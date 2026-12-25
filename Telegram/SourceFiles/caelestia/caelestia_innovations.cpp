#include "caelestia/caelestia_innovations.h"

#include "base/flat_set.h"
#include "base/unixtime.h"
#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_streamer.h"
#include "calls/calls_call.h"
#include "calls/calls_instance.h"
#include "calls/group/calls_group_call.h"
#include "core/application.h"
#include "core/click_handler_types.h"
#include "data/data_channel.h"
#include "data/data_document.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_indexed_list.h"
#include "dialogs/dialogs_main_list.h"
#include "dialogs/dialogs_row.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "mainwidget.h"
#include "media/audio/media_audio.h"
#include "media/player/media_player_instance.h"
#include "settings/settings_common.h"
#include "ui/layers/generic_box.h"
#include "ui/text/text_entity.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_separate_id.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLocale>
#include <QtCore/QProcess>
#include <QtCore/QProcessEnvironment>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtCore/QUuid>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include <QtGui/QImage>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <algorithm>
#include <cmath>
#include <deque>
#include <unordered_map>
#include <vector>

namespace Caelestia {
namespace {

constexpr auto kMaxSearchResults = 50;
constexpr auto kMaxDiffLines = 350;
constexpr auto kFfmpegTimeoutMs = 20000;
constexpr auto kDuckingTimeoutMs = 3000;
constexpr auto kDuckRampStepMs = 45;
constexpr auto kRestoreRampStepMs = 60;
constexpr auto kDuckRescanIntervalMs = 1500;
constexpr auto kVoiceStopGraceMs = 140;

struct SavedStream {
	int origPercent = 100;
	int currentPercent = 100;
	int targetPercent = 20;
	QString appName;
};

struct QueuedPactlCmd {
	QString script;
	Fn<void()> onDone;
};

struct DuckingState {
	bool voiceOrRoundActive = false;
	bool callActive = false;
	bool groupCallActive = false;
	bool ducked = false;
	uint64 generation = 0;
	std::unordered_map<QString, SavedStream> savedVolumes;
	std::deque<QueuedPactlCmd> cmdQueue;
	QProcess *activeCmd = nullptr;
	QProcess *listProc = nullptr;
	QTimer *rampTimer = nullptr;
	QMetaObject::Connection rampConn;
	QTimer *rescanTimer = nullptr;
	QTimer *voiceStopGraceTimer = nullptr;
	rpl::lifetime callStateLifetime;
	rpl::lifetime groupCallStateLifetime;
};

struct ParsedSinkInput {
	QString id;
	QString appName;
	int volumePercent = 100;
	bool corked = false;
};

[[nodiscard]] QProcessEnvironment PactlEnvironment() {
	auto env = QProcessEnvironment::systemEnvironment();
	env.insert(u"LC_ALL"_q, u"C"_q);
	env.insert(u"LANG"_q, u"C"_q);
	return env;
}

[[nodiscard]] bool IsNumericId(const QString &id) {
	return !id.isEmpty() && std::all_of(id.begin(), id.end(), [](QChar c) {
		return c.isDigit();
	});
}

[[nodiscard]] QString DuckingStatePath() {
	return cWorkingDir() + u"tdata/caelestia_ducking_state.json"_q;
}

void SaveDuckingState(const std::shared_ptr<DuckingState> &state) {
	const auto path = DuckingStatePath();
	if (state->savedVolumes.empty()) {
		QFile::remove(path);
		return;
	}
	QJsonArray streams;
	for (const auto &[id, entry] : state->savedVolumes) {
		QJsonObject obj;
		obj.insert(u"id"_q, id);
		obj.insert(u"app"_q, entry.appName);
		obj.insert(u"orig"_q, entry.origPercent);
		obj.insert(u"target"_q, entry.targetPercent);
		streams.push_back(obj);
	}
	QJsonObject root;
	root.insert(u"streams"_q, streams);
	QDir().mkpath(QFileInfo(path).absolutePath());
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly)) {
		return;
	}
	file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
	file.commit();
}

[[nodiscard]] QString SinkInputProperty(const QString &block, QStringView key) {
	for (const auto &rawLine : block.split(u'\n')) {
		const auto line = rawLine.trimmed();
		if (!line.startsWith(key)) {
			continue;
		}
		const auto rest = line.mid(key.size()).trimmed();
		if (!rest.startsWith(u'=')) {
			continue;
		}
		auto value = rest.mid(1).trimmed();
		if (value.size() >= 2 && value.startsWith(u'"') && value.endsWith(u'"')) {
			value = value.mid(1, value.size() - 2);
		}
		return value;
	}
	return {};
}

[[nodiscard]] bool IsSinkInputCorked(const QString &block) {
	for (const auto &rawLine : block.split(u'\n')) {
		if (rawLine.trimmed().compare(u"Corked: yes"_q, Qt::CaseInsensitive) == 0) {
			return true;
		}
	}
	return SinkInputProperty(block, u"pulse.corked").compare(
		u"true"_q,
		Qt::CaseInsensitive) == 0;
}

[[nodiscard]] QString SinkInputHeaderField(const QString &block, QStringView key) {
	for (const auto &rawLine : block.split(u'\n')) {
		const auto line = rawLine.trimmed();
		if (line.compare(u"Properties:"_q, Qt::CaseInsensitive) == 0) {
			break;
		}
		if (!line.startsWith(key)) {
			continue;
		}
		return line.mid(key.size()).trimmed();
	}
	return {};
}

[[nodiscard]] bool ContainsSelfAppIdentity(const QString &value) {
	return value.contains(u"caelestia-gram"_q, Qt::CaseInsensitive)
		|| value.contains(u"caelestiagram"_q, Qt::CaseInsensitive)
		|| value.contains(u"telegram"_q, Qt::CaseInsensitive);
}

[[nodiscard]] base::flat_set<QString> ParseSelfClientIds(
		const QString &clientsOutput,
		const QString &selfPid) {
	base::flat_set<QString> result;
	const auto blocks = clientsOutput.split(u"Client #"_q, Qt::SkipEmptyParts);
	for (const auto &block : blocks) {
		const auto nl = block.indexOf(u'\n');
		const auto id = (nl > 0 ? block.left(nl) : block).trimmed();
		if (!IsNumericId(id)) {
			continue;
		}
		const auto appProcPid = SinkInputProperty(block, u"application.process.id");
		const auto pwSecPid = SinkInputProperty(block, u"pipewire.sec.pid");
		const auto appBinary = SinkInputProperty(block, u"application.process.binary");
		const auto appName = SinkInputProperty(block, u"application.name");
		const auto appId = SinkInputProperty(block, u"application.id");
		const auto portalAppId = SinkInputProperty(block, u"pipewire.access.portal.app_id");
		const auto iconName = SinkInputProperty(block, u"application.icon_name");
		const auto isSelf = (appProcPid == selfPid)
			|| (pwSecPid == selfPid)
			|| ContainsSelfAppIdentity(appBinary)
			|| ContainsSelfAppIdentity(appName)
			|| ContainsSelfAppIdentity(appId)
			|| ContainsSelfAppIdentity(portalAppId)
			|| ContainsSelfAppIdentity(iconName);
		if (!isSelf) {
			continue;
		}
		result.insert(id);
		const auto objectId = SinkInputProperty(block, u"object.id");
		if (IsNumericId(objectId)) {
			result.insert(objectId);
		}
		const auto objectSerial = SinkInputProperty(block, u"object.serial");
		if (IsNumericId(objectSerial)) {
			result.insert(objectSerial);
		}
	}
	return result;
}

[[nodiscard]] bool IsExcludedFromDucking(
		const QString &block,
		const QString &selfPid,
		const base::flat_set<QString> &selfClientIds) {
	const auto headerClient = SinkInputHeaderField(block, u"Client:");
	const auto propClientId = SinkInputProperty(block, u"client.id");
	if ((!headerClient.isEmpty() && selfClientIds.contains(headerClient))
		|| (!propClientId.isEmpty() && selfClientIds.contains(propClientId))) {
		return true;
	}
	const auto appProcPid = SinkInputProperty(block, u"application.process.id");
	const auto pwSecPid = SinkInputProperty(block, u"pipewire.sec.pid");
	if (appProcPid == selfPid || pwSecPid == selfPid) {
		return true;
	}
	const auto appBinary = SinkInputProperty(block, u"application.process.binary");
	const auto appName = SinkInputProperty(block, u"application.name");
	const auto appId = SinkInputProperty(block, u"application.id");
	const auto portalAppId = SinkInputProperty(block, u"pipewire.access.portal.app_id");
	const auto iconName = SinkInputProperty(block, u"application.icon_name");
	const auto nodeName = SinkInputProperty(block, u"node.name");
	const auto nodeDesc = SinkInputProperty(block, u"node.description");
	const auto deviceDesc = SinkInputProperty(block, u"device.description");
	const auto mediaName = SinkInputProperty(block, u"media.name");
	const auto presenceKey = SinkInputProperty(block, u"app.presence.key");
	if (ContainsSelfAppIdentity(appBinary)
		|| ContainsSelfAppIdentity(appName)
		|| ContainsSelfAppIdentity(appId)
		|| ContainsSelfAppIdentity(portalAppId)
		|| ContainsSelfAppIdentity(iconName)
		|| ContainsSelfAppIdentity(nodeName)
		|| ContainsSelfAppIdentity(nodeDesc)
		|| ContainsSelfAppIdentity(deviceDesc)
		|| ContainsSelfAppIdentity(mediaName)
		|| ContainsSelfAppIdentity(presenceKey)) {
		return true;
	}
	const auto mediaRole = SinkInputProperty(block, u"media.role");
	if (mediaRole.compare(u"Notification"_q, Qt::CaseInsensitive) == 0
		|| mediaRole.compare(u"Event"_q, Qt::CaseInsensitive) == 0
		|| appName.compare(u"pw-play"_q, Qt::CaseInsensitive) == 0
		|| appName.compare(u"paplay"_q, Qt::CaseInsensitive) == 0
		|| appName.compare(u"canberra"_q, Qt::CaseInsensitive) == 0
		|| appBinary.compare(u"pw-play"_q, Qt::CaseInsensitive) == 0
		|| appBinary.compare(u"paplay"_q, Qt::CaseInsensitive) == 0
		|| block.contains(u"libcanberra"_q, Qt::CaseInsensitive)) {
		return true;
	}
	const auto nodeVirtual = SinkInputProperty(block, u"node.virtual");
	const auto nodeLoopback = SinkInputProperty(block, u"node.loopback");
	const auto presencePlaceholder = SinkInputProperty(block, u"app.presence.placeholder");
	const auto nodePassive = SinkInputProperty(block, u"node.passive");
	const auto targetObject = SinkInputProperty(block, u"target.object");
	const auto isLoopbackIdentity = [&](const QString &v) {
		return v.contains(u"pw-loopback"_q, Qt::CaseInsensitive)
			|| v.contains(u"loopback-"_q, Qt::CaseInsensitive)
			|| v.contains(u"linuxsoundboard"_q, Qt::CaseInsensitive)
			|| v.contains(u"easyeffects"_q, Qt::CaseInsensitive);
	};
	if (nodeVirtual.compare(u"true"_q, Qt::CaseInsensitive) == 0
		|| nodeLoopback.compare(u"true"_q, Qt::CaseInsensitive) == 0
		|| presencePlaceholder.compare(u"true"_q, Qt::CaseInsensitive) == 0
		|| nodePassive.compare(u"true"_q, Qt::CaseInsensitive) == 0
		|| targetObject.compare(u"app_presence_void"_q, Qt::CaseInsensitive) == 0
		|| appName.compare(u"all"_q, Qt::CaseInsensitive) == 0
		|| mediaName.compare(u"all"_q, Qt::CaseInsensitive) == 0
		|| isLoopbackIdentity(appBinary)
		|| isLoopbackIdentity(appName)
		|| isLoopbackIdentity(nodeName)) {
		return true;
	}
	return false;
}

