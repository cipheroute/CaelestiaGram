#pragma once

#include <optional>

class HistoryItem;
class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace Window {
class SessionController;
} // namespace Window

namespace Caelestia {

void ShowCommandPalette(not_null<Window::SessionController*> controller);
void ShowPeerNoteBox(
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer);
void ShowSnippetsBox(not_null<Window::SessionController*> controller);
void ShowPeerFilterBox(
	not_null<Window::SessionController*> controller,
	const QString &title,
	const QString &modeKey,
	const QString &peersKey);
void ShowChannelFeedBox(not_null<Window::SessionController*> controller);
void RecordVisitedPeer(uint64 peerId);
void ShowOpenChatTabsBox(not_null<Window::SessionController*> controller);
[[nodiscard]] bool IsSystemDndActive();

[[nodiscard]] std::optional<qint64> FindSnoozeDueAt(
	uint64 sessionId,
	FullMsgId itemId);
bool CancelSnooze(
	uint64 sessionId,
	FullMsgId itemId);
void ScheduleSnooze(
	not_null<Main::Session*> session,
	FullMsgId itemId,
	int delaySeconds);
void StartBackgroundTools();

void ShowWhisperModelsBox(not_null<Window::SessionController*> controller);
void RunLocalWhisperTranscribe(
	not_null<Window::SessionController*> controller,
	not_null<HistoryItem*> item);

[[nodiscard]] QString ReleaseVersion();
[[nodiscard]] bool AutoUpdateEnabled();
void SetAutoUpdateEnabled(bool enabled);
void CheckForUpdates(
	Window::SessionController *controller,
	bool manual = false);

} // namespace Caelestia
