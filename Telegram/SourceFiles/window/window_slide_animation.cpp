/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "window/window_slide_animation.h"

#include "ui/effects/animation_value.h"
#include "styles/style_basic.h"

#include <algorithm>


namespace Window {

void SlideAnimation::paintContents(QPainter &p) const {
	const auto retina = style::DevicePixelRatio();

	const auto slideLeft = (_direction == SlideDirection::FromLeft);
	const auto progress = _animation.value(slideLeft ? 0. : 1.);
	if (_withFade) {
		const auto dt = slideLeft
			? (1. - progress)
			: progress;
		const auto expressive = anim::ExpressiveEnabled() && !anim::Disabled();
		if (expressive && _mask.isNull()) {
			const auto t = std::clamp(dt, 0., 1.);
			const auto &departingCache = slideLeft ? _cacheOver : _cacheUnder;
			const auto &arrivingCache = slideLeft ? _cacheUnder : _cacheOver;
			const auto frameSize = arrivingCache.isNull()
				? (departingCache.size() / retina)
				: (arrivingCache.size() / retina);
			const auto frameW = float64(frameSize.width());
			const auto frameH = float64(frameSize.height());
			if (frameW <= 0. || frameH <= 0.) {
				return;
			}
			const auto ease = std::clamp(
				anim::emphasizedDecelerate(1., t),
				0.,
				1.);
			const auto arriveAlpha = std::clamp(
				anim::expressiveEffects(1., t),
				0.,
				1.);
			const auto departAlpha = std::clamp(
				1.0 - anim::expressiveEffects(1., std::clamp(t * 1.15, 0., 1.)),
				0.,
				1.);
			const auto minShift = float64(style::ConvertScale(64));
			const auto maxShift = std::max(
				minShift,
				float64(style::ConvertScale(140)));
			const auto shiftDist = std::clamp(frameW * 0.16, minShift, maxShift);
			const auto slideDir = slideLeft ? -1.0 : 1.0;

			p.save();
			p.setClipRect(QRectF(0., 0., frameW, frameH), Qt::IntersectClip);
			p.setRenderHint(QPainter::SmoothPixmapTransform, true);

			if (!departingCache.isNull() && departAlpha > 0.001) {
				const auto departScale = 1.0 - 0.015 * ease;
				const auto departX = -slideDir * shiftDist * 0.35 * ease;
				const auto cx = frameW * 0.5 + departX;
				const auto cy = frameH * 0.5;
				p.save();
				p.setOpacity(departAlpha);
				p.translate(cx, cy);
				p.scale(departScale, departScale);
				p.translate(-frameW * 0.5, -cy);
				p.drawPixmap(
					QRect(0, 0, frameSize.width(), frameSize.height()),
					departingCache,
					QRect(QPoint(), departingCache.size()));
				p.restore();
			}
			if (!arrivingCache.isNull() && arriveAlpha > 0.001) {
				const auto arriveScale = 0.965 + 0.035 * ease;
				const auto arriveX = slideDir * shiftDist * (1.0 - ease);
				const auto cx = frameW * 0.5 + arriveX;
				const auto cy = frameH * 0.5;
				p.save();
				p.setOpacity(arriveAlpha);
				p.translate(cx, cy);
				p.scale(arriveScale, arriveScale);
				p.translate(-frameW * 0.5, -cy);
				p.drawPixmap(
					QRect(0, 0, frameSize.width(), frameSize.height()),
					arrivingCache,
					QRect(QPoint(), arrivingCache.size()));
				p.restore();
			}
			p.restore();
			return;
		}
		const auto easeOut = expressive
			? anim::emphasizedDecelerate(1., dt)
			: anim::easeOutCirc(1., dt);
		const auto easeIn = expressive
			? anim::emphasizedDecelerate(1., dt)
			: anim::easeInCirc(1., dt);
		const auto arrivingAlpha = expressive
			? std::clamp(anim::expressiveEffects(1., dt), 0., 1.)
			: easeIn;
		const auto departingAlpha = expressive
			? std::clamp(1. - anim::expressiveEffects(1., dt), 0., 1.)
			: (1. - easeOut);
		const auto leftWidthFull = _cacheUnder.width() / retina;
		const auto rightWidthFull = _cacheOver.width() / retina;
		const auto leftCoord = slideLeft
			? anim::interpolate(-leftWidthFull, 0, easeOut)
			: anim::interpolate(0, -leftWidthFull, easeIn);
		const auto leftAlpha = (slideLeft ? arrivingAlpha : departingAlpha);
		const auto rightCoord = slideLeft
			? anim::interpolate(0, rightWidthFull, easeIn)
			: anim::interpolate(rightWidthFull, 0, easeOut);
		const auto rightAlpha = (slideLeft ? departingAlpha : arrivingAlpha);

		const auto leftWidth = (leftWidthFull + leftCoord);
		const auto rightWidth = rightWidthFull - rightCoord;

		if (!_mask.isNull()) {
			auto frame = QImage(
				_mask.size(),
				QImage::Format_ARGB32_Premultiplied);
			frame.setDevicePixelRatio(_mask.devicePixelRatio());
			frame.fill(Qt::transparent);
			QPainter q(&frame);

			if (leftWidth > 0) {
				q.setOpacity(leftAlpha);
				q.drawPixmap(
					0,
					0,
					_cacheUnder,
					_cacheUnder.width()
						- leftWidth * style::DevicePixelRatio(),
					0,
					leftWidth * style::DevicePixelRatio(),
					_topSkip * retina);
			}

			if (rightWidth > 0) {
				q.setOpacity(rightAlpha);
				q.drawPixmap(
					rightCoord,
					0,
					_cacheOver,
					0,
					0,
					rightWidth * style::DevicePixelRatio(),
					_topSkip * retina);
			}

			q.setOpacity(1.);
			q.setCompositionMode(QPainter::CompositionMode_DestinationIn);
			q.drawPixmap(0, 0, _mask);

			p.drawImage(0, 0, frame);
		}

		if (leftWidth > 0) {
			p.setOpacity(leftAlpha);
			p.drawPixmap(
				0,
				_topSkip,
				_cacheUnder,
				(_cacheUnder.width() - leftWidth * retina),
				_topSkip * retina,
				leftWidth * retina,
				_cacheUnder.height() - _topSkip * retina);
		}
		if (rightWidth > 0) {
			p.setOpacity(rightAlpha);
			p.drawPixmap(
				rightCoord,
				_topSkip,
				_cacheOver,
				0,
				_topSkip * retina,
				rightWidth * retina,
				_cacheOver.height() - _topSkip * retina);
		}
	} else if (_direction == SlideDirection::FromBottom) {
		const auto height = _cacheOver.height() / retina;
		const auto offset = anim::interpolate(0, height, progress);
		p.drawPixmap(
			QRect(QPoint(0, -offset), _cacheUnder.size() / retina),
			_cacheUnder,
			QRect(QPoint(), _cacheUnder.size()));
		p.drawPixmap(
			QRect(QPoint(0, height - offset), _cacheOver.size() / retina),
			_cacheOver,
			QRect(QPoint(), _cacheOver.size()));
	} else {
		const auto coordUnder = anim::interpolate(
			0,
			-st::slideShift,
			progress);
		const auto coordOver = anim::interpolate(
			_cacheOver.width() / retina,
			0,
			progress);
		if (coordOver) {
			p.drawPixmap(
				QRect(0, 0, coordOver, _cacheUnder.height() / retina),
				_cacheUnder,
				QRect(
					-coordUnder * retina,
					0,
					coordOver * retina,
					_cacheUnder.height()));
			p.setOpacity(progress);
			p.fillRect(
				0,
				0,
				coordOver, _cacheUnder.height() / retina,
				st::slideFadeOutBg);
			p.setOpacity(1);
		}
		p.drawPixmap(
			QRect(QPoint(coordOver, 0), _cacheOver.size() / retina),
			_cacheOver,
			QRect(QPoint(), _cacheOver.size()));
		p.setOpacity(progress);
		st::slideShadow.fill(
			p,
			QRect(
				coordOver - st::slideShadow.width(),
				0,
				st::slideShadow.width(),
				_cacheOver.height() / retina));
	}
}

float64 SlideAnimation::progress() const {
	const auto slideLeft = (_direction == SlideDirection::FromLeft);
	const auto progress = _animation.value(slideLeft ? 0. : 1.);
	return slideLeft ? (1. - progress) : progress;
}

void SlideAnimation::setDirection(SlideDirection direction) {
	_direction = direction;
}

void SlideAnimation::setPixmaps(
		const QPixmap &oldContentCache,
		const QPixmap &newContentCache) {
	_cacheUnder = oldContentCache;
	_cacheOver = newContentCache;
}

void SlideAnimation::setTopBarShadow(bool enabled) {
	_topBarShadowEnabled = enabled;
}

void SlideAnimation::setTopSkip(int skip) {
	_topSkip = skip;
}

void SlideAnimation::setWithFade(bool withFade) {
	_withFade = withFade;
}

void Window::SlideAnimation::setDuration(crl::time duration) {
	_duration = duration;
}

void SlideAnimation::setRepaintCallback(RepaintCallback &&callback) {
	_repaintCallback = std::move(callback);
}

void SlideAnimation::setFinishedCallback(FinishedCallback &&callback) {
	_finishedCallback = std::move(callback);
}

void SlideAnimation::setTopBarMask(const QPixmap &mask) {
	_mask = mask;
}

void SlideAnimation::start() {
	const auto fromLeft = (_direction == SlideDirection::FromLeft);
	if (fromLeft) {
		std::swap(_cacheUnder, _cacheOver);
	}
	const auto fromBottom = (_direction == SlideDirection::FromBottom);
	const auto expressive = anim::ExpressiveEnabled();
	const auto curve = fromBottom
		? anim::easeOutQuint
		: _withFade
		? anim::linear
		: (expressive
			? anim::transition(anim::emphasizedDecelerate)
			: transition());
	const auto baseDuration = _duration ? _duration : st::slideDuration;
	const auto duration = fromBottom
		? (st::slideDuration * 2)
		: (expressive
			? std::max<crl::time>(baseDuration, 320)
			: baseDuration);
	_animation.start(
		[this] { animationCallback(); },
		fromLeft ? 1. : 0.,
		fromLeft ? 0. : 1.,
		duration,
		curve);
	if (const auto onstack = _repaintCallback) {
		onstack();
	}
}

void SlideAnimation::animationCallback() {
	if (const auto onstack = _repaintCallback) {
		onstack();
	}
	if (!_animation.animating()) {
		if (const auto onstack = _finishedCallback) {
			onstack();
		}
	}
}

} // namespace Window
