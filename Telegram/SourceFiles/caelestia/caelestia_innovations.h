#pragma once

#include <optional>

class HistoryItem;
class PeerData;

namespace Window {
class SessionController;
} // namespace Window

namespace Caelestia {

void StartInnovations();
void ShowSmartSearchBox(not_null<Window::SessionController*> controller);
void ShowScratchpadBox(
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer);
void PinMessageToScratchpad(
	uint64 peerId,
	MsgId msgId,
	const QString &preview);
void ShowCodeDiffBox(
	not_null<Window::SessionController*> controller,
	not_null<HistoryItem*> item);
void ShowSplitViewBox(
	not_null<Window::SessionController*> controller,
	PeerData *preferredPeer = nullptr);
[[nodiscard]] std::optional<QString> CheckSuspiciousUrl(const QString &url);
void ShowPhishingWarningBox(
	not_null<Window::SessionController*> controller,
	const QString &url,
	const QString &reason,
	Fn<void()> openAnyway);
void ShowDecoySettingsBox(not_null<Window::SessionController*> controller);
void ShowRulesBox(not_null<Window::SessionController*> controller);
[[nodiscard]] QString StripImageExifToTemp(const QString &sourcePath);
[[nodiscard]] QString MaybeConvertMediaWithFfmpeg(const QString &sourcePath);

} // namespace Caelestia
