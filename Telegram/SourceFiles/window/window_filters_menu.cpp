/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "window/window_filters_menu.h"

#include <algorithm>

#include "api/api_chat_filters.h"
#include "apiwrap.h"
#include "base/event_filter.h"
#include "base/flat_map.h"
#include "base/options.h"
#include "boxes/filters/edit_filter_box.h"
#include "boxes/choose_filter_box.h"
#include "boxes/premium_limits_box.h"
#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_local_folders.h"
#include "caelestia/caelestia_streamer.h"
#include "caelestia/caelestia_theme.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "core/ui_integration.h"
#include "data/data_chat_filters.h"
#include "data/data_peer_values.h"
#include "data/data_premium_limits.h"
#include "data/data_session.h"
#include "data/data_unread_value.h"
#include "data/data_user.h"
#include "dialogs/dialogs_loading_skeleton.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "menu/menu_mark_as_read.h"
#include "settings/sections/settings_folders.h"
#include "storage/storage_media_prepare.h"
#include "ui/boxes/confirm_box.h"
#include "ui/effects/animation_value.h"
#include "ui/painter.h"
#include "ui/widgets/menu/menu_add_action_callback_factory.h"
#include "ui/widgets/popup_menu.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/wrap/vertical_layout_reorder.h"
#include "ui/filter_icons.h"
#include "ui/filter_title_icon.h"
#include "ui/power_saving.h"
#include "ui/screen_reader_mode.h"
#include "ui/ui_utility.h"
#include "window/window_controller.h"
#include "window/window_filters_favorite.h"
#include "window/window_main_menu.h"
#include "window/window_peer_menu.h"
#include "window/window_session_controller.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QTimer>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPixmap>
#include <QtGui/QtEvents>
#include <QtSvg/QSvgRenderer>

#include <cmath>

#include "ui/style/style_core.h"

#include "styles/style_dialogs.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"

namespace Window {
namespace {

[[nodiscard]] QPainterPath ParseSvgPath(const QString &d) {
	QPainterPath path;
	const auto len = d.size();
	auto i = 0;
	const auto skipWs = [&] {
		while (i < len && (d[i].isSpace() || d[i] == QChar(','))) {
			++i;
		}
	};
	const auto readNumber = [&]() -> qreal {
		skipWs();
		const auto start = i;
		if (i < len && (d[i] == QChar('+') || d[i] == QChar('-'))) {
			++i;
		}
		while (i < len && (d[i].isDigit() || d[i] == QChar('.'))) {
			++i;
		}
		return d.mid(start, i - start).toDouble();
	};
	QChar cmd;
	while (i < len) {
		skipWs();
		if (i >= len) {
			break;
		}
		if (d[i].isLetter()) {
			cmd = d[i++];
		}
		switch (cmd.toLatin1()) {
		case 'M': {
			const auto x = readNumber();
			const auto y = readNumber();
			path.moveTo(x, y);
			cmd = QChar('L');
			break;
		}
		case 'L': {
			const auto x = readNumber();
			const auto y = readNumber();
			path.lineTo(x, y);
			break;
		}
		case 'C': {
			const auto x1 = readNumber();
			const auto y1 = readNumber();
			const auto x2 = readNumber();
			const auto y2 = readNumber();
			const auto x = readNumber();
			const auto y = readNumber();
			path.cubicTo(x1, y1, x2, y2, x, y);
			break;
		}
		case 'Z':
		case 'z':
			path.closeSubpath();
			break;
		default:
			++i;
			break;
		}
	}
	return path;
}

// The folder tabs container, exposed as a list to screen readers.
class TabListLayout final : public Ui::VerticalLayout {
public:
	using Ui::VerticalLayout::VerticalLayout;