[[nodiscard]] int ParseSinkInputVolumePercent(const QString &block) {
	static const auto kVolRe = QRegularExpression(
		uR"(Volume:[^\n]*?\b(\d+)%)"_q);
	const auto match = kVolRe.match(block);
	if (!match.hasMatch()) {
		return 100;
	}
	auto ok = false;
	const auto pct = match.captured(1).toInt(&ok);
	return ok ? std::clamp(pct, 0, 150) : 100;
}

[[nodiscard]] std::vector<ParsedSinkInput> ParseSinkInputs(
		const QString &output,
		const QString &selfPid) {
	static const auto kSep = u"\n===CAELESTIA_SINK_INPUTS===\n"_q;
	const auto sepIdx = output.indexOf(kSep);
	const auto selfClientIds = (sepIdx >= 0)
		? ParseSelfClientIds(output.left(sepIdx), selfPid)
		: base::flat_set<QString>();
	const auto sinksOutput = (sepIdx >= 0)
		? output.mid(sepIdx + kSep.size())
		: output;
	std::vector<ParsedSinkInput> result;
	const auto blocks = sinksOutput.split(u"Sink Input #"_q, Qt::SkipEmptyParts);
	for (const auto &block : blocks) {
		const auto nl = block.indexOf(u'\n');
		const auto id = (nl > 0 ? block.left(nl) : block).trimmed();
		if (!IsNumericId(id) || IsExcludedFromDucking(block, selfPid, selfClientIds)) {
			continue;
		}
		result.push_back({
			.id = id,
			.appName = SinkInputProperty(block, u"application.name"),
			.volumePercent = ParseSinkInputVolumePercent(block),
			.corked = IsSinkInputCorked(block),
		});
	}
	return result;
}

[[nodiscard]] QString BuildPactlBatch(
		const std::vector<std::pair<QString, int>> &updates) {
	QStringList parts;
	parts.reserve(int(updates.size()));
	for (const auto &[id, percent] : updates) {
		if (!IsNumericId(id)) {
			continue;
		}
		parts.push_back(
			u"pactl set-sink-input-volume %1 %2% 2>/dev/null"_q.arg(
				id,
				QString::number(std::clamp(percent, 0, 150))));
	}
	return parts.join(u"; "_q);
}

void CancelPendingListProc(const std::shared_ptr<DuckingState> &state) {
	if (!state->listProc) {
		return;
	}
	const auto proc = state->listProc;
	state->listProc = nullptr;
	proc->disconnect();
	if (proc->state() != QProcess::NotRunning) {
		QObject::connect(
			proc,
			&QProcess::finished,
			proc,
			&QObject::deleteLater);
		proc->kill();
		QTimer::singleShot(1000, proc, &QObject::deleteLater);
	} else {
		proc->deleteLater();
	}
}

void PumpPactlQueue(const std::shared_ptr<DuckingState> &state) {
	if (state->activeCmd || state->cmdQueue.empty()) {
		return;
	}
	auto cmd = std::move(state->cmdQueue.front());
	state->cmdQueue.pop_front();

	const auto proc = new QProcess();
	state->activeCmd = proc;
	proc->setProcessEnvironment(PactlEnvironment());

	const auto handled = std::make_shared<bool>(false);
	const auto timeout = new QTimer(proc);
	timeout->setSingleShot(true);
	const auto onDone = std::move(cmd.onDone);

	const auto finalize = [=](bool timedOut) {
		if (*handled) {
			return;
		}
		*handled = true;
		timeout->stop();
		proc->disconnect();
		if (state->activeCmd == proc) {
			state->activeCmd = nullptr;
		}
		if (timedOut && proc->state() != QProcess::NotRunning) {
			QObject::connect(
				proc,
				&QProcess::finished,
				proc,
				&QObject::deleteLater);
			proc->kill();
			QTimer::singleShot(1000, proc, &QObject::deleteLater);
		} else {
			proc->deleteLater();
		}
		if (onDone) {
			onDone();
		}
		PumpPactlQueue(state);
	};

	QObject::connect(timeout, &QTimer::timeout, proc, [=] {
		finalize(true);
	});
	QObject::connect(
		proc,
		&QProcess::finished,
		proc,
		[=](int, QProcess::ExitStatus) { finalize(false); });
	QObject::connect(
		proc,
		&QProcess::errorOccurred,
		proc,
		[=](QProcess::ProcessError) { finalize(false); });

	timeout->start(kDuckingTimeoutMs);
	proc->start(u"sh"_q, { u"-c"_q, cmd.script });
}

void EnqueuePactlBatch(
		const std::shared_ptr<DuckingState> &state,
		const std::vector<std::pair<QString, int>> &updates,
		Fn<void()> onDone = nullptr) {
	const auto script = BuildPactlBatch(updates);
	if (script.isEmpty()) {
		if (onDone) {
			onDone();
		}
		return;
	}
	state->cmdQueue.push_back({ script, std::move(onDone) });
	PumpPactlQueue(state);
}

void StopRampTimer(const std::shared_ptr<DuckingState> &state) {
	if (state->rampConn) {
		QObject::disconnect(state->rampConn);
		state->rampConn = {};
	}
	if (state->rampTimer) {
		state->rampTimer->stop();
	}
}

struct RampContext {
	struct Entry {
		QString id;
		int start = 100;
		int dest = 100;
	};
	uint64 gen = 0;
	std::vector<Entry> entries;
	std::vector<double> fractions;
	int stepMs = 45;
	Fn<void()> onFinished;
};

void RunRampStep(
		const std::shared_ptr<DuckingState> &state,
		const std::shared_ptr<RampContext> &ctx,
		size_t stepIndex) {
	if (ctx->gen != state->generation || stepIndex >= ctx->fractions.size()) {
		return;
	}
	const auto isLast = (stepIndex + 1 >= ctx->fractions.size());
	const auto f = ctx->fractions[stepIndex];
	std::vector<std::pair<QString, int>> updates;
	updates.reserve(ctx->entries.size());
	for (const auto &entry : ctx->entries) {
		const auto vol = isLast
			? entry.dest
			: std::clamp(
				int(std::lround(entry.start + (entry.dest - entry.start) * f)),
				0,
				150);
		if (const auto it = state->savedVolumes.find(entry.id);
			it != state->savedVolumes.end()) {
			it->second.currentPercent = vol;
		}
		updates.emplace_back(entry.id, vol);
	}
	EnqueuePactlBatch(
		state,
		updates,
		isLast ? ctx->onFinished : nullptr);
	if (!isLast && state->rampTimer) {
		StopRampTimer(state);
		state->rampConn = QObject::connect(
			state->rampTimer,
			&QTimer::timeout,
			state->rampTimer,
			[=] { RunRampStep(state, ctx, stepIndex + 1); });
		state->rampTimer->start(ctx->stepMs);
	}
}

void StartVolumeRamp(
		const std::shared_ptr<DuckingState> &state,
		uint64 gen,
		const std::vector<double> &fractions,
		int stepMs,
		bool toOriginal,
		const std::vector<QString> &idsFilter,
		Fn<void()> onFinished = nullptr) {
	auto ctx = std::make_shared<RampContext>();
	ctx->gen = gen;
	ctx->fractions = fractions;
	ctx->stepMs = stepMs;
	ctx->onFinished = std::move(onFinished);

	const auto collect = [&](const QString &id, const SavedStream &s) {
		const auto dest = toOriginal ? s.origPercent : s.targetPercent;
		if (s.currentPercent == dest) {
			return;
		}
		ctx->entries.push_back({ id, s.currentPercent, dest });
	};
	if (idsFilter.empty()) {
		for (const auto &[id, s] : state->savedVolumes) {
			collect(id, s);
		}
	} else {
		for (const auto &id : idsFilter) {
			if (const auto it = state->savedVolumes.find(id);
				it != state->savedVolumes.end()) {
				collect(id, it->second);
			}
		}
	}
	if (ctx->entries.empty() || ctx->fractions.empty()) {
		if (ctx->onFinished) {
			ctx->onFinished();
		}
		return;
	}
	RunRampStep(state, ctx, 0);
}

