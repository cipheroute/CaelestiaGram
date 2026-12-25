/*
This file is part of CaelestiaGram.
*/
#include "caelestia/caelestia_tabs.h"

#include "base/event_filter.h"
#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_streamer.h"
#include "caelestia/caelestia_theme.h"
#include "core/application.h"
#include "data/data_changes.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "dialogs/dialogs_key.h"
#include "history/history.h"
#include "lang/lang_instance.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/effects/animation_value.h"
#include "ui/painter.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_session_controller.h"
#include "styles/style_dialogs.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"

#include <QtGui/QContextMenuEvent>
#include <QtGui/QFontMetrics>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainterPath>
#include <QtGui/QWheelEvent>

#include <algorithm>

namespace Caelestia {
namespace {

constexpr auto kMaxTabs = 10;

[[nodiscard]] bool IsFloatingCard(not_null<const ChatTabBar*> bar) {
	return ThemeManager::Instance().floatingPanels()
		&& (bar->x() > 0)
		&& (bar->y() > 0);
}

[[nodiscard]] QString TabTitle(not_null<PeerData*> peer) {
	if (peer->isSelf()) {
		return tr::lng_saved_messages(tr::now);
	}
	const auto &shortName = peer->shortName();
	return shortName.isEmpty() ? peer->name() : shortName;
}

} // namespace

ChatTabBar::ChatTabBar(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller)
, _enabled(Config::Instance().boolValue(u"chat_tabs_bar"_q, true)) {
	setMouseTracking(true);
	setVisible(false);

	const auto syncOpaque = [=] {
		setAttribute(Qt::WA_OpaquePaintEvent, !IsFloatingCard(this));
	};
	syncOpaque();

	const auto refreshTabs = [=] {
		const auto wasEmpty = _tabs.empty();
		updateLayout();
		if (wasEmpty != _tabs.empty() || (_tabs.empty() && _shown)) {
			toggleShown(_enabled && !_tabs.empty(), anim::type::normal);
		}
		update();
	};

	const auto lastDecoy = lifetime().make_state<bool>(DecoyModeActive());
	base::install_event_filter(this, [=](not_null<QEvent*> e) {
		const auto type = e->type();
		if (type == QEvent::Move
			|| type == QEvent::Resize
			|| type == QEvent::Show) {
			syncOpaque();
		} else if (type == QEvent::Paint
			|| type == QEvent::MouseButtonPress
			|| type == QEvent::MouseMove
			|| type == QEvent::ContextMenu) {
			const auto decoy = DecoyModeActive();
			if (*lastDecoy != decoy) {
				*lastDecoy = decoy;
				if (type == QEvent::Paint) {
					const auto wasEmpty = _tabs.empty();
					updateLayout();
					if (wasEmpty != _tabs.empty() || (_tabs.empty() && _shown)) {
						crl::on_main(this, [=] {
							toggleShown(_enabled && !_tabs.empty(), anim::type::normal);
						});
					}
				} else {
					refreshTabs();
				}
			}
		}
		return base::EventFilterResult::Continue;
	});

	ThemeManager::Instance().layoutChanges(
	) | rpl::on_next([=] {
		syncOpaque();
		update();
	}, lifetime());

	style::PaletteChanged(
	) | rpl::on_next([=] {
		update();
	}, lifetime());

	Config::Instance().boolChanges(
		u"chat_tabs_bar"_q,
		true
	) | rpl::on_next([=](bool enabled) {
		if (_enabled == enabled) {
			return;
		}
		_enabled = enabled;
		toggleShown(_enabled && !_tabs.empty(), anim::type::normal);
		update();
	}, lifetime());

	Config::Instance().changes(
	) | rpl::on_next([=](const QString &key) {
		if (key == u"panel_edge_style"_q) {
			update();
		} else if (key.startsWith(u"streamer_"_q)
			|| key == u"decoy_hidden_peers"_q
			|| key == u"caelestia_language"_q) {
			crl::on_main(this, refreshTabs);
		}
	}, lifetime());

	Streamer::ActiveValue(
	) | rpl::skip(1) | rpl::on_next([=](bool) {
		crl::on_main(this, refreshTabs);
	}, lifetime());

	_controller->session().changes().peerUpdates(
		Data::PeerUpdate::Flag::Name
	) | rpl::on_next([=](const Data::PeerUpdate &update) {
		const auto id = update.peer->id;
		const auto hasTab = std::any_of(
			_tabs.begin(),
			_tabs.end(),
			[&](const Tab &tab) { return tab.peerId == id; });
		if (hasTab) {
			refreshTabs();
		}
	}, lifetime());

	Lang::GetInstance().updated(
	) | rpl::on_next(refreshTabs, lifetime());

	Core::App().passcodeLockChanges(
	) | rpl::on_next([=] {
		crl::on_main(this, refreshTabs);
	}, lifetime());

	_controller->activeChatChanges(
	) | rpl::on_next([=](Dialogs::Key key) {
		if (const auto history = key.history()) {
			onActiveChat(history->peer, true);
		} else {
			_activePeerId = PeerId();
			update();
		}
	}, lifetime());

	if (const auto history = _controller->activeChatCurrent().history()) {
		onActiveChat(history->peer, false);
	}
}

ChatTabBar::~ChatTabBar() = default;

int ChatTabBar::fullHeight() const {
	return style::ConvertScale(34);
}

int ChatTabBar::desiredHeight() const {
	return _currentHeight;
}

void ChatTabBar::toggleShown(bool shown, anim::type animated) {
	const auto fullH = fullHeight();
	const auto targetHeight = shown ? fullH : 0;
	if (_shown == shown
		&& (animated == anim::type::normal || _currentHeight == targetHeight)) {
		return;
	}
	const auto wasShown = _shown;
	_shown = shown;
	if (animated == anim::type::instant || anim::Disabled()) {
		_a_shown.stop();
		if (_currentHeight != targetHeight) {
			_currentHeight = targetHeight;
			_heightChanges.fire({});
		}
		setVisible(_shown);
		update();
		return;
	}
	const auto from = _a_shown.animating()
		? std::clamp(_a_shown.value(wasShown ? 1.0 : 0.0), 0.0, 1.0)
		: std::clamp(
			float64(_currentHeight) / float64(std::max(1, fullH)),
			0.0,
			1.0);
	const auto to = _shown ? 1.0 : 0.0;
	if (std::abs(from - to) < 0.001) {
		_a_shown.stop();
		if (_currentHeight != targetHeight) {
			_currentHeight = targetHeight;
			_heightChanges.fire({});
		}
		setVisible(_shown);
		update();
		return;
	}
	if (_shown) {
		setVisible(true);
	}
	const auto duration = _shown
		? std::max<crl::time>(st::slideWrapDuration, 240)
		: std::max<crl::time>(st::slideWrapDuration, 190);
	const auto curve = _shown
		? anim::transition(anim::expressiveSpatial)
		: anim::transition(anim::expressiveEffects);
	_a_shown.start(
		[=] {
			const auto progress = std::clamp(_a_shown.value(to), 0.0, 1.0);
			const auto nextHeight = anim::interpolate(0, fullH, progress);
			if (_currentHeight != nextHeight) {
				_currentHeight = nextHeight;
				_heightChanges.fire({});
			}
			if (!_a_shown.animating() && !_shown) {
				setVisible(false);
			}
			update();
		},
		from,
		to,
		duration,
		curve);
}

rpl::producer<> ChatTabBar::heightChanges() const {
	return _heightChanges.events();
}

void ChatTabBar::onActiveChat(PeerData *peer, bool animated) {
	if (!peer) {
		return;
	}
	if (DecoyModeActive() && IsDecoyHiddenPeer(peer->id.value)) {
		_activePeerId = PeerId();
		updateLayout();
		toggleShown(
			_enabled && !_tabs.empty(),
			animated ? anim::type::normal : anim::type::instant);
		update();
		return;
	}
	const auto peerId = peer->id;
	const auto title = TabTitle(peer);
	_activePeerId = peerId;

	const auto it = std::find_if(
		_tabs.begin(),
		_tabs.end(),
		[&](const Tab &tab) { return tab.peerId == peerId; });
	if (it != _tabs.end()) {
		it->title = title;
	} else {
		if (_tabs.size() >= kMaxTabs) {
			const auto victim = (_tabs.front().peerId != _activePeerId)
				? _tabs.begin()
				: (_tabs.begin() + 1);
			_tabs.erase(victim);
		}
		_tabs.push_back(Tab{
			.peerId = peerId,
			.title = title,
		});
	}

	updateLayout();
	toggleShown(
		_enabled && !_tabs.empty(),
		animated ? anim::type::normal : anim::type::instant);
	update();
}

void ChatTabBar::closeTab(int index) {
	if (index < 0 || index >= int(_tabs.size())) {
		return;
	}
	const auto wasActive = (_tabs[index].peerId == _activePeerId);
	_tabs.erase(_tabs.begin() + index);
	_hoveredTab = -1;
	_hoveredClose = -1;
	_pressedTab = -1;
	_pressedClose = -1;

	if (_tabs.empty()) {
		_activePeerId = PeerId();
		updateLayout();
		toggleShown(false, anim::type::normal);
		update();
		return;
	}

	updateLayout();
	if (wasActive) {
		const auto nextIndex = std::min(index, int(_tabs.size()) - 1);
		_controller->showPeerHistory(
			_tabs[nextIndex].peerId,
			Window::SectionShow::Way::ClearStack);
	}
	update();
}

void ChatTabBar::updateLayout() {
	if (DecoyModeActive()) {
		const auto beforeCount = _tabs.size();
		_tabs.erase(
			std::remove_if(
				_tabs.begin(),
				_tabs.end(),
				[](const Tab &tab) {
					return IsDecoyHiddenPeer(tab.peerId.value);
				}),
			_tabs.end());
		if (_tabs.size() != beforeCount) {
			_hoveredTab = -1;
			_hoveredClose = -1;
			_pressedTab = -1;
			_pressedClose = -1;
		}
		if (_activePeerId && IsDecoyHiddenPeer(_activePeerId.value)) {
			_activePeerId = PeerId();
		}
	}
	auto &owner = _controller->session().data();
	for (auto &tab : _tabs) {
		if (const auto peer = owner.peerLoaded(tab.peerId)) {
			tab.title = TabTitle(peer);
		}
	}

	const auto h = fullHeight();
	if (_tabs.empty() || h <= 0) {
		_maxScrollX = 0;
		_scrollX = 0;
		return;
	}

	const auto pillHeight = std::min(style::ConvertScale(26), std::max(1, h - style::ConvertScale(6)));
	const auto pillTop = (h - pillHeight) / 2;
	const auto gap = style::ConvertScale(6);
	const auto outerMargin = style::ConvertScale(8);
	const auto leftPad = style::ConvertScale(10);
	const auto rightPad = style::ConvertScale(6);
	const auto closeSize = style::ConvertScale(16);
	const auto closeGap = style::ConvertScale(4);
	const auto minTabWidth = style::ConvertScale(84);
	const auto maxTabWidth = style::ConvertScale(180);
	const auto fm = QFontMetrics(st::semiboldFont->f);

	auto totalWidth = outerMargin;
	std::vector<int> widths;
	widths.reserve(_tabs.size());
	for (const auto &tab : _tabs) {
		const auto textWidth = fm.horizontalAdvance(tab.title);
		const auto raw = leftPad + textWidth + closeGap + closeSize + rightPad;
		const auto w = std::clamp(raw, minTabWidth, maxTabWidth);
		widths.push_back(w);
		totalWidth += w + gap;
	}
	totalWidth += outerMargin - gap;

	_maxScrollX = std::max(0, totalWidth - width());
	clampScroll();

	auto x = outerMargin - _scrollX;
	for (auto i = 0; i < int(_tabs.size()); ++i) {
		const auto w = widths[i];
		_tabs[i].rect = QRect(x, pillTop, w, pillHeight);
		_tabs[i].closeRect = QRect(
			x + w - rightPad - closeSize,
			pillTop + (pillHeight - closeSize) / 2,
			closeSize,
			closeSize);
		x += w + gap;
	}
}

void ChatTabBar::clampScroll() {
	_scrollX = std::clamp(_scrollX, 0, _maxScrollX);
}

int ChatTabBar::hitTestTab(const QPoint &pos) const {
	const auto decoy = DecoyModeActive();
	for (auto i = 0; i < int(_tabs.size()); ++i) {
		if (decoy && IsDecoyHiddenPeer(_tabs[i].peerId.value)) {
			continue;
		}
		if (_tabs[i].rect.contains(pos)) {
			return i;
		}
	}
	return -1;
}

int ChatTabBar::hitTestClose(int tabIndex, const QPoint &pos) const {
	if (tabIndex >= 0
		&& tabIndex < int(_tabs.size())
		&& _tabs[tabIndex].closeRect.contains(pos)) {
		return tabIndex;
	}
	return -1;
}

void ChatTabBar::paintEvent(QPaintEvent *e) {
	QPainter p(this);
	const auto floating = IsFloatingCard(this);
	const auto fullH = std::max(1, fullHeight());
	const auto progress = std::clamp(
		float64(height()) / float64(fullH),
		0.0,
		1.0);

	if (floating) {
		if (width() < 2 || height() < 2) {
			return;
		}
		PainterHighQualityEnabler hq(p);
		const auto cardRect = QRectF(rect());
		const auto maxR = std::min(cardRect.width(), cardRect.height()) / 2.0;
		const auto cardRadius = std::min(
			float64(style::ConvertScale(17)),
			maxR);
		auto cardPath = QPainterPath();
		cardPath.addRoundedRect(cardRect, cardRadius, cardRadius);

		p.save();
		p.setOpacity(progress);
		p.setPen(Qt::NoPen);
		p.setBrush(st::windowBg);
		p.drawPath(cardPath);
		p.setClipPath(cardPath, Qt::IntersectClip);
	} else {
		p.fillRect(rect(), st::windowBg);
		p.fillRect(
			0,
			height() - st::lineWidth,
			width(),
			st::lineWidth,
			st::shadowFg);
	}

	if (!_tabs.empty() && height() > (floating ? 1 : st::lineWidth)) {
		PainterHighQualityEnabler hq(p);
		if (!floating) {
			p.setClipRect(0, 0, width(), height() - st::lineWidth);
		}
		p.setOpacity(progress);
		p.translate(0, height() - fullH);

		const auto visibleRect = rect().translated(0, fullH - height());
		const auto leftPad = style::ConvertScale(10);
		const auto closeGap = style::ConvertScale(4);
		const auto decoy = DecoyModeActive();
		auto &owner = _controller->session().data();

		for (auto i = 0; i < int(_tabs.size()); ++i) {
			const auto &tab = _tabs[i];
			if (decoy && IsDecoyHiddenPeer(tab.peerId.value)) {
				continue;
			}
			if (!tab.rect.intersects(visibleRect)) {
				continue;
			}
			const auto peer = owner.peerLoaded(tab.peerId);
			const auto title = peer ? TabTitle(peer) : tab.title;
			const auto active = (tab.peerId == _activePeerId);
			const auto hovered = (i == _hoveredTab);
			const auto radius = tab.rect.height() / 2.0;

			p.setPen(Qt::NoPen);
			if (active) {
				p.setBrush(st::dialogsBgActive);
			} else {
				p.setBrush(st::windowBgOver);
			}
			p.drawRoundedRect(tab.rect, radius, radius);
			if (!active && hovered) {
				p.setOpacity(progress * 0.18);
				p.setBrush(st::dialogsBgActive);
				p.drawRoundedRect(tab.rect, radius, radius);
				p.setOpacity(progress);
			}

			const auto textLeft = tab.rect.x() + leftPad;
			const auto textRight = tab.closeRect.x() - closeGap;
			const auto textRect = QRect(
				textLeft,
				tab.rect.y(),
				std::max(0, textRight - textLeft),
				tab.rect.height());

			p.setFont(active ? st::semiboldFont : st::normalFont);
			p.setPen(active ? st::dialogsTextFgActive : st::windowFg);
			const auto elided = p.fontMetrics().elidedText(
				title,
				Qt::ElideRight,
				textRect.width());
			p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, elided);

			if (i == _hoveredClose) {
				p.setPen(Qt::NoPen);
				p.setOpacity(progress * (active ? 0.22 : 0.14));
				p.setBrush(active ? st::dialogsTextFgActive : st::windowFg);
				p.drawEllipse(tab.closeRect);
				p.setOpacity(progress);
			}

			const auto cx = tab.closeRect.center();
			const auto arm = style::ConvertScale(3);
			auto closePen = QPen(
				(active ? st::dialogsTextFgActive : st::windowSubTextFg)->c,
				std::max(1.0, style::ConvertScale(1) * 1.3),
				Qt::SolidLine,
				Qt::RoundCap);
			p.setPen(closePen);
			p.drawLine(QPointF(cx.x() - arm, cx.y() - arm), QPointF(cx.x() + arm, cx.y() + arm));
			p.drawLine(QPointF(cx.x() - arm, cx.y() + arm), QPointF(cx.x() + arm, cx.y() - arm));
		}
	}