	QAccessible::Role accessibilityRole() override {
		return QAccessible::List;
	}
	Qt::FocusPolicy accessibilityFocusPolicy() override {
		// Let the accessibility layer decide focusability (like PopupMenu),
		// exposing the list as focusable in screen-reader mode.
		return Qt::ClickFocus;
	}
	std::optional<Qt::Orientation> accessibilityOrientation() const override {
		// The folders strip is a vertically stacked list.
		return Qt::Vertical;
	}
	bool accessibilitySelectionList() const override {
		// Opt in to the single-selection list behaviour (selection interface +
		// container focus forwarding to the active folder). Other List-role
		// widgets (e.g. message history) must not get this.
		return true;
	}
	std::vector<not_null<QWidget*>> accessibilityChildWidgets() const override {
		// Report the tab buttons in visual (row) order, which can differ from
		// the QObject child order after a drag-reorder. This override lives
		// here, on the one VerticalLayout that exposes an accessibility role,
		// rather than in the base class: a role-less VerticalLayout gets no
		// custom accessible interface, so it would never call this anyway, and
		// the widely-used base type keeps Qt's default child enumeration.
		auto result = std::vector<not_null<QWidget*>>();
		const auto rows = count();
		result.reserve(rows);
		for (auto i = 0; i != rows; ++i) {
			result.push_back(widgetAt(i).get());
		}
		return result;
	}
};

struct RailPillState {
	Ui::Animations::Simple yAnim;
	Ui::Animations::Simple hAnim;
	QRectF targetRect;
	QRectF currentRect;
	bool hasPill = false;
};

base::flat_map<const QWidget*, RailPillState*> sRailPillStates;

[[nodiscard]] RailPillState *FindRailPillState(const QWidget *outer) {
	const auto i = sRailPillStates.find(outer);
	return (i != end(sRailPillStates)) ? i->second : nullptr;
}

void UpdateRailChildren(QWidget *list) {
	if (!list) {
		return;
	}
	for (const auto child : list->children()) {
		if (const auto widget = qobject_cast<QWidget*>(child)) {
			widget->update();
		}
	}
}

[[nodiscard]] QRectF ComputeRailPillRect(not_null<Ui::RpWidget*> button) {
	const auto insetX = style::ConvertScale(4);
	const auto insetY = style::ConvertScale(3);
	return QRectF(
		button->x() + insetX,
		button->y() + insetY,
		std::max(1, button->width() - 2 * insetX),
		std::max(1, button->height() - 2 * insetY));
}

void SyncRailPill(
		Ui::RpWidget *list,
		Ui::RpWidget *activeButton,
		RailPillState *state,
		bool animated,
		bool suppressGlide,
		Ui::RpWidget *fromButton = nullptr) {
	if (!list || !state) {
		return;
	}
	const auto clearGlide = [&] {
		state->yAnim.stop();
		state->hAnim.stop();
		if (list->property("caelestia_rail_has_glide").toBool()
			|| list->property("caelestia_rail_pill_rect").isValid()) {
			list->setProperty("caelestia_rail_has_glide", false);
			list->setProperty("caelestia_rail_pill_rect", QVariant());
			UpdateRailChildren(list);
		}
	};
	const auto expressive = anim::ExpressiveEnabled()
		&& !anim::Disabled()
		&& !suppressGlide
		&& !list->property("caelestia_rail_reordering").toBool();
	if (!expressive
		|| !activeButton
		|| activeButton->isHidden()
		|| activeButton->height() <= 0) {
		clearGlide();
		if (!activeButton) {
			state->hasPill = false;
		}
		return;
	}
	const auto targetRect = ComputeRailPillRect(activeButton);
	if (!animated) {
		state->targetRect = targetRect;
		state->currentRect = targetRect;
		state->hasPill = true;
		clearGlide();
		return;
	}
	auto startRect = QRectF();
	if (state->yAnim.animating() || state->hAnim.animating()) {
		startRect = state->currentRect;
	} else if (fromButton
		&& !fromButton->isHidden()
		&& fromButton->height() > 0) {
		startRect = ComputeRailPillRect(fromButton);
	} else if (state->hasPill) {
		startRect = state->currentRect;
	} else {
		state->targetRect = targetRect;
		state->currentRect = targetRect;
		state->hasPill = true;
		clearGlide();
		return;
	}
	if (std::abs(startRect.y() - targetRect.y()) < 0.5
		&& std::abs(startRect.height() - targetRect.height()) < 0.5
		&& std::abs(startRect.x() - targetRect.x()) < 0.5
		&& std::abs(startRect.width() - targetRect.width()) < 0.5) {
		state->targetRect = targetRect;
		state->currentRect = targetRect;
		state->hasPill = true;
		clearGlide();
		return;
	}
	const auto startY = startRect.y();
	const auto startH = startRect.height();
	state->targetRect = targetRect;
	state->currentRect = startRect;
	state->hasPill = true;
	list->setProperty("caelestia_rail_has_glide", true);
	list->setProperty("caelestia_rail_pill_rect", startRect);
	UpdateRailChildren(list);

	const auto weakList = base::make_weak(list);
	const auto weakTarget = base::make_weak(activeButton);
	const auto tick = [=] {
		const auto strongList = weakList.get();
		if (!strongList) {
			return;
		}
		if (strongList->property("caelestia_rail_reordering").toBool()) {
			state->yAnim.stop();
			state->hAnim.stop();
			strongList->setProperty("caelestia_rail_has_glide", false);
			strongList->setProperty("caelestia_rail_pill_rect", QVariant());
			UpdateRailChildren(strongList);
			return;
		}
		if (const auto strongTarget = weakTarget.get();
			strongTarget
				&& !strongTarget->isHidden()
				&& strongTarget->height() > 0) {
			state->targetRect = ComputeRailPillRect(strongTarget);
		}
		const auto running = state->yAnim.animating()
			|| state->hAnim.animating();
		if (!running) {
			state->currentRect = state->targetRect;
			strongList->setProperty("caelestia_rail_has_glide", false);
			strongList->setProperty("caelestia_rail_pill_rect", QVariant());
			UpdateRailChildren(strongList);
			return;
		}
		const auto y = state->yAnim.value(state->targetRect.y());
		const auto h = state->hAnim.value(state->targetRect.height());
		const auto stretch = state->yAnim.animating()
			? std::min(
				float64(style::ConvertScale(4)),
				std::abs(y - state->targetRect.y()) * 0.08)
			: 0.0;
		const auto rectH = std::max(1.0, h + stretch);
		const auto maxY = std::max(
			0.0,
			float64(strongList->height()) - rectH);
		const auto rectY = std::clamp(y - stretch * 0.5, 0.0, maxY);
		const auto rect = QRectF(
			state->targetRect.x(),
			rectY,
			state->targetRect.width(),
			rectH);
		state->currentRect = rect;
		strongList->setProperty("caelestia_rail_has_glide", true);
		strongList->setProperty("caelestia_rail_pill_rect", rect);
		UpdateRailChildren(strongList);
	};
	constexpr auto kRailPillGlideDuration = crl::time(340);
	state->yAnim.start(
		tick,
		startY,
		targetRect.y(),
		kRailPillGlideDuration,
		anim::transition(anim::expressiveSpatial));
	state->hAnim.start(
		tick,
		startH,
		targetRect.height(),
		kRailPillGlideDuration,
		anim::transition(anim::expressiveSpatial));
}

} // namespace

FiltersMenu::FiltersMenu(
	not_null<Ui::RpWidget*> parent,
	not_null<SessionController*> session)
: _session(session)
, _parent(parent)
, _outer(_parent)
, _menu(&_outer, TextWithEntities(), st::windowFiltersMainMenu)
, _scroll(&_outer, st::dialogsTabsScroll)
, _container(
	_scroll.setOwnedWidget(
		object_ptr<Ui::VerticalLayout>(&_scroll))) {

	_drag.timer.setCallback([=] {
		if (_drag.filterId >= 0) {
			_session->setActiveChatsFilter(_drag.filterId);
		}
	});
	setup();
	Dialogs::SetupFiltersLoadingSkeleton(
		&_outer,
		&_session->session(),
		buttonStyle(),
		_scroll.geometryValue());
}

FiltersMenu::~FiltersMenu() = default;

void FiltersMenu::setup() {
	const auto pillState = _outer.lifetime().make_state<RailPillState>();
	sRailPillStates.emplace(&_outer, pillState);
	_outer.lifetime().add([key = &_outer] {
		sRailPillStates.erase(key);
	});

	setupDragAndDrop();
	setupMainMenuIcon();
	_menu.setIsMenuButton(true);
	_menu.setAccessibleName(tr::lng_main_menu(tr::now));

	const auto updateLayout = [=](int height) {
		const auto floating = Caelestia::ThemeManager::Instance().floatingPanels();
		_outer.setAttribute(Qt::WA_OpaquePaintEvent, !floating);
		const auto width = st::windowFiltersWidth;
		const auto mx = floating ? style::ConvertScale(8) : 0;
		const auto mr = floating ? style::ConvertScale(4) : 0;
		const auto my = floating ? style::ConvertScale(12) : 0;
		const auto padY = floating ? style::ConvertScale(10) : 0;
		const auto innerWidth = std::max(0, width - mx - mr);
		const auto safeHeight = std::max(0, height);
		_outer.setGeometry({ 0, 0, width, safeHeight });
		_menu.resizeToWidth(innerWidth);
		if (floating) {
			_menu.resize(innerWidth, std::max(_menu.height(), style::ConvertScale(66)));
		}
		_menu.move(mx, my + padY);
		const auto oldScrollTop = _scroll.scrollTop();
		_scroll.setGeometry({
			mx,
			my + padY + _menu.height(),
			innerWidth,
			std::max(0, safeHeight - 2 * my - 2 * padY - _menu.height()),
		});
		_container->resizeToWidth(innerWidth);
		_scroll.scrollToY(oldScrollTop);
		_outer.update();
	};

	_outer.setMouseTracking(true);
	_outer.setAttribute(
		Qt::WA_OpaquePaintEvent,
		!Caelestia::ThemeManager::Instance().floatingPanels());
	_outer.showOn(_session->mainWidgetShownValue());
	Caelestia::AttachCardOverlay(&_outer, 28, QMargins(8, 12, 4, 12));

	const auto clearRailHover = [=] {
		for (const auto &[id, button] : _filters) {
			if (button && button->isOver() && !button->isDown()) {
				button->setSynteticOver(false);
			}
		}
		if (_setup && _setup->isOver() && !_setup->isDown()) {
			_setup->setSynteticOver(false);
		}
	};

	_scroll.events(
	) | rpl::on_next([=](not_null<QEvent*> e) {
		if (e->type() == QEvent::Leave) {
			clearRailHover();
		}
	}, _outer.lifetime());

	if (const auto vp = _scroll.viewport()) {
		base::install_event_filter(&_outer, vp, [=](not_null<QEvent*> e) {
			if (e->type() == QEvent::Leave) {
				clearRailHover();
			}
			return base::EventFilterResult::Continue;
		});
	}

	_menu.events(
	) | rpl::on_next([=](not_null<QEvent*> e) {
		if (e->type() == QEvent::Enter || e->type() == QEvent::MouseMove) {
			clearRailHover();
		}
	}, _outer.lifetime());

	_outer.events(
	) | rpl::on_next([=](not_null<QEvent*> e) {
		const auto type = e->type();
		if (type == QEvent::Leave || type == QEvent::WindowDeactivate) {
			clearRailHover();
		} else if (type == QEvent::Enter) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
			const auto pt = static_cast<QEnterEvent*>(e.get())->position().toPoint();
#else
			const auto pt = static_cast<QEnterEvent*>(e.get())->pos();
#endif
			if (!_scroll.geometry().contains(pt)) {
				clearRailHover();
			}
		} else if (type == QEvent::MouseMove) {
			const auto pt = static_cast<QMouseEvent*>(e.get())->pos();
			if (!_scroll.geometry().contains(pt)) {
				clearRailHover();
			}
		} else if (type == QEvent::Wheel && _scroll.scrollTopMax() > 0) {
			if (_scroll.viewportEvent(e.get())) {
				e->accept();
			}
		}
	}, _outer.lifetime());

	if (const auto win = _outer.window()) {
		base::install_event_filter(&_outer, win, [=](not_null<QEvent*> e) {
			if (e->type() == QEvent::Leave || e->type() == QEvent::WindowDeactivate) {
				clearRailHover();
			}
			return base::EventFilterResult::Continue;
		});
	}

