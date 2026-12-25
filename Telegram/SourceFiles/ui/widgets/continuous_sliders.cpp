/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ui/widgets/continuous_sliders.h"

#include "base/flat_map.h"
#include "base/platform/base_platform_info.h"
#include "base/timer.h"
#include "base/weak_qptr.h"
#include "ui/effects/animation_value.h"
#include "ui/painter.h"
#include "ui/rect.h"

#include "styles/palette.h"
#include "styles/style_widgets.h"

#include <QtCore/QPointer>
#include <QtGui/QPainterPath>

#include <algorithm>
#include <cmath>
#include <memory>

namespace Ui {
namespace {

constexpr auto kByWheelFinishedTimeout = 1000;

void EnsureWavySliderTicker(QWidget *w, bool active) {
	static base::flat_map<const QWidget*, std::unique_ptr<Ui::Animations::Basic>> sTickers;
	const auto shouldRun = active
		&& !anim::Disabled()
		&& w->isVisible()
		&& (!w->window() || !w->window()->isMinimized());
	const auto it = sTickers.find(w);
	if (shouldRun) {
		if (it == sTickers.end()) {
			const auto weak = QPointer<QWidget>(w);
			const auto key = w;
			auto ticker = std::make_unique<Ui::Animations::Basic>([weak](crl::time) {
				if (!weak
					|| anim::Disabled()
					|| !weak->isVisible()
					|| (weak->window() && weak->window()->isMinimized())) {
					return false;
				}
				weak->update();
				return true;
			});
			QObject::connect(w, &QObject::destroyed, w, [key] {
				sTickers.erase(key);
			});
			ticker->start();
			sTickers.emplace(key, std::move(ticker));
		} else if (!it->second->animating()) {
			it->second->start();
		}
	} else if (it != sTickers.end() && it->second->animating()) {
		it->second->stop();
	}
}

} // namespace

ContinuousSlider::ContinuousSlider(QWidget *parent) : RpWidget(parent) {
	setCursor(style::cur_pointer);
}

void ContinuousSlider::setDisabled(bool disabled) {
	if (_disabled != disabled) {
		_disabled = disabled;
		setCursor(_disabled ? style::cur_default : style::cur_pointer);
		update();
	}
}

void ContinuousSlider::setMoveByWheel(bool move) {
	if (move != moveByWheel()) {
		if (move) {
			_byWheelFinished = std::make_unique<base::Timer>([=] {
				if (_changeFinishedCallback) {
					_changeFinishedCallback(getCurrentValue());
				}
			});
		} else {
			_byWheelFinished = nullptr;
		}
	}
}

QRect ContinuousSlider::getSeekRect() const {
	const auto decrease = getSeekDecreaseSize();
	return isHorizontal()
		? QRect(decrease.width() / 2, 0, width() - decrease.width(), height())
		: QRect(0, decrease.height() / 2, width(), height() - decrease.width());
}

float64 ContinuousSlider::value() const {
	return getCurrentValue();
}

void ContinuousSlider::setValue(float64 value) {
	setValue(value, -1);
}

void ContinuousSlider::setValue(float64 value, float64 receivedTill) {
	if (_value != value || _receivedTill != receivedTill) {
		_value = value;
		_receivedTill = receivedTill;
		update();
	}
}

void ContinuousSlider::setFadeOpacity(float64 opacity) {
	_fadeOpacity = opacity;
	update();
}

void ContinuousSlider::mouseMoveEvent(QMouseEvent *e) {
	if (_mouseDown) {
		updateDownValueFromPos(e->pos());
	}
}

float64 ContinuousSlider::computeValue(const QPoint &pos) const {
	const auto seekRect = myrtlrect(getSeekRect());
	const auto result = isHorizontal() ?
		(pos.x() - seekRect.x()) / float64(seekRect.width()) :
		(1. - (pos.y() - seekRect.y()) / float64(seekRect.height()));
	const auto snapped = std::clamp(result, 0., 1.);
	return _adjustCallback ? _adjustCallback(snapped) : snapped;
}

void ContinuousSlider::mousePressEvent(QMouseEvent *e) {
	_mouseDown = true;
	_downValue = computeValue(e->pos());
	update();
	if (_changeProgressCallback) {
		_changeProgressCallback(_downValue);
	}
}

void ContinuousSlider::mouseReleaseEvent(QMouseEvent *e) {
	if (_mouseDown) {
		_mouseDown = false;
		const auto weak = base::make_weak(this);
		if (_changeFinishedCallback) {
			_changeFinishedCallback(_downValue);
		}
		if (!weak) {
			return;
		}
		_value = _downValue;
		update();
	}
}

void ContinuousSlider::wheelEvent(QWheelEvent *e) {
	if (_mouseDown || !moveByWheel()) {
		return;
	}
	constexpr auto step = static_cast<int>(QWheelEvent::DefaultDeltasPerStep);
	constexpr auto coef = 1. / (step * 10.);

	auto deltaX = e->angleDelta().x(), deltaY = e->angleDelta().y();
	if (Platform::IsMac()) {
		deltaY *= -1;
	} else {
		deltaX *= -1;
	}
	auto delta = (std::abs(deltaX) > std::abs(deltaY)) ? deltaX : deltaY;
	auto finalValue = std::clamp(_value + delta * coef, 0., 1.);
	setValue(finalValue);
	const auto weak = base::make_weak(this);
	if (_changeProgressCallback) {
		_changeProgressCallback(finalValue);
	}
	if (!weak) {
		return;
	}
	_byWheelFinished->callOnce(kByWheelFinishedTimeout);
}

void ContinuousSlider::keyPressEvent(QKeyEvent *e) {
	const auto changeBy = [&](float64 step) {
		Expects(step != 0.);

		auto steps = 0;
		while (true) {
			++steps;
			auto result = _value + (steps * step);
			const auto stopping = (result <= 0.) || (result >= 1.);
			if (_adjustCallback) {
				result = _adjustCallback(result);
			}
			result = std::clamp(result, 0., 1.);
			if (result != _value || stopping) {
				return result;
			}
		}
	};

	const auto newValue = [&] {
		constexpr auto kSmallStep = 0.01;
		constexpr auto kLargeStep = 0.10;
		switch (e->key()) {
		case Qt::Key_Right:
		case Qt::Key_Up: return changeBy(kSmallStep);
		case Qt::Key_Left:
		case Qt::Key_Down: return changeBy(-kSmallStep);
		case Qt::Key_PageUp: return changeBy(kLargeStep);
		case Qt::Key_PageDown: return changeBy(-kLargeStep);
		case Qt::Key_Home: return changeBy(-1.);
		case Qt::Key_End: return changeBy(1.);
		default: e->ignore();
		}
		return _value;
	}();

	if (_value == newValue) {
		return;
	}
	setValue(newValue);
	const auto weak = base::make_weak(this);
	if (_changeProgressCallback) {
		_changeProgressCallback(_value);
	}
	if (weak && _changeFinishedCallback) {
		_changeFinishedCallback(_value);
	}
	if (!weak) {
		return;
	}
	accessibilityValueChanged();
}

void ContinuousSlider::updateDownValueFromPos(const QPoint &pos) {
	_downValue = computeValue(pos);
	update();
	if (_changeProgressCallback) {
		_changeProgressCallback(_downValue);
	}
}

void ContinuousSlider::enterEventHook(QEnterEvent *e) {
	setOver(true);
}

void ContinuousSlider::leaveEventHook(QEvent *e) {
	setOver(false);
}

void ContinuousSlider::setOver(bool over) {
	if (_over == over) return;

	_over = over;
	auto from = _over ? 0. : 1., to = _over ? 1. : 0.;
	_overAnimation.start([=] { update(); }, from, to, getOverDuration());
}

FilledSlider::FilledSlider(QWidget *parent, const style::FilledSlider &st) : ContinuousSlider(parent)
, _st(st) {
}

QSize FilledSlider::getSeekDecreaseSize() const {
	return QSize(0, 0);
}

float64 FilledSlider::getOverDuration() const {
	return _st.duration;
}

void FilledSlider::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);

	p.setPen(Qt::NoPen);

	const auto masterOpacity = fadeOpacity();
	const auto disabled = isDisabled();
	const auto over = getCurrentOverFactor();
	const auto lineWidth = _st.lineWidth + ((_st.fullWidth - _st.lineWidth) * over);
	if (lineWidth <= 0.) {
		return;
	}
	const auto seekRect = getSeekRect();
	const auto value = getCurrentValue();
	const auto from = float64(seekRect.x());
	const auto end = from + seekRect.width();
	const auto mid = from + value * seekRect.width();
	const auto top = height() - lineWidth;
	const auto radius = lineWidth / 2.;
	const auto &activeColor = disabled ? _st.disabledFg : _st.activeFg;
	if (anim::ExpressiveEnabled() && !disabled) {
		const auto wavyActive = (value > 0.002 && value < 0.998);
		EnsureWavySliderTicker(this, wavyActive);

		const auto strokeW = std::clamp(
			lineWidth,
			float64(style::ConvertScaleExact(2.2)),
			float64(style::ConvertScaleExact(3.5)));
		const auto trackY = std::clamp(
			height() / 2.0,
			strokeW / 2.0,
			height() - strokeW / 2.0);
		const auto trackFrom = from + strokeW / 2.0;
		const auto trackEnd = end - strokeW / 2.0;
		const auto trackSpan = std::max(0.0, trackEnd - trackFrom);
		const auto trackMid = trackFrom + value * trackSpan;
		const auto gap = float64(style::ConvertScale(4));
		const auto inactiveStart = trackMid + ((trackMid - trackFrom > 0.5) ? gap : 0.0);

		if (trackEnd > inactiveStart + strokeW * 0.5) {
			p.setOpacity(masterOpacity * std::max(0.35, over));
			p.setPen(Qt::NoPen);
			p.setBrush(_st.inactiveFg);
			p.drawRoundedRect(
				QRectF(
					inactiveStart,
					trackY - strokeW / 2.0,
					trackEnd - inactiveStart,
					strokeW),
				strokeW / 2.0,
				strokeW / 2.0);

			if (trackEnd - inactiveStart > strokeW * 2.0) {
				p.setOpacity(masterOpacity);
				p.setBrush(activeColor);
				p.drawEllipse(
					QPointF(trackEnd - strokeW / 2.0, trackY),
					strokeW / 2.0,
					strokeW / 2.0);
			}
		}

		if (trackMid - trackFrom > 0.5) {
			p.setOpacity(masterOpacity);
			const auto activeLen = trackMid - trackFrom;
			const auto wavelength = float64(style::ConvertScale(24));
			const auto maxAmp = std::min(
				float64(style::ConvertScale(2.0)) + over * style::ConvertScale(0.6),
				std::max(0.0, (height() - strokeW) * 0.42));
			static const auto kPhaseOrigin = crl::now();
			const auto phase = std::fmod(
				(float64(crl::now() - kPhaseOrigin) / 1000.0) * 5.0,
				2.0 * M_PI);
			const auto steps = std::clamp(int(std::ceil(activeLen / 2.0)), 8, 220);

			QPainterPath wavePath;
			wavePath.reserve(steps + 1);
			for (auto i = 0; i <= steps; ++i) {
				const auto t = float64(i) / float64(steps);
				const auto x = trackFrom + activeLen * t;
				const auto distEdge = std::min(x - trackFrom, trackMid - x);
				const auto taper = std::clamp(
					distEdge / float64(style::ConvertScale(10)),
					0.0,
					1.0);
				const auto y = trackY
					+ maxAmp
						* taper
						* std::sin((x - trackFrom) * (2.0 * M_PI / wavelength) - phase);
				if (i == 0) {
					wavePath.moveTo(x, y);
				} else {
					wavePath.lineTo(x, y);
				}
			}
			p.setPen(QPen(
				activeColor->c,
				strokeW,
				Qt::SolidLine,
				Qt::RoundCap,
				Qt::RoundJoin));
			p.setBrush(Qt::NoBrush);
			p.drawPath(wavePath);
		}
		return;
	}
	EnsureWavySliderTicker(this, false);
	if (end > mid && over > 0.) {
		p.setOpacity(masterOpacity * over);
		p.setBrush(_st.inactiveFg);
		const auto fullRect = QRectF(from, top, end - from, lineWidth);
		if (mid - from > 0.5 && activeColor->c.alpha() < 255) {
			auto fullPath = QPainterPath();
			fullPath.addRoundedRect(fullRect, radius, radius);
			auto activePath = QPainterPath();
			activePath.addRoundedRect(
				QRectF(from, top, mid - from, lineWidth),
				radius,
				radius);
			p.drawPath(fullPath.subtracted(activePath));
		} else {
			p.drawRoundedRect(fullRect, radius, radius);
		}
	}
	if (mid - from > 0.5) {
		p.setOpacity(masterOpacity);
		p.setBrush(activeColor);
		p.drawRoundedRect(
			QRectF(from, top, mid - from, lineWidth),
			radius,
			radius);
	}
}