void RestoreDuckedVolumes(const std::shared_ptr<DuckingState> &state) {
	CancelPendingListProc(state);
	StopRampTimer(state);
	if (state->rescanTimer) {
		state->rescanTimer->stop();
	}
	state->cmdQueue.clear();
	const auto gen = ++state->generation;
	if (state->savedVolumes.empty()) {
		QFile::remove(DuckingStatePath());
		return;
	}
	StartVolumeRamp(
		state,
		gen,
		{ 0.30, 0.60, 0.85, 1.00 },
		kRestoreRampStepMs,
		true,
		{},
		[=] {
			if (gen == state->generation && !state->ducked) {
				state->savedVolumes.clear();
				QFile::remove(DuckingStatePath());
			}
		});
}

void RestoreDuckedVolumesSync(const std::shared_ptr<DuckingState> &state) {
	++state->generation;
	StopRampTimer(state);
	if (state->rescanTimer) {
		state->rescanTimer->stop();
	}
	if (state->voiceStopGraceTimer) {
		state->voiceStopGraceTimer->stop();
	}
	CancelPendingListProc(state);
	state->cmdQueue.clear();
	if (state->activeCmd) {
		const auto proc = state->activeCmd;
		state->activeCmd = nullptr;
		proc->disconnect();
		if (proc->state() != QProcess::NotRunning) {
			proc->waitForFinished(300);
		}
		proc->deleteLater();
	}
	if (!state->savedVolumes.empty()) {
		std::vector<std::pair<QString, int>> updates;
		updates.reserve(state->savedVolumes.size());
		for (const auto &[id, entry] : state->savedVolumes) {
			updates.emplace_back(id, entry.origPercent);
		}
		const auto script = BuildPactlBatch(updates);
		if (!script.isEmpty()) {
			QProcess::execute(u"sh"_q, { u"-c"_q, script });
		}
		state->savedVolumes.clear();
	}
	QFile::remove(DuckingStatePath());
}

void ApplyAudioDucking(
		const std::shared_ptr<DuckingState> &state,
		int targetPercent,
		bool isRescan) {
	const auto clampedTarget = std::clamp(targetPercent, 0, 100);
	uint64 gen = state->generation;
	if (!isRescan) {
		CancelPendingListProc(state);
		StopRampTimer(state);
		state->cmdQueue.clear();
		gen = ++state->generation;
	} else if (!state->ducked
		|| state->listProc
		|| (state->rampTimer && state->rampTimer->isActive())) {
		return;
	}

	const auto proc = new QProcess();
	state->listProc = proc;
	proc->setProcessEnvironment(PactlEnvironment());

	const auto handled = std::make_shared<bool>(false);
	const auto timeout = new QTimer(proc);
	timeout->setSingleShot(true);
	const auto selfPid = QString::number(QCoreApplication::applicationPid());

	const auto cleanupProc = [=](bool killIfRunning) {
		proc->disconnect();
		if (state->listProc == proc) {
			state->listProc = nullptr;
		}
		if (killIfRunning && proc->state() != QProcess::NotRunning) {
			QObject::connect(
				proc,
				&QProcess::finished,
				proc,
				&QObject::deleteLater);
			proc->kill();
			QTimer::singleShot(1000, proc, &QObject::deleteLater);
		} else {
			proc->deleteLater();
		}
	};

	const auto finish = [=](int exitCode, QProcess::ExitStatus status) {
		if (*handled) {
			return;
		}
		*handled = true;
		timeout->stop();
		if (status == QProcess::NormalExit
			&& exitCode == 0
			&& state->ducked
			&& gen == state->generation) {
			const auto output = QString::fromUtf8(proc->readAllStandardOutput());
			const auto liveStreams = ParseSinkInputs(output, selfPid);
			std::vector<QString> newIds;
			for (const auto &stream : liveStreams) {
				auto it = state->savedVolumes.find(stream.id);
				if (it == state->savedVolumes.end()) {
					if (stream.corked || stream.volumePercent <= clampedTarget) {
						continue;
					}
					state->savedVolumes.emplace(
						stream.id,
						SavedStream{
							.origPercent = stream.volumePercent,
							.currentPercent = stream.volumePercent,
							.targetPercent = std::min(stream.volumePercent, clampedTarget),
							.appName = stream.appName,
						});
					newIds.push_back(stream.id);
				} else if (!isRescan) {
					it->second.targetPercent = std::min(
						it->second.origPercent,
						clampedTarget);
				}
			}
			SaveDuckingState(state);
			if (!isRescan) {
				StartVolumeRamp(
					state,
					gen,
					{ 0.45, 0.80, 1.00 },
					kDuckRampStepMs,
					false,
					{});
				if (state->rescanTimer) {
					state->rescanTimer->start(kDuckRescanIntervalMs);
				}
			} else if (!newIds.empty()) {
				StartVolumeRamp(
					state,
					gen,
					{ 0.45, 0.80, 1.00 },
					kDuckRampStepMs,
					false,
					newIds);
			}
		}
		cleanupProc(false);
	};

	QObject::connect(timeout, &QTimer::timeout, proc, [=] {
		if (!*handled) {
			*handled = true;
			cleanupProc(true);
		}
	});
	QObject::connect(proc, &QProcess::finished, proc, finish);
	QObject::connect(
		proc,
		&QProcess::errorOccurred,
		proc,
		[=](QProcess::ProcessError) {
			if (!*handled) {
				*handled = true;
				timeout->stop();
				cleanupProc(false);
			}
		});
	timeout->start(kDuckingTimeoutMs);
	proc->start(
		u"sh"_q,
		{
			u"-c"_q,
			u"pactl list clients 2>/dev/null; printf '\\n===CAELESTIA_SINK_INPUTS===\\n'; pactl list sink-inputs 2>/dev/null"_q,
		});
}

void RecoverStaleDuckingState(const std::shared_ptr<DuckingState> &state) {
	const auto path = DuckingStatePath();
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	const auto doc = QJsonDocument::fromJson(file.readAll());
	file.close();
	if (!doc.isObject()) {
		QFile::remove(path);
		return;
	}
	struct StaleEntry {
		QString id;
		QString appName;
		int orig = 100;
		int target = 20;
	};
	std::vector<StaleEntry> entries;
	for (const auto &val : doc.object().value(u"streams"_q).toArray()) {
		const auto obj = val.toObject();
		const auto id = obj.value(u"id"_q).toString();
		const auto orig = std::clamp(obj.value(u"orig"_q).toInt(100), 0, 150);
		const auto target = std::clamp(obj.value(u"target"_q).toInt(20), 0, 150);
		if (IsNumericId(id) && orig > target) {
			entries.push_back({
				.id = id,
				.appName = obj.value(u"app"_q).toString(),
				.orig = orig,
				.target = target,
			});
		}
	}
	if (entries.empty()) {
		QFile::remove(path);
		return;
	}

	const auto proc = new QProcess();
	proc->setProcessEnvironment(PactlEnvironment());
	const auto handled = std::make_shared<bool>(false);
	const auto timeout = new QTimer(proc);
	timeout->setSingleShot(true);
	const auto selfPid = QString::number(QCoreApplication::applicationPid());

	const auto cleanupProc = [=](bool killIfRunning) {
		proc->disconnect();
		if (killIfRunning && proc->state() != QProcess::NotRunning) {
			QObject::connect(
				proc,
				&QProcess::finished,
				proc,
				&QObject::deleteLater);
			proc->kill();
			QTimer::singleShot(1000, proc, &QObject::deleteLater);
		} else {
			proc->deleteLater();
		}
	};

	const auto finish = [=](int exitCode, QProcess::ExitStatus status) {
		if (*handled) {
			return;
		}
		*handled = true;
		timeout->stop();
		if (status == QProcess::NormalExit
			&& exitCode == 0
			&& !state->ducked) {
			const auto liveStreams = ParseSinkInputs(
				QString::fromUtf8(proc->readAllStandardOutput()),
				selfPid);
			std::vector<std::pair<QString, int>> updates;
			for (const auto &saved : entries) {
				auto matched = false;
				for (const auto &live : liveStreams) {
					if (live.id != saved.id) {
						continue;
					}
					if (!saved.appName.isEmpty() && live.appName != saved.appName) {
						continue;
					}
					matched = true;
					if (live.volumePercent < saved.orig) {
						updates.emplace_back(live.id, saved.orig);
					}
					break;
				}
				if (!matched && !saved.appName.isEmpty()) {
					for (const auto &live : liveStreams) {
						if (live.appName == saved.appName
							&& live.volumePercent <= saved.target + 2
							&& live.volumePercent < saved.orig) {
							updates.emplace_back(live.id, saved.orig);
						}
					}
				}
			}
			EnqueuePactlBatch(state, updates);
		}
		if (!state->ducked) {
			QFile::remove(path);
		}
		cleanupProc(false);
	};

	QObject::connect(timeout, &QTimer::timeout, proc, [=] {
		if (!*handled) {
			*handled = true;
			cleanupProc(true);
		}
	});
	QObject::connect(proc, &QProcess::finished, proc, finish);
	QObject::connect(
		proc,
		&QProcess::errorOccurred,
		proc,
		[=](QProcess::ProcessError) {
			if (!*handled) {
				*handled = true;
				timeout->stop();
				cleanupProc(false);
			}
		});
	timeout->start(kDuckingTimeoutMs);
	proc->start(
		u"sh"_q,
		{
			u"-c"_q,
			u"pactl list clients 2>/dev/null; printf '\\n===CAELESTIA_SINK_INPUTS===\\n'; pactl list sink-inputs 2>/dev/null"_q,
		});
}

[[nodiscard]] bool IsCallStateDucking(Calls::Call::State state) {
	using State = Calls::Call::State;
	return state != State::FailedHangingUp
		&& state != State::Failed
		&& state != State::HangingUp
		&& state != State::MigrationHangingUp
		&& state != State::Ended
		&& state != State::EndedByOtherDevice
		&& state != State::Busy
		&& state != State::WaitingUserConfirmation;
}