	// Thin M3 Expressive overlay scrollbar for the folder rail.
	const auto scrollBarOverlay = Ui::CreateChild<Ui::RpWidget>(&_scroll);
	scrollBarOverlay->setAttribute(Qt::WA_TransparentForMouseEvents);
	scrollBarOverlay->setAttribute(Qt::WA_NoSystemBackground);
	scrollBarOverlay->setAttribute(Qt::WA_OpaquePaintEvent, false);
	struct RailScrollState {
		Ui::Animations::Simple fade;
		base::Timer hideTimer;
		bool visible = false;
	};
	const auto scrollState = scrollBarOverlay->lifetime().make_state<RailScrollState>();
	const auto wakeScrollBar = [=] {
		scrollBarOverlay->raise();
		if (!scrollState->visible) {
			scrollState->visible = true;
			scrollState->fade.start(
				[=] { scrollBarOverlay->update(); },
				0.,
				1.,
				150);
		}
		scrollState->hideTimer.callOnce(900);
	};
	scrollState->hideTimer.setCallback([=] {
		if (scrollState->visible) {
			scrollState->visible = false;
			scrollState->fade.start(
				[=] { scrollBarOverlay->update(); },
				1.,
				0.,
				280);
		}
	});
	_scroll.sizeValue(
	) | rpl::on_next([=](QSize size) {
		scrollBarOverlay->setGeometry(QRect(QPoint(), size));
		scrollBarOverlay->raise();
	}, scrollBarOverlay->lifetime());
	_scroll.scrollTopChanges(
	) | rpl::on_next([=](int) {
		wakeScrollBar();
		scrollBarOverlay->update();
		if (const auto vp = _scroll.viewport()) {
			const auto vpRect = vp->rect();
			for (const auto &[id, button] : _filters) {
				if (button && button->isOver() && !button->isDown()) {
					const auto topLeft = button->mapTo(vp, QPoint(0, 0));
					if (!QRect(topLeft, button->size()).intersects(vpRect)) {
						button->setSynteticOver(false);
					}
				}
			}
		}
	}, scrollBarOverlay->lifetime());
	scrollBarOverlay->paintRequest(
	) | rpl::on_next([=] {
		const auto maxScroll = _scroll.scrollTopMax();
		if (maxScroll <= 0) {
			return;
		}
		const auto alpha = scrollState->fade.value(scrollState->visible ? 1. : 0.);
		if (alpha <= 0.01) {
			return;
		}
		const auto viewH = float64(_scroll.height());
		const auto totalH = viewH + float64(maxScroll);
		const auto thumbH = std::max(
			float64(style::ConvertScale(28)),
			viewH * (viewH / totalH));
		const auto progress = std::clamp(
			float64(_scroll.scrollTop()) / float64(maxScroll),
			0.,
			1.);
		const auto trackPad = float64(style::ConvertScale(6));
		const auto usableH = std::max(0., viewH - 2. * trackPad - thumbH);
		const auto thumbY = trackPad + usableH * progress;
		const auto thumbW = float64(style::ConvertScale(3));
		const auto thumbX = float64(_scroll.width())
			- thumbW
			- float64(style::ConvertScale(3));
		auto p = QPainter(scrollBarOverlay);
		PainterHighQualityEnabler hq(p);
		auto c = st::windowSubTextFg->c;
		c.setAlphaF(0.65 * alpha);
		p.setPen(Qt::NoPen);
		p.setBrush(c);
		p.drawRoundedRect(
			QRectF(thumbX, thumbY, thumbW, thumbH),
			thumbW / 2.,
			thumbW / 2.);
	}, scrollBarOverlay->lifetime());

	// Keep the sidebar's Tab chain in visual order: the main menu button
	// above the scroll area, and inside it the folders list (entered at
	// its roving Tab-stop), the favorite link and the edit button - even
	// as folders are reordered and the favorite appears or disappears.
	_outer.setVisualTabOrder(true);
	_container->setVisualTabOrder(true);
	_outer.paintRequest(
	) | rpl::on_next([=](QRect clip) {
		auto p = QPainter(&_outer);
		if (Caelestia::ThemeManager::Instance().floatingPanels()) {
			const auto &theme = Caelestia::ThemeManager::Instance();
			p.fillRect(clip, theme.surfaceColor());
			const auto mx = style::ConvertScale(8);
			const auto mr = style::ConvertScale(4);
			const auto my = style::ConvertScale(12);
			const auto cardRect = QRectF(_outer.rect().marginsRemoved(
				QMargins(mx, my, mr, my)));
			if (cardRect.isValid()
				&& cardRect.width() >= 2.
				&& cardRect.height() >= 2.) {
				PainterHighQualityEnabler hq(p);
				const auto radius = std::min(
					float64(style::ConvertScale(28)),
					std::min(cardRect.width(), cardRect.height()) / 2.);
				p.setPen(Qt::NoPen);
				p.setBrush(st::sideBarBg);
				p.drawRoundedRect(cardRect, radius, radius);
			}
		} else {
			p.setPen(Qt::NoPen);
			p.setBrush(st::windowFiltersButton.textBg);
			p.drawRect(clip);
		}
	}, _outer.lifetime());

	_parent->heightValue(
	) | rpl::on_next([=](int height) {
		updateLayout(height);
	}, _outer.lifetime());

	Caelestia::ThemeManager::Instance().layoutChanges(
	) | rpl::on_next([=] {
		updateLayout(_parent->height());
		const auto activeIt = _filters.find(_activeFilterId);
		SyncRailPill(
			_list,
			(activeIt != end(_filters)) ? activeIt->second.get() : nullptr,
			FindRailPillState(&_outer),
			false,
			_reordering > 0);
	}, _outer.lifetime());

	auto premium = Data::AmPremiumValue(&_session->session());

	const auto filters = &_session->session().data().chatsFilters();
	rpl::combine(
		rpl::single(rpl::empty) | rpl::then(filters->changed()),
		std::move(premium)
	) | rpl::on_next([=] {
		refresh();
	}, _outer.lifetime());

	Caelestia::Config::Instance().boolChanges(
		u"hide_all_chats"_q
	) | rpl::on_next([=] {
		refresh();
	}, _outer.lifetime());

	_activeFilterId = _session->activeChatsFilterCurrent();
	_session->activeChatsFilter(
	) | rpl::filter([=](FilterId id) {
		return (id != _activeFilterId);
	}) | rpl::on_next([=](FilterId id) {
		if (!_list) {
			_activeFilterId = id;
			return;
		}
		const auto activeRemoved = _reordering
			&& !ranges::contains(
				filters->list(),
				_activeFilterId,
				&Data::ChatFilter::id);
		const auto i = _filters.find(_activeFilterId);
		const auto oldButton = (i != end(_filters)) ? i->second.get() : nullptr;
		if (oldButton) {
			oldButton->setActive(false);
			if (activeRemoved) {
				oldButton->clearState();
			}
		}
		_activeFilterId = id;
		const auto j = _filters.find(_activeFilterId);
		const auto newButton = (j != end(_filters)) ? j->second.get() : nullptr;
		if (newButton) {
			newButton->setActive(true);
			scrollToButton(newButton);
		}
		if (activeRemoved) {
			_reorder->cancel();
		}
		_reorder->finishReordering();
		SyncRailPill(
			_list,
			newButton,
			FindRailPillState(&_outer),
			true,
			_reordering > 0 || _reorder->animating(),
			oldButton);
	}, _outer.lifetime());

	Core::App().settings().chatFiltersTabsModeValue(
	) | rpl::skip(1) | rpl::on_next([=] {
		if (!_list) {
			return;
		}
		_setup = prepareButton(
			_container,
			-1,
			{ TextWithEntities{ tr::lng_filters_setup(tr::now) } },
			Ui::FilterIcon::Edit);
		if (_favorite) {
			_favorite = nullptr;
			updateFavorite();
		}
		refresh();
	}, _outer.lifetime());
}

void FiltersMenu::setupDragAndDrop() {
	SetupFilterDragAndDrop(
		&_outer,
		&_session->session(),
		[=](QPoint globalPos) -> std::optional<FilterId> {
			if (!_list) {
				return std::nullopt;
			}
			const auto localPos = _list->mapFromGlobal(globalPos);
			for (const auto &[id, button] : _filters) {
				if (button->geometry().contains(localPos)) {
					return id;
				}
			}
			return std::nullopt;
		},
		[=] { return _activeFilterId; },
		[=](FilterId filterId) {
			for (const auto &[id, button] : _filters) {
				button->setForceRippled(id == filterId);
			}
		});
}

