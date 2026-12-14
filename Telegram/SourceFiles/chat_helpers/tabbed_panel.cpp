/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "chat_helpers/tabbed_panel.h"

#include "base/flat_map.h"
#include "base/options.h"
#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_theme.h"
#include "chat_helpers/tabbed_selector.h"
#include "core/application.h"
#include "data/stickers/data_stickers.h"
#include "data/data_session.h"
#include "main/main_session.h"
#include "ui/effects/animation_value.h"
#include "ui/image/image_prepare.h"
#include "ui/painter.h"
#include "ui/style/style_core.h"
#include "ui/widgets/shadow.h"
#include "ui/ui_utility.h"
#include "window/window_session_controller.h"

#include "styles/style_chat_helpers.h"

#include <algorithm>

namespace ChatHelpers {
namespace {

constexpr auto kHideTimeoutMs = 300;
constexpr auto kDelayedHideTimeoutMs = 3000;

base::options::toggle TabbedPanelShowOnClick({
	.id = kOptionTabbedPanelShowOnClick,
	.name = "Show tabbed panel by click",
	.description = "Show Emoji / Stickers / GIFs panel only after a click.",
});

[[nodiscard]] int PanelRadius() {
	return style::ConvertScale(20);
}

struct TabbedShowCache {
	QPixmap pixmap;
	Ui::PanelAnimation::Origin origin = Ui::PanelAnimation::Origin::BottomRight;
	bool active = false;
};

base::flat_map<const TabbedPanel*, TabbedShowCache*> sTabbedShowCaches;

[[nodiscard]] TabbedShowCache *FindShowCache(const TabbedPanel *panel) {
	const auto i = sTabbedShowCaches.find(panel);
	return (i != end(sTabbedShowCaches)) ? i->second : nullptr;
}

[[nodiscard]] QPointF PanelOriginAnchor(
		const QRect &inner,
		Ui::PanelAnimation::Origin origin) {
	using Origin = Ui::PanelAnimation::Origin;
	const auto x = (origin == Origin::TopLeft || origin == Origin::BottomLeft)
		? float64(inner.left())
		: float64(inner.right());
	const auto y = (origin == Origin::TopLeft || origin == Origin::TopRight)
		? float64(inner.top())
		: float64(inner.bottom());
	return QPointF(x, y);
}

} // namespace

const char kOptionTabbedPanelShowOnClick[] = "tabbed-panel-show-on-click";

bool ShowPanelOnClick() {
	return TabbedPanelShowOnClick.value();
}

TabbedPanel::TabbedPanel(
	QWidget *parent,
	not_null<Window::SessionController*> controller,
	not_null<TabbedSelector*> selector)
: TabbedPanel(parent, {
	.regularWindow = controller,
	.nonOwnedSelector = selector,
}) {
}

TabbedPanel::TabbedPanel(
	QWidget *parent,
	not_null<Window::SessionController*> controller,
	object_ptr<TabbedSelector> selector)
: TabbedPanel(parent, {
	.regularWindow = controller,
	.ownedSelector = std::move(selector),
}) {
}

TabbedPanel::TabbedPanel(
	QWidget *parent,
	TabbedPanelDescriptor &&descriptor)
: RpWidget(parent)
, _regularWindow(descriptor.regularWindow)
, _ownedSelector(std::move(descriptor.ownedSelector))
, _selector(descriptor.nonOwnedSelector
	? descriptor.nonOwnedSelector
	: _ownedSelector.data())
, _heightRatio(st::emojiPanHeightRatio)
, _minContentHeight(st::emojiPanMinHeight)
, _maxContentHeight(st::emojiPanMaxHeight)
, _shadow(_selector->st().showAnimation.shadow) {
	Expects(_selector != nullptr);
	const auto showCache = lifetime().make_state<TabbedShowCache>();
	sTabbedShowCaches.emplace(this, showCache);
	lifetime().add([this] {
		sTabbedShowCaches.erase(this);
	});

	_selector->setParent(this);
	_selector->setRoundRadius(PanelRadius());
	_selector->setAfterShownCallback([=](SelectorTab tab) {
		if (_regularWindow) {
			_regularWindow->enableGifPauseReason(_selector->level());
		}
	});
	_selector->setBeforeHidingCallback([=](SelectorTab tab) {
		if (_regularWindow) {
			_regularWindow->disableGifPauseReason(_selector->level());
		}
	});
	_selector->showRequests(
	) | rpl::on_next([=] {
		showFromSelector();
	}, lifetime());

	resize(
		QRect(0, 0, st::emojiPanWidth, st::emojiPanMaxHeight).marginsAdded(
			innerPadding()).size());

	_contentMaxHeight = st::emojiPanMaxHeight;
	_contentHeight = _contentMaxHeight;

	Caelestia::ThemeManager::Instance().layoutChanges(
	) | rpl::on_next([=] {
		update();
	}, lifetime());
	style::PaletteChanged(
	) | rpl::on_next([=] {
		update();
	}, lifetime());

	_selector->resize(st::emojiPanWidth, _contentHeight);
	_selector->move(innerRect().topLeft());

	_hideTimer.setCallback([this] { hideByTimerOrLeave(); });

	_selector->checkForHide(
	) | rpl::on_next([=] {
		if (!rect().contains(mapFromGlobal(QCursor::pos()))) {
			_hideTimer.callOnce(kDelayedHideTimeoutMs);
		}
	}, lifetime());

	_selector->cancelled(
	) | rpl::on_next([=] {
		hideAnimated();
	}, lifetime());

	if (_regularWindow) {
		_regularWindow->session().data().stickers().gifWithCaptionSent(
		) | rpl::on_next([=] {
			hideAnimated();
		}, lifetime());
	}

	_selector->slideFinished(
	) | rpl::on_next([=] {
		InvokeQueued(this, [=] {
			if (_hideAfterSlide) {
				startOpacityAnimation(true);
			}
		});
	}, lifetime());

	macWindowDeactivateEvents(
	) | rpl::filter([=] {
		return !isHidden() && !preventAutoHide();
	}) | rpl::on_next([=] {
		hideAnimated();
	}, lifetime());

	setAttribute(Qt::WA_OpaquePaintEvent, false);

	hideChildren();
	hide();
}

not_null<TabbedSelector*> TabbedPanel::selector() const {
	return _selector;
}

void TabbedPanel::moveBottomRight(int bottom, int right) {
	const auto isNew = (_bottom != bottom || _right != right);
	_bottom = bottom;
	_right = right;
	// If the panel is already shown, update the position.
	if (!isHidden() && isNew) {
		moveHorizontally();
	} else {
		updateContentHeight();
	}
}

void TabbedPanel::moveTopRight(int top, int right) {
	const auto isNew = (_top != top || _right != right);
	_top = top;
	_right = right;
	// If the panel is already shown, update the position.
	if (!isHidden() && isNew) {
		moveHorizontally();
	} else {
		updateContentHeight();
	}
}

void TabbedPanel::setDesiredHeightValues(
		float64 ratio,
		int minHeight,
		int maxHeight) {
	_heightRatio = ratio;
	_minContentHeight = minHeight;
	_maxContentHeight = maxHeight;
	updateContentHeight();
}

void TabbedPanel::setShowAnimationOrigin(Ui::PanelAnimation::Origin origin) {
	_showAnimationOrigin = origin;
}

void TabbedPanel::setDropDown(bool dropDown) {
	selector()->setDropDown(dropDown);
	_dropDown = dropDown;
}

void TabbedPanel::updateContentHeight() {
	auto addedHeight = innerPadding().top() + innerPadding().bottom();
	auto marginsHeight = _selector->marginTop() + _selector->marginBottom();
	auto availableHeight = _dropDown
		? (parentWidget()->height() - _top - marginsHeight)
		: (_bottom - marginsHeight);
	const auto wanted = int(base::SafeRound(_heightRatio * availableHeight));
	auto wantedContentHeight = wanted - addedHeight;
	auto contentHeight = marginsHeight + std::clamp(
		wantedContentHeight,
		_minContentHeight,
		_maxContentHeight);
	auto resultTop = _dropDown
		? _top
		: (_bottom - addedHeight - contentHeight);
	if (contentHeight == _contentHeight) {
		move(x(), resultTop);
		return;
	}

	_contentHeight = contentHeight;

	resize(QRect(0, 0, innerRect().width(), _contentHeight).marginsAdded(innerPadding()).size());
	move(x(), resultTop);

	_selector->resize(innerRect().width(), _contentHeight);

	update();
}

void TabbedPanel::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);

	// This call can finish _a_show animation and destroy _showAnimation.
	auto opacityAnimating = _a_opacity.animating();

	auto showAnimating = _a_show.animating();
	const auto showCache = FindShowCache(this);
	if (showCache && showCache->active && !showAnimating) {
		showCache->active = false;
		showCache->pixmap = QPixmap();
		if (!opacityAnimating) {
			showChildren();
			_selector->afterShown();
		}
	}
	if (_showAnimation && !showAnimating) {
		_showAnimation.reset();
		if (!opacityAnimating) {
			showChildren();
			_selector->afterShown();
		}
	}

	const auto expressive = anim::ExpressiveEnabled() && !anim::Disabled();
	if (showAnimating) {
		if (auto opacity = _a_opacity.value(_hiding ? 0. : 1.)) {
			if (expressive
				&& showCache
				&& showCache->active
				&& !showCache->pixmap.isNull()) {
				const auto progress = _a_show.value(1.);
				const auto effOpacity = std::clamp(
					opacity * std::clamp(progress * 1.4, 0., 1.),
					0.,
					1.);
				const auto scale = 0.84 + 0.16 * progress;
				const auto isTop = (showCache->origin == Ui::PanelAnimation::Origin::TopLeft)
					|| (showCache->origin == Ui::PanelAnimation::Origin::TopRight);
				const auto yShift = (1. - progress)
					* style::ConvertScale(isTop ? -8 : 8);
				const auto anchor = PanelOriginAnchor(innerRect(), showCache->origin);
				p.save();
				p.setRenderHint(QPainter::SmoothPixmapTransform, true);
				p.setOpacity(effOpacity);
				p.translate(anchor.x(), anchor.y() + yShift);
				p.scale(scale, scale);
				p.translate(-anchor.x(), -anchor.y());
				p.drawPixmap(0, 0, showCache->pixmap);
				p.restore();
			} else if (_showAnimation) {
				_showAnimation->paintFrame(p, 0, 0, width(), _a_show.value(1.), opacity);
			} else if (!_cache.isNull()) {
				p.setOpacity(opacity);
				p.drawPixmap(0, 0, _cache);
			}
		}
	} else if (opacityAnimating) {
		const auto op = std::clamp(_a_opacity.value(_hiding ? 0. : 1.), 0., 1.);
		if (expressive && !_cache.isNull()) {
			const auto scale = 0.94 + 0.06 * op;
			const auto origin = _showAnimationOrigin.value_or(_dropDown
				? Ui::PanelAnimation::Origin::TopRight
				: Ui::PanelAnimation::Origin::BottomRight);
			const auto anchor = PanelOriginAnchor(innerRect(), origin);
			p.save();
			p.setRenderHint(QPainter::SmoothPixmapTransform, true);
			p.setOpacity(op);
			p.translate(anchor);
			p.scale(scale, scale);
			p.translate(-anchor);
			p.drawPixmap(0, 0, _cache);
			p.restore();
		} else {
			p.setOpacity(op);
			p.drawPixmap(0, 0, _cache);
		}
	} else if (_hiding || isHidden()) {
		hideFinished();
	} else {
		if (!_cache.isNull()) _cache = QPixmap();
		const auto inner = innerRect();
		const auto radius = PanelRadius();
		_shadow.paint(p, inner, radius);
		if (!inner.isEmpty() && Caelestia::PanelEdgeStyle() == 1) {
			auto hq = PainterHighQualityEnabler(p);
			auto borderColor = Caelestia::ThemeManager::Instance().outlineVariantColor();
			borderColor.setAlphaF(0.35f);
			p.setPen(QPen(borderColor, 1.));
			p.setBrush(Qt::NoBrush);
			const auto borderRect = QRectF(inner).adjusted(-0.5, -0.5, 0.5, 0.5);
			const auto borderRadius = std::min(
				float64(radius) + 0.5,
				std::min(borderRect.width(), borderRect.height()) / 2.);
			p.drawRoundedRect(borderRect, borderRadius, borderRadius);
		}
	}
}

