#pragma once

namespace Window {
class SessionController;
} // namespace Window

namespace Caelestia::AppIcon {

struct Variant {
	QString id;
	QString title;
};

[[nodiscard]] const std::vector<Variant> &Variants();
[[nodiscard]] QImage Render(const QString &id, int size, bool square);
[[nodiscard]] QImage Current(int size = 256);
void Apply();
void ShowAppIconBox(not_null<Window::SessionController*> controller);

} // namespace Caelestia::AppIcon