void FiltersMenu::setupMainMenuIcon() {
	struct LogoState {
		QPainterPath whiteBody;
		QPainterPath upperC;
		QPainterPath star1;
		QPainterPath star2;
		QPainterPath star3;
		QPixmap staticBodyCache;
		int cachedLogoDim = 0;
		int cachedDpr = 0;
		QColor cachedBodyColor;
		QColor cachedPrimaryColor;
		QElapsedTimer clock;
		Ui::Animations::Simple openAnim;
		Ui::Animations::Simple hoverAnim;
		bool hovered = false;
		OthersUnreadState unread;
	};
	const auto state = _outer.lifetime().make_state<LogoState>();
	state->whiteBody = ParseSvgPath(
		u"M759.77 386.377 C768.178 384.176 777.088 387.2 782.42 394.063 C787.753 400.926 788.481 410.307 784.271 417.91 L644.796 669.818 C641.518 675.74 635.759 679.883 629.102 681.109 C622.445 682.336 615.589 680.517 610.415 676.153 L564.929 637.784 C541.402 617.95 509.79 610.605 479.929 618.036 C461.974 622.505 445.039 626.561 427.035 630.828 C407.561 635.453 392.413 650.751 387.979 670.269 C383.544 689.788 390.597 710.129 406.161 722.714 C454.862 762.07 517.671 779.531 579.697 770.957 C641.722 762.382 697.439 728.536 733.636 677.443 C738.939 669.959 749.145 667.885 756.948 672.706 C764.751 677.527 767.463 687.583 763.142 695.674 C724.072 768.834 655.678 821.88 575.098 841.521 C494.518 861.161 409.386 845.535 341.034 798.558 C283.539 759.043 236.908 722.615 168.1 711.1 C91.337 698.254 114.267 671.614 171.72 649.56 C259.324 615.932 340.474 598.472 428.425 577.474 C438.06 575.174 445.579 567.646 447.866 558.008 C450.154 548.37 446.821 538.266 439.247 531.881 L408.581 506.014 C403.722 501.916 401.552 495.451 402.954 489.251 C404.356 483.051 409.096 478.149 415.245 476.54 Z M683.513 435.333 L462.152 493.264 C458.228 494.291 455.203 497.419 454.309 501.376 C453.415 505.333 454.8 509.458 457.902 512.073 L510.213 556.175 C514.241 559.57 520.034 559.875 524.395 556.921 L688.302 445.894 C690.674 444.287 691.543 441.205 690.36 438.595 C689.177 435.985 686.285 434.608 683.513 435.333 Z M726.345 441.522 L547.561 568.42 C544.593 570.527 542.767 573.889 542.616 577.525 C542.464 581.161 544.005 584.663 546.787 587.009 L612.9 642.747 C615.384 644.841 618.675 645.713 621.87 645.124 C625.064 644.535 627.828 642.546 629.401 639.704 L734.896 449.168 C736.226 446.766 735.717 443.764 733.671 441.934 C731.624 440.104 728.583 439.933 726.345 441.522 Z"_q);
	state->upperC = ParseSvgPath(
		u"M343.617 580.453 C290.224 593.463 240.131 606.995 188.392 625.522 C184.814 626.803 183.613 622.791 185.052 620.489 C210.286 580.105 211.037 546.965 220.531 500.302 C239.838 405.404 305.027 326.297 394.485 289.208 C483.943 252.119 585.982 261.894 666.771 315.292 C674.043 320.097 676.312 329.737 671.947 337.281 C667.582 344.826 658.095 347.663 650.304 343.755 C586.286 311.641 510.858 311.666 446.862 343.825 C382.867 375.983 337.831 436.491 325.394 507.023 C320.373 535.5 331.474 550.277 343.756 573.377 C345.456 576.573 347.31 579.553 343.617 580.453 Z"_q);
	state->star1 = ParseSvgPath(
		u"M747.3 157.693 C753.193 198.279 775.517 221.658 814.27 227.83 C775.517 234.002 753.193 257.381 747.3 297.967 C741.407 257.381 719.083 234.002 680.33 227.83 C719.083 221.658 741.407 198.279 747.3 157.693 Z"_q);
	state->star2 = ParseSvgPath(
		u"M868.57 264.03 C872.154 288.12 885.729 301.997 909.295 305.66 C885.729 309.323 872.154 323.2 868.57 347.29 C864.986 323.2 851.411 309.323 827.845 305.66 C851.411 301.997 864.986 288.12 868.57 264.03 Z"_q);
	state->star3 = ParseSvgPath(
		u"M866.76 653.633 C869.388 671.176 879.343 681.282 896.625 683.95 C879.343 686.618 869.388 696.724 866.76 714.268 C864.132 696.724 854.177 686.618 836.895 683.95 C854.177 681.282 864.132 671.176 866.76 653.633 Z"_q);
	state->clock.start();

	const auto ticker = _outer.lifetime().make_state<QTimer>(&_outer);
	ticker->setInterval(33);
	QObject::connect(ticker, &QTimer::timeout, &_menu, [=] {
		if (!anim::Disabled()
			&& _outer.isVisible()
			&& _menu.isVisible()
			&& _outer.window()
			&& !_outer.window()->isMinimized()) {
			_menu.update();
		}
	});
	ticker->start();

	_menu.events(
	) | rpl::on_next([=](not_null<QEvent*> e) {
		if (e->type() == QEvent::Enter && !state->hovered) {
			state->hovered = true;
			state->hoverAnim.start(
				[=] { _menu.update(); },
				0.,
				1.,
				320,
				anim::transition(anim::expressiveSpatial));
		} else if (e->type() == QEvent::Leave && state->hovered) {
			state->hovered = false;
			state->hoverAnim.start(
				[=] { _menu.update(); },
				1.,
				0.,
				320,
				anim::transition(anim::expressiveSpatial));
		}
	}, _outer.lifetime());

	_menu.setClickedCallback([=] {
		state->openAnim.start(
			[=] { _menu.update(); },
			0.,
			1.,
			580,
			anim::transition(anim::expressiveBounce));
		_session->widget()->showMainMenu();
	});

	_menu.setIconPainter([=](QPainter &p, QRect rect, QColor) {
		const auto tSec = float64(state->clock.elapsed()) / 1000.0;
		const auto hoverT = state->hoverAnim.value(state->hovered ? 1. : 0.);
		const auto hoverClamped = std::clamp(hoverT, 0., 1.);
		const auto openT = state->openAnim.animating()
			? state->openAnim.value(1.)
			: 0.;
		const auto openPulse = std::sin(std::clamp(openT, 0., 1.) * M_PI);

		const auto boxSize = float64(std::min({
			_menu.width() - style::ConvertScale(12),
			_menu.height() - style::ConvertScale(8),
			style::ConvertScale(54),
		}));
		if (openPulse > 0.01) {
			const auto pillR = float64(style::ConvertScale(18));
			const auto cx = float64(_menu.width()) / 2.;
			const auto cy = float64(_menu.height()) / 2.;
			auto bg = st::windowBgOver->c;
			bg.setAlphaF(std::clamp(0.45 * openPulse, 0., 1.));
			PainterHighQualityEnabler hq(p);
			p.setPen(Qt::NoPen);
			p.setBrush(bg);
			p.drawRoundedRect(
				QRectF(cx - boxSize / 2., cy - boxSize / 2., boxSize, boxSize),
				pillR,
				pillR);
		}

		const auto logoDimInt = style::ConvertScale(50);
		const auto logoDim = float64(logoDimInt);
		const auto scale = (logoDim / 1024.0)
			* (1.0 + 0.12 * hoverT + 0.18 * openPulse);
		const auto cx = float64(_menu.width()) / 2.;
		const auto cy = float64(_menu.height()) / 2.;

		const auto primary = Caelestia::ThemeManager::Instance().primaryColor();
		const auto bodyColor = st::windowFg->c;

		PainterHighQualityEnabler hq(p);
		const auto atRest = (std::abs(hoverT) < 0.001) && (openPulse <= 0.001);
		if (atRest && logoDimInt > 0) {
			const auto dpr = std::max(style::DevicePixelRatio(), 2);
			if (state->staticBodyCache.isNull()
				|| state->cachedLogoDim != logoDimInt
				|| state->cachedDpr != dpr
				|| state->cachedBodyColor != bodyColor
				|| state->cachedPrimaryColor != primary) {
				auto img = QImage(
					QSize(logoDimInt, logoDimInt) * dpr,
					QImage::Format_ARGB32_Premultiplied);
				img.setDevicePixelRatio(dpr);
				img.fill(Qt::transparent);
				{
					auto bp = QPainter(&img);
					PainterHighQualityEnabler bhq(bp);
					const auto restScale = logoDim / 1024.0;
					bp.scale(restScale, restScale);
					bp.setPen(Qt::NoPen);
					bp.setBrush(bodyColor);
					bp.drawPath(state->whiteBody);
					bp.setBrush(primary);
					bp.drawPath(state->upperC);
				}
				state->staticBodyCache = QPixmap::fromImage(std::move(img));
				state->cachedLogoDim = logoDimInt;
				state->cachedDpr = dpr;
				state->cachedBodyColor = bodyColor;
				state->cachedPrimaryColor = primary;
			}
			const auto smoothWas = p.testRenderHint(QPainter::SmoothPixmapTransform);
			if (!smoothWas) {
				p.setRenderHint(QPainter::SmoothPixmapTransform, true);
			}
			p.drawPixmap(
				QPointF(cx - logoDim / 2., cy - logoDim / 2.),
				state->staticBodyCache);
			if (!smoothWas) {
				p.setRenderHint(QPainter::SmoothPixmapTransform, false);
			}
		}

		p.save();
		p.translate(cx, cy);
		if (openPulse > 0.001) {
			p.rotate(-10.0 * openPulse);
		}
		p.scale(scale, scale);
		p.translate(-512.0, -512.0);
		p.setPen(Qt::NoPen);
		if (!atRest || logoDimInt <= 0) {
			p.setBrush(bodyColor);
			p.drawPath(state->whiteBody);
			p.setBrush(primary);
			p.drawPath(state->upperC);
		}

		const auto drawStar = [&](
				const QPainterPath &starPath,
				QPointF pivot,
				float64 speed,
				float64 phase) {
			const auto wave = 0.5 + 0.5 * std::sin(tSec * speed + phase);
			const auto starScale = 0.72
				+ 0.42 * wave
				+ 0.28 * openPulse
				+ 0.10 * hoverClamped;
			const auto starAlpha = std::clamp(
				0.48 + 0.52 * wave + 0.30 * openPulse,
				0.,
				1.);
			const auto starRot = 18.0 * std::sin(tSec * (speed * 0.65) + phase)
				+ 35.0 * openPulse;
			const auto driftY = 12.0 * std::cos(tSec * (speed * 0.8) + phase);
			auto c = primary;
			c.setAlphaF(starAlpha);
			p.save();
			p.translate(pivot.x(), pivot.y() + driftY);
			p.rotate(starRot);
			p.scale(starScale, starScale);
			p.translate(-pivot.x(), -pivot.y());
			p.setBrush(c);
			p.drawPath(starPath);
			p.restore();
		};

		drawStar(state->star1, QPointF(747.3, 227.83), 2.8, 0.0);
		drawStar(state->star2, QPointF(868.57, 305.66), 3.6, 2.09);
		drawStar(state->star3, QPointF(866.76, 683.95), 3.2, 4.19);
		p.restore();

		if (state->unread.count > 0 && !Caelestia::HideUnreadLogo()) {
			const auto dotSize = float64(style::ConvertScale(7));
			const auto dotX = cx + logoDim * 0.42;
			const auto dotY = cy - logoDim * 0.42;
			p.setPen(Qt::NoPen);
			p.setBrush(state->unread.allMuted
				? st::sideBarBadgeBgMuted
				: st::sideBarBadgeBg);
			p.drawEllipse(QRectF(dotX, dotY, dotSize, dotSize));
		}
		return true;
	});

	OtherAccountsUnreadState(
		&_session->session().account()
	) | rpl::on_next([=](const OthersUnreadState &unread) {
		state->unread = unread;
		_menu.update();
	}, _outer.lifetime());

	rpl::merge(
		style::PaletteChanged(),
		Caelestia::ThemeManager::Instance().schemeChanges() | rpl::to_empty
	) | rpl::on_next([=] {
		state->staticBodyCache = QPixmap();
		_menu.update();
	}, _outer.lifetime());

	Caelestia::Config::Instance().changes(
	) | rpl::on_next([=](const QString &key) {
		if (key == u"hide_unread_logo"_q || key == u"hide_unread_all"_q) {
			_menu.update();
		}
	}, _outer.lifetime());
}