void TabbedPanel::moveHorizontally() {
	const auto padding = innerPadding();
	const auto width = innerRect().width() + padding.left() + padding.right();
	const auto right = std::max(
		parentWidget()->width() - std::max(_right, width),
		0);
	moveToRight(right, y());
	updateContentHeight();
}

void TabbedPanel::enterEventHook(QEnterEvent *e) {
	Core::App().registerLeaveSubscription(this);
	showAnimated();
}

bool TabbedPanel::preventAutoHide() const {
	return _selector->preventAutoHide();
}

void TabbedPanel::leaveEventHook(QEvent *e) {
	Core::App().unregisterLeaveSubscription(this);
	if (preventAutoHide()) {
		return;
	}
	if (_a_show.animating() || _a_opacity.animating()) {
		hideAnimated();
	} else {
		_hideTimer.callOnce(kHideTimeoutMs);
	}
	return RpWidget::leaveEventHook(e);
}

void TabbedPanel::otherEnter() {
	showAnimated();
}

void TabbedPanel::otherLeave() {
	if (preventAutoHide()) {
		return;
	}

	if (_a_opacity.animating()) {
		hideByTimerOrLeave();
	} else {
		// In case of animations disabled add some delay before hiding.
		// Otherwise if emoji suggestions panel is shown in between
		// (z-order wise) the emoji toggle button and tabbed panel,
		// we won't be able to move cursor from the button to the panel.
		_hideTimer.callOnce(anim::Disabled() ? kHideTimeoutMs : 0);
	}
}

