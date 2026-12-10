#pragma once

class QColor;
class QPainter;
class QRectF;

class PeerData;

namespace Caelestia::Streamer {

enum class PhoneMode {
	Unknown,
	Spoiler,
	Shown,
};

enum class UsernameMode {
	Spoiler,
	Hidden,
	Shown,
};

enum class IdMode {
	Middle,
	Full,
	Shown,
};

enum class ChatType {
	Private,
	Bot,
	Group,
	Channel,
};

struct ChatHide {
	bool avatar = false;
	bool name = false;
	bool text = false;

	[[nodiscard]] bool any() const {
		return avatar || name || text;
	}
	[[nodiscard]] bool all() const {
		return avatar && name && text;
	}
};

enum class Exception {
	None,
	Shown,
	Hidden,
};

[[nodiscard]] bool DemoMode();
[[nodiscard]] const QString &DemoName(not_null<const PeerData*> peer);
[[nodiscard]] const QString &DemoPreview(not_null<const PeerData*> peer);
[[nodiscard]] const QString &DemoMessageText(uint64 seed, int maxChars = 0);
[[nodiscard]] QString DemoFolderTitle(int index);

[[nodiscard]] bool Active();
[[nodiscard]] rpl::producer<bool> ActiveValue();
void SetEnabled(bool enabled);
void Toggle();
void Refresh();
void Start();

[[nodiscard]] bool NotificationsMuted();
[[nodiscard]] ChatType TypeOf(not_null<const PeerData*> peer);
[[nodiscard]] ChatHide ForPeer(not_null<const PeerData*> peer);

[[nodiscard]] bool HideAvatar();
[[nodiscard]] bool HideAvatar(not_null<const PeerData*> peer);
[[nodiscard]] bool HideName();
[[nodiscard]] bool HideProfile();
[[nodiscard]] bool HideNameOf(not_null<const PeerData*> peer);
[[nodiscard]] bool HideAvatarOf(not_null<const PeerData*> peer);
[[nodiscard]] bool HideTextOf(not_null<const PeerData*> peer);

[[nodiscard]] PhoneMode Phone();
[[nodiscard]] PhoneMode SelfPhone();
[[nodiscard]] QString SelfPhoneText(const QString &formatted);
[[nodiscard]] UsernameMode Username();
[[nodiscard]] IdMode Id();

[[nodiscard]] QString MaskName(const QString &name);
[[nodiscard]] bool MaskUsername();
[[nodiscard]] QString MaskUsername(const QString &username);
[[nodiscard]] QString MaskId(const QString &id);
[[nodiscard]] const QString &PlaceholderName();
[[nodiscard]] const QImage &Avatar();
void PaintAvatar(
	QPainter &p,
	const QRectF &rect,
	uint64 seed = 0,
	bool forum = false);
void PaintRedactedBar(
	QPainter &p,
	const QRectF &rect,
	const QColor &baseColor,
	float64 startAlpha = 0.28,
	float64 endAlpha = 0.14);

[[nodiscard]] Exception ExceptionFor(not_null<const PeerData*> peer);
void SetException(not_null<PeerData*> peer, Exception exception);
[[nodiscard]] bool IsPeerShownException(not_null<const PeerData*> peer);
[[nodiscard]] bool IsPeerHiddenException(not_null<const PeerData*> peer);
void TogglePeerShownException(not_null<PeerData*> peer);
void TogglePeerHiddenException(not_null<PeerData*> peer);

} // namespace Caelestia::Streamer
