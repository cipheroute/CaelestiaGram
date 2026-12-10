#pragma once

class History;

namespace Window {
class SessionController;
} // namespace Window

namespace Caelestia::AI {

void ShowChatDigestBox(
	not_null<Window::SessionController*> controller,
	not_null<History*> history);

void ShowRewriteBox(
	not_null<Window::SessionController*> controller,
	QString originalText,
	Fn<void(QString)> apply);

} // namespace Caelestia::AI