void TabbedPanel::hideFast() {
	if (isHidden()) return;

	if (_selector && !_selector->isHidden()) {
		_selector->beforeHiding();
	}
	_hideTimer.cancel();
	_hiding = false;
	_a_opacity.stop();
	hideFinished();
}

void TabbedPanel::opacityAnimationCallback() {
	update();
	if (!_a_opacity.animating()) {
		if (_hiding) {
			_hiding = false;
			hideFinished();
		} else if (!_a_show.animating()) {
			showChildren();
			_selector->afterShown();
		}
	}
}

void TabbedPanel::hideByTimerOrLeave() {
	if (isHidden() || preventAutoHide()) {
		return;
	}
	hideAnimated();
}

void TabbedPanel::prepareCacheFor(bool hiding) {
	if (_a_opacity.animating()) {
		_hiding = hiding;
		return;
	}

	auto showAnimation = base::take(_a_show);
	auto showAnimationData = base::take(_showAnimation);
	auto savedShowCacheActive = false;
	auto savedShowCachePixmap = QPixmap();
	if (const auto showCache = FindShowCache(this)) {
		savedShowCacheActive = base::take(showCache->active);
		savedShowCachePixmap = base::take(showCache->pixmap);
	}
	_hiding = false;
	showChildren();

	_cache = Ui::GrabWidget(this);

	_a_show = base::take(showAnimation);
	_showAnimation = base::take(showAnimationData);
	if (const auto showCache = FindShowCache(this)) {
		showCache->active = savedShowCacheActive;
		showCache->pixmap = std::move(savedShowCachePixmap);
	}
	_hiding = hiding;
	if (_a_show.animating()) {
		hideChildren();
	}
}

