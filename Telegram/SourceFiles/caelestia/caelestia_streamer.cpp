#include "caelestia/caelestia_streamer.h"

#include "base/call_delayed.h"
#include "base/flat_set.h"
#include "base/timer.h"
#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_theme.h"
#include "core/application.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "styles/style_widgets.h"
#include "ui/effects/animations.h"
#include "ui/userpic_view.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QProcess>
#include <QtCore/QTimer>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QApplication>
#include <QtWidgets/QWidget>

#include <array>
#include <functional>

namespace Caelestia::Streamer {
namespace {

constexpr auto kNotifyChunk = 250;
constexpr auto kObsCheckInterval = crl::time(5000);
constexpr auto kAsyncCheckTimeoutMs = 3000;

struct Snapshot {
	bool active = false;
	bool full = false;
	bool everywhere = false;
	std::array<ChatHide, 4> types;
	base::flat_set<uint64> shown;
	base::flat_set<uint64> hidden;
};

[[nodiscard]] int TypeIndex(ChatType type) {
	switch (type) {
	case ChatType::Private: return 0;
	case ChatType::Bot: return 1;
	case ChatType::Group: return 2;
	case ChatType::Channel: return 3;
	}
	return 0;
}

[[nodiscard]] QString TypeKey(ChatType type) {
	switch (type) {
	case ChatType::Private: return u"private"_q;
	case ChatType::Bot: return u"bots"_q;
	case ChatType::Group: return u"groups"_q;
	case ChatType::Channel: return u"channels"_q;
	}
	return u"private"_q;
}

[[nodiscard]] base::flat_set<uint64> ParseIds(const QString &key) {
	auto result = base::flat_set<uint64>();
	for (const auto &part : String(key).split(',', Qt::SkipEmptyParts)) {
		bool ok = false;
		const auto value = part.toULongLong(&ok);
		if (ok && value) {
			result.emplace(value);
		}
	}
	return result;
}

[[nodiscard]] QStringList ExceptionList(const QString &key) {
	return String(key).split(',', Qt::SkipEmptyParts);
}

void SaveExceptionList(const QString &key, const QStringList &list) {
	Config::Instance().setString(key, list.join(','));
}

[[nodiscard]] uint64 DemoHash(uint64 x) {
	x += 0x9e3779b97f4a7c15ULL;
	x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
	x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
	return x ^ (x >> 31);
}

[[nodiscard]] QColor BlendColors(const QColor &a, const QColor &b, float64 t) {
	return QColor(
		std::clamp(int(std::round(a.red() + (b.red() - a.red()) * t)), 0, 255),
		std::clamp(int(std::round(a.green() + (b.green() - a.green()) * t)), 0, 255),
		std::clamp(int(std::round(a.blue() + (b.blue() - a.blue()) * t)), 0, 255),
		std::clamp(int(std::round(a.alpha() + (b.alpha() - a.alpha()) * t)), 0, 255));
}

void DrawEyeOffGlyph(QPainter &p, const QRectF &rect, const QColor &color) {
	const auto side = std::min(rect.width(), rect.height());
	if (side <= 0.) {
		return;
	}
	const auto s = side * 0.46;
	const auto cx = rect.center().x();
	const auto cy = rect.center().y();
	const auto strokeW = std::max(1.4, s * 0.11);

	p.save();
	p.setRenderHint(QPainter::Antialiasing, true);

	QPen pen(color, strokeW, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
	p.setPen(pen);
	p.setBrush(Qt::NoBrush);

	// Almond eye contour
	const auto halfW = s * 0.44;
	const auto archH = s * 0.34;
	QPainterPath eye;
	eye.moveTo(cx - halfW, cy);
	eye.quadTo(cx, cy - archH, cx + halfW, cy);
	eye.quadTo(cx, cy + archH, cx - halfW, cy);
	p.drawPath(eye);

	// Center pupil ring
	const auto pupilR = s * 0.14;
	p.drawEllipse(QPointF(cx, cy), pupilR, pupilR);

	// Diagonal slash
	const auto slash = s * 0.36;
	p.drawLine(QPointF(cx - slash, cy + slash), QPointF(cx + slash, cy - slash));

	p.restore();
}

struct AvatarColors {
	QColor from;
	QColor to;
	QColor glyph;
};

[[nodiscard]] AvatarColors ResolveAvatarColors(uint64 seed) {
	const auto &theme = Caelestia::ThemeManager::Instance();
	const auto fallbackBg = st::windowBgOver->c.isValid()
		? st::windowBgOver->c
		: QColor(46, 52, 64);
	const auto fallbackAccent = st::windowBgActive->c.isValid()
		? st::windowBgActive->c
		: QColor(120, 140, 220);
	const auto fallbackFg = st::windowFg->c.isValid()
		? st::windowFg->c
		: QColor(235, 240, 250);

	const auto primary = theme.primaryColor().isValid()
		? theme.primaryColor()
		: fallbackAccent;
	const auto primaryContainer = theme.primaryContainerColor().isValid()
		? theme.primaryContainerColor()
		: fallbackBg;
	const auto onPrimaryContainer = theme.onPrimaryContainerColor().isValid()
		? theme.onPrimaryContainerColor()
		: fallbackFg;
	const auto secondaryContainer = theme.secondaryContainerColor().isValid()
		? theme.secondaryContainerColor()
		: fallbackBg;
	const auto onSecondaryContainer = theme.onSecondaryContainerColor().isValid()
		? theme.onSecondaryContainerColor()
		: fallbackFg;
	const auto surfaceHighest = theme.surfaceContainerHighestColor().isValid()
		? theme.surfaceContainerHighestColor()
		: fallbackBg;
	const auto tertiary = theme.tertiaryColor().isValid()
		? theme.tertiaryColor()
		: primary;

	switch (DemoHash(seed) % 3) {
	case 0:
		return {
			.from = primaryContainer,
			.to = BlendColors(primaryContainer, primary, 0.20),
			.glyph = onPrimaryContainer,
		};
	case 1:
		return {
			.from = secondaryContainer,
			.to = BlendColors(secondaryContainer, primary, 0.18),
			.glyph = onSecondaryContainer,
		};
	default:
		return {
			.from = surfaceHighest,
			.to = BlendColors(surfaceHighest, tertiary, 0.22),
			.glyph = primary,
		};
	}
}

[[nodiscard]] QPainterPath AvatarClipPath(const QRectF &rect, bool forum) {
	QPainterPath path;
	if (forum) {
		const auto radius = rect.width() * Ui::ForumUserpicRadiusMultiplier();
		path.addRoundedRect(rect, radius, radius);
		return path;
	}
	const auto corners = Ui::UserpicCorners();
	if (corners >= 28) {
		path.addEllipse(rect);
	} else if (corners > 0) {
		const auto radius = std::min(
			rect.width() / 2.0,
			rect.width() * (float64(corners) / 56.0));
		path.addRoundedRect(rect, radius, radius);
	} else {
		path.addRect(rect);
	}
	return path;
}

[[nodiscard]] Snapshot ComputeSnapshot() {
	auto result = Snapshot();
	result.active = Bool(u"streamer_mode"_q);
	result.full = result.active && Bool(u"streamer_full"_q);
	result.everywhere = result.active
		&& (result.full || Bool(u"streamer_everywhere"_q));
	for (const auto type : {
			ChatType::Private,
			ChatType::Bot,
			ChatType::Group,
			ChatType::Channel }) {
		const auto prefix = u"streamer_"_q + TypeKey(type) + '_';
		result.types[TypeIndex(type)] = result.full
			? ChatHide{ .avatar = true, .name = true, .text = true }
			: ChatHide{
				.avatar = Bool(prefix + u"avatar"_q),
				.name = Bool(prefix + u"name"_q),
				.text = Bool(prefix + u"text"_q),
			};
	}
	result.shown = ParseIds(u"streamer_shown"_q);
	result.hidden = ParseIds(u"streamer_hidden"_q);
	return result;
}

bool SnapshotDirty = true;

[[nodiscard]] const Snapshot &Current() {
	static auto result = Snapshot();
	static auto subscribed = false;
	if (!subscribed) {
		subscribed = true;
		Config::Instance().changes(
		) | rpl::filter([](const QString &key) {
			return key.startsWith(u"streamer_"_q);
		}) | rpl::on_next([] {
			SnapshotDirty = true;
		}, *(new rpl::lifetime()));
	}
	if (SnapshotDirty) {
		SnapshotDirty = false;
		result = ComputeSnapshot();
	}
	return result;
}

[[nodiscard]] bool Full() {
	return Current().full;
}

[[nodiscard]] bool Option(const QString &key, bool fallback = false) {
	return Active() && (Full() || Bool(key, fallback));
}

[[nodiscard]] int Choice(const QString &key, int shown, int full) {
	return !Active() ? shown : Full() ? full : Int(key);
}

[[nodiscard]] ChatHide HideFor(ChatType type) {
	return Current().types[TypeIndex(type)];
}

void NotifyChunk(
		base::weak_ptr<Main::Session> weak,
		std::shared_ptr<std::vector<PeerId>> peers,
		int offset,
		uint64 generation) {
	static uint64 CurrentGeneration = 0;
	if (offset == 0) {
		CurrentGeneration = generation;
	} else if (generation != CurrentGeneration) {
		return;
	}
	const auto session = weak.get();
	if (!session || offset >= int(peers->size())) {
		return;
	}
	using Flag = Data::PeerUpdate::Flag;
	const auto flags = Flag::Name | Flag::Photo | Flag::Username;
	const auto endOffset = std::min(offset + kNotifyChunk, int(peers->size()));
	for (auto i = offset; i != endOffset; ++i) {
		if (const auto peer = session->data().peerLoaded((*peers)[i])) {
			session->changes().peerUpdated(peer, flags);
		}
	}
	if (endOffset < int(peers->size())) {
		base::call_delayed(crl::time(16), [=] {
			NotifyChunk(weak, peers, endOffset, generation);
		});
	}
}

void Apply() {
	SnapshotDirty = true;
	static uint64 Generation = 0;
	const auto generation = ++Generation;
	if (Core::Quitting() || !Core::IsAppLaunched()) {
		return;
	}
	using Flag = Data::PeerUpdate::Flag;
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (const auto session = account->maybeSession()) {
			const auto peers = std::make_shared<std::vector<PeerId>>();
			const auto collect = [&](not_null<PeerData*> peer) {
				peers->push_back(peer->id);
			};
			session->data().enumerateUsers(collect);
			session->data().enumerateGroups(collect);
			session->data().enumerateBroadcasts([&](
					not_null<ChannelData*> channel) {
				collect(channel);
			});
			NotifyChunk(base::make_weak(session), peers, 0, generation);
			session->data().caelestiaRefreshAllViews();
			session->changes().peerUpdated(
				session->user(),
				Flag::Name
					| Flag::Photo
					| Flag::EmojiStatus
					| Flag::Username
					| Flag::Usernames
					| Flag::PhoneNumber
					| Flag::About
					| Flag::Birthday
					| Flag::BusinessDetails
					| Flag::PersonalChannel);
		}
	}
	for (const auto widget : QApplication::topLevelWidgets()) {
		if (widget) {
			widget->update();
		}
	}
}

[[nodiscard]] bool IsCaptureProcessRunning() {
	auto procDir = QDir(u"/proc"_q);
	const auto entries = procDir.entryList(
		QDir::Dirs | QDir::NoDotAndDotDot);
	for (const auto &entry : entries) {
		bool ok = false;
		entry.toInt(&ok);
		if (!ok) {
			continue;
		}
		auto commFile = QFile(u"/proc/"_q + entry + u"/comm"_q);
		if (!commFile.open(QIODevice::ReadOnly)) {
			continue;
		}
		const auto comm = QString::fromUtf8(commFile.readAll()).trimmed();
		if (comm == u"obs"_q
			|| comm == u"obs-ffmpeg-mux"_q
			|| comm == u"wf-recorder"_q) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] bool IsPortalScreencastOutput(const QByteArray &stdoutData) {
	const auto output = QString::fromUtf8(stdoutData);
	return output.contains(u"xdg-desktop-portal"_q, Qt::CaseInsensitive)
		|| output.contains(u"screencast"_q, Qt::CaseInsensitive);
}

[[nodiscard]] bool IsHyprClientMatched(
		const QByteArray &stdoutData,
		const QString &targetMonitor,
		const QString &targetWorkspace) {
	if (targetMonitor.isEmpty() && targetWorkspace.isEmpty()) {
		return false;
	}
	const auto doc = QJsonDocument::fromJson(stdoutData);
	if (!doc.isArray()) {
		return false;
	}
	const auto selfPid = QCoreApplication::applicationPid();
	for (const auto &item : doc.array()) {
		const auto obj = item.toObject();
		const auto pid = obj.value(u"pid"_q).toInteger();
		const auto clientClass = obj.value(u"class"_q).toString();
		const auto isSelf = (pid > 0 && pid == selfPid)
			|| clientClass.compare(u"caelestia-gram"_q, Qt::CaseInsensitive) == 0
			|| clientClass.compare(u"Telegram"_q, Qt::CaseInsensitive) == 0;
		if (!isSelf) {
			continue;
		}
		if (!targetMonitor.isEmpty()) {
			const auto monVal = obj.value(u"monitor"_q);
			const auto monName = obj.value(u"monitorName"_q).toString();
			const auto monMatched = (monVal.isString()
					&& monVal.toString().compare(targetMonitor, Qt::CaseInsensitive) == 0)
				|| (monVal.isDouble()
					&& QString::number(monVal.toInteger()) == targetMonitor)
				|| (!monName.isEmpty()
					&& monName.compare(targetMonitor, Qt::CaseInsensitive) == 0);
			if (monMatched) {
				return true;
			}
		}
		if (!targetWorkspace.isEmpty()) {
			const auto wsObj = obj.value(u"workspace"_q).toObject();
			const auto wsName = wsObj.value(u"name"_q).toString();
			const auto wsId = wsObj.value(u"id"_q);
			const auto wsMatched = (!wsName.isEmpty()
					&& wsName.compare(targetWorkspace, Qt::CaseInsensitive) == 0)
				|| (wsId.isDouble()
					&& QString::number(wsId.toInteger()) == targetWorkspace);
			if (wsMatched) {
				return true;
			}
		}
	}
	return false;
}

} // namespace

bool Active() {
	return Current().active;
}

rpl::producer<bool> ActiveValue() {
	return Config::Instance().boolChanges(u"streamer_mode"_q, false);
}

void SetEnabled(bool enabled) {
	if (Bool(u"streamer_mode"_q) == enabled) {
		return;
	}
	Config::Instance().setBool(u"streamer_mode"_q, enabled);
	Apply();
}

void Toggle() {
	SetEnabled(!Active());
}

void Refresh() {
	Apply();
}

void Start() {
	static auto started = false;
	if (started) {
		return;
	}
	started = true;

	struct DetectorState {
		bool autoActivated = false;
		bool inFlight = false;
		int pending = 0;
		bool detected = false;
	};
	const auto state = std::make_shared<DetectorState>();

	const auto applyAutoState = [=](bool autoDetected) {
		if (Core::Quitting()) {
			return;
		}
		if (autoDetected && !Active()) {
			state->autoActivated = true;
			SetEnabled(true);
		} else if (!autoDetected && state->autoActivated) {
			state->autoActivated = false;
			SetEnabled(false);
		}
	};

	const auto runAsyncCheck = [=](
			const QString &program,
			const QStringList &arguments,
			std::function<bool(const QByteArray &)> matcher) {
		if (Core::Quitting()) {
			return;
		}
		const auto proc = new QProcess();
		const auto completed = std::make_shared<bool>(false);
		const auto timeout = new QTimer(proc);
		timeout->setSingleShot(true);
		const auto finish = [=](bool matched) {
			if (*completed) {
				return;
			}
			*completed = true;
			timeout->stop();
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
			if (matched) {
				state->detected = true;
			}
			if (--state->pending <= 0) {
				state->pending = 0;
				state->inFlight = false;
				applyAutoState(state->detected);
			}
		};
		QObject::connect(timeout, &QTimer::timeout, proc, [=] {
			finish(false);
		});
		QObject::connect(
			proc,
			&QProcess::finished,
			[=](int exitCode, QProcess::ExitStatus status) {
				const auto matched = (status == QProcess::NormalExit
					&& exitCode == 0
					&& matcher(proc->readAllStandardOutput()));
				finish(matched);
			});
		QObject::connect(
			proc,
			&QProcess::errorOccurred,
			[=](QProcess::ProcessError) {
				finish(false);
			});
		timeout->start(kAsyncCheckTimeoutMs);
		proc->start(program, arguments);
	};

	static auto timer = base::Timer([=] {
		if (state->inFlight || Core::Quitting()) {
			return;
		}
		const auto checkObs = Bool(u"streamer_auto_obs"_q);
		const auto checkPortal = Bool(u"streamer_auto_portal"_q);
		const auto hyprMonitor = String(u"streamer_hypr_monitor"_q).trimmed();
		const auto hyprWorkspace = String(u"streamer_hypr_workspace"_q).trimmed();
		const auto checkHypr = !hyprMonitor.isEmpty() || !hyprWorkspace.isEmpty();

		if (!checkObs && !checkPortal && !checkHypr) {
			applyAutoState(false);
			return;
		}

		if (checkObs && IsCaptureProcessRunning()) {
			applyAutoState(true);
			return;
		}

		const auto asyncCount = (checkPortal ? 1 : 0) + (checkHypr ? 1 : 0);
		if (asyncCount == 0) {
			applyAutoState(false);
			return;
		}

		state->inFlight = true;
		state->pending = asyncCount;
		state->detected = false;

		if (checkPortal) {
			runAsyncCheck(
				u"pw-cli"_q,
				{ u"ls"_q, u"Node"_q },
				[](const QByteArray &out) {
					return IsPortalScreencastOutput(out);
				});
		}
		if (checkHypr) {
			runAsyncCheck(
				u"hyprctl"_q,
				{ u"clients"_q, u"-j"_q },
				[=](const QByteArray &out) {
					return IsHyprClientMatched(out, hyprMonitor, hyprWorkspace);
				});
		}
	});
	timer.callEach(kObsCheckInterval);
}

bool DemoMode() {
	static const auto enabled = (qEnvironmentVariableIntValue("CAELESTIA_DEMO_MODE") > 0);
	return enabled;
}

const QString &DemoName(not_null<const PeerData*> peer) {
	if (peer->isSelf()) {
		static const auto kSelf = u"Alex Mercer"_q;
		return kSelf;
	}
	const auto h = DemoHash(uint64(peer->id.value));
	switch (TypeOf(peer)) {
	case ChatType::Private: {
		static const std::array<QString, 12> kNames = {
			u"Elena Vance"_q,
			u"Marcus Chen"_q,
			u"Sofia Lindqvist"_q,
			u"Liam Brooks"_q,
			u"Kira Sato"_q,
			u"Daniel Weber"_q,
			u"Nora Patel"_q,
			u"Alex Rivera"_q,
			u"Maya Kim"_q,
			u"Lucas Meyer"_q,
			u"Chloe Laurent"_q,
			u"Ethan Cole"_q,
		};
		return kNames[h % kNames.size()];
	}
	case ChatType::Group: {
		static const std::array<QString, 6> kGroups = {
			u"Caelestia Design"_q,
			u"Hyprland & Wayland"_q,
			u"Linux Rice Lab"_q,
			u"Core Engineering"_q,
			u"Material UI Studio"_q,
			u"Desktop Perf"_q,
		};
		return kGroups[h % kGroups.size()];
	}
	case ChatType::Channel: {
		static const std::array<QString, 6> kChannels = {
			u"Material Motion"_q,
			u"Arch Linux News"_q,
			u"Qt6 & Graphics"_q,
			u"Release Notes"_q,
			u"Wayland Weekly"_q,
			u"Caelestia Updates"_q,
		};
		return kChannels[h % kChannels.size()];
	}
	case ChatType::Bot: {
		static const std::array<QString, 4> kBots = {
			u"Build Bot"_q,
			u"Ollama Assistant"_q,
			u"CI Runner"_q,
			u"Translate Bot"_q,
		};
		return kBots[h % kBots.size()];
	}
	}
	static const auto kFallback = u"Caelestia User"_q;
	return kFallback;
}

const QString &DemoPreview(not_null<const PeerData*> peer) {
	static const std::array<QString, 12> kPreviews = {
		u"Dynamic MD3 palette synced from Caelestia Shell"_q,
		u"Spring animations feel super smooth at 144 Hz"_q,
		u"Just pushed the new ChatTabBar transitions"_q,
		u"Wayland fractional scaling looks razor sharp"_q,
		u"Check out the updated settings & folder rail"_q,
		u"PipeWire audio ducking works cleanly during calls"_q,
		u"Voice message · 0:24"_q,
		u"Try Ctrl+Shift+P for the command palette"_q,
		u"Zero stutter on first open — feels native"_q,
		u"Build finished in 10s across 16 threads"_q,
		u"Transparent E2EE session verified"_q,
		u"Unified channel feed is live"_q,
	};
	return kPreviews[DemoHash(uint64(peer->id.value) ^ 0x517cc1b727220a95ULL) % kPreviews.size()];
}

const QString &DemoMessageText(uint64 seed, int maxChars) {
	const auto h = DemoHash(seed);
	if (maxChars > 0 && maxChars <= 22) {
		static const std::array<QString, 8> kShort = {
			u"Looks super clean!"_q,
			u"Works on Hyprland"_q,
			u"144 Hz feels great"_q,
			u"Just pushed it"_q,
			u"Zero lag now"_q,
			u"MD3 looks crisp"_q,
			u"Nice catch!"_q,
			u"Ready for release"_q,
		};
		return kShort[h % kShort.size()];
	}
	if (maxChars > 0 && maxChars <= 52) {
		static const std::array<QString, 6> kMedium = {
			u"Dynamic MD3 colors sync from Caelestia Shell."_q,
			u"Spring animations feel silky smooth at 144 Hz."_q,
			u"ChatTabBar collapses and expands smoothly now."_q,
			u"Try Ctrl+Shift+P for the Command Palette."_q,
			u"PipeWire audio ducking works cleanly in calls."_q,
			u"Zero micro-stutter when opening Settings."_q,
		};
		return kMedium[h % kMedium.size()];
	}
	static const std::array<QString, 10> kMessages = {
		u"Just switched to the new Material Design 3 palette — the contrast and surface elevation look super clean."_q,
		u"Notice how opening Settings or switching chats uses spring physics with zero frame drops."_q,
		u"You can press Ctrl+Shift+P anytime to open the Command Palette or Ctrl+Shift+F for the unified channel feed."_q,
		u"Dynamic colors sync automatically from Caelestia Shell, or run standalone with built-in palettes."_q,
		u"PipeWire audio ducking gently lowers background music while listening to voice messages."_q,
		u"Local Ollama integration is ready — summarize long threads without sending data to the cloud."_q,
		u"Chat tabs at the top make jumping between active conversations effortless."_q,
		u"Native C++20 and Qt6 performance on Hyprland Wayland — fast startup and smooth 144 Hz scrolling."_q,
		u"Streamer Mode and Ghost Mode keep your workspace private whenever you share your screen."_q,
		u"Everything looks crisp. Ready to tag the release and push the screenshots!"_q,
	};
	return kMessages[h % kMessages.size()];
}

QString DemoFolderTitle(int index) {
	static const std::array<QString, 10> kFolders = {
		u"Design"_q,
		u"Dev"_q,
		u"Linux"_q,
		u"Channels"_q,
		u"Work"_q,
		u"Bots"_q,
		u"Media"_q,
		u"News"_q,
		u"Community"_q,
		u"Tools"_q,
	};
	return kFolders[std::abs(index) % int(kFolders.size())];
}

bool NotificationsMuted() {
	return DemoMode() || (Active() && Bool(u"streamer_notifications_off"_q));
}

ChatType TypeOf(not_null<const PeerData*> peer) {
	if (const auto user = peer->asUser()) {
		return user->isBot() ? ChatType::Bot : ChatType::Private;
	} else if (peer->isBroadcast()) {
		return ChatType::Channel;
	}
	return ChatType::Group;
}

ChatHide ForPeer(not_null<const PeerData*> peer) {
	if (DemoMode()) {
		return { .avatar = false, .name = false, .text = true };
	}
	if (!Active()) {
		return {};
	}
	switch (ExceptionFor(peer)) {
	case Exception::Shown: return {};
	case Exception::Hidden: return { .avatar = true, .name = true, .text = true };
	case Exception::None: break;
	}
	return HideFor(TypeOf(peer));
}

bool HideAvatar() {
	return DemoMode() || Option(u"streamer_private_avatar"_q, true);
}

bool HideName() {
	return DemoMode() || Option(u"streamer_private_name"_q, true);
}

bool HideProfile() {
	return DemoMode() || Option(u"streamer_profile"_q, true);
}

bool HideNameOf(not_null<const PeerData*> peer) {
	return DemoMode()
		|| (Current().everywhere && !peer->isSelf() && ForPeer(peer).name);
}

bool HideAvatarOf(not_null<const PeerData*> peer) {
	return DemoMode()
		|| (Current().everywhere && !peer->isSelf() && ForPeer(peer).avatar);
}

bool HideAvatar(not_null<const PeerData*> peer) {
	return HideAvatarOf(peer);
}

bool HideTextOf(not_null<const PeerData*> peer) {
	return DemoMode() || (Current().everywhere && ForPeer(peer).text);
}

PhoneMode Phone() {
	return PhoneMode(Choice(
		u"streamer_phone"_q,
		int(PhoneMode::Shown),
		int(PhoneMode::Unknown)));
}

PhoneMode SelfPhone() {
	const auto streamer = Phone();
	if (streamer != PhoneMode::Shown) {
		return streamer;
	} else if (Bool(u"hide_phone"_q)) {
		return (Int(u"hide_phone_mode"_q) == 1)
			? PhoneMode::Unknown
			: PhoneMode::Spoiler;
	}
	return PhoneMode::Shown;
}

QString SelfPhoneText(const QString &formatted) {
	if (DemoMode()) {
		return u"+1 202 555 0147"_q;
	}
	switch (SelfPhone()) {
	case PhoneMode::Unknown:
		return Loc(u"Неизвестен"_q, u"Unknown"_q);
	case PhoneMode::Spoiler: {
		auto result = formatted;
		auto digits = 0;
		for (auto &ch : result) {
			if (ch.isDigit() && ++digits > 1) {
				ch = QChar(0x2022);
			}
		}
		return result;
	}
	case PhoneMode::Shown:
		break;
	}
	return formatted;
}

UsernameMode Username() {
	return UsernameMode(Choice(
		u"streamer_username"_q,
		int(UsernameMode::Shown),
		int(UsernameMode::Hidden)));
}

IdMode Id() {
	return IdMode(Choice(
		u"streamer_id"_q,
		int(IdMode::Shown),
		int(IdMode::Full)));
}

QString MaskName(const QString &name) {
	if (DemoMode()) {
		return u"Alex Mercer"_q;
	}
	if (!HideName()) {
		return name;
	}
	return PlaceholderName();
}

QString MaskUsername(const QString &username) {
	if (DemoMode()) {
		return u"@caelestia_demo"_q;
	}
	switch (Username()) {
	case UsernameMode::Hidden:
		return QString();
	case UsernameMode::Spoiler:
		return username.startsWith('@')
			? (u"@"_q + QString(std::max(1, int(username.size()) - 1), QChar(0x2022)))
			: QString(std::max(1, int(username.size())), QChar(0x2022));
	case UsernameMode::Shown:
		break;
	}
	return username;
}

QString MaskId(const QString &id) {
	if (DemoMode()) {
		return u"774019283"_q;
	}
	const auto bullet = QChar(0x2022);
	switch (Id()) {
	case IdMode::Middle:
		return (id.size() > 4)
			? (id.left(2) + QString(id.size() - 4, bullet) + id.right(2))
			: QString(id.size(), bullet);
	case IdMode::Full:
		return QString(id.size(), bullet);
	case IdMode::Shown:
		break;
	}
	return id;
}

const QString &PlaceholderName() {
	static const auto result = QString(3, QChar(0x2022));
	return result;
}

bool MaskUsername() {
	return DemoMode() || (Username() != UsernameMode::Shown);
}

const QImage &Avatar() {
	static QImage cached;
	static QColor cachedSurface;
	static QColor cachedPrimaryContainer;
	static QColor cachedPrimary;
	static QColor cachedOnPrimaryContainer;

	const auto &theme = Caelestia::ThemeManager::Instance();
	const auto surface = theme.surfaceContainerHighestColor();
	const auto primaryContainer = theme.primaryContainerColor();
	const auto primary = theme.primaryColor();
	const auto onPrimaryContainer = theme.onPrimaryContainerColor();

	if (cached.isNull()
		|| cachedSurface != surface
		|| cachedPrimaryContainer != primaryContainer
		|| cachedPrimary != primary
		|| cachedOnPrimaryContainer != onPrimaryContainer) {
		cachedSurface = surface;
		cachedPrimaryContainer = primaryContainer;
		cachedPrimary = primary;
		cachedOnPrimaryContainer = onPrimaryContainer;

		constexpr auto kSize = 256;
		auto image = QImage(kSize, kSize, QImage::Format_ARGB32_Premultiplied);
		image.fill(Qt::transparent);

		const auto colors = ResolveAvatarColors(0);
		QPainter p(&image);
		p.setRenderHint(QPainter::Antialiasing, true);
		QLinearGradient grad(0., 0., kSize, kSize);
		grad.setColorAt(0., colors.from);
		grad.setColorAt(1., colors.to);
		p.setPen(Qt::NoPen);
		p.setBrush(grad);
		p.drawRect(QRectF(0., 0., kSize, kSize));
		DrawEyeOffGlyph(p, QRectF(0., 0., kSize, kSize), colors.glyph);
		cached = std::move(image);
	}
	return cached;
}

void PaintAvatar(
		QPainter &p,
		const QRectF &rect,
		uint64 seed,
		bool forum) {
	if (rect.width() <= 0. || rect.height() <= 0.) {
		return;
	}
	const auto colors = ResolveAvatarColors(seed);
	const auto clipPath = AvatarClipPath(rect, forum);

	p.save();
	p.setRenderHint(QPainter::Antialiasing, true);
	p.setClipPath(
		clipPath,
		p.hasClipping() ? Qt::IntersectClip : Qt::ReplaceClip);

	QLinearGradient grad(rect.topLeft(), rect.bottomRight());
	grad.setColorAt(0., colors.from);
	grad.setColorAt(1., colors.to);
	p.setPen(Qt::NoPen);
	p.setBrush(grad);
	p.drawRect(rect);

	const auto ringWidth = std::max(1.0, rect.width() * 0.025);
	auto ringColor = colors.glyph;
	ringColor.setAlphaF(ringColor.alphaF() * 0.18);
	p.setPen(QPen(ringColor, ringWidth));
	p.setBrush(Qt::NoBrush);
	p.drawPath(clipPath);

	DrawEyeOffGlyph(p, rect, colors.glyph);
	p.restore();
}

void PaintRedactedBar(
		QPainter &p,
		const QRectF &rect,
		const QColor &baseColor,
		float64 startAlpha,
		float64 endAlpha) {
	if (rect.width() <= 0. || rect.height() <= 0.) {
		return;
	}
	p.save();
	p.setRenderHint(QPainter::Antialiasing, true);
	QLinearGradient grad(
		rect.left(),
		rect.center().y(),
		rect.right(),
		rect.center().y());
	grad.setColorAt(0., anim::with_alpha(baseColor, startAlpha));
	grad.setColorAt(1., anim::with_alpha(baseColor, endAlpha));
	p.setPen(Qt::NoPen);
	p.setBrush(grad);
	const auto radius = rect.height() / 2.0;
	p.drawRoundedRect(rect, radius, radius);
	p.restore();
}

Exception ExceptionFor(not_null<const PeerData*> peer) {
	const auto &state = Current();
	const auto id = uint64(peer->id.value);
	if (state.shown.contains(id)) {
		return Exception::Shown;
	} else if (state.hidden.contains(id)) {
		return Exception::Hidden;
	}
	return Exception::None;
}

void SetException(not_null<PeerData*> peer, Exception exception) {
	const auto id = QString::number(peer->id.value);
	auto shown = ExceptionList(u"streamer_shown"_q);
	auto hidden = ExceptionList(u"streamer_hidden"_q);
	shown.removeAll(id);
	hidden.removeAll(id);
	if (exception == Exception::Shown) {
		shown.push_back(id);
	} else if (exception == Exception::Hidden) {
		hidden.push_back(id);
	}
	SaveExceptionList(u"streamer_shown"_q, shown);
	SaveExceptionList(u"streamer_hidden"_q, hidden);
	Apply();
}

bool IsPeerShownException(not_null<const PeerData*> peer) {
	return ExceptionFor(peer) == Exception::Shown;
}

bool IsPeerHiddenException(not_null<const PeerData*> peer) {
	return ExceptionFor(peer) == Exception::Hidden;
}

void TogglePeerShownException(not_null<PeerData*> peer) {
	SetException(
		peer,
		IsPeerShownException(peer) ? Exception::None : Exception::Shown);
}

void TogglePeerHiddenException(not_null<PeerData*> peer) {
	SetException(
		peer,
		IsPeerHiddenException(peer) ? Exception::None : Exception::Hidden);
}

[[nodiscard]] bool IsPortalScreencastOutput(const QByteArray &stdoutData) {
	const auto output = QString::fromUtf8(stdoutData);
	return output.contains(u"xdg-desktop-portal"_q, Qt::CaseInsensitive)
		|| output.contains(u"screencast"_q, Qt::CaseInsensitive);
}

[[nodiscard]] bool IsHyprClientMatched(
		const QByteArray &stdoutData,
		const QString &targetMonitor,
		const QString &targetWorkspace) {
	if (targetMonitor.isEmpty() && targetWorkspace.isEmpty()) {
		return false;
	}
	const auto doc = QJsonDocument::fromJson(stdoutData);
	if (!doc.isArray()) {
		return false;
	}
	const auto selfPid = QCoreApplication::applicationPid();
	for (const auto &item : doc.array()) {
		const auto obj = item.toObject();
		const auto pid = obj.value(u"pid"_q).toInteger();
		const auto clientClass = obj.value(u"class"_q).toString();
		const auto isSelf = (pid > 0 && pid == selfPid)
			|| clientClass.compare(u"caelestia-gram"_q, Qt::CaseInsensitive) == 0
			|| clientClass.compare(u"Telegram"_q, Qt::CaseInsensitive) == 0;
		if (!isSelf) {
			continue;
		}
		if (!targetMonitor.isEmpty()) {
			const auto monVal = obj.value(u"monitor"_q);
			const auto monName = obj.value(u"monitorName"_q).toString();
			const auto monMatched = (monVal.isString()
					&& monVal.toString().compare(targetMonitor, Qt::CaseInsensitive) == 0)
				|| (monVal.isDouble()
					&& QString::number(monVal.toInteger()) == targetMonitor)
				|| (!monName.isEmpty()
					&& monName.compare(targetMonitor, Qt::CaseInsensitive) == 0);
			if (monMatched) {
				return true;
			}
		}
		if (!targetWorkspace.isEmpty()) {
			const auto wsObj = obj.value(u"workspace"_q).toObject();
			const auto wsName = wsObj.value(u"name"_q).toString();
			const auto wsId = wsObj.value(u"id"_q);
			const auto wsMatched = (!wsName.isEmpty()
					&& wsName.compare(targetWorkspace, Qt::CaseInsensitive) == 0)
				|| (wsId.isDouble()
					&& QString::number(wsId.toInteger()) == targetWorkspace);
			if (wsMatched) {
				return true;
			}
		}
	}
	return false;
}

} // namespace Caelestia::Streamer