MediaSlider::MediaSlider(QWidget *parent, const style::MediaSlider &st) : ContinuousSlider(parent)
, _st(st) {
}

QSize MediaSlider::getSeekDecreaseSize() const {
	return _alwaysDisplayMarker ? _st.seekSize : QSize();
}

float64 MediaSlider::getOverDuration() const {
	return _st.duration;
}

void MediaSlider::disablePaint(bool disabled) {
	_paintDisabled = disabled;
}

void MediaSlider::addDivider(float64 atValue, const QSize &size) {
	_dividers.push_back(Divider{ atValue, size });
	_dividerExclusionSize = QSize();
}

void MediaSlider::clearDividers() {
	_dividers.clear();
	_dividerExclusion = QRegion();
	_dividerExclusionSize = QSize();
}

void MediaSlider::rebuildDividerExclusion() {
	const auto currentSize = size();
	if (_dividerExclusionSize == currentSize) {
		return;
	}
	_dividerExclusionSize = currentSize;
	_dividerExclusion = QRegion();
	if (_dividers.empty()) {
		return;
	}
	const auto horizontal = isHorizontal();
	const auto from = 0;
	const auto length = horizontal ? width() : height();
	for (const auto &divider : _dividers) {
		const auto dividerValue = horizontal
			? divider.atValue
			: (1. - divider.atValue);
		const auto dividerMid = int(base::SafeRound(
			from + dividerValue * length));
		const auto &s = divider.size;
		_dividerExclusion += horizontal
			? QRect(
				dividerMid - s.width() / 2,
				(height() - s.height()) / 2,
				s.width(),
				s.height())
			: QRect(
				(width() - s.height()) / 2,
				dividerMid - s.width() / 2,
				s.height(),
				s.width());
	}
}