void TabbedPanel::startOpacityAnimation(bool hiding) {
	if (_selector && !_selector->isHidden()) {
		_selector->beforeHiding();
	}
	prepareCacheFor(hiding);
	hideChildren();
	const auto expressive = anim::ExpressiveEnabled() && !anim::Disabled();
	const auto duration = expressive
		? std::max<crl::time>(st::emojiPanDuration, _hiding ? 190 : 220)
		: st::emojiPanDuration;
	_a_opacity.start(
		[=] { opacityAnimationCallback(); },
		_hiding ? 1. : 0.,
		_hiding ? 0. : 1.,
		duration,
		expressive
			? anim::transition(anim::expressiveEffects)
			: anim::linear);
}

void TabbedPanel::startShowAnimation() {
	if (!_a_show.animating()) {
		const auto ratio = style::DevicePixelRatio();
		auto image = grabForAnimation();
		if (image.size() != size() * ratio) {
			// Rendering the selector can relayout the window and resize us.
			image = grabForAnimation();
		}

		const auto origin = _showAnimationOrigin.value_or(_dropDown
			? Ui::PanelAnimation::Origin::TopRight
			: Ui::PanelAnimation::Origin::BottomRight);
		const auto radius = PanelRadius();
		if (anim::ExpressiveEnabled() && !anim::Disabled()) {
			_showAnimation.reset();
			auto composed = QPixmap(image.size());
			composed.setDevicePixelRatio(ratio);
			composed.fill(Qt::transparent);
			{
				auto q = QPainter(&composed);
				const auto inner = innerRect();
				_shadow.paint(q, inner, radius);
				if (!inner.isEmpty()) {
					q.save();
					auto hq = PainterHighQualityEnabler(q);
					auto clipPath = QPainterPath();
					const auto innerR = std::min(
						float64(radius),
						std::min(inner.width(), inner.height()) / 2.);
					clipPath.addRoundedRect(QRectF(inner), innerR, innerR);
					q.setClipPath(clipPath);
					q.drawImage(0, 0, image);
					q.restore();

					if (Caelestia::PanelEdgeStyle() == 1) {
						auto borderColor = Caelestia::ThemeManager::Instance().outlineVariantColor();
						borderColor.setAlphaF(0.35f);
						q.setPen(QPen(borderColor, 1.));
						q.setBrush(Qt::NoBrush);
						const auto borderRect = QRectF(inner).adjusted(-0.5, -0.5, 0.5, 0.5);
						const auto borderRadius = std::min(
							float64(radius) + 0.5,
							std::min(borderRect.width(), borderRect.height()) / 2.);
						q.drawRoundedRect(borderRect, borderRadius, borderRadius);
					}
				}
			}
			if (const auto showCache = FindShowCache(this)) {
				showCache->pixmap = std::move(composed);
				showCache->origin = origin;
				showCache->active = true;
			}
			hideChildren();
			_a_show.start(
				[this] { update(); },
				0.,
				1.,
				std::max<crl::time>(st::emojiPanShowDuration, 280),
				anim::transition(anim::expressiveSpatial));
			return;
		}
		_showAnimation = std::make_unique<Ui::PanelAnimation>(
			_selector->st().showAnimation,
			origin);
		const auto full = QRect(QPoint(), image.size() / ratio);
		const auto inner = full.marginsRemoved(st::emojiPanMargins);
		_showAnimation->setFinalImage(
			std::move(image),
			QRect(inner.topLeft() * ratio, inner.size() * ratio),
			radius);
		_showAnimation->setCornerMasks(Images::CornersMask(radius));
		_showAnimation->start();
	}
	hideChildren();
	_a_show.start([this] { update(); }, 0., 1., st::emojiPanShowDuration);
}

