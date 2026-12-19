#pragma once

#include <vector>

class HistoryItem;
class HistoryInner;

namespace HistoryView {
class ListWidget;
struct SelectedItem;
} // namespace HistoryView

namespace Ui {
class PopupMenu;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Caelestia {

void AddExportSelectedHtmlAction(
	not_null<Ui::PopupMenu*> menu,
	not_null<Window::SessionController*> controller,
	const std::vector<HistoryView::SelectedItem> &selectedItems,
	not_null<HistoryView::ListWidget*> list);

void AddExportSelectedHtmlAction(
	not_null<Ui::PopupMenu*> menu,
	not_null<Window::SessionController*> controller,
	const std::vector<not_null<HistoryItem*>> &items,
	not_null<HistoryInner*> list);

void AddExportSingleHtmlAction(
	not_null<Ui::PopupMenu*> menu,
	not_null<Window::SessionController*> controller,
	not_null<HistoryItem*> item);

} // namespace Caelestia