	if (floating) {
		p.restore();
		const auto edgeStyle = Caelestia::PanelEdgeStyle();
		if (edgeStyle == 0 || edgeStyle == 1) {
			PainterHighQualityEnabler hq(p);
			const auto strokeRect = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
			if (strokeRect.width() > 1. && strokeRect.height() > 1.) {
				const auto maxR = std::min(strokeRect.width(), strokeRect.height()) / 2.0;
				const auto strokeR = std::min(
					float64(style::ConvertScale(17)),
					maxR);
				const auto &theme = ThemeManager::Instance();
				const auto dark = theme.liveSchemeSync()
					? theme.currentScheme().dark
					: (st::windowBg->c.lightnessF() < 0.5);
				auto border = (edgeStyle == 0)
					? QColor(0, 0, 0, dark ? 18 : 12)
					: theme.outlineVariantColor();
				if (edgeStyle == 1 && border.isValid()) {
					border.setAlphaF(dark ? 0.18 : 0.12);
				}
				if (border.isValid()) {
					p.setOpacity(progress);
					p.setBrush(Qt::NoBrush);
					p.setPen(QPen(border, std::max(1.0, float64(st::lineWidth))));
					p.drawRoundedRect(strokeRect, strokeR, strokeR);
				}
			}
		}
	}
}