QImage TabbedPanel::grabForAnimation() {
	auto cache = base::take(_cache);
	auto opacityAnimation = base::take(_a_opacity);
	auto showAnimationData = base::take(_showAnimation);
	auto showAnimation = base::take(_a_show);
	auto savedShowCacheActive = false;
	auto savedShowCachePixmap = QPixmap();
	if (const auto showCache = FindShowCache(this)) {
		savedShowCacheActive = base::take(showCache->active);
		savedShowCachePixmap = base::take(showCache->pixmap);
	}

	showChildren();
	Ui::SendPendingMoveResizeEvents(this);

	auto result = QImage(
		size() * style::DevicePixelRatio(),
		QImage::Format_ARGB32_Premultiplied);
	result.setDevicePixelRatio(style::DevicePixelRatio());
	result.fill(Qt::transparent);
	if (_selector) {
		QPainter p(&result);
		Ui::RenderWidget(p, _selector, _selector->pos());
	}

	if (const auto showCache = FindShowCache(this)) {
		showCache->active = savedShowCacheActive;
		showCache->pixmap = std::move(savedShowCachePixmap);
	}
	_a_show = base::take(showAnimation);
	_showAnimation = base::take(showAnimationData);
	_a_opacity = base::take(opacityAnimation);
	_cache = base::take(cache);

	return result;
}