void FiltersMenu::scrollToButton(not_null<Ui::RpWidget*> widget) {
	const auto globalPosition = widget->mapToGlobal(QPoint(0, 0));
	const auto localTop = _scroll.mapFromGlobal(globalPosition).y();
	const auto localBottom = localTop + widget->height() - _scroll.height();
	const auto isTopEdge = (localTop < 0);
	const auto isBottomEdge = (localBottom > 0);
	if (!isTopEdge && !isBottomEdge) {
		return;
	}

	_scrollToAnimation.stop();
	const auto scrollTop = _scroll.scrollTop();
	const auto scrollTo = scrollTop + (isBottomEdge ? localBottom : localTop);

	auto scroll = [=] {
		const auto animated
			= int(base::SafeRound(_scrollToAnimation.value(scrollTo)));
		_scroll.scrollToY(animated);
	};

	const auto expressive = anim::ExpressiveEnabled();
	_scrollToAnimation.start(
		std::move(scroll),
		scrollTop,
		scrollTo,
		expressive
			? std::max<crl::time>(st::slideDuration, 300)
			: st::slideDuration,
		expressive
			? anim::transition(anim::emphasizedDecelerate)
			: anim::sineInOut);
}

void FiltersMenu::applyFilterAt(int start, int delta) {
	const auto &list = _session->session().data().chatsFilters().list();
	const auto count = int(list.size());
	// Move focus to the folder at `start`, then in the `delta` direction,
	// stopping at the bounds (no wrap). Arrow keys only move focus; activation
	// (switching the chat list, or opening the Premium box for a locked folder)
	// happens when the user presses Enter on the focused folder.
	for (auto index = start; index >= 0 && index < count; index += delta) {
		const auto i = _filters.find(list[index].id());
		if (i != end(_filters)) {
			const auto raw = i->second.get();
			// Just move focus; the FocusIn handler makes this the list's single
			// Tab-stop (setListTabStop). Arrows only move focus, so - unlike the
			// old activate-on-arrow path - nothing scrolls the focused folder
			// into view; do that explicitly.
			raw->setFocus();
			scrollToButton(raw);
			return;
		}
	}
}

void FiltersMenu::moveToFilter(int delta) {
	const auto &list = _session->session().data().chatsFilters().list();
	const auto count = int(list.size());
	// Move relative to the currently focused folder, so navigation continues
	// from a locked one (which only takes focus, without becoming active); fall
	// back to the active folder when nothing is focused.
	auto current = 0;
	for (auto i = 0; i != count; ++i) {
		const auto it = _filters.find(list[i].id());
		if (it != end(_filters) && it->second->hasFocus()) {
			current = i;
			break;
		} else if (list[i].id() == _activeFilterId) {
			current = i;
		}
	}
	applyFilterAt(current + delta, delta);
}

void FiltersMenu::moveToFilterEdge(int delta) {
	const auto count = int(
		_session->session().data().chatsFilters().list().size());
	applyFilterAt((delta > 0) ? 0 : (count - 1), delta);
}

