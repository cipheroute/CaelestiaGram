/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ui/widgets/level_meter.h"

#include "ui/painter.h"

#include "styles/style_widgets.h"

namespace Ui {

LevelMeter::LevelMeter(QWidget *parent, const style::LevelMeter &st)
: RpWidget(parent)
, _st(st)
, _animation([=](crl::time now) {
	return animationCallback(now);
}) {
}

void LevelMeter::animateTo(float value, crl::time duration) {
	_value.start(value);
	_duration = duration * anim::SlowMultiplier();
	_animation.start();
}

void LevelMeter::stopAnimation() {
	_animation.stop();
}

bool LevelMeter::animationCallback(crl::time now) {
	const auto time = now - _animation.started();
	const auto dt = anim::Disabled()
		? 1.
		: (time / float64(_duration));
	if (dt >= 1.) {
		_value.finish();
	} else {
		_value.update(dt, anim::easeOutCubic);
	}
	repaint();
	return (dt < 1.);
}

void LevelMeter::paintEvent(QPaintEvent* event) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);

	p.setPen(Qt::NoPen);

	const auto value = std::clamp(float(_value.current()), 0.f, 1.f);
	if (anim::ExpressiveEnabled() && width() > 20 && height() > 16) {
		const auto cardRect = QRectF(rect());
		const auto cardR = std::min(
			float64(style::ConvertScale(14)),
			std::min(cardRect.width(), cardRect.height()) / 2.);
		p.setBrush(anim::color(st::boxBg->c, st::windowBgOver->c, 0.48));
		p.drawRoundedRect(cardRect, cardR, cardR);

		const auto padX = float64(style::ConvertScale(14));
		const auto trackH = float64(style::ConvertScale(10));
		const auto trackRect = QRectF(
			padX,
			(cardRect.height() - trackH) / 2.,
			std::max(0., cardRect.width() - 2. * padX),
			trackH);
		const auto trackR = trackH / 2.;
		auto trackBg = _st.inactiveFg->c;
		trackBg.setAlphaF(trackBg.alphaF() * 0.45);
		p.setBrush(trackBg);
		p.drawRoundedRect(trackRect, trackR, trackR);

		if (value > 0.005f && trackRect.width() > 2.) {
			const auto fillW = std::max(
				trackH,
				trackRect.width() * float64(value));
			const auto fillRect = QRectF(
				trackRect.left(),
				trackRect.top(),
				std::min(trackRect.width(), fillW),
				trackH);
			p.setBrush(_st.activeFg);
			p.drawRoundedRect(fillRect, trackR, trackR);
		}
		return;
	}

	const auto activeFg = _st.activeFg;
	const auto inactiveFg = _st.inactiveFg;
	const auto radius = _st.lineWidth / 2;
	const auto r = QRect(0, 0, _st.lineWidth, height());
	p.setBrush(activeFg);
	for (auto i = 0; i < _st.lineCount; ++i) {
		const auto valueAtLine = (float64)(i + 1) / _st.lineCount;
		if (valueAtLine > value) {
			p.setBrush(inactiveFg);
		}
		p.drawRoundedRect(
			r.translated((_st.lineWidth + _st.lineSpacing) * i, 0),
			radius,
			radius);
	}
}

} // namespace Ui