void ChatTabBar::mouseMoveEvent(QMouseEvent *e) {
	const auto pos = e->pos();
	const auto tab = hitTestTab(pos);
	const auto close = hitTestClose(tab, pos);
	if (tab != _hoveredTab || close != _hoveredClose) {
		_hoveredTab = tab;
		_hoveredClose = close;
		setCursor((tab >= 0) ? style::cur_pointer : style::cur_default);
		update();
	}
}

void ChatTabBar::mousePressEvent(QMouseEvent *e) {
	const auto pos = e->pos();
	_pressedTab = hitTestTab(pos);
	_pressedClose = (e->button() == Qt::LeftButton)
		? hitTestClose(_pressedTab, pos)
		: -1;
}

void ChatTabBar::mouseReleaseEvent(QMouseEvent *e) {
	const auto pos = e->pos();
	const auto releasedTab = hitTestTab(pos);
	const auto releasedClose = hitTestClose(releasedTab, pos);

	const auto pressedTab = _pressedTab;
	const auto pressedClose = _pressedClose;
	_pressedTab = -1;
	_pressedClose = -1;

	if (e->button() == Qt::MiddleButton) {
		if (pressedTab >= 0 && pressedTab == releasedTab) {
			closeTab(releasedTab);
		}
		return;
	}
	if (e->button() != Qt::LeftButton) {
		return;
	}
	if (pressedClose >= 0 && pressedClose == releasedClose) {
		closeTab(releasedClose);
	} else if (pressedTab >= 0
		&& pressedTab == releasedTab
		&& releasedClose < 0
		&& releasedTab < int(_tabs.size())) {
		_controller->showPeerHistory(
			_tabs[releasedTab].peerId,
			Window::SectionShow::Way::ClearStack);
	}
}