void MediaSlider::setDividerStyle(DividerStyle style) {
	_dividerStyle = style;
	_dividerExclusionSize = QSize();
	update();
}

void MediaSlider::setColorOverrides(ColorOverrides overrides) {
	_overrides = std::move(overrides);
	update();
}

void MediaSlider::paintEvent(QPaintEvent *e) {
	if (_paintDisabled) {
		return;
	}
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);

	p.setPen(Qt::NoPen);
	p.setOpacity(fadeOpacity());

	const auto horizontal = isHorizontal();
	const auto borderWidth = _st.borderWidth;
	const auto borderHalf = borderWidth / 2;
	const auto radius = _st.width / 2;
	const auto disabled = isDisabled();
	const auto over = getCurrentOverFactor();
	const auto seekRect = getSeekRect();

	// invert colors and value for vertical
	const auto value = horizontal
		? getCurrentValue()
		: (1. - getCurrentValue());

	// receivedTill is not supported for vertical
	const auto receivedTill = horizontal
		? getCurrentReceivedTill()
		: value;

	const auto markerFrom = (horizontal ? seekRect.x() : seekRect.y());
	const auto markerLength = horizontal
		? seekRect.width()
		: seekRect.height();
	const auto from = 0;
	const auto length = (horizontal ? width() : height());
	const auto alwaysSeekSize = horizontal
		? _st.seekSize.width()
		: _st.seekSize.height();
	const auto mid = _alwaysDisplayMarker
		? int(base::SafeRound(from
			+ (alwaysSeekSize / 2.)
			+ value * (length - alwaysSeekSize)))
		: int(base::SafeRound(from + value * length));
	const auto till = horizontal
		? std::max(mid, int(base::SafeRound(from + receivedTill * length)))
		: mid;
	const auto end = from + length;
	const auto activeFg = disabled
		? _st.activeFgDisabled
		: _overrides.activeFg
		? QBrush(*_overrides.activeFg)
		: anim::brush(_st.activeFg, _st.activeFgOver, over);
	const auto receivedTillFg = _st.receivedTillFg;
	const auto inactiveFg = disabled
		? _st.inactiveFgDisabled
		: _overrides.inactiveFg
		? QBrush(*_overrides.inactiveFg)
		: anim::brush(_st.inactiveFg, _st.inactiveFgOver, over);
	const auto borderFg = _st.borderFg;
	const auto gapStyle = (_dividerStyle == DividerStyle::Gaps);
	if (gapStyle) {
		rebuildDividerExclusion();
	}
	const auto clip = [&](const QRect &rect) {
		if (!gapStyle || _dividerExclusion.isEmpty()) {
			p.setClipRect(rect);
		} else {
			p.setClipRegion(QRegion(rect) - _dividerExclusion);
		}
	};
	const auto crossSize = horizontal ? height() : width();
	if (anim::ExpressiveEnabled()
		&& horizontal
		&& (borderWidth == 0)
		&& (crossSize >= style::ConvertScale(12))
		&& (length > 0)
		&& property("caelestia_wavy_timeline").toBool()) {
		struct WavyTimelineState {
			float64 ampProgress = 0.0;
			float64 ampVel = 0.0;
			float64 phaseRad = 0.0;
			crl::time lastMs = 0;
			bool initialized = false;
			bool destroyBound = false;
			std::unique_ptr<Ui::Animations::Basic> ticker;
		};
		static base::flat_map<const MediaSlider*, WavyTimelineState> sWavyStates;

		auto &state = sWavyStates[this];
		if (!state.destroyBound) {
			state.destroyBound = true;
			const auto key = this;
			QObject::connect(this, &QObject::destroyed, this, [key] {
				sWavyStates.erase(key);
			});
		}

		const auto now = crl::now();
		const auto playing = property("caelestia_wavy_playing").toBool();
		const auto animDisabled = anim::Disabled();
		const auto wantWave = playing && !isChanging() && !disabled && !animDisabled;
		const auto ampTarget = wantWave ? 1.0 : 0.0;
		if (!state.initialized) {
			state.ampProgress = ampTarget;
			state.ampVel = 0.0;
			state.phaseRad = 0.0;
			state.lastMs = now;
			state.initialized = true;
		} else {
			const auto dtSec = std::clamp<float64>(
				float64(std::max<crl::time>(0, now - state.lastMs)) / 1000.0,
				0.0,
				0.05);
			state.lastMs = now;
			if (animDisabled) {
				state.ampProgress = ampTarget;
				state.ampVel = 0.0;
			} else {
				const auto steps = std::max(1, int(std::ceil(dtSec / 0.008)));
				const auto h = dtSec / float64(steps);
				constexpr auto kStiffness = 300.0;
				constexpr auto kDamping = 26.0;
				for (auto i = 0; i < steps; ++i) {
					const auto accel = kStiffness * (ampTarget - state.ampProgress)
						- kDamping * state.ampVel;
					state.ampVel += accel * h;
					state.ampProgress += state.ampVel * h;
				}
				if (std::abs(ampTarget - state.ampProgress) < 0.002
					&& std::abs(state.ampVel) < 0.01) {
					state.ampProgress = ampTarget;
					state.ampVel = 0.0;
				}
				state.ampProgress = std::clamp<float64>(state.ampProgress, 0.0, 1.35);
			}
			if (state.ampProgress > 0.001 && !animDisabled) {
				constexpr auto kTwoPi = 6.28318530717958647692;
				constexpr auto kCyclesPerSec = 1.35;
				const auto speedScale = std::clamp<float64>(state.ampProgress, 0.0, 1.0);
				state.phaseRad = std::fmod(
					state.phaseRad + dtSec * kCyclesPerSec * kTwoPi * speedScale,
					kTwoPi * 100.0);
			}
		}

		const auto needTick = isVisible()
			&& (fadeOpacity() > 0.001)
			&& !animDisabled
			&& (wantWave
				|| state.ampProgress > 0.002
				|| std::abs(state.ampVel) > 0.01);
		if (needTick) {
			if (!state.ticker) {
				const auto weak = QPointer<QWidget>(this);
				const auto key = this;
				state.ticker = std::make_unique<Ui::Animations::Basic>([weak, key](crl::time) {
					const auto it = sWavyStates.find(key);
					if (!weak || it == sWavyStates.end() || !weak->isVisible() || anim::Disabled()) {
						return false;
					}
					const auto *slider = static_cast<const MediaSlider*>(weak.data());
					if (slider->fadeOpacity() <= 0.001) {
						return false;
					}
					const auto playingNow = weak->property("caelestia_wavy_playing").toBool();
					const auto wantNow = playingNow && !slider->isChanging() && !slider->isDisabled();
					if (!wantNow
						&& it->second.ampProgress <= 0.002
						&& std::abs(it->second.ampVel) <= 0.01) {
						return false;
					}
					weak->update();
					return true;
				});
			}
			if (!state.ticker->animating()) {
				state.ticker->start();
			}
		}

		if (gapStyle) {
			clip(rect());
		}

		const auto centerY = float64(height()) / 2.0;
		const auto strokeW = std::max<float64>(1.5, style::ConvertScaleExact(4.5));
		const auto maxAmp = std::min<float64>(
			style::ConvertScaleExact(3.2),
			std::max<float64>(0.0, (float64(height()) - strokeW) * 0.45));
		const auto amp = maxAmp * std::clamp<float64>(state.ampProgress, 0.0, 1.0);
		const auto wavelength = std::max<float64>(6.0, style::ConvertScaleExact(26.0));
		const auto hoverOrDrag = disabled
			? 0.0
			: std::max<float64>(over, isChanging() ? 1.0 : 0.0);
		const auto markerSizeRatio = disabled
			? 0.0
			: (_alwaysDisplayMarker ? 1.0 : over);
		const auto handleW = style::ConvertScaleExact(4.0 + 1.0 * hoverOrDrag)
			* markerSizeRatio;
		const auto handleH = std::min<float64>(
			float64(height()),
			style::ConvertScaleExact(18.0 + 2.0 * hoverOrDrag))
			* (_alwaysDisplayMarker ? 1.0 : (0.65 + 0.35 * markerSizeRatio));
		const auto halfHandle = handleW / 2.0;
		const auto exactPosition = markerFrom + value * markerLength;
		const auto handleCenter = (length >= handleW)
			? std::clamp<float64>(exactPosition, halfHandle, float64(length) - halfHandle)
			: (float64(length) / 2.0);
		const auto gapFromCenter = (markerSizeRatio > 0.0)
			? std::max<float64>(
				style::ConvertScaleExact(5.0),
				halfHandle + style::ConvertScaleExact(3.0)) * markerSizeRatio
			: 0.0;
		const auto trackStart = std::min<float64>(strokeW / 2.0, float64(length) / 2.0);
		const auto trackEnd = std::max<float64>(trackStart, float64(length) - strokeW / 2.0);
		const auto activeEnd = std::min<float64>(trackEnd, handleCenter - gapFromCenter);
		const auto inactiveStart = std::max<float64>(trackStart, handleCenter + gapFromCenter);

		const auto activeColor = disabled
			? _st.activeFgDisabled->c
			: _overrides.activeFg
			? *_overrides.activeFg
			: _st.activeFg->c;

		if (trackEnd > inactiveStart + 0.5) {
			p.setBrush(Qt::NoBrush);
			p.setPen(QPen(inactiveFg, strokeW, Qt::SolidLine, Qt::RoundCap));
			p.drawLine(QPointF(inactiveStart, centerY), QPointF(trackEnd, centerY));

			if (receivedTill > value) {
				const auto receivedX = std::clamp<float64>(
					markerFrom + receivedTill * markerLength,
					inactiveStart,
					trackEnd);
				if (receivedX > inactiveStart + 0.5) {
					p.setPen(QPen(receivedTillFg, strokeW, Qt::SolidLine, Qt::RoundCap));
					p.drawLine(QPointF(inactiveStart, centerY), QPointF(receivedX, centerY));
				}
			}

			const auto rem = trackEnd - inactiveStart;
			if (rem > strokeW * 0.6) {
				const auto dotFade = std::clamp<float64>(
					(rem - strokeW * 0.6) / std::max<float64>(1.0, strokeW),
					0.0,
					1.0);
				const auto dotDiameter = std::min<float64>(
					style::ConvertScaleExact(4.0),
					strokeW * 0.9);
				const auto dotRadius = dotDiameter / 2.0;
				p.setPen(Qt::NoPen);
				p.setBrush(anim::with_alpha(
					activeColor,
					(disabled ? 0.25 : 0.85) * dotFade));
				p.drawEllipse(QPointF(trackEnd, centerY), dotRadius, dotRadius);
			}
		}

		if (activeEnd > trackStart + 0.5) {
			p.setBrush(Qt::NoBrush);
			p.setPen(QPen(activeFg, strokeW, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
			const auto activeLen = activeEnd - trackStart;
			if (amp <= 0.02 || activeLen <= 1.0) {
				p.drawLine(QPointF(trackStart, centerY), QPointF(activeEnd, centerY));
			} else {
				constexpr auto kTwoPi = 6.28318530717958647692;
				const auto stepPx = std::max<float64>(
					1.5,
					style::ConvertScaleExact(2.0));
				const auto steps = std::clamp(
					int(std::ceil(activeLen / stepPx)),
					8,
					320);
				const auto taperLen = std::max<float64>(
					1.0,
					style::ConvertScaleExact(8.0));
				QPainterPath wavePath;
				wavePath.reserve(steps + 1);
				for (auto i = 0; i <= steps; ++i) {
					const auto t = float64(i) / float64(steps);
					const auto x = trackStart + activeLen * t;
					const auto edgeDist = std::min<float64>(
						x - trackStart,
						activeEnd - x);
					const auto u = std::clamp<float64>(edgeDist / taperLen, 0.0, 1.0);
					const auto taper = u * u * (3.0 - 2.0 * u);
					const auto angle = (x - trackStart) * (kTwoPi / wavelength)
						- state.phaseRad;
					const auto y = centerY + amp * taper * std::sin(angle);
					if (i == 0) {
						wavePath.moveTo(x, y);
					} else {
						wavePath.lineTo(x, y);
					}
				}
				p.drawPath(wavePath);
			}
		}

		if (!gapStyle && !_dividers.empty()) {
			p.setClipRect(rect());
			for (const auto &divider : _dividers) {
				const auto dividerMid = base::SafeRound(
					from + divider.atValue * length);
				const auto &divSize = divider.size;
				const auto dividerRect = QRect(
					dividerMid - divSize.width() / 2,
					(height() - divSize.height()) / 2,
					divSize.width(),
					divSize.height());
				p.setPen(Qt::NoPen);
				p.setBrush((value < divider.atValue) ? inactiveFg : activeFg);
				const auto dividerRadius = divSize.width() / 2.0;
				p.drawRoundedRect(dividerRect, dividerRadius, dividerRadius);
			}
		}

		if (markerSizeRatio > 0.0 && handleW > 0.5 && handleH > 0.5) {
			p.setClipRect(rect());
			const auto seekFg = _overrides.seekFg
				? QBrush(*_overrides.seekFg)
				: activeFg;
			const auto handleRect = QRectF(
				handleCenter - halfHandle,
				centerY - handleH / 2.0,
				handleW,
				handleH);
			p.setPen(Qt::NoPen);
			p.setBrush(seekFg);
			p.drawRoundedRect(handleRect, halfHandle, halfHandle);
		}
		return;
	}
	if (anim::ExpressiveEnabled()
		&& (borderWidth == 0)
		&& (crossSize >= style::ConvertScale(12))
		&& (length > 0)) {
		const auto trackThickness = (crossSize >= style::ConvertScale(24))
			? float64(style::ConvertScale(14))
			: (crossSize >= style::ConvertScale(16))
			? float64(style::ConvertScale(10))
			: std::min(float64(crossSize), float64(style::ConvertScale(8)));
		const auto outerRadius = trackThickness / 2.;
		const auto innerRadius = std::min(
			float64(style::ConvertScale(2)),
			outerRadius);
		const auto trackCrossOffset = (crossSize - trackThickness) / 2.;
		const auto markerSizeRatio = disabled
			? 0.
			: (_alwaysDisplayMarker ? 1. : over);
		const auto handleThicknessBase = isChanging()
			? float64(style::ConvertScale(5))
			: float64(style::ConvertScale(4));
		const auto handleThickness = handleThicknessBase * markerSizeRatio;
		const auto handleLengthBase = std::min(
			float64(crossSize - 2),
			trackThickness * (isChanging() ? 2.4 : 2.1));
		const auto handleLength = _alwaysDisplayMarker
			? handleLengthBase
			: (handleLengthBase * (0.65 + 0.35 * markerSizeRatio));
		const auto gap = float64(style::ConvertScale(4)) * markerSizeRatio;
		const auto halfHandle = handleThickness / 2.;

		const auto exactPosition = markerFrom + value * markerLength;
		const auto handleCenter = (length >= handleThickness)
			? std::clamp(exactPosition, halfHandle, length - halfHandle)
			: (length / 2.);
		const auto trackStart = std::max(0., markerFrom - outerRadius);
		const auto trackEnd = std::min(
			float64(length),
			markerFrom + markerLength + outerRadius);
		const auto makeTrackRect = [&](float64 startPos, float64 endPos) {
			return horizontal
				? QRectF(
					startPos,
					trackCrossOffset,
					endPos - startPos,
					trackThickness)
				: QRectF(
					trackCrossOffset,
					startPos,
					trackThickness,
					endPos - startPos);
		};
		const auto asymmetricRectPath = [](
				const QRectF &box,
				float64 tl,
				float64 tr,
				float64 br,
				float64 bl) {
			const auto scaleX = std::min(
				(tl + tr > 0.) ? (box.width() / (tl + tr)) : 1.,
				(bl + br > 0.) ? (box.width() / (bl + br)) : 1.);
			const auto scaleY = std::min(
				(tl + bl > 0.) ? (box.height() / (tl + bl)) : 1.,
				(tr + br > 0.) ? (box.height() / (tr + br)) : 1.);
			const auto s = std::min({ 1., scaleX, scaleY });
			const auto rtl = tl * s;
			const auto rtr = tr * s;
			const auto rbr = br * s;
			const auto rbl = bl * s;
			auto path = QPainterPath();
			path.moveTo(box.left() + rtl, box.top());
			if (rtr > 0.) {
				path.lineTo(box.right() - rtr, box.top());
				path.arcTo(box.right() - 2. * rtr, box.top(), 2. * rtr, 2. * rtr, 90., -90.);
			} else {
				path.lineTo(box.right(), box.top());
			}
			if (rbr > 0.) {
				path.lineTo(box.right(), box.bottom() - rbr);
				path.arcTo(box.right() - 2. * rbr, box.bottom() - 2. * rbr, 2. * rbr, 2. * rbr, 0., -90.);
			} else {
				path.lineTo(box.right(), box.bottom());
			}
			if (rbl > 0.) {
				path.lineTo(box.left() + rbl, box.bottom());
				path.arcTo(box.left(), box.bottom() - 2. * rbl, 2. * rbl, 2. * rbl, 270., -90.);
			} else {
				path.lineTo(box.left(), box.bottom());
			}
			if (rtl > 0.) {
				path.lineTo(box.left(), box.top() + rtl);
				path.arcTo(box.left(), box.top(), 2. * rtl, 2. * rtl, 180., -90.);
			} else {
				path.lineTo(box.left(), box.top());
			}
			path.closeSubpath();
			return path;
		};
		const auto drawTrackSegment = [&](
				float64 startPos,
				float64 endPos,
				const QBrush &brush,
				bool roundStart,
				bool roundEnd) {
			if (endPos - startPos < 0.5) {
				return;
			}
			const auto box = makeTrackRect(startPos, endPos);
			const auto rStart = roundStart ? outerRadius : innerRadius;
			const auto rEnd = roundEnd ? outerRadius : innerRadius;
			const auto path = horizontal
				? asymmetricRectPath(box, rStart, rEnd, rEnd, rStart)
				: asymmetricRectPath(box, rStart, rStart, rEnd, rEnd);
			p.setPen(Qt::NoPen);
			p.setBrush(brush);
			p.drawPath(path);
		};

		if (gapStyle) {
			clip(rect());
		}

		const auto activeColor = disabled
			? _st.activeFgDisabled->c
			: _overrides.activeFg
			? *_overrides.activeFg
			: _st.activeFg->c;
		const auto drawStopDot = [&](float64 centerX, float64 centerY, float64 alphaScale) {
			const auto dotSize = std::min(
				float64(style::ConvertScale(4)),
				trackThickness * 0.45);
			const auto dotRadius = dotSize / 2.;
			p.setPen(Qt::NoPen);
			p.setBrush(anim::with_alpha(
				activeColor,
				(disabled ? 0.25 : 0.75) * alphaScale));
			p.drawEllipse(QRectF(
				centerX - dotRadius,
				centerY - dotRadius,
				dotSize,
				dotSize));
		};

		if (horizontal) {
			const auto activeEnd = std::min(
				trackEnd,
				handleCenter - halfHandle - gap);
			const auto inactiveStart = std::max(
				trackStart,
				handleCenter + halfHandle + gap);
			if (markerSizeRatio <= 0.) {
				drawTrackSegment(trackStart, trackEnd, inactiveFg, true, true);
				if (receivedTill > value && trackEnd > trackStart) {
					const auto receivedEnd = std::clamp(
						markerFrom + receivedTill * markerLength,
						trackStart,
						trackEnd);
					drawTrackSegment(trackStart, receivedEnd, receivedTillFg, true, true);
				}
				drawTrackSegment(trackStart, activeEnd, activeFg, true, true);
			} else {
				drawTrackSegment(trackStart, activeEnd, activeFg, true, false);
				drawTrackSegment(inactiveStart, trackEnd, inactiveFg, false, true);
				if (receivedTill > value && trackEnd > inactiveStart) {
					const auto receivedEnd = std::clamp(
						markerFrom + receivedTill * markerLength,
						inactiveStart,
						trackEnd);
					drawTrackSegment(inactiveStart, receivedEnd, receivedTillFg, false, true);
				}
			}
			const auto remW = trackEnd - inactiveStart;
			if (remW >= trackThickness * 0.85) {
				const auto fade = std::clamp((remW - trackThickness * 0.85) / trackThickness, 0., 1.);
				drawStopDot(trackEnd - outerRadius, crossSize / 2., fade);
			}
		} else {
			// Vertical orientation maps value 0 to bottom and 1 to top.
			const auto inactiveEnd = std::min(
				trackEnd,
				handleCenter - halfHandle - gap);
			const auto activeStart = std::max(
				trackStart,
				handleCenter + halfHandle + gap);
			if (markerSizeRatio <= 0.) {
				drawTrackSegment(trackStart, trackEnd, inactiveFg, true, true);
				drawTrackSegment(activeStart, trackEnd, activeFg, true, true);
			} else {
				drawTrackSegment(trackStart, inactiveEnd, inactiveFg, true, false);
				drawTrackSegment(activeStart, trackEnd, activeFg, false, true);
			}
			const auto remH = inactiveEnd - trackStart;
			if (remH >= trackThickness * 0.85) {
				const auto fade = std::clamp((remH - trackThickness * 0.85) / trackThickness, 0., 1.);
				drawStopDot(crossSize / 2., trackStart + outerRadius, fade);
			}
		}

		if (!gapStyle && !_dividers.empty()) {
			p.setClipRect(rect());
			for (const auto &divider : _dividers) {
				const auto dividerValue = horizontal
					? divider.atValue
					: (1. - divider.atValue);
				const auto dividerMid = base::SafeRound(from
					+ dividerValue * length);
				const auto &size = divider.size;
				const auto dividerRect = horizontal
					? QRect(
						dividerMid - size.width() / 2,
						(height() - size.height()) / 2,
						size.width(),
						size.height())
					: QRect(
						(width() - size.height()) / 2,
						dividerMid - size.width() / 2,
						size.height(),
						size.width());
				p.setBrush(((value < dividerValue) == horizontal)
					? inactiveFg
					: activeFg);
				const auto dividerRadius = size.width() / 2.;
				p.drawRoundedRect(dividerRect, dividerRadius, dividerRadius);
			}
		}

		if (markerSizeRatio > 0.
			&& handleThickness > 0.5
			&& handleLength > 0.5) {
			p.setClipRect(rect());
			const auto seekFg = _overrides.seekFg
				? QBrush(*_overrides.seekFg)
				: activeFg;
			const auto handleRect = horizontal
				? QRectF(
					handleCenter - halfHandle,
					(height() - handleLength) / 2.,
					handleThickness,
					handleLength)
				: QRectF(
					(width() - handleLength) / 2.,
					handleCenter - halfHandle,
					handleLength,
					handleThickness);
			const auto handleRadius = std::min(
				handleThickness,
				handleLength) / 2.;
			p.setPen(Qt::NoPen);
			p.setBrush(seekFg);
			p.drawRoundedRect(handleRect, handleRadius, handleRadius);
		}
		return;
	}
	if (mid > from) {
		const auto fromClipRect = horizontal
			? QRect(0, 0, mid, height())
			: QRect(0, 0, width(), mid);
		const auto till = std::min(mid + radius, end);
		const auto fromRect = horizontal
			? QRect(
				from + borderHalf,
				(height() - _st.width) / 2 + borderHalf,
				till - from - borderWidth,
				_st.width - borderWidth)
			: QRect(
				(width() - _st.width) / 2 + borderHalf,
				from + borderHalf,
				_st.width - borderWidth,
				till - from - borderWidth);
		clip(fromClipRect);
		if (borderWidth > 0) {
			const auto borderPen = _overrides.activeBorder
				? QPen(*_overrides.activeBorder, borderWidth)
				: QPen(borderFg, borderWidth);
			const auto bgBrush = _overrides.activeBg
				? QBrush(*_overrides.activeBg)
				: (horizontal ? borderFg : inactiveFg);
			p.setPen(borderPen);
			p.setBrush(bgBrush);
		} else {
			p.setPen(Qt::NoPen);
			p.setBrush(horizontal ? activeFg : inactiveFg);
		}
		p.drawRoundedRect(fromRect, radius, radius);
	}
	if (till > mid) {
		Assert(horizontal);
		auto clipRect = QRect(mid, 0, till - mid, height());
		const auto left = std::max(mid - radius, from);
		const auto right = std::min(till + radius, end);
		const auto rect = QRect(
			left,
			(height() - _st.width) / 2,
			right - left,
			_st.width);
		clip(clipRect);
		p.setBrush(receivedTillFg);
		p.drawRoundedRect(rect, radius, radius);
	}
	if (end > till) {
		const auto endClipRect = horizontal
			? QRect(till, 0, width() - till, height())
			: QRect(0, till, width(), height() - till);
		const auto begin = std::max(till - radius, from);
		const auto endRect = horizontal
			? QRect(
				begin + borderHalf,
				(height() - _st.width) / 2 + borderHalf,
				end - begin - borderWidth,
				_st.width - borderWidth)
			: QRect(
				(width() - _st.width) / 2 + borderHalf,
				begin + borderHalf,
				_st.width - borderWidth,
				end - begin - borderWidth);
		clip(endClipRect);
		if (borderWidth > 0) {
			const auto endBorderPen = _overrides.inactiveBorder
				? QPen(*_overrides.inactiveBorder, borderWidth)
				: QPen(borderFg, borderWidth);
			p.setPen(endBorderPen);
		} else {
			p.setPen(Qt::NoPen);
		}
		p.setBrush(horizontal ? inactiveFg : activeFg);
		p.drawRoundedRect(endRect, radius, radius);
	}
	if (!gapStyle && !_dividers.empty()) {
		p.setClipRect(rect());
		for (const auto &divider : _dividers) {
			const auto dividerValue = horizontal
				? divider.atValue
				: (1. - divider.atValue);
			const auto dividerMid = base::SafeRound(from
				+ dividerValue * length);
			const auto &size = divider.size;
			const auto rect = horizontal
				? QRect(
					dividerMid - size.width() / 2,
					(height() - size.height()) / 2,
					size.width(),
					size.height())
				: QRect(
					(width() - size.height()) / 2,
					dividerMid - size.width() / 2,
					size.height(),
					size.width());
			p.setBrush(((value < dividerValue) == horizontal)
				? inactiveFg
				: activeFg);
			const auto dividerRadius = size.width() / 2.;
			p.drawRoundedRect(rect, dividerRadius, dividerRadius);
		}
	}
	const auto markerSizeRatio = disabled
		? 0.
		: (_alwaysDisplayMarker ? 1. : over);
	if (markerSizeRatio > 0) {
		const auto exactPosition = markerFrom + value * markerLength;
		const auto position = int(base::SafeRound(exactPosition))
			- (horizontal
				? (_st.seekSize.width() / 2)
				: (_st.seekSize.height() / 2));
		const auto seekButton = horizontal
			? QRect(
				position,
				(height() - _st.seekSize.height()) / 2,
				_st.seekSize.width(),
				_st.seekSize.height())
			: QRect(
				(width() - _st.seekSize.width()) / 2,
				position,
				_st.seekSize.width(),
				_st.seekSize.height());
		const auto size = horizontal
			? _st.seekSize.width()
			: _st.seekSize.height();
		const auto remove = static_cast<int>(
			((1. - markerSizeRatio) * size) / 2.);
		if (remove * 2 < size) {
			p.setClipRect(rect());
			const auto seekFg = _overrides.seekFg
				? QBrush(*_overrides.seekFg)
				: activeFg;
			if (borderWidth > 0) {
				const auto seekBorderPen = _overrides.seekBorder
					? QPen(*_overrides.seekBorder, borderWidth)
					: QPen(borderFg, borderWidth);
				p.setPen(seekBorderPen);
				p.setBrush(seekFg);
			} else {
				p.setPen(Qt::NoPen);
				p.setBrush(seekFg);
			}
			const auto xshift = horizontal
				? std::max(
					seekButton.x() + seekButton.width() - remove - width(),
					0) + std::min(seekButton.x() + remove, 0)
				: 0;
			const auto yshift = horizontal
				? 0
				: std::max(
					seekButton.y() + seekButton.height() - remove - height(),
					0) + std::min(seekButton.y() + remove, 0);
			auto ellipseRect = (seekButton - Margins(remove)).translated(
				-xshift,
				-yshift);
			if (borderWidth > 0) {
				ellipseRect -= Margins(borderHalf);
			}
			p.drawEllipse(ellipseRect);
		}
	}
}

} // namespace Ui