[[nodiscard]] bool IsGroupCallStateDucking(Calls::GroupCall::State state) {
	using State = Calls::GroupCall::State;
	return state != State::FailedHangingUp
		&& state != State::Failed
		&& state != State::HangingUp
		&& state != State::Ended;
}

[[nodiscard]] bool IsMixerTypePlaying(AudioMsgId::Type type) {
	const auto mixer = Media::Player::mixer();
	if (!mixer) {
		return false;
	}
	const auto s = mixer->currentState(type);
	if (!s.id
		|| Media::Player::IsStoppedOrStopping(s.state)
		|| Media::Player::IsPausedOrPausing(s.state)) {
		return false;
	}
	if (type == AudioMsgId::Type::Song && mixer->getSongVolume() <= 0.001) {
		return false;
	}
	if (type == AudioMsgId::Type::Video && mixer->getVideoVolume() <= 0.001) {
		return false;
	}
	return true;
}

[[nodiscard]] bool IsAnyMediaAudioPlaying() {
	return IsMixerTypePlaying(AudioMsgId::Type::Voice)
		|| IsMixerTypePlaying(AudioMsgId::Type::Song)
		|| IsMixerTypePlaying(AudioMsgId::Type::Video);
}

[[nodiscard]] QString SwitchKeyboardLayout(const QString &input) {
	static const auto kEn = QString::fromUtf8(
		"`qwertyuiop[]asdfghjkl;'zxcvbnm,./"
		"~QWERTYUIOP{}ASDFGHJKL:\"ZXCVBNM<>?");
	static const auto kRu = QString::fromUtf8(
		"ёйцукенгшщзхъфывапролджэячсмитьбю."
		"ЁЙЦУКЕНГШЩЗХЪФЫВАПРОЛДЖЭЯЧСМИТЬБЮ,");
	QString out;
	out.reserve(input.size());
	for (const auto ch : input) {
		if (const auto idx = kEn.indexOf(ch); idx >= 0 && idx < kRu.size()) {
			out.append(kRu.at(idx));
		} else if (const auto ridx = kRu.indexOf(ch);
			ridx >= 0 && ridx < kEn.size()) {
			out.append(kEn.at(ridx));
		} else {
			out.append(ch);
		}
	}
	return out;
}

[[nodiscard]] bool ItemHasCode(not_null<HistoryItem*> item) {
	const auto &text = item->originalText();
	for (const auto &entity : text.entities) {
		if (entity.type() == EntityType::Code
			|| entity.type() == EntityType::Pre) {
			return true;
		}
	}
	return text.text.contains(u"```"_q);
}

[[nodiscard]] bool ItemHasLink(not_null<HistoryItem*> item) {
	const auto &text = item->originalText();
	for (const auto &entity : text.entities) {
		if (entity.type() == EntityType::Url
			|| entity.type() == EntityType::CustomUrl) {
			return true;
		}
	}
	return text.text.contains(u"http://"_q, Qt::CaseInsensitive)
		|| text.text.contains(u"https://"_q, Qt::CaseInsensitive);
}

[[nodiscard]] bool ItemHasFile(not_null<HistoryItem*> item) {
	if (const auto media = item->media()) {
		return media->document() != nullptr;
	}
	return false;
}

[[nodiscard]] QString ScratchpadPath() {
	return cWorkingDir() + u"tdata/caelestia_scratchpad.json"_q;
}

[[nodiscard]] QJsonObject LoadScratchpadRoot() {
	QFile file(ScratchpadPath());
	if (!file.open(QIODevice::ReadOnly)) {
		return {};
	}
	const auto doc = QJsonDocument::fromJson(file.readAll());
	return doc.isObject() ? doc.object() : QJsonObject();
}

void SaveScratchpadRoot(const QJsonObject &root) {
	const auto path = ScratchpadPath();
	QDir().mkpath(QFileInfo(path).absolutePath());
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly)) {
		return;
	}
	file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
	file.commit();
}

[[nodiscard]] QString ExtractCodeFromItem(not_null<HistoryItem*> item) {
	const auto &text = item->originalText();
	QStringList parts;
	for (const auto &entity : text.entities) {
		if (entity.type() == EntityType::Pre
			|| entity.type() == EntityType::Code) {
			const auto slice = text.text.mid(entity.offset(), entity.length());
			if (!slice.trimmed().isEmpty()) {
				parts.push_back(slice);
			}
		}
	}
	if (!parts.isEmpty()) {
		return parts.join(u"\n\n"_q);
	}
	return text.text;
}

[[nodiscard]] HistoryItem *FindPreviousCodeItem(not_null<HistoryItem*> item) {
	const auto history = item->history();
	auto passedTarget = false;
	for (auto bi = history->blocks.rbegin();
		bi != history->blocks.rend();
		++bi) {
		const auto &msgs = (*bi)->messages;
		for (auto mi = msgs.rbegin(); mi != msgs.rend(); ++mi) {
			const auto cur = (*mi)->data();
			if (!passedTarget) {
				if (cur == item) {
					passedTarget = true;
				}
				continue;
			}
			if (cur->isRegular() && ItemHasCode(cur)) {
				return cur;
			}
		}
	}
	return nullptr;
}

[[nodiscard]] QString BuildLineDiff(
		const QString &oldText,
		const QString &newText) {
	auto a = oldText.split(u'\n');
	auto b = newText.split(u'\n');
	if (a.size() > kMaxDiffLines) {
		a = a.mid(0, kMaxDiffLines);
	}
	if (b.size() > kMaxDiffLines) {
		b = b.mid(0, kMaxDiffLines);
	}
	const auto n = int(a.size());
	const auto m = int(b.size());
	std::vector<std::vector<int>> dp(n + 1, std::vector<int>(m + 1, 0));
	for (auto i = n - 1; i >= 0; --i) {
		for (auto j = m - 1; j >= 0; --j) {
			if (a[i] == b[j]) {
				dp[i][j] = 1 + dp[i + 1][j + 1];
			} else {
				dp[i][j] = std::max(dp[i + 1][j], dp[i][j + 1]);
			}
		}
	}
	QStringList out;
	auto i = 0;
	auto j = 0;
	while (i < n && j < m) {
		if (a[i] == b[j]) {
			out.push_back(u"  "_q + a[i]);
			++i;
			++j;
		} else if (dp[i + 1][j] >= dp[i][j + 1]) {
			out.push_back(u"- "_q + a[i]);
			++i;
		} else {
			out.push_back(u"+ "_q + b[j]);
			++j;
		}
	}
	while (i < n) {
		out.push_back(u"- "_q + a[i++]);
	}
	while (j < m) {
		out.push_back(u"+ "_q + b[j++]);
	}
	return out.join(u'\n');
}

[[nodiscard]] bool LooksLikeMermaid(const QString &code) {
	const auto trimmed = code.trimmed();
	static const QStringList kPrefixes = {
		u"graph "_q,
		u"flowchart "_q,
		u"sequenceDiagram"_q,
		u"classDiagram"_q,
		u"stateDiagram"_q,
		u"erDiagram"_q,
		u"gantt"_q,
		u"pie "_q,
		u"mindmap"_q,
		u"timeline"_q,
		u"gitGraph"_q,
	};
	for (const auto &prefix : kPrefixes) {
		if (trimmed.startsWith(prefix, Qt::CaseInsensitive)) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] QString DisplayPeerName(not_null<const PeerData*> peer) {
	if (Streamer::DemoMode()) {
		return Streamer::DemoName(peer);
	}
	if (Streamer::HideNameOf(peer) || Streamer::ForPeer(peer).name) {
		return Streamer::PlaceholderName();
	}
	return peer->name();
}

[[nodiscard]] std::vector<PeerData*> CollectRecentAndLoadedPeers(
		not_null<Main::Session*> session) {
	auto result = std::vector<PeerData*>();
	base::flat_set<PeerId> seen;
	const auto decoy = DecoyModeActive();
	for (const auto row : *session->data().chatsList()->indexed()) {
		if (const auto history = row->history()) {
			const auto peer = history->peer;
			if (!peer->name().isEmpty()
				&& !(decoy && IsDecoyHiddenPeer(peer->id.value))
				&& seen.insert(peer->id).second) {
				result.push_back(peer.get());
			}
		}
	}
	const auto appendPeer = [&](not_null<PeerData*> peer) {
		if (!peer->name().isEmpty()
			&& !(decoy && IsDecoyHiddenPeer(peer->id.value))
			&& seen.insert(peer->id).second) {
			result.push_back(peer.get());
		}
	};
	session->data().enumerateUsers(appendPeer);
	session->data().enumerateGroups(appendPeer);
	session->data().enumerateBroadcasts([&](not_null<ChannelData*> channel) {
		appendPeer(channel);
	});
	return result;
}

void PopulatePeerCsvChecklist(
		not_null<Ui::GenericBox*> box,
		not_null<Main::Session*> session,
		const QString &peersKey) {
	const auto peers = CollectRecentAndLoadedPeers(session);
	for (const auto peer : peers) {
		const auto peerId = peer->id.value;
		const auto check = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				DisplayPeerName(peer),
				PeerInCsv(peersKey, peerId),
				st::defaultBoxCheckbox),
			st::boxRowPadding + QMargins(0, 4, 0, 4));
		check->checkedChanges() | rpl::on_next([=](bool checked) {
			SetPeerInCsv(peersKey, peerId, checked);
		}, check->lifetime());
	}
}

[[nodiscard]] QString ExtractRawHost(const QString &url) {
	auto rest = url.trimmed();
	const auto schemeIdx = rest.indexOf(u"://"_q);
	if (schemeIdx >= 0) {
		rest = rest.mid(schemeIdx + 3);
	}
	const auto atIdx = rest.indexOf(u'@');
	const auto slashIdx = rest.indexOf(u'/');
	if (atIdx >= 0 && (slashIdx < 0 || atIdx < slashIdx)) {
		rest = rest.mid(atIdx + 1);
	}
	const auto endIdx = rest.indexOf(QRegularExpression(u"[/?#:]"_q));
	if (endIdx >= 0) {
		rest = rest.left(endIdx);
	}
	return rest;
}

} // namespace

