#pragma once

#include <optional>
#include <QtCore/QPoint>

class HistoryItem;

namespace style {
namespace internal {
class Icon;
} // namespace internal
using icon = internal::Icon;
} // namespace style

namespace Ui {
class PopupMenu;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Caelestia {

void AddMessageMenuActions(
	not_null<Ui::PopupMenu*> menu,
	not_null<HistoryItem*> item,
	not_null<Window::SessionController*> controller);

void ApplyQuickActions(
	not_null<Ui::PopupMenu*> menu,
	std::optional<QPoint> globalPos = std::nullopt);
[[nodiscard]] QStringList QuickActionIds();
[[nodiscard]] QString QuickActionTitle(const QString &id);
[[nodiscard]] const style::icon *QuickActionIcon(const QString &id);

void ShowEditHistoryBox(
	not_null<Window::SessionController*> controller,
	FullMsgId itemId);
void ShowDeletedLogBox(not_null<Window::SessionController*> controller);

} // namespace Caelestia