void FiltersMenu::setListTabStop(not_null<Ui::SideBarButton*> stop) {
	// Single source of truth for the list's roving Tab-stop: promote `stop`
	// to the only TabFocus item and demote the previous one, so Tab always
	// enters the list at the same folder. Its position in the Tab chain
	// comes from the containers' visual order (see setup()).
	if (const auto previous = _tabStop.get(); previous && previous != stop) {
		previous->setFocusPolicy(Qt::ClickFocus);
	}
	stop->setFocusPolicy(Qt::TabFocus);
	_tabStop = stop.get();

	// The Tab-stop moved outside of any layout change, so a Tab entering
	// the sidebar from outside would still walk to the demoted button's
	// old chain position - rewire the visual order right away.
	_outer.refreshVisualTabOrder();
	_container->refreshVisualTabOrder();
}

bool FiltersMenu::listFocused() const {
	for (const auto &[id, button] : _filters) {
		if (button->hasFocus()) {
			return true;
		}
	}
	return false;
}

void FiltersMenu::refresh() {
	const auto filters = &_session->session().data().chatsFilters();
	if (!filters->has() || _ignoreRefresh) {
		return;
	}
	const auto oldTop = _scroll.scrollTop();
	const auto reorderAll = premium();
	if (!reorderAll) {
		filters->moveAllToFront();
	}
	if (!_list) {
		setupList();
	}
	_reorder->cancel();
	_reorder->finishReordering();

	_reorder->clearPinnedIntervals();
	const auto hideAll = Caelestia::Bool(u"hide_all_chats"_q)
		&& ranges::any_of(filters->list(), [](const auto &f) {
			return bool(f.id());
		});
	const auto hasAll = !hideAll && ranges::any_of(
		filters->list(),
		[](const auto &f) { return !f.id(); });
	const auto serverLimit = Data::PremiumLimits(
		&_session->session()
	).dialogFiltersCurrent();
	if (hasAll && !reorderAll) {
		_reorder->addPinnedInterval(0, 1);
	}

	// Remember which folder holds keyboard focus so the roving Tab-stop can be
	// re-established on its replacement after the rebuild: the new buttons are
	// constructed while _filters still holds the old ones, so their own seeding
	// can't see the focus and would leave the list with no Tab-stop.
	auto focusedId = std::optional<FilterId>();
	for (const auto &[id, button] : _filters) {
		if (button->hasFocus()) {
			focusedId = id;
			break;
		}
	}

	auto now = base::flat_map<int, base::unique_qptr<Ui::SideBarButton>>();
	if (!_session->activeChatsFilterCurrent() && hideAll) {
		for (const auto &filter : filters->list()) {
			if (filter.id()) {
				_session->setActiveChatsFilter(filter.id());
				break;
			}
		}
	}
	const auto currentFilter = _session->activeChatsFilterCurrent();
	using Mode = Ui::ChatsFiltersTabsMode;
	const auto withIcons = (tabsMode() != Mode::TextOnly);
	_titleIconsLifetime.destroy();
	auto demoFolderIdx = 0;
	auto serverFoldersSeen = 0;
	auto visibleIndex = 0;
	auto lockedRunStart = -1;
	for (const auto &filter : filters->list()) {
		if (!filter.id() && hideAll) {
			continue;
		}
		auto nextIsLocked = false;
		if (filter.id() && !filter.isLocal()) {
			++serverFoldersSeen;
			nextIsLocked = (serverFoldersSeen > serverLimit);
		}
		if (nextIsLocked) {
			if (lockedRunStart < 0) {
				lockedRunStart = visibleIndex;
			}
		} else if (lockedRunStart >= 0) {
			_reorder->addPinnedInterval(
				lockedRunStart,
				visibleIndex - lockedRunStart);
			lockedRunStart = -1;
		}
		++visibleIndex;
		if (nextIsLocked && (currentFilter == filter.id())) {
			auto fallback = FilterId(0);
			if (hideAll) {
				for (const auto &candidate : filters->list()) {
					if (candidate.id()) {
						fallback = candidate.id();
						break;
					}
				}
			}
			_session->setActiveChatsFilter(fallback);
		}
		const auto demoFolder = filter.id() && Caelestia::Streamer::DemoMode();
		const auto title = demoFolder
			? Data::ChatFilterTitle{
				TextWithEntities{
					Caelestia::Streamer::DemoFolderTitle(demoFolderIdx++)
				},
				true,
			}
			: filter.title();
		const auto titleIcon = (withIcons && filter.id() && !demoFolder)
			? Ui::ResolveFilterTitleIcon(
				&_session->session(),
				filter,
				title,
				&_outer,
				_titleIconsLifetime,
				[=] { refresh(); })
			: Ui::FilterTitleIcon();
		auto button = prepareButton(
			_list,
			filter.id(),
			title,
			Ui::ComputeFilterIcon(filter),
			nextIsLocked,
			false,
			&titleIcon);
		now.emplace(filter.id(), std::move(button));
	}
	if (lockedRunStart >= 0) {
		_reorder->addPinnedInterval(
			lockedRunStart,
			visibleIndex - lockedRunStart);
	}
	_filters = std::move(now);
	const auto active = _filters.find(_session->activeChatsFilterCurrent());
	if (active != end(_filters)) {
		active->second->setActive(true);
	}
	// Re-establish the list's Tab-stop on the folder that was focused (if it
	// survived the rebuild), else on the active one, so a refresh - rename,
	// deletion, Premium-state change - never leaves the list without a Tab-stop.
	auto refocus = (Ui::SideBarButton*)nullptr;
	if (Ui::ScreenReaderModeActive()) {
		auto i = focusedId ? _filters.find(*focusedId) : end(_filters);
		if (i == end(_filters)) {
			i = active;
		}
		if (i != end(_filters)) {
			setListTabStop(i->second.get());
			// setListTabStop only fixes the Tab order; the std::move above
			// destroyed the focused button, so Qt also dropped keyboard focus
			// (to the menu, the edit button or nowhere). If a folder held it,
			// restore focus to the replacement - or the active fallback - below,
			// once the scroll is restored, so it lands focused and visible and a
			// screen reader keeps reading a folder rather than where focus fell.
			if (focusedId) {
				refocus = i->second.get();
			}
		}
	}
	_reorder->start();

	_container->resizeToWidth(_scroll.width());

	// After the filters are refreshed, the scroll is reset,
	// so we have to restore it.
	_scroll.scrollToY(oldTop);

	const auto activeIt = _filters.find(_activeFilterId);
	SyncRailPill(
		_list,
		(activeIt != end(_filters)) ? activeIt->second.get() : nullptr,
		FindRailPillState(&_outer),
		false,
		_reordering > 0);

	if (refocus) {
		refocus->setFocus();
		scrollToButton(refocus);
	}
}