void ChatTabBar::leaveEventHook(QEvent *e) {
	if (_hoveredTab != -1 || _hoveredClose != -1) {
		_hoveredTab = -1;
		_hoveredClose = -1;
		setCursor(style::cur_default);
		update();
	}
}

void ChatTabBar::wheelEvent(QWheelEvent *e) {
	if (_maxScrollX <= 0) {
		e->ignore();
		return;
	}
	const auto delta = (std::abs(e->angleDelta().x()) > std::abs(e->angleDelta().y()))
		? e->angleDelta().x()
		: e->angleDelta().y();
	if (!delta) {
		e->ignore();
		return;
	}
	_scrollX -= delta / 2;
	clampScroll();
	updateLayout();
	update();
	e->accept();
}

void ChatTabBar::resizeEvent(QResizeEvent *e) {
	updateLayout();
}

void ChatTabBar::contextMenuEvent(QContextMenuEvent *e) {
	const auto tab = hitTestTab(e->pos());
	_menu = base::make_unique_q<Ui::PopupMenu>(this, st::popupMenuWithIcons);
	if (tab >= 0 && tab < int(_tabs.size())) {
		_menu->addAction(Loc(u"Закрыть вкладку"_q, u"Close tab"_q), [=] {
			closeTab(tab);
		}, &st::menuIconCancel);
		if (_tabs.size() > 1) {
			const auto keepPeerId = _tabs[tab].peerId;
			_menu->addAction(
				Loc(u"Закрыть остальные"_q, u"Close other tabs"_q),
				[=] {
					const auto it = std::find_if(
						_tabs.begin(),
						_tabs.end(),
						[&](const Tab &t) { return t.peerId == keepPeerId; });
					if (it == _tabs.end()) {
						return;
					}
					auto kept = *it;
					_tabs.clear();
					_tabs.push_back(std::move(kept));
					_hoveredTab = -1;
					_hoveredClose = -1;
					_pressedTab = -1;
					_pressedClose = -1;
					updateLayout();
					if (_activePeerId != keepPeerId) {
						_controller->showPeerHistory(
							keepPeerId,
							Window::SectionShow::Way::ClearStack);
					}
					update();
				},
				&st::menuIconClear);
		}
		_menu->addSeparator();
	}
	_menu->addAction(Loc(u"Скрыть вкладки"_q, u"Hide tabs"_q), [] {
		Config::Instance().setBool(u"chat_tabs_bar"_q, false);
	}, &st::menuIconCancel);
	_menu->popup(e->globalPos());
	e->accept();
}

} // namespace Caelestia