void StartInnovations() {
	static auto started = false;
	if (started) {
		return;
	}
	started = true;

	static auto lifetime = rpl::lifetime();
	const auto state = std::make_shared<DuckingState>();
	const auto app = QCoreApplication::instance();

	state->rampTimer = new QTimer(app);
	state->rampTimer->setSingleShot(true);
	state->rescanTimer = new QTimer(app);
	state->voiceStopGraceTimer = new QTimer(app);
	state->voiceStopGraceTimer->setSingleShot(true);

	const auto updateDucking = [=] {
		const auto wantDuck = Bool(u"audio_ducking"_q)
			&& (state->voiceOrRoundActive
				|| state->callActive
				|| state->groupCallActive);
		if (wantDuck == state->ducked) {
			return;
		}
		state->ducked = wantDuck;
		if (wantDuck) {
			const auto level = std::clamp(Int(u"audio_ducking_level"_q, 20), 0, 100);
			ApplyAudioDucking(state, level, false);
		} else {
			RestoreDuckedVolumes(state);
		}
	};

	QObject::connect(
		state->rescanTimer,
		&QTimer::timeout,
		app,
		[=] {
			if (state->ducked && Bool(u"audio_ducking"_q)) {
				const auto level = std::clamp(
					Int(u"audio_ducking_level"_q, 20),
					0,
					100);
				ApplyAudioDucking(state, level, true);
			}
		});

	QObject::connect(
		state->voiceStopGraceTimer,
		&QTimer::timeout,
		app,
		[=] {
			state->voiceOrRoundActive = IsAnyMediaAudioPlaying();
			updateDucking();
		});

	RecoverStaleDuckingState(state);

	const auto handleMediaUpdate = [=](
			AudioMsgId::Type,
			Media::Player::State trackState) {
		if (IsAnyMediaAudioPlaying()) {
			state->voiceStopGraceTimer->stop();
			state->voiceOrRoundActive = true;
			updateDucking();
		} else if (Media::Player::IsStoppedAtEnd(trackState)) {
			state->voiceStopGraceTimer->start(kVoiceStopGraceMs);
		} else {
			state->voiceStopGraceTimer->stop();
			state->voiceOrRoundActive = false;
			updateDucking();
		}
	};

	if (const auto mixer = Media::Player::mixer()) {
		QObject::connect(
			mixer,
			&Media::Player::Mixer::updated,
			app,
			[=](const AudioMsgId &audio) {
				const auto m = Media::Player::mixer();
				const auto s = m ? m->currentState(audio.type()) : Media::Player::TrackState();
				handleMediaUpdate(audio.type(), s.state);
			});
	}

	Media::Player::instance()->updatedNotifier(
	) | rpl::on_next([=](const Media::Player::TrackState &track) {
		const auto type = track.id.type();
		if (type != AudioMsgId::Type::Voice && type != AudioMsgId::Type::Song) {
			return;
		}
		handleMediaUpdate(type, track.state);
	}, lifetime);

	Core::App().calls().currentCallValue(
	) | rpl::on_next([=](Calls::Call *call) {
		state->callStateLifetime.destroy();
		if (!call) {
			state->callActive = false;
			updateDucking();
			return;
		}
		call->stateValue(
		) | rpl::on_next([=](Calls::Call::State callState) {
			state->callActive = IsCallStateDucking(callState)
				&& !call->ratingInPanel();
			updateDucking();
		}, state->callStateLifetime);
	}, lifetime);

	Core::App().calls().currentGroupCallValue(
	) | rpl::on_next([=](Calls::GroupCall *groupCall) {
		state->groupCallStateLifetime.destroy();
		if (!groupCall) {
			state->groupCallActive = false;
			updateDucking();
			return;
		}
		groupCall->stateValue(
		) | rpl::on_next([=](Calls::GroupCall::State groupState) {
			state->groupCallActive = IsGroupCallStateDucking(groupState);
			updateDucking();
		}, state->groupCallStateLifetime);
	}, lifetime);

	Config::Instance().changes(
	) | rpl::on_next([=](const QString &key) {
		if (key == u"audio_ducking"_q || key == u"audio_ducking_level"_q) {
			if (!Bool(u"audio_ducking"_q) && state->ducked) {
				state->ducked = false;
				RestoreDuckedVolumes(state);
			} else if (state->ducked && key == u"audio_ducking_level"_q) {
				ApplyAudioDucking(
					state,
					std::clamp(Int(u"audio_ducking_level"_q, 20), 0, 100),
					false);
			} else {
				updateDucking();
			}
		}
	}, lifetime);

	if (app) {
		QObject::connect(app, &QCoreApplication::aboutToQuit, [=] {
			state->ducked = false;
			RestoreDuckedVolumesSync(state);
		});
	}
}

void ShowSmartSearchBox(not_null<Window::SessionController*> controller) {
	const auto session = &controller->session();
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(u"Умный поиск"_q, u"Smart search"_q)));
		box->setWidth(st::boxWideWidth);

		const auto queryField = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				rpl::single(Loc(
					u"Запрос, /regex/, has:link, has:file, has:code"_q,
					u"Query, /regex/, has:link, has:file, has:code"_q))),
			st::boxRowPadding + QMargins(0, 0, 0, 6));
		box->setFocusCallback([=] {
			queryField->setFocusFast();
		});

		const auto layoutCheck = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				Loc(
					u"Учитывать раскладку (QWERTY↔ЙЦУКЕН)"_q,
					u"Match switched layout (QWERTY↔ЙЦУКЕН)"_q),
				true,
				st::defaultBoxCheckbox),
			st::boxRowPadding + QMargins(0, 2, 0, 4));

		const auto switchBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(Loc(
					u"Переключить раскладку текста"_q,
					u"Switch keyboard layout"_q)),
				st::settingsButtonNoIcon),
			QMargins());
		switchBtn->setClickedCallback([=] {
			queryField->setText(SwitchKeyboardLayout(queryField->getLastText()));
		});

		Ui::AddDivider(box->verticalLayout());
		Ui::AddSkip(box->verticalLayout());

		const auto resultsWrap = box->addRow(
			object_ptr<Ui::VerticalLayout>(box),
			QMargins());

		const auto runSearch = [=] {
			while (resultsWrap->count() > 0) {
				delete resultsWrap->widgetAt(0);
			}
			const auto rawQuery = queryField->getLastText().trimmed();
			if (rawQuery.isEmpty()) {
				resultsWrap->add(
					object_ptr<Ui::FlatLabel>(
						resultsWrap,
						rpl::single(Loc(
							u"Введите текст, /regex/ или фильтры has:link / has:file / has:code"_q,
							u"Enter text, /regex/ or filters has:link / has:file / has:code"_q)),
						st::boxLabel),
					st::boxRowPadding);
				return;
			}

			auto wantLink = false;
			auto wantFile = false;
			auto wantCode = false;
			QStringList restTokens;
			const auto tokens = rawQuery.split(
				QRegularExpression(u"\\s+"_q),
				Qt::SkipEmptyParts);
			for (const auto &tok : tokens) {
				if (tok.compare(u"has:link"_q, Qt::CaseInsensitive) == 0) {
					wantLink = true;
				} else if (tok.compare(u"has:file"_q, Qt::CaseInsensitive) == 0) {
					wantFile = true;
				} else if (tok.compare(u"has:code"_q, Qt::CaseInsensitive) == 0) {
					wantCode = true;
				} else {
					restTokens.push_back(tok);
				}
			}
			const auto textQuery = restTokens.join(u' ');
			std::optional<QRegularExpression> regex;
			if (textQuery.size() >= 2
				&& textQuery.startsWith(u'/')
				&& textQuery.endsWith(u'/')) {
				const auto pattern = textQuery.mid(1, textQuery.size() - 2);
				QRegularExpression re(
					pattern,
					QRegularExpression::CaseInsensitiveOption);
				if (re.isValid()) {
					regex = std::move(re);
				}
			}
			const auto altQuery = layoutCheck->checked()
				? SwitchKeyboardLayout(textQuery)
				: QString();

			auto histories = std::vector<not_null<History*>>();
			base::flat_set<not_null<History*>> seenHistories;
			const auto decoy = DecoyModeActive();
			for (const auto row : *session->data().chatsList()->indexed()) {
				if (const auto h = row->history()) {
					if (!(decoy && IsDecoyHiddenPeer(h->peer->id.value))
						&& seenHistories.insert(h).second) {
						histories.push_back(h);
					}
				}
			}
			const auto collectPeer = [&](not_null<PeerData*> peer) {
				if (decoy && IsDecoyHiddenPeer(peer->id.value)) {
					return;
				}
				if (const auto h = session->data().historyLoaded(peer)) {
					if (seenHistories.insert(h).second) {
						histories.push_back(h);
					}
				}
			};
			session->data().enumerateUsers(collectPeer);
			session->data().enumerateGroups(collectPeer);
			session->data().enumerateBroadcasts([&](not_null<ChannelData*> ch) {
				collectPeer(ch);
			});

			const auto demo = Streamer::DemoMode();
			auto found = 0;
			for (const auto history : histories) {
				if (found >= kMaxSearchResults) {
					break;
				}
				const auto peer = history->peer;
				const auto hideText = !demo
					&& (Streamer::HideTextOf(peer) || Streamer::ForPeer(peer).text);
				if (hideText && !textQuery.isEmpty()) {
					continue;
				}
				for (auto bi = history->blocks.rbegin();
					bi != history->blocks.rend() && found < kMaxSearchResults;
					++bi) {
					const auto &msgs = (*bi)->messages;
					for (auto mi = msgs.rbegin();
						mi != msgs.rend() && found < kMaxSearchResults;
						++mi) {
						const auto item = (*mi)->data();
						if (!item->isRegular()) {
							continue;
						}
						if (wantLink && !ItemHasLink(item)) {
							continue;
						}
						if (wantFile && !ItemHasFile(item)) {
							continue;
						}
						if (wantCode && !ItemHasCode(item)) {
							continue;
						}
						const auto &plain = demo
							? Streamer::DemoMessageText(uint64(item->id.bare), 140)
							: item->originalText().text;
						if (!textQuery.isEmpty()) {
							if (regex) {
								if (!regex->match(plain).hasMatch()) {
									continue;
								}
							} else {
								const auto matched = plain.contains(
									textQuery,
									Qt::CaseInsensitive)
									|| (!altQuery.isEmpty()
										&& plain.contains(
											altQuery,
											Qt::CaseInsensitive));
								if (!matched) {
									continue;
								}
							}
						}
						const auto peerTitle = DisplayPeerName(peer);
						const auto msgId = item->id;
						const auto dateStr = QLocale().toString(
							base::unixtime::parse(item->date()),
							u"dd.MM HH:mm"_q);
						const auto btn = resultsWrap->add(
							object_ptr<Ui::SettingsButton>(
								resultsWrap,
								rpl::single(peerTitle),
								st::settingsButtonNoIcon),
							QMargins());
						Settings::CreateRightLabel(
							btn,
							rpl::single(dateStr),
							st::settingsButtonNoIcon,
							rpl::single(peerTitle));
						btn->setClickedCallback([=] {
							box->closeBox();
							controller->showPeerHistory(
								peer,
								Window::SectionShow::Way::ClearStack,
								msgId);
						});
						auto preview = hideText
							? Loc(
								u"[Скрыто в режиме стримера]"_q,
								u"[Hidden in streamer mode]"_q)
							: plain.simplified();
						if (preview.isEmpty()) {
							preview = Loc(u"[Медиа]"_q, u"[Media]"_q);
						} else if (preview.size() > 140) {
							preview = preview.left(137) + u"..."_q;
						}
						resultsWrap->add(
							object_ptr<Ui::FlatLabel>(
								resultsWrap,
								rpl::single(preview),
								st::boxLabel),
							st::boxRowPadding + QMargins(0, 0, 0, 8));
						++found;
					}
				}
			}

			if (found == 0) {
				resultsWrap->add(
					object_ptr<Ui::FlatLabel>(
						resultsWrap,
						rpl::single(Loc(
							u"Ничего не найдено среди загруженных сообщений."_q,
							u"Nothing found in loaded messages."_q)),
						st::boxLabel),
					st::boxRowPadding);
			}
		};

		queryField->changes() | rpl::on_next(runSearch, queryField->lifetime());
		layoutCheck->checkedChanges(
		) | rpl::on_next([=](bool) { runSearch(); }, layoutCheck->lifetime());
		runSearch();

		box->addButton(
			rpl::single(Loc(u"Закрыть"_q, u"Close"_q)),
			[=] { box->closeBox(); });
	}));
}