void FiltersMenu::setupList() {
	_list = _container->add(object_ptr<TabListLayout>(_container));
	_list->setAccessibleName(tr::lng_filters_title(tr::now));
	_list->setProperty("caelestia_rail_list", true);
	_setup = prepareButton(
		_container,
		-1,
		{ TextWithEntities{ tr::lng_filters_setup(tr::now) } },
		Ui::FilterIcon::Edit);
	_reorder = std::make_unique<Ui::VerticalLayoutReorder>(_list, &_scroll);

	struct DragVisualState {
		base::weak_qptr<Ui::SideBarButton> draggedButton;
	};
	const auto dragVisual = _list->lifetime().make_state<DragVisualState>();
	const auto clearDraggedVisuals = [=] {
		if (const auto btn = dragVisual->draggedButton.get()) {
			btn->setProperty("caelestia_rail_dragged", false);
			btn->setAttribute(Qt::WA_OpaquePaintEvent, true);
			btn->update();
		}
		dragVisual->draggedButton = nullptr;
		if (_list) {
			_list->setProperty("caelestia_rail_reordering", false);
			UpdateRailChildren(_list);
		}
	};

	_list->geometryValue(
	) | rpl::on_next([=](QRect) {
		const auto state = FindRailPillState(&_outer);
		if (state && !state->yAnim.animating()) {
			const auto activeIt = _filters.find(_activeFilterId);
			SyncRailPill(
				_list,
				(activeIt != end(_filters)) ? activeIt->second.get() : nullptr,
				state,
				false,
				_reordering > 0 || _reorder->animating());
		}
	}, _list->lifetime());

	_reorder->updates(
	) | rpl::on_next([=](Ui::VerticalLayoutReorder::Single data) {
		using State = Ui::VerticalLayoutReorder::State;
		if (data.state == State::Started) {
			++_reordering;
			if (const auto prev = dragVisual->draggedButton.get();
				prev && prev != data.widget.get()) {
				prev->setProperty("caelestia_rail_dragged", false);
				prev->setAttribute(Qt::WA_OpaquePaintEvent, true);
				prev->update();
			}
			_list->setProperty("caelestia_rail_reordering", true);
			if (const auto btn = dynamic_cast<Ui::SideBarButton*>(data.widget.get())) {
				dragVisual->draggedButton = btn;
				btn->setProperty("caelestia_rail_dragged", true);
				btn->setAttribute(Qt::WA_OpaquePaintEvent, false);
				btn->update();
			}
			SyncRailPill(_list, nullptr, FindRailPillState(&_outer), false, true);
			UpdateRailChildren(_list);
		} else {
			Ui::PostponeCall(&_outer, [=] {
				--_reordering;
			});
			if (data.state == State::Applied) {
				applyReorder(data.widget, data.oldPosition, data.newPosition);
			}
		}
	}, _outer.lifetime());

	_reorder->settled(
	) | rpl::on_next([=] {
		clearDraggedVisuals();
		const auto activeIt = _filters.find(_activeFilterId);
		SyncRailPill(
			_list,
			(activeIt != end(_filters)) ? activeIt->second.get() : nullptr,
			FindRailPillState(&_outer),
			false,
			false);
	}, _outer.lifetime());

	base::options::lookup<QString>(kOptionFolderFavoriteLink).changes(
	) | rpl::on_next([=] {
		updateFavorite();
	}, _outer.lifetime());
	updateFavorite();
}

void FiltersMenu::updateFavorite() {
	const auto link = base::options::lookup<QString>(
		kOptionFolderFavoriteLink).value().trimmed();
	if (link.isEmpty()) {
		if (_favorite && _favorite->toggled()) {
			// Animate out; the finished callback drops it afterwards.
			_favorite->toggle(false, anim::type::normal);
		} else if (_favorite) {
			// Hidden already (e.g. still resolving), so nothing to animate.
			destroyFavorite();
		}
		return;
	}
	if (!_favorite) {
		createFavorite();
	}
	const auto button = _favorite->entity();
	button->setLink(link);
	if (button->shown() && !_favorite->toggled()) {
		_favorite->toggle(true, anim::type::normal);
	}
}

void FiltersMenu::createFavorite() {
	_favorite = base::unique_qptr<Ui::SlideWrap<FolderFavoriteButton>>(
		_container->insert(
			_container->count() - 1,
			object_ptr<Ui::SlideWrap<FolderFavoriteButton>>(
				_container,
				object_ptr<FolderFavoriteButton>(
					_container,
					_session,
					buttonStyle()))));
	_favorite->toggle(false, anim::type::instant);
	_favorite->setFinishedCallback([=] {
		if (_favorite && !_favorite->toggled()) {
			destroyFavorite();
		}
	});
	_favorite->entity()->shownValue(
	) | rpl::on_next([=](bool shown) {
		if (_favorite && shown) {
			_favorite->toggle(true, anim::type::normal);
		}
	}, _favorite->lifetime());
}

void FiltersMenu::destroyFavorite() {
	Ui::PostponeCall(&_outer, [=] {
		const auto empty = base::options::lookup<QString>(
			kOptionFolderFavoriteLink).value().trimmed().isEmpty();
		if (_favorite && !_favorite->toggled() && empty) {
			_favorite = nullptr;
		}
	});
}

bool FiltersMenu::premium() const {
	return _session->session().user()->isPremium();
}

Ui::ChatsFiltersTabsMode FiltersMenu::tabsMode() const {
	return Ui::VerticalChatsFiltersTabsMode(
		Core::App().settings().chatFiltersTabsMode());
}

const style::SideBarButton &FiltersMenu::buttonStyle() const {
	using Mode = Ui::ChatsFiltersTabsMode;
	switch (tabsMode()) {
	case Mode::TextOnly: return st::windowFiltersButtonTextOnly;
	case Mode::TextAndIcons: return st::windowFiltersButton;
	case Mode::IconsOnly: return st::windowFiltersButtonIconsOnly;
	}
	return st::windowFiltersButton;
}

base::unique_qptr<Ui::SideBarButton> FiltersMenu::prepareButton(
		not_null<Ui::VerticalLayout*> container,
		FilterId id,
		Data::ChatFilterTitle title,
		Ui::FilterIcon icon,
		bool locked,
		bool toBeginning,
		const Ui::FilterTitleIcon *titleIcon) {
	const auto isStatic = title.isStatic;
	const auto paused = [=] {
		return On(PowerSaving::kEmojiChat)
			|| _session->isGifPausedAtLeastFor(Window::GifPauseReason::Any);
	};
	// A real folder (id >= 0), locked or not, is a selectable list item; only
	// the "Edit" button (id < 0) stays a plain button. Establish this before
	// inserting the widget - insertion shows the child immediately, so
	// configuring the role up front avoids a transient or separately-announced
	// role change.
	const auto listItem = (id >= 0);
	const auto mode = tabsMode();
	auto prepared = object_ptr<Ui::SideBarButton>(
		container,
		!id
			? tr::marked(tr::lng_filters_all(tr::now))
			: titleIcon
			? Ui::FilterTitleWithoutIcon(title.text, *titleIcon)
			: title.text,
		buttonStyle(),
		Core::TextContext({
			.session = &_session->session(),
			.customEmojiLoopLimit = isStatic ? -1 : 0,
		}),
		paused);
	prepared->setLocked(locked);
	prepared->setIsListItem(listItem);
	prepared->setShowIcon(mode != Ui::ChatsFiltersTabsMode::TextOnly);
	prepared->setShowText(mode != Ui::ChatsFiltersTabsMode::IconsOnly);
	auto added = toBeginning
		? container->insert(0, std::move(prepared))
		: container->add(std::move(prepared));
	auto button = base::unique_qptr<Ui::SideBarButton>(std::move(added));
	const auto raw = button.get();
	const auto nameText = id
		? title.text.text
		: tr::lng_filters_all(tr::now);
	const auto &icons = Ui::LookupFilterIcon(id
		? icon
		: Ui::FilterIcon::All);
	raw->setIconOverride(icons.normal, icons.active);
	if (titleIcon && titleIcon->document) {
		raw->setIconPainter(
			Ui::MakeFilterEmojiIcon(
				raw,
				*titleIcon,
				isStatic,
				paused));
	}
	if (id >= 0) {
		if (locked) {
			// Surface a locked folder's premium-gated status and what pressing
			// it does, which the visual lock glyph alone can't convey to a
			// screen reader.
			raw->setAccessibleName(
				tr::lng_sr_folder_locked(tr::now, lt_text, nameText));
			raw->setAccessibleDescription(
				tr::lng_sr_folder_locked_about(tr::now));
		}
		rpl::combine(
			Data::UnreadStateValue(&_session->session(), id),
			Data::IncludeMutedCounterFoldersValue(),
			rpl::single(rpl::empty) | rpl::then(
				Caelestia::Config::Instance().changes(
				) | rpl::filter([](const QString &key) {
					return key == u"hide_unread_folders"_q
						|| key == u"hide_unread_all"_q;
				}) | rpl::to_empty
			)
		) | rpl::on_next([=](
				const Dialogs::UnreadState &state,
				bool includeMuted,
				rpl::empty_value) {
			const auto chats = state.chats;
			const auto chatsMuted = state.chatsMuted;
			const auto muted = (chatsMuted + state.marksMuted);
			const auto count = Caelestia::HideUnreadFolders()
				? 0
				: ((chats + state.marks) - (includeMuted ? 0 : muted));
			const auto string = !count
				? QString()
				: (count > 999)
				? "99+"
				: QString::number(count);
			raw->setBadge(string, includeMuted && (count == muted));
			if (!locked) {
				raw->setAccessibleName(count
					? tr::lng_filter_unread_chats(
						tr::now,
						lt_count,
						count,
						lt_text,
						nameText)
					: nameText);
			}
		}, raw->lifetime());
	}
	if (listItem) {
		// The list has one roving Tab-stop and it follows keyboard focus (the
		// FocusIn handler below makes the focused folder the single Tab-stop via
		// setListTabStop). Here we only track screen-reader mode - which toggles
		// whether the items are focusable at all - and seed the Tab-stop on the
		// active folder, so Tab reaches the list there while nothing is focused.
		rpl::combine(
			Ui::ScreenReaderModeActiveValue(),
			rpl::single(
				_session->activeChatsFilterCurrent()
			) | rpl::then(
				_session->activeChatsFilter()
			) | rpl::map([=](FilterId active) {
				return (active == id);
			}) | rpl::distinct_until_changed()
		) | rpl::on_next([=](bool screenReaderActive, bool selected) {
			if (!screenReaderActive) {
				raw->setFocusPolicy(Qt::NoFocus);
			} else if (selected && !listFocused()) {
				setListTabStop(raw);
			} else if (raw->focusPolicy() == Qt::NoFocus) {
				raw->setFocusPolicy(Qt::ClickFocus);
			}
		}, raw->lifetime());
		// Up/Down move focus to the previous/next folder, Home/End to the
		// first/last one (the items are only focusable in screen-reader mode, so
		// this is scoped to it). Activation - switching the chat list, or opening
		// the Premium box for a locked folder - happens on Enter. Focusing an
		// item (by arrow, mouse or UIA SetFocus) makes it the list's Tab-stop.
		base::install_event_filter(raw, [=](not_null<QEvent*> event) {
			if (event->type() == QEvent::FocusIn) {
				setListTabStop(raw);
				return base::EventFilterResult::Continue;
			} else if (event->type() != QEvent::KeyPress) {
				return base::EventFilterResult::Continue;
			}
			switch (static_cast<QKeyEvent*>(event.get())->key()) {
			case Qt::Key_Up: moveToFilter(-1); break;
			case Qt::Key_Down: moveToFilter(1); break;
			case Qt::Key_Home: moveToFilterEdge(1); break;
			case Qt::Key_End: moveToFilterEdge(-1); break;
			default: return base::EventFilterResult::Continue;
			}
			return base::EventFilterResult::Cancel;
		});
	}
	raw->setClickedCallback([=] {
		if (_reordering) {
			return;
		} else if (raw->locked()) {
			_session->show(Box(
				FiltersLimitBox,
				&_session->session(),
				std::nullopt));
		} else if (id >= 0) {
			_session->setActiveChatsFilter(id);
		} else {
			openFiltersSettings();
		}
	});
	if (id >= 0) {
		raw->setAcceptDrops(true);
		raw->events(
		) | rpl::filter([=](not_null<QEvent*> e) {
			return ((e->type() == QEvent::ContextMenu) && (id >= 0))
				|| e->type() == QEvent::DragEnter
				|| e->type() == QEvent::DragMove
				|| e->type() == QEvent::DragLeave;
		}) | rpl::on_next([=](not_null<QEvent*> e) {
			if (raw->locked()) {
				return;
			}
			if (e->type() == QEvent::ContextMenu) {
				showMenu(QCursor::pos(), id);
			} else if (e->type() == QEvent::DragEnter) {
				using namespace Storage;
				const auto d = static_cast<QDragEnterEvent*>(e.get());
				const auto data = d->mimeData();
				if (ComputeMimeDataState(data) != MimeDataState::None) {
					_drag.timer.callOnce(ChoosePeerByDragTimeout);
					_drag.filterId = id;
					d->setDropAction(Qt::CopyAction);
					d->accept();
				}
			} else if (e->type() == QEvent::DragMove) {
				_drag.timer.callOnce(ChoosePeerByDragTimeout);
			} else if (e->type() == QEvent::DragLeave) {
				_drag.filterId = FilterId(-1);
				_drag.timer.cancel();
			}
		}, raw->lifetime());
	}
	return button;
}

