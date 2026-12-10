#include "caelestia/caelestia_streamer.h"

#include "base/call_delayed.h"
#include "base/flat_set.h"
#include "base/timer.h"
#include "caelestia/caelestia_config.h"
#include "core/application.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QProcess>
#include <QtWidgets/QApplication>
#include <QtWidgets/QWidget>

#include <array>
#include <functional>

namespace Caelestia::Streamer {
namespace {

constexpr auto kNotifyChunk = 250;
constexpr auto kObsCheckInterval = crl::time(5000);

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

[[nodiscard]] bool Option(const QString &key) {
	return Active() && (Full() || Bool(key));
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
		const auto proc = new QProcess();
		const auto completed = std::make_shared<bool>(false);
		const auto finish = [=](bool matched) {
			if (*completed) {
				return;
			}
			*completed = true;
			proc->deleteLater();
			if (matched) {
				state->detected = true;
			}
			if (--state->pending <= 0) {
				state->pending = 0;
				state->inFlight = false;
				applyAutoState(state->detected);
			}
		};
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

bool NotificationsMuted() {
	return Active() && Bool(u"streamer_notifications_off"_q);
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
	return Option(u"streamer_avatar"_q);
}

bool HideName() {
	return Option(u"streamer_name"_q);
}

bool HideProfile() {
	return Option(u"streamer_profile"_q);
}

bool HideNameOf(not_null<const PeerData*> peer) {
	return Current().everywhere
		&& !peer->isSelf()
		&& ForPeer(peer).name;
}

bool HideAvatarOf(not_null<const PeerData*> peer) {
	return Current().everywhere
		&& !peer->isSelf()
		&& ForPeer(peer).avatar;
}

bool HideAvatar(not_null<const PeerData*> peer) {
	return HideAvatarOf(peer);
}

bool HideTextOf(not_null<const PeerData*> peer) {
	return Current().everywhere && ForPeer(peer).text;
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
	switch (SelfPhone()) {
	case PhoneMode::Unknown:
		return u"Неизвестен"_q;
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
	if (!HideName()) {
		return name;
	}
	return PlaceholderName();
}

QString MaskUsername(const QString &username) {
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
	return Username() != UsernameMode::Shown;
}

const QImage &Avatar() {
	static const auto result = [] {
		auto image = QImage(256, 256, QImage::Format_ARGB32_Premultiplied);
		image.fill(QColor(46, 52, 64));
		return image;
	}();
	return result;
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