void PinMessageToScratchpad(
		uint64 peerId,
		MsgId msgId,
		const QString &preview) {
	const auto key = QString::number(peerId);
	auto root = LoadScratchpadRoot();
	auto entry = root.value(key).toObject();
	auto pins = entry.value(u"pins"_q).toArray();
	const auto idVal = qint64(msgId.bare);
	for (const auto &p : pins) {
		if (p.toObject().value(u"msgId"_q).toInteger() == idVal) {
			return;
		}
	}
	QJsonObject pinObj;
	pinObj.insert(u"msgId"_q, idVal);
	auto cleanPreview = preview.simplified();
	if (cleanPreview.isEmpty()) {
		cleanPreview = Loc(u"[Сообщение]"_q, u"[Message]"_q);
	} else if (cleanPreview.size() > 140) {
		cleanPreview = cleanPreview.left(137) + u"..."_q;
	}
	pinObj.insert(u"preview"_q, cleanPreview);
	pins.append(pinObj);
	entry.insert(u"pins"_q, pins);
	root.insert(key, entry);
	SaveScratchpadRoot(root);
}

void ShowScratchpadBox(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	if (DecoyModeActive() && IsDecoyHiddenPeer(peer->id.value)) {
		return;
	}
	const auto peerId = peer->id.value;
	const auto key = QString::number(peerId);
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(
			Loc(u"Блокнот: "_q, u"Scratchpad: "_q) + DisplayPeerName(peer)));
		box->setWidth(st::boxWideWidth);

		const auto root0 = LoadScratchpadRoot();
		const auto entry0 = root0.value(key).toObject();

		const auto notesField = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				Ui::InputField::Mode::MultiLine,
				rpl::single(Loc(u"Заметки по чату..."_q, u"Chat notes..."_q)),
				entry0.value(u"notes"_q).toString()),
			st::boxRowPadding);

		notesField->changes() | rpl::on_next([=] {
			auto root = LoadScratchpadRoot();
			auto entry = root.value(key).toObject();
			entry.insert(u"notes"_q, notesField->getLastText());
			root.insert(key, entry);
			SaveScratchpadRoot(root);
		}, notesField->lifetime());

		Ui::AddDivider(box->verticalLayout());
		Ui::AddSkip(box->verticalLayout());

		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(Loc(u"Задачи"_q, u"Tasks"_q)),
				st::boxTitle),
			st::boxRowPadding + QMargins(0, 0, 0, 4));

		const auto tasksWrap = box->addRow(
			object_ptr<Ui::VerticalLayout>(box),
			QMargins());

		const auto newTaskField = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				rpl::single(Loc(u"Новая задача..."_q, u"New task..."_q))),
			st::boxRowPadding + QMargins(0, 4, 0, 4));

		const auto addTaskBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(Loc(u"+ Добавить задачу"_q, u"+ Add task"_q)),
				st::settingsButtonNoIcon),
			QMargins());

		const auto rebuildTasks = [=] {
			while (tasksWrap->count() > 0) {
				delete tasksWrap->widgetAt(0);
			}
			const auto root = LoadScratchpadRoot();
			const auto tasks = root.value(key).toObject()
				.value(u"tasks"_q).toArray();
			for (auto i = 0; i < tasks.size(); ++i) {
				const auto obj = tasks.at(i).toObject();
				const auto text = obj.value(u"text"_q).toString();
				const auto done = obj.value(u"done"_q).toBool();
				const auto check = tasksWrap->add(
					object_ptr<Ui::Checkbox>(
						tasksWrap,
						text,
						done,
						st::defaultBoxCheckbox),
					st::boxRowPadding + QMargins(0, 2, 0, 2));
				check->checkedChanges() | rpl::on_next([=](bool checked) {
					auto r = LoadScratchpadRoot();
					auto e = r.value(key).toObject();
					auto arr = e.value(u"tasks"_q).toArray();
					if (i >= 0 && i < arr.size()) {
						auto t = arr.at(i).toObject();
						t.insert(u"done"_q, checked);
						arr[i] = t;
						e.insert(u"tasks"_q, arr);
						r.insert(key, e);
						SaveScratchpadRoot(r);
					}
				}, check->lifetime());
			}
		};
		rebuildTasks();

		addTaskBtn->setClickedCallback([=] {
			const auto txt = newTaskField->getLastText().trimmed();
			if (txt.isEmpty()) {
				return;
			}
			auto r = LoadScratchpadRoot();
			auto e = r.value(key).toObject();
			auto arr = e.value(u"tasks"_q).toArray();
			QJsonObject taskObj;
			taskObj.insert(u"text"_q, txt);
			taskObj.insert(u"done"_q, false);
			arr.append(taskObj);
			e.insert(u"tasks"_q, arr);
			r.insert(key, e);
			SaveScratchpadRoot(r);
			newTaskField->setText(QString());
			rebuildTasks();
		});

		const auto clearDoneBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(Loc(
					u"Удалить выполненные задачи"_q,
					u"Remove completed tasks"_q)),
				st::settingsButtonNoIcon),
			QMargins());
		clearDoneBtn->setClickedCallback([=] {
			auto r = LoadScratchpadRoot();
			auto e = r.value(key).toObject();
			const auto arr = e.value(u"tasks"_q).toArray();
			QJsonArray kept;
			for (const auto &v : arr) {
				if (!v.toObject().value(u"done"_q).toBool()) {
					kept.append(v);
				}
			}
			e.insert(u"tasks"_q, kept);
			r.insert(key, e);
			SaveScratchpadRoot(r);
			rebuildTasks();
		});

		Ui::AddDivider(box->verticalLayout());
		Ui::AddSkip(box->verticalLayout());

		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(Loc(
					u"Закреплённые сообщения"_q,
					u"Pinned messages"_q)),
				st::boxTitle),
			st::boxRowPadding + QMargins(0, 0, 0, 4));

		const auto pinsWrap = box->addRow(
			object_ptr<Ui::VerticalLayout>(box),
			QMargins());

		const auto rebuildPins = [=] {
			while (pinsWrap->count() > 0) {
				delete pinsWrap->widgetAt(0);
			}
			const auto root = LoadScratchpadRoot();
			const auto pins = root.value(key).toObject()
				.value(u"pins"_q).toArray();
			if (pins.isEmpty()) {
				pinsWrap->add(
					object_ptr<Ui::FlatLabel>(
						pinsWrap,
						rpl::single(Loc(
							u"Нет закреплённых сообщений."_q,
							u"No pinned messages."_q)),
						st::boxLabel),
					st::boxRowPadding);
				return;
			}
			for (const auto &p : pins) {
				const auto obj = p.toObject();
				const auto msgId = MsgId(obj.value(u"msgId"_q).toInteger());
				const auto preview = obj.value(u"preview"_q).toString();
				const auto btn = pinsWrap->add(
					object_ptr<Ui::SettingsButton>(
						pinsWrap,
						rpl::single(preview),
						st::settingsButtonNoIcon),
					QMargins());
				btn->setClickedCallback([=] {
					box->closeBox();
					controller->showPeerHistory(
						peer,
						Window::SectionShow::Way::ClearStack,
						msgId);
				});
			}
		};
		rebuildPins();

		const auto clearPinsBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(Loc(
					u"Очистить закреплённые"_q,
					u"Clear pinned"_q)),
				st::settingsButtonNoIcon),
			QMargins());
		clearPinsBtn->setClickedCallback([=] {
			auto r = LoadScratchpadRoot();
			auto e = r.value(key).toObject();
			e.insert(u"pins"_q, QJsonArray());
			r.insert(key, e);
			SaveScratchpadRoot(r);
			rebuildPins();
		});

		box->addButton(
			rpl::single(Loc(u"Закрыть"_q, u"Close"_q)),
			[=] { box->closeBox(); });
	}));
}