void TabbedPanel::hideAnimated() {
	if (isHidden() || _hiding) {
		return;
	}

	_hideTimer.cancel();
	if (_selector->isSliding()) {
		_hideAfterSlide = true;
	} else {
		startOpacityAnimation(true);
	}

	// There is no reason to worry about the message scheduling box
	// while it moves the user to the separate scheduled section.
	_shouldFinishHide = _selector->hasMenu();
}

void TabbedPanel::toggleAnimated() {
	if (isHidden() || _hiding || _hideAfterSlide) {
		showAnimated();
	} else {
		hideAnimated();
	}
}

void TabbedPanel::hideFinished() {
	hide();
	_a_show.stop();
	_showAnimation.reset();
	if (const auto showCache = FindShowCache(this)) {
		showCache->active = false;
		showCache->pixmap = QPixmap();
	}
	_cache = QPixmap();
	_hiding = false;
	_shouldFinishHide = false;
	_selector->hideFinished();
}

void TabbedPanel::showAnimated() {
	_hideTimer.cancel();
	_hideAfterSlide = false;
	showStarted();
}

void TabbedPanel::showStarted() {
	if (_shouldFinishHide) {
		return;
	}
	if (isHidden()) {
		_selector->showStarted();
		moveHorizontally();
		raise();
		show();
		startShowAnimation();
	} else if (_hiding) {
		startOpacityAnimation(false);
	}
}

bool TabbedPanel::eventFilter(QObject *obj, QEvent *e) {
	if (TabbedPanelShowOnClick.value()) {
		return false;
	} else if (e->type() == QEvent::Enter) {
		otherEnter();
	} else if (e->type() == QEvent::Leave) {
		otherLeave();
	}
	return false;
}

void TabbedPanel::showFromSelector() {
	if (isHidden()) {
		moveHorizontally();
		startShowAnimation();
		show();
	}
	showAnimated();
	const auto showCache = FindShowCache(this);
	if (!_a_show.animating()
		&& !_a_opacity.animating()
		&& !_hiding
		&& (!showCache || !showCache->active)
		&& !_showAnimation) {
		showChildren();
	}
}

style::margins TabbedPanel::innerPadding() const {
	return st::emojiPanMargins;
}

QRect TabbedPanel::innerRect() const {
	return rect().marginsRemoved(innerPadding());
}

bool TabbedPanel::overlaps(const QRect &globalRect) const {
	if (isHidden() || !_cache.isNull()) return false;

	auto testRect = QRect(mapFromGlobal(globalRect.topLeft()), globalRect.size());
	auto inner = rect().marginsRemoved(st::emojiPanMargins);
	const auto radius = PanelRadius();
	return inner.marginsRemoved(QMargins(radius, 0, radius, 0)).contains(testRect)
		|| inner.marginsRemoved(QMargins(0, radius, 0, radius)).contains(testRect);
}

TabbedPanel::~TabbedPanel() {
	hideFast();
	if (!_ownedSelector && _regularWindow) {
		_regularWindow->takeTabbedSelectorOwnershipFrom(this);
	}
}

} // namespace ChatHelpers
