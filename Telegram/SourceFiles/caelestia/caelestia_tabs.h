/*
This file is part of CaelestiaGram.
*/
#pragma once

#include "base/unique_qptr.h"
#include "ui/effects/animations.h"
#include "ui/rp_widget.h"

#include <vector>

class PeerData;

namespace Ui {
class PopupMenu;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Caelestia {

class ChatTabBar final : public Ui::RpWidget {
public:
	ChatTabBar(
		QWidget *parent,
		not_null<Window::SessionController*> controller);
	~ChatTabBar();

	[[nodiscard]] int desiredHeight() const;
	[[nodiscard]] rpl::producer<> heightChanges() const;

protected:
	void paintEvent(QPaintEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void leaveEventHook(QEvent *e) override;
	void wheelEvent(QWheelEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;
	void contextMenuEvent(QContextMenuEvent *e) override;

private:
	struct Tab {
		PeerId peerId;
		QString title;
		QRect rect;
		QRect closeRect;
	};

	void onActiveChat(PeerData *peer, bool animated = true);
	void toggleShown(bool shown, anim::type animated = anim::type::normal);
	[[nodiscard]] int fullHeight() const;
	void closeTab(int index);
	void updateLayout();
	void clampScroll();
	[[nodiscard]] int hitTestTab(const QPoint &pos) const;
	[[nodiscard]] int hitTestClose(int tabIndex, const QPoint &pos) const;

	const not_null<Window::SessionController*> _controller;
	std::vector<Tab> _tabs;
	PeerId _activePeerId;
	bool _enabled = true;
	bool _shown = false;
	int _currentHeight = 0;
	int _scrollX = 0;
	int _maxScrollX = 0;
	int _hoveredTab = -1;
	int _hoveredClose = -1;
	int _pressedTab = -1;
	int _pressedClose = -1;
	Ui::Animations::Simple _a_shown;
	base::unique_qptr<Ui::PopupMenu> _menu;
	rpl::event_stream<> _heightChanges;

};

} // namespace Caelestia