void ShowCodeDiffBox(
		not_null<Window::SessionController*> controller,
		not_null<HistoryItem*> item) {
	const auto curCode = ExtractCodeFromItem(item);
	const auto prevItem = FindPreviousCodeItem(item);
	const auto prevCode = prevItem ? ExtractCodeFromItem(prevItem) : QString();

	QJsonParseError jsonError;
	const auto jsonDoc = QJsonDocument::fromJson(curCode.toUtf8(), &jsonError);
	const auto isValidJson = !jsonDoc.isNull()
		&& (jsonError.error == QJsonParseError::NoError);
	const auto prettyJson = isValidJson
		? QString::fromUtf8(jsonDoc.toJson(QJsonDocument::Indented))
		: QString();

	const auto isMermaid = LooksLikeMermaid(curCode);
	const auto mermaidUrl = isMermaid
		? (u"https://mermaid.ink/img/"_q
			+ QString::fromLatin1(
				curCode.trimmed().toUtf8().toBase64(
					QByteArray::Base64UrlEncoding
						| QByteArray::OmitTrailingEquals)))
		: QString();

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(
			u"Код / Diff / Инспектор"_q,
			u"Code / Diff / Inspector"_q)));
		box->setWidth(st::boxWideWidth);

		if (prevItem) {
			box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(Loc(
						u"Сравнение с предыдущим кодом в чате:"_q,
						u"Comparison with previous code in chat:"_q)),
					st::boxTitle),
				st::boxRowPadding + QMargins(0, 0, 0, 4));
			const auto diffText = BuildLineDiff(prevCode, curCode);
			const auto diffLabel = box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(diffText),
					st::boxLabel),
				st::boxRowPadding + QMargins(0, 0, 0, 8));
			diffLabel->setSelectable(true);
		} else {
			box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(Loc(
						u"Предыдущий блок кода в загруженной истории не найден."_q,
						u"No previous code block found in loaded history."_q)),
					st::boxLabel),
				st::boxRowPadding + QMargins(0, 0, 0, 8));
		}

		if (isValidJson) {
			Ui::AddDivider(box->verticalLayout());
			Ui::AddSkip(box->verticalLayout());
			box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(Loc(
						u"Форматированный JSON:"_q,
						u"Formatted JSON:"_q)),
					st::boxTitle),
				st::boxRowPadding + QMargins(0, 0, 0, 4));
			const auto jsonLabel = box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(prettyJson),
					st::boxLabel),
				st::boxRowPadding + QMargins(0, 0, 0, 8));
			jsonLabel->setSelectable(true);

			const auto copyJsonBtn = box->addRow(
				object_ptr<Ui::SettingsButton>(
					box,
					rpl::single(Loc(
						u"Копировать форматированный JSON"_q,
						u"Copy formatted JSON"_q)),
					st::settingsButtonNoIcon),
				QMargins());
			copyJsonBtn->setClickedCallback([=] {
				QGuiApplication::clipboard()->setText(prettyJson);
				controller->showToast(Loc(u"JSON скопирован"_q, u"JSON copied"_q));
			});
		}

		if (isMermaid) {
			Ui::AddDivider(box->verticalLayout());
			Ui::AddSkip(box->verticalLayout());
			const auto mermaidBtn = box->addRow(
				object_ptr<Ui::SettingsButton>(
					box,
					rpl::single(Loc(
						u"Открыть диаграмму (mermaid.ink)"_q,
						u"Open diagram (mermaid.ink)"_q)),
					st::settingsButtonNoIcon),
				QMargins());
			mermaidBtn->setClickedCallback([=] {
				UrlClickHandler::Open(mermaidUrl);
			});
		}

		const auto copyCodeBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(Loc(
					u"Копировать исходный код"_q,
					u"Copy source code"_q)),
				st::settingsButtonNoIcon),
			QMargins());
		copyCodeBtn->setClickedCallback([=] {
			QGuiApplication::clipboard()->setText(curCode);
			controller->showToast(Loc(u"Код скопирован"_q, u"Code copied"_q));
		});

		box->addButton(
			rpl::single(Loc(u"Закрыть"_q, u"Close"_q)),
			[=] { box->closeBox(); });
	}));
}

void ShowSplitViewBox(
		not_null<Window::SessionController*> controller,
		PeerData *preferredPeer) {
	const auto inWindow = Bool(u"split_view_in_window"_q, true);
	if (preferredPeer) {
		if (DecoyModeActive() && IsDecoyHiddenPeer(preferredPeer->id.value)) {
			return;
		}
		if (inWindow) {
			controller->content()->showCaelestiaSplitChat(
				preferredPeer->owner().history(preferredPeer));
		} else {
			controller->showInNewWindow(Window::SeparateId(preferredPeer));
		}
		return;
	}
	const auto session = &controller->session();
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(inWindow
			? Loc(u"Разделённый просмотр чата"_q, u"Split chat view"_q)
			: Loc(u"Открыть чат в отдельном окне"_q, u"Open chat in separate window"_q)));
		box->setWidth(st::boxWideWidth);

		const auto separateWindowCheck = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				Loc(
					u"Открыть в отдельном окне"_q,
					u"Open in separate window"_q),
				!inWindow,
				st::defaultBoxCheckbox),
			st::boxRowPadding + QMargins(0, 4, 0, 8));

		auto peers = CollectRecentAndLoadedPeers(session);
		if (peers.size() > 40) {
			peers.resize(40);
		}
		if (peers.empty()) {
			box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(Loc(
						u"Нет доступных диалогов."_q,
						u"No available chats."_q)),
					st::boxLabel),
				st::boxRowPadding);
		} else {
			for (const auto peer : peers) {
				const auto btn = box->addRow(
					object_ptr<Ui::SettingsButton>(
						box,
						rpl::single(DisplayPeerName(peer)),
						st::settingsButtonNoIcon),
					QMargins());
				btn->setClickedCallback([=] {
					const auto separate = separateWindowCheck->checked();
					box->closeBox();
					if (separate) {
						controller->showInNewWindow(Window::SeparateId(peer));
					} else {
						controller->content()->showCaelestiaSplitChat(
							peer->owner().history(peer));
					}
				});
			}
		}

		box->addButton(
			rpl::single(Loc(u"Закрыть"_q, u"Close"_q)),
			[=] { box->closeBox(); });
	}));
}

std::optional<QString> CheckSuspiciousUrl(const QString &url) {
	const auto parsed = QUrl::fromUserInput(url);
	const auto rawHost = ExtractRawHost(url);
	const auto host = parsed.host().toLower();
	const auto encodedUrl = QString::fromLatin1(parsed.toEncoded());

	if (url.contains(u"xn--"_q, Qt::CaseInsensitive)
		|| host.contains(u"xn--"_q, Qt::CaseInsensitive)
		|| encodedUrl.contains(u"xn--"_q, Qt::CaseInsensitive)) {
		return Loc(
			u"Обнаружен Punycode (xn--) — возможна подмена домена (IDN-фишинг)."_q,
			u"Punycode (xn--) detected — possible spoofed domain (IDN phishing)."_q);
	}

	auto hasLatin = false;
	auto hasCyrillic = false;
	for (const auto ch : rawHost) {
		const auto code = ch.unicode();
		if ((code >= 'A' && code <= 'Z') || (code >= 'a' && code <= 'z')) {
			hasLatin = true;
		} else if (code >= 0x0400 && code <= 0x04FF) {
			hasCyrillic = true;
		}
	}
	if (hasLatin && hasCyrillic) {
		return Loc(
			u"В домене смешаны латиница и кириллица (homograph-атака)."_q,
			u"Domain mixes Latin and Cyrillic characters (homograph attack)."_q);
	}

	static const QStringList kShorteners = {
		u"bit.ly"_q,
		u"tinyurl.com"_q,
		u"t.co"_q,
		u"clck.ru"_q,
		u"goo.su"_q,
		u"is.gd"_q,
		u"rb.gy"_q,
		u"cutt.ly"_q,
	};
	for (const auto &shortener : kShorteners) {
		if (host == shortener || host.endsWith(u'.' + shortener)) {
			return Loc(
				u"Сокращённая ссылка (%1) скрывает конечный адрес."_q,
				u"Shortened URL (%1) hides the destination address."_q).arg(host);
		}
	}

	return std::nullopt;
}

