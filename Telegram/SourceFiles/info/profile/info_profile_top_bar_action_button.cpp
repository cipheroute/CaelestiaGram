/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/profile/info_profile_top_bar_action_button.h"

#include "lottie/lottie_icon.h"
#include "ui/effects/animation_value.h"
#include "ui/effects/ripple_animation.h"
#include "ui/painter.h"
#include "ui/rect.h"

#include "styles/style_info.h"
#include "styles/style_layers.h"

#include <QtGui/QPainterPath>

#include <algorithm>
#include <cmath>

namespace Info::Profile {
namespace {

constexpr auto kIconFadeStart = 0.4;
constexpr auto kIconFadeRange = 1.0 - kIconFadeStart;

struct ConnectedNeighbors {
	bool hasLeft = false;
	bool hasRight = false;
};

[[nodiscard]] ConnectedNeighbors DetectConnectedNeighbors(
		const TopBarActionButton *self) {
	ConnectedNeighbors out;
	const auto *parent = self->parentWidget();
	if (!parent) {
		return out;
	}
	const auto myY = self->y();
	const auto myLeft = self->x();
	const auto myRight = self->x() + self->width();
	for (const auto *child : parent->children()) {
		if (child == self) {
			continue;
		}
		const auto *sib = dynamic_cast<const TopBarActionButton*>(child);
		if (!sib || sib->isHidden() || sib->width() <= 0 || sib->height() <= 0) {
			continue;
		}
		if (std::abs(sib->y() - myY) > 6) {
			continue;
		}
		const auto sibLeft = sib->x();
		const auto sibRight = sib->x() + sib->width();
		if (sibRight <= myLeft + 2 && (myLeft - sibRight) <= style::ConvertScale(20)) {
			out.hasLeft = true;
		} else if (sibLeft >= myRight - 2 && (sibLeft - myRight) <= style::ConvertScale(20)) {
			out.hasRight = true;
		}
	}
	return out;
}

[[nodiscard]] QPainterPath ConnectedRoundedPath(
		const QRectF &r,
		float64 tl,
		float64 tr,
		float64 br,
		float64 bl) {
	QPainterPath path;
	path.moveTo(r.left() + tl, r.top());
	path.lineTo(r.right() - tr, r.top());
	if (tr > 0.) {
		path.arcTo(r.right() - 2 * tr, r.top(), 2 * tr, 2 * tr, 90, -90);
	}
	path.lineTo(r.right(), r.bottom() - br);
	if (br > 0.) {
		path.arcTo(r.right() - 2 * br, r.bottom() - 2 * br, 2 * br, 2 * br, 0, -90);
	}
	path.lineTo(r.left() + bl, r.bottom());
	if (bl > 0.) {
		path.arcTo(r.left(), r.bottom() - 2 * bl, 2 * bl, 2 * bl, 270, -90);
	}
	path.lineTo(r.left(), r.top() + tl);
	if (tl > 0.) {
		path.arcTo(r.left(), r.top(), 2 * tl, 2 * tl, 180, -90);
	}
	path.closeSubpath();
	return path;
}

// A label shrinks before it gets elided.
[[nodiscard]] style::font FittingFont(const QString &text, int width) {
	const auto &font = st::infoProfileTopBarActionButtonFont;
	if (font->width(text) <= width) {
		return font;
	}
	const auto min = st::infoProfileTopBarActionButtonMinFontSize;
	for (auto size = font->size() - 1; size > min; --size) {
		auto smaller = style::font(size, font->flags(), font->family());
		if (smaller->width(text) <= width) {
			return smaller;
		}
	}
	return style::font(min, font->flags(), font->family());
}

} // namespace

TopBarActionButton::TopBarActionButton(
	not_null<QWidget*> parent,
	const QString &text,
	const QString &lottieName)
: RippleButton(parent, st::universalRippleAnimation)
, _text(text) {
	setupLottie(lottieName);
}

TopBarActionButton::TopBarActionButton(
	not_null<QWidget*> parent,
	const QString &text,
	const style::icon &icon)
: RippleButton(parent, st::universalRippleAnimation)
, _text(text)
, _icon(&icon) {
}

TopBarActionButton::~TopBarActionButton() = default;

void TopBarActionButton::setupLottie(const QString &lottieName) {
	_lottie = std::make_unique<Lottie::Icon>(Lottie::IconDescriptor{
		.name = lottieName,
		.color = _lottieColor,
		.sizeOverride = Size(st::infoProfileTopBarActionButtonLottieSize),
	});
	_lottie->animate([=] { update(); }, 0, _lottie->framesCount() - 1);
}

void TopBarActionButton::convertToToggle(
		const style::icon &offIcon,
		const style::icon &onIcon,
		const QString &offLottie,
		const QString &onLottie) {
	_isToggle = true;
	_offIcon = &offIcon;
	_onIcon = &onIcon;
	_offLottie = offLottie;
	_onLottie = onLottie;
	_icon = _offIcon;
	_lottie.reset();
}

void TopBarActionButton::toggle(bool state) {
	if (!_isToggle || _toggleState == state) {
		return;
	}
	_toggleState = state;
	const auto &lottie = _toggleState ? _onLottie : _offLottie;
	setupLottie(lottie);
	_lottie->animate([=] {
		update();
		if (_lottie->frameIndex() == _lottie->framesCount() - 1) {
			_icon = _toggleState ? _onIcon : _offIcon;
			_lottie.reset();
		}
	}, 0, _lottie->framesCount() - 1);
}

void TopBarActionButton::finishAnimating() {
	if (_lottie) {
		_icon = _toggleState ? _onIcon : _offIcon;
		_lottie.reset();
		update();
	}
}

void TopBarActionButton::setText(const QString &text) {
	_text = text;
	update();
}

void TopBarActionButton::setLottieColor(const style::color *color) {
	_lottieColor = color;
	_lottie.reset();
	update();
}

void TopBarActionButton::setStyle(const TopBarActionButtonStyle &style) {
	_bgColor = style.bgColor;
	_fgColor = style.fgColor;
	_rippleColor = _fgColor
		? std::make_optional(
			anim::with_alpha(
				*_fgColor,
				st::infoProfileTopBarBackdropRippleOpacity))
		: std::nullopt;
	update();
}

void TopBarActionButton::setDragHover(bool hover) {
	if (_dragHover == hover) {
		return;
	}
	_dragHover = hover;
	_overAnimation.start(
		[=] { update(); },
		_dragHover ? 0. : 1.,
		_dragHover ? 1. : 0.,
		st::universalDuration);
}

void TopBarActionButton::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);

	const auto progress = float64(height())
		/ st::infoProfileTopBarActionButtonSize;
	p.setOpacity(progress);

	const auto maxR = std::min(width(), height()) / 2.;
	const auto neighbors = anim::ExpressiveEnabled()
		? DetectConnectedNeighbors(this)
		: ConnectedNeighbors{};
	const auto outerIdle = std::min(float64(style::ConvertScale(22)), maxR);
	const auto innerIdle = std::min(float64(style::ConvertScale(6)), maxR);
	const auto hoverR = std::min(float64(style::ConvertScale(14)), maxR);
	const auto pressR = std::min(float64(style::ConvertScale(10)), maxR);
	const auto hoveredRaw = _rippleColor
		? _overAnimation.value((isOver() || _dragHover) ? 1. : 0.)
		: 0.;
	const auto hovered = std::clamp(hoveredRaw, 0., 1.);
	const auto leftBase = (neighbors.hasLeft && !neighbors.hasRight)
		? innerIdle
		: (neighbors.hasLeft && neighbors.hasRight)
		? innerIdle
		: outerIdle;
	const auto rightBase = (neighbors.hasRight)
		? innerIdle
		: outerIdle;
	const auto leftAfterHover = leftBase + (hoverR - leftBase) * hovered;
	const auto rightAfterHover = rightBase + (hoverR - rightBase) * hovered;
	const auto leftR = isDown() ? pressR : leftAfterHover;
	const auto rightR = isDown() ? pressR : rightAfterHover;
	const auto radius = std::min(leftR, rightR);

	if (anim::ExpressiveEnabled()) {
		const auto scale = isDown() ? 0.96 : 1.0;
		if (std::abs(scale - 1.0) > 0.001) {
			const auto cx = width() / 2.0;
			const auto cy = height() / 2.0;
			p.translate(cx, cy);
			p.scale(scale, scale);
			p.translate(-cx, -cy);
		}
	}

	const auto clipPath = (neighbors.hasLeft || neighbors.hasRight)
		? ConnectedRoundedPath(QRectF(rect()), leftR, rightR, rightR, leftR)
		: [&] {
			QPainterPath path;
			path.addRoundedRect(QRectF(rect()), outerIdle + (hoverR - outerIdle) * hovered, outerIdle + (hoverR - outerIdle) * hovered);
			return path;
		}();

	p.setPen(Qt::NoPen);
	p.setBrush(_bgColor);
	{
		auto hq = PainterHighQualityEnabler(p);
		p.drawPath(clipPath);

		if (hovered > 0.) {
			p.setOpacity(progress * hovered * 0.45);
			p.setBrush(*_rippleColor);
			p.drawPath(clipPath);
			p.setOpacity(progress);
		}
		if (_dragHover) {
			const auto border = st::infoProfileTopBarActionButtonDragBorder;
			const auto half = border / 2.;
			p.setPen(QPen(
				_fgColor ? *_fgColor : st::windowBoldFg->c,
				border));
			p.setBrush(Qt::NoBrush);
			p.drawPath(ConnectedRoundedPath(
				QRectF(rect()).marginsRemoved({ half, half, half, half }),
				std::max(0., leftR - half),
				std::max(0., rightR - half),
				std::max(0., rightR - half),
				std::max(0., leftR - half)));
		} else {
			auto rim = _fgColor.value_or(st::windowBoldFg->c);
			const auto rimAlpha = int(std::round(12. * (1. - hovered)));
			if (rimAlpha > 0) {
				rim.setAlpha(rimAlpha);
				p.setPen(QPen(rim, 1.0));
				p.setBrush(Qt::NoBrush);
				p.drawPath(ConnectedRoundedPath(
					QRectF(rect()).marginsRemoved({ 0.5, 0.5, 0.5, 0.5 }),
					std::max(0., leftR - 0.5),
					std::max(0., rightR - 0.5),
					std::max(0., rightR - 0.5),
					std::max(0., leftR - 0.5)));
			}
			p.setPen(Qt::NoPen);
		}
	}

	p.save();
	{
		auto hq = PainterHighQualityEnabler(p);
		p.setClipPath(
			clipPath,
			p.hasClipping() ? Qt::IntersectClip : Qt::ReplaceClip);
		paintRipple(p, 0, 0, _rippleColor ? &*_rippleColor : nullptr);
	}
	p.restore();

	const auto iconSize = st::infoProfileTopBarActionButtonIconSize;
	const auto iconTop = st::infoProfileTopBarActionButtonIconTop;
	const auto textAlpha = std::clamp((progress - 0.68) / 0.32, 0.0, 1.0);
	const auto iconAlpha = std::clamp((progress - 0.25) / 0.25, 0.0, 1.0);

	if (_lottie || _icon) {
		const auto iconScale = 0.84
			+ 0.16 * std::clamp((progress - 0.35) / 0.65, 0.0, 1.0);
		const auto collapsedIconTop = (height() - iconSize) / 2.0;
		const auto effectiveIconTop = collapsedIconTop
			+ (float64(iconTop) - collapsedIconTop) * textAlpha;
		p.setOpacity(progress * iconAlpha);
		p.save();
		const auto iconLeft = (width() - iconSize) / 2.;
		const auto half = iconSize / 2.;
		const auto iconCenter = QPointF(
			iconLeft + half,
			effectiveIconTop + half);
		p.translate(iconCenter);
		p.scale(iconScale, iconScale);
		p.translate(-iconCenter);
		p.translate(iconLeft, effectiveIconTop);
		if (_lottie) {
			_lottie->paint(p, 0, 0, _fgColor);
		} else if (_icon) {
			if (_fgColor) {
				_icon->paint(p, 0, 0, width(), *_fgColor);
			} else {
				_icon->paint(p, 0, 0, width());
			}
		}
		p.restore();
		p.setOpacity(progress);
	}

	const auto skip = st::infoProfileTopBarActionButtonTextSkip;
	if (textAlpha <= 0.01) {
		return;
	}

	p.setOpacity(progress * textAlpha);
	p.setClipRect(0, 0, width(), height() - skip);

	if (_fgColor.has_value()) {
		p.setPen(*_fgColor);
	} else {
		p.setPen(st::windowBoldFg);
	}

	const auto textScale = std::max(kIconFadeStart, progress);
	const auto textRect = rect()
		- QMargins(0, st::infoProfileTopBarActionButtonTextTop, 0, 0);
	const auto textCenter = rect::center(textRect);
	p.translate(textCenter);
	p.scale(textScale, textScale);
	p.translate(-textCenter);

	const auto available = textRect.width()
		- 2 * st::infoProfileTopBarActionButtonTextPadding;
	const auto font = FittingFont(_text, available);
	p.setFont(font);
	const auto elidedText = font->elided(
		_text,
		available,
		Qt::ElideMiddle);
	p.drawText(textRect, elidedText, style::al_top);
}

void TopBarActionButton::onStateChanged(
		State was,
		StateChangeSource source) {
	RippleButton::onStateChanged(was, source);

	const auto over = isOver();
	if (over != ((was & StateFlag::Over) != 0)) {
		_overAnimation.start(
			[=] { update(); },
			over ? 0. : 1.,
			over ? 1. : 0.,
			st::universalDuration);
	}
}

QImage TopBarActionButton::prepareRippleMask() const {
	return Ui::RippleAnimation::RectMask(size());
}

QPoint TopBarActionButton::prepareRippleStartPosition() const {
	return mapFromGlobal(QCursor::pos());
}

} // namespace Info::Profile