void FiltersMenu::openFiltersSettings() {
	const auto filters = &_session->session().data().chatsFilters();
	if (filters->suggestedLoaded()) {
		_session->showSettings(Settings::FoldersId());
	} else if (!_waitingSuggested) {
		_waitingSuggested = true;
		filters->requestSuggested();
		filters->suggestedUpdated(
		) | rpl::take(1) | rpl::on_next([=] {
			_session->showSettings(Settings::FoldersId());
		}, _outer.lifetime());
	}
}

void FiltersMenu::showMenu(QPoint position, FilterId id) {
	if (_popupMenu) {
		_popupMenu = nullptr;
		return;
	}
	const auto i = _filters.find(id);
	if ((i == end(_filters)) && id) {
		return;
	}
	_popupMenu = base::make_unique_q<Ui::PopupMenu>(
		i->second.get(),
		st::popupMenuWithIcons);
	const auto addAction = Ui::Menu::CreateAddActionCallback(_popupMenu);
	if (id) {
		addAction(
			tr::lng_filters_context_edit(tr::now),
			crl::guard(&_outer, [=] { EditExistingFilter(_session, id); }),
			&st::menuIconEdit);

		auto filteredChats = [=] {
			return _session->session().data().chatsFilters().chatsList(id);
		};
		MarkAsReadMenu::AddChatListAction(
			_session,
			MarkAsReadMenu::ChatListKind::Folder,
			std::move(filteredChats),
			addAction);

		addAction({
			.text = tr::lng_filters_context_remove(tr::now),
			.handler = crl::guard(&_outer, [=, this] {
				if (Caelestia::IsLocalFolderId(id)) {
					_session->window().show(Ui::MakeConfirmBox({
						.text = rpl::single(Caelestia::Loc(
							u"Локальная папка будет удалена. Чаты останутся на месте."_q,
							u"This will remove the local folder. Your chats will not be deleted."_q)),
						.confirmed = [session = &_session->session(), id](
								Fn<void()> &&close) {
							close();
							session->data().chatsFilters().remove(id);
						},
						.confirmText = rpl::single(Caelestia::Loc(
							u"Удалить"_q,
							u"Remove"_q)),
						.confirmStyle = &st::attentionBoxButton,
					}));
					return;
				}
				_removeApi.request(base::make_weak(&_outer), _session, id);
			}),
			.icon = &st::menuIconDeleteAttention,
			.isAttention = true,
		});
	} else {
		addAction(
			tr::lng_filters_setup_menu(tr::now),
			crl::guard(&_outer, [=] { openFiltersSettings(); }),
			&st::menuIconEdit);

		MarkAsReadMenu::AddChatListAction(
			_session,
			MarkAsReadMenu::ChatListKind::AllChats,
			[=] { return _session->session().data().chatsList(); },
			addAction);
	}
	if (_popupMenu->empty()) {
		_popupMenu = nullptr;
		return;
	}
	_popupMenu->popup(position);
}

void FiltersMenu::applyReorder(
		not_null<Ui::RpWidget*> widget,
		int oldPosition,
		int newPosition) {
	if (newPosition == oldPosition) {
		return;
	}

	const auto filters = &_session->session().data().chatsFilters();
	const auto &list = filters->list();
	auto visibleIds = std::vector<FilterId>();
	visibleIds.reserve(_filters.size());
	for (const auto &filter : list) {
		if (_filters.find(filter.id()) != end(_filters)) {
			visibleIds.push_back(filter.id());
		}
	}
	Assert(oldPosition >= 0 && oldPosition < visibleIds.size());
	Assert(newPosition >= 0 && newPosition < visibleIds.size());
	const auto oldId = visibleIds[oldPosition];
	const auto newId = visibleIds[newPosition];
	const auto i = _filters.find(oldId);
	Assert(i != end(_filters));
	Assert(i->second == widget);

	auto order = ranges::views::all(
		list
	) | ranges::views::transform(
		&Data::ChatFilter::id
	) | ranges::to_vector;
	const auto oldIt = ranges::find(order, oldId);
	const auto newIt = ranges::find(order, newId);
	Assert(oldIt != end(order) && newIt != end(order));
	base::reorder(
		order,
		int(oldIt - begin(order)),
		int(newIt - begin(order)));

	_ignoreRefresh = true;
	filters->saveOrder(order);
	_ignoreRefresh = false;
}

} // namespace Window