void ShowPhishingWarningBox(
		not_null<Window::SessionController*> controller,
		const QString &url,
		const QString &reason,
		Fn<void()> openAnyway) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(
			u"Подозрительная ссылка"_q,
			u"Suspicious link"_q)));
		box->setWidth(st::boxWideWidth);

		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(reason),
				st::boxLabel),
			st::boxRowPadding + QMargins(0, 0, 0, 6));

		const auto urlLabel = box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(url),
				st::boxLabel),
			st::boxRowPadding + QMargins(0, 0, 0, 8));
		urlLabel->setSelectable(true);

		const auto statusLabel = box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(QString()),
				st::boxLabel),
			st::boxRowPadding + QMargins(0, 0, 0, 8));
		statusLabel->setSelectable(true);

		const auto nam = Ui::CreateChild<QNetworkAccessManager>(box);
		const auto checkBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(Loc(
					u"Проверить редирект (HEAD)"_q,
					u"Check redirect (HEAD)"_q)),
				st::settingsButtonNoIcon),
			QMargins());
		checkBtn->setClickedCallback([=] {
			statusLabel->setText(Loc(
				u"Проверка редиректа..."_q,
				u"Checking redirect..."_q));
			QNetworkRequest req(QUrl::fromUserInput(url));
			req.setAttribute(
				QNetworkRequest::RedirectPolicyAttribute,
				QNetworkRequest::ManualRedirectPolicy);
			const auto reply = nam->head(req);
			QObject::connect(reply, &QNetworkReply::finished, box, [=] {
				const auto code = reply->attribute(
					QNetworkRequest::HttpStatusCodeAttribute).toInt();
				const auto target = reply->attribute(
					QNetworkRequest::RedirectionTargetAttribute).toUrl();
				if (reply->error() != QNetworkReply::NoError && code == 0) {
					statusLabel->setText(
						Loc(u"Ошибка проверки: "_q, u"Check error: "_q)
						+ reply->errorString());
				} else if (!target.isEmpty()) {
					const auto resolved = reply->url().resolved(target);
					statusLabel->setText(
						u"HTTP "_q
						+ QString::number(code)
						+ u" → "_q
						+ resolved.toString());
				} else {
					statusLabel->setText(
						u"HTTP "_q
						+ QString::number(code)
						+ Loc(
							u" (редирект не обнаружен)"_q,
							u" (no redirect detected)"_q));
				}
				reply->deleteLater();
			});
		});

		box->addButton(
			rpl::single(Loc(u"Всё равно открыть"_q, u"Open anyway"_q)),
			[=] {
				box->closeBox();
				if (openAnyway) {
					openAnyway();
				}
			});
		box->addButton(
			rpl::single(Loc(u"Отмена"_q, u"Cancel"_q)),
			[=] { box->closeBox(); });
	}));
}

void ShowDecoySettingsBox(not_null<Window::SessionController*> controller) {
	if (DecoyModeActive()) {
		controller->showToast(Loc(
			u"Настройки ложного код-пароля недоступны в этом режиме."_q,
			u"Decoy passcode settings are unavailable in this mode."_q));
		return;
	}
	const auto session = &controller->session();
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(
			u"Ложный код-пароль (Decoy Mode)"_q,
			u"Decoy passcode (Decoy Mode)"_q)));
		box->setWidth(st::boxWideWidth);

		const auto passField = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				rpl::single(Loc(
					u"Новый ложный код-пароль..."_q,
					u"New decoy passcode..."_q))),
			st::boxRowPadding + QMargins(0, 0, 0, 6));

		const auto setPassBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(Loc(
					u"Установить ложный код-пароль"_q,
					u"Set decoy passcode"_q)),
				st::settingsButtonNoIcon),
			QMargins());
		setPassBtn->setClickedCallback([=] {
			const auto code = passField->getLastText().trimmed();
			if (code.isEmpty()) {
				controller->showToast(Loc(
					u"Введите непустой код-пароль"_q,
					u"Enter a non-empty passcode"_q));
				return;
			}
			SetDecoyPasscode(code);
			passField->setText(QString());
			controller->showToast(Loc(
				u"Ложный код-пароль сохранён"_q,
				u"Decoy passcode saved"_q));
		});

		const auto clearPassBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(Loc(
					u"Сбросить ложный код-пароль"_q,
					u"Clear decoy passcode"_q)),
				st::settingsButtonNoIcon),
			QMargins());
		clearPassBtn->setClickedCallback([=] {
			SetDecoyPasscode(QString());
			SetDecoyModeActive(false);
			controller->showToast(Loc(
				u"Ложный код-пароль удалён"_q,
				u"Decoy passcode removed"_q));
		});

		const auto activeCheck = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				Loc(
					u"Decoy Mode активен сейчас"_q,
					u"Decoy Mode active now"_q),
				DecoyModeActive(),
				st::defaultBoxCheckbox),
			st::boxRowPadding + QMargins(0, 4, 0, 4));
		activeCheck->checkedChanges() | rpl::on_next([=](bool checked) {
			SetDecoyModeActive(checked);
		}, activeCheck->lifetime());

		Ui::AddDivider(box->verticalLayout());
		Ui::AddSkip(box->verticalLayout());

		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(Loc(
					u"Чаты, скрываемые в Decoy Mode:"_q,
					u"Chats hidden in Decoy Mode:"_q)),
				st::boxTitle),
			st::boxRowPadding + QMargins(0, 0, 0, 4));

		PopulatePeerCsvChecklist(box, session, u"decoy_hidden_peers"_q);

		box->addButton(
			rpl::single(Loc(u"Закрыть"_q, u"Close"_q)),
			[=] { box->closeBox(); });
	}));
}

void ShowRulesBox(not_null<Window::SessionController*> controller) {
	const auto session = &controller->session();
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(
			u"Правила и автоответчик"_q,
			u"Rules & auto-reply"_q)));
		box->setWidth(st::boxWideWidth);

		const auto keywordsField = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				rpl::single(Loc(
					u"Ключевые слова через запятую..."_q,
					u"Comma-separated keywords..."_q)),
				String(u"rules_keywords"_q)),
			st::boxRowPadding + QMargins(0, 0, 0, 6));
		keywordsField->changes() | rpl::on_next([=] {
			Config::Instance().setString(
				u"rules_keywords"_q,
				keywordsField->getLastText());
		}, keywordsField->lifetime());

		const auto autoReplyCheck = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				Loc(
					u"Автоответ при срабатывании правила"_q,
					u"Auto-reply when a rule matches"_q),
				Bool(u"rules_auto_reply"_q),
				st::defaultBoxCheckbox),
			st::boxRowPadding + QMargins(0, 4, 0, 4));
		autoReplyCheck->checkedChanges() | rpl::on_next([=](bool checked) {
			Config::Instance().setBool(u"rules_auto_reply"_q, checked);
		}, autoReplyCheck->lifetime());

		const auto replyTextField = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				Ui::InputField::Mode::MultiLine,
				rpl::single(Loc(
					u"Текст автоответа..."_q,
					u"Auto-reply message..."_q)),
				String(u"rules_auto_reply_text"_q)),
			st::boxRowPadding + QMargins(0, 4, 0, 6));
		replyTextField->changes() | rpl::on_next([=] {
			Config::Instance().setString(
				u"rules_auto_reply_text"_q,
				replyTextField->getLastText());
		}, replyTextField->lifetime());

		Ui::AddDivider(box->verticalLayout());
		Ui::AddSkip(box->verticalLayout());

		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(Loc(
					u"VIP-чаты (правило срабатывает всегда):"_q,
					u"VIP chats (rule always matches):"_q)),
				st::boxTitle),
			st::boxRowPadding + QMargins(0, 0, 0, 4));

		PopulatePeerCsvChecklist(box, session, u"rules_vip_peers"_q);

		box->addButton(
			rpl::single(Loc(u"Закрыть"_q, u"Close"_q)),
			[=] { box->closeBox(); });
	}));
}

QString StripImageExifToTemp(const QString &sourcePath) {
	const auto suffix = QFileInfo(sourcePath).suffix().toLower();
	QString outExt;
	const char *format = nullptr;
	if (suffix == u"jpg"_q || suffix == u"jpeg"_q) {
		outExt = u"jpg"_q;
		format = "JPEG";
	} else if (suffix == u"png"_q) {
		outExt = u"png"_q;
		format = "PNG";
	} else if (suffix == u"webp"_q) {
		outExt = u"webp"_q;
		format = "WEBP";
	} else {
		return sourcePath;
	}

	QImage image(sourcePath);
	if (image.isNull()) {
		return sourcePath;
	}
	const auto outPath = QDir::tempPath()
		+ u"/caelestia_clean_"_q
		+ QUuid::createUuid().toString(QUuid::WithoutBraces)
		+ u"."_q
		+ outExt;
	if (!image.save(outPath, format, 95)) {
		return sourcePath;
	}
	return outPath;
}

QString MaybeConvertMediaWithFfmpeg(const QString &sourcePath) {
	if (!Bool(u"auto_convert_media"_q)) {
		return sourcePath;
	}
	const auto suffix = QFileInfo(sourcePath).suffix().toLower();
	QString outExt;
	QStringList codecArgs;
	if (suffix == u"mkv"_q || suffix == u"avi"_q || suffix == u"mov"_q) {
		outExt = u"mp4"_q;
		codecArgs = {
			u"-c:v"_q, u"libx264"_q,
			u"-preset"_q, u"veryfast"_q,
			u"-c:a"_q, u"aac"_q,
		};
	} else if (suffix == u"wav"_q) {
		outExt = u"ogg"_q;
		codecArgs = { u"-c:a"_q, u"libopus"_q };
	} else if (suffix == u"bmp"_q) {
		outExt = u"webp"_q;
	} else {
		return sourcePath;
	}

	const auto ffmpeg = QStandardPaths::findExecutable(u"ffmpeg"_q);
	if (ffmpeg.isEmpty()) {
		return sourcePath;
	}

	const auto outPath = QDir::tempPath()
		+ u"/caelestia_conv_"_q
		+ QUuid::createUuid().toString(QUuid::WithoutBraces)
		+ u"."_q
		+ outExt;

	QStringList args = { u"-y"_q, u"-nostdin"_q, u"-i"_q, sourcePath };
	args.append(codecArgs);
	args.append(outPath);

	QProcess proc;
	proc.start(ffmpeg, args);
	if (!proc.waitForFinished(kFfmpegTimeoutMs)) {
		proc.kill();
		proc.waitForFinished(1000);
		QFile::remove(outPath);
		return sourcePath;
	}
	if (proc.exitStatus() == QProcess::NormalExit
		&& proc.exitCode() == 0
		&& QFileInfo::exists(outPath)
		&& QFileInfo(outPath).size() > 0) {
		return outPath;
	}
	QFile::remove(outPath);
	return sourcePath;
}

} // namespace Caelestia
