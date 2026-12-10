#pragma once

#include "base/object_ptr.h"
#include "window/section_memento.h"
#include "window/section_widget.h"

#include <QtCore/QPointer>

#include <vector>

namespace Ui {
class FlatLabel;
class RoundButton;
class RpWidget;
class ScrollArea;
class VerticalLayout;
} // namespace Ui

namespace Caelestia {

class FeedMemento final : public Window::SectionMemento {
public:
	object_ptr<Window::SectionWidget> createWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		Window::Column column,
		const QRect &geometry) override;
};

class FeedSection final : public Window::SectionWidget {
public:
	FeedSection(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	bool showInternal(
		not_null<Window::SectionMemento*> memento,
		const Window::SectionShow &params) override;
	bool sameTypeAs(not_null<Window::SectionMemento*> memento) override;
	std::shared_ptr<Window::SectionMemento> createMemento() override;
	std::shared_ptr<Window::SectionMemento> createIdentityMemento() override;
	bool hasTopBarShadow() const override {
		return true;
	}
	QRect floatPlayerAvailableRect() override;
	bool floatPlayerHandleWheelEvent(QEvent *e) override;

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;

private:
	enum class Filter {
		All,
		Unread,
		Media,
		Hidden,
	};

	void setupTopBar();
	void rebuildFilterButtons();
	void rebuildFeed();
	void updateControlsGeometry();

	Filter _filter = Filter::All;
	object_ptr<Ui::RpWidget> _topBar;
	Ui::FlatLabel *_title = nullptr;
	Ui::RoundButton *_refreshButton = nullptr;
	std::vector<Ui::RoundButton*> _filterButtons;
	object_ptr<Ui::ScrollArea> _scroll;
	QPointer<Ui::VerticalLayout> _content;

};

} // namespace Caelestia
