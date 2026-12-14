/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ui/controls/jump_down_button.h"

#include "base/flat_map.h"
#include "caelestia/caelestia_config.h"
#include "ui/effects/animation_value.h"
#include "ui/effects/animations.h"
#include "ui/effects/ripple_animation.h"
#include "ui/painter.h"
#include "ui/style/style_core.h"
#include "ui/unread_badge_paint.h"

#include "styles/palette.h"
#include "styles/style_chat_helpers.h"

#include <QtGui/QPainterPath>

#include <algorithm>
#include <cmath>

namespace Ui {
namespace {

struct JumpMorphState {
	Animations::Simple hover;
	Animations::Simple press;
	bool lastOver = false;
	bool lastDown = false;
};

base::flat_map<const JumpDownButton*, JumpMorphState*> sJumpMorphs;

[[nodiscard]] JumpMorphState *EnsureJumpMorph(JumpDownButton *button) {
	if (const auto i = sJumpMorphs.find(button); i != end(sJumpMorphs)) {
		return i->second;
	}
	const auto state = button->lifetime().make_state<JumpMorphState>();
	sJumpMorphs.emplace(button, state);
	button->lifetime().add([button] {
		sJumpMorphs.erase(button);
	});
	return state;
}

} // namespace

JumpDownButton::JumpDownButton(
	QWidget *parent,
	const style::TwoIconButton &st)
: RippleButton(parent, st.ripple)
, _st(st) {
	resize(_st.width, _st.height);
	setCursor(style::cur_pointer);

	hide();
}

QImage JumpDownButton::prepareRippleMask() const {
	if (anim::ExpressiveEnabled()) {
		return Ui::RippleAnimation::RoundRectMask(
			QSize(_st.rippleAreaSize, _st.rippleAreaSize),
			style::ConvertScale(16));
	}
	return Ui::RippleAnimation::EllipseMask(
		QSize(_st.rippleAreaSize, _st.rippleAreaSize));
}

QPoint JumpDownButton::prepareRippleStartPosition() const {
	return mapFromGlobal(QCursor::pos()) - _st.rippleAreaPosition;
}

void JumpDownButton::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);

	const auto over = isOver();
	const auto down = isDown();
	if (anim::ExpressiveEnabled()) {
		const auto morph = EnsureJumpMorph(this);
		const auto nowOver = over && !isDisabled();
		const auto nowDown = down && !isDisabled();
		if (nowOver != morph->lastOver) {
			morph->lastOver = nowOver;
			morph->hover.start(
				[this] { update(); },
				nowOver ? 0. : 1.,
				nowOver ? 1. : 0.,
				260,
				anim::transition(anim::expressiveSpatial));
		}
		if (nowDown != morph->lastDown) {
			morph->lastDown = nowDown;
			morph->press.start(
				[this] { update(); },
				nowDown ? 0. : 1.,
				nowDown ? 1. : 0.,
				nowDown ? 150 : 240,
				anim::transition(nowDown
					? anim::expressiveEffects
					: anim::expressiveSpatial));
		}
		const auto hoverVal = std::clamp(
			morph->hover.value(nowOver ? 1. : 0.),
			0.,
			1.);
		const auto pressVal = std::clamp(
			morph->press.value(nowDown ? 1. : 0.),
			0.,
			1.);
		const auto fabRect = QRectF(
			_st.rippleAreaPosition,
			QSizeF(_st.rippleAreaSize, _st.rippleAreaSize));
		const auto maxR = std::max(
			0.0,
			std::min(fabRect.width(), fabRect.height()) / 2.0);
		const auto idleR = std::min(float64(style::ConvertScale(16)), maxR);
		const auto hoverR = std::min(float64(style::ConvertScale(14)), maxR);
		const auto pressR = std::min(float64(style::ConvertScale(11)), maxR);
		const auto hoverMorphR = idleR + (hoverR - idleR) * hoverVal;
		const auto r = std::clamp(
			hoverMorphR + (pressR - hoverMorphR) * pressVal,
			0.0,
			maxR);
		const auto scale = 1.0 + 0.03 * hoverVal - 0.06 * pressVal;
		const auto cx = fabRect.center().x();
		const auto cy = fabRect.center().y();

		p.save();
		PainterHighQualityEnabler hq(p);
		if (std::abs(scale - 1.0) > 0.001) {
			p.translate(cx, cy);
			p.scale(scale, scale);
			p.translate(-cx, -cy);
		}

		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0, 0, 0, 38));
		p.drawRoundedRect(
			fabRect.translated(0.0, float64(style::ConvertScale(2))),
			r,
			r);

		const auto fillMix = std::clamp(std::max(hoverVal, pressVal), 0., 1.);
		p.setBrush(anim::color(
			st::historyToDownBg->c,
			st::historyToDownBgOver->c,
			fillMix));
		p.drawRoundedRect(fabRect, r, r);

		auto rim = st::windowFg->c;
		rim.setAlpha(std::clamp(
			int(std::lround(10.0 + 6.0 * hoverVal + 4.0 * pressVal)),
			0,
			255));
		const auto strokeW = float64(style::ConvertScaleExact(1.0));
		const auto halfStroke = strokeW / 2.0;
		p.setPen(QPen(rim, strokeW));
		p.setBrush(Qt::NoBrush);
		p.drawRoundedRect(
			fabRect.marginsRemoved(
				QMarginsF(halfStroke, halfStroke, halfStroke, halfStroke)),
			std::max(0.0, r - halfStroke),
			std::max(0.0, r - halfStroke));
		p.setPen(Qt::NoPen);

		QPainterPath clipPath;
		clipPath.addRoundedRect(fabRect, r, r);
		p.save();
		p.setClipPath(
			clipPath,
			p.hasClipping() ? Qt::IntersectClip : Qt::ReplaceClip);
		paintRipple(p, _st.rippleAreaPosition.x(), _st.rippleAreaPosition.y());
		p.restore();

		((over || down)
			? _st.iconAboveOver
			: _st.iconAbove).paint(p, _st.iconPosition, width());
		p.restore();
	} else {
		((over || down)
			? _st.iconBelowOver
			: _st.iconBelow).paint(p, _st.iconPosition, width());
		paintRipple(p, _st.rippleAreaPosition.x(), _st.rippleAreaPosition.y());
		((over || down)
			? _st.iconAboveOver
			: _st.iconAbove).paint(p, _st.iconPosition, width());
	}
	if (_unreadCount > 0 && !Caelestia::HideUnreadJumpDown()) {
		auto unreadString = QString::number(_unreadCount);

		Ui::UnreadBadgeStyle st;
		st.align = style::al_center;
		st.font = st::historyToDownBadgeFont;
		st.size = st::historyToDownBadgeSize;
		st.sizeId = Ui::UnreadBadgeSize::HistoryToDown;
		Ui::PaintUnreadBadge(p, unreadString, width(), 0, st, 4);
	}
}

void JumpDownButton::setUnreadCount(int unreadCount) {
	if (_unreadCount != unreadCount) {
		_unreadCount = unreadCount;
		update();
	}
}

} // namespace Ui
