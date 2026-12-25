/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/event_filter.h"
#include "base/timer.h"
#include "ui/effects/animations.h"
#include "ui/painter.h"
#include "ui/power_saving.h"
#include "ui/rect.h"
#include "ui/rp_widget.h"
#include "ui/text/text_custom_emoji.h"
#include "ui/ui_utility.h"

#include "styles/style_info.h"
#include "styles/style_widgets.h"

#include <QtGui/QPainterPath>
#include <QtGui/QRadialGradient>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace Info::Profile::IosGifts {

inline constexpr auto kMaxPinnedGifts = 6;
inline constexpr auto kMinPatternRadius = 7.;

struct GiftOrbitSlot {
	float64 dxFactor = 0.;
	float64 dyFactor = 0.;
	float64 depthScale = 1.;
	float64 collapseDelay = 0.;
	float64 floatPhase = 0.;
	float64 floatFreqY = 0.9;
	float64 floatFreqX = 0.6;
	int ring = 0;
};

struct GiftOrbitPlacement {
	QPointF center;
	float64 scale = 1.;
	float64 alpha = 1.;
	float64 depthScale = 1.;
};

[[nodiscard]] inline int BaseGiftIconSize() {
	return style::ConvertScale(26);
}

[[nodiscard]] inline int LottieRenderSize() {
	return style::ConvertScale(32);
}

[[nodiscard]] inline int GlowDiameter() {
	return style::ConvertScale(64);
}

[[nodiscard]] inline const std::array<GiftOrbitSlot, kMaxPinnedGifts> &OrbitSlots() {
	static constexpr auto kSlots = std::array<GiftOrbitSlot, kMaxPinnedGifts>{{
		// Inner ring (4 symmetric slots hugging the circular avatar).
		{ -1.64, -0.52, 1.07, 0.00, 0.35, 0.92, 0.61, 0 }, // Inner Left-Upper
		{ +1.64, -0.52, 1.07, 0.14, 1.92, 0.98, 0.67, 0 }, // Inner Right-Upper
		{ -1.78, +0.52, 0.99, 0.46, 3.25, 0.86, 0.58, 0 }, // Inner Left-Lower
		{ +1.78, +0.52, 0.99, 0.60, 4.55, 0.94, 0.64, 0 }, // Inner Right-Lower
		// Outer ring (2 wing slots slightly smaller for radial depth).
		{ -2.62, -0.06, 0.87, 1.15, 2.45, 0.82, 0.54, 1 }, // Outer Left Wing
		{ +2.62, +0.06, 0.87, 1.30, 5.40, 0.88, 0.59, 1 }, // Outer Right Wing
	}};
	return kSlots;
}

[[nodiscard]] inline int SlotForIndex(int index, int totalCount) {
	if (totalCount <= 1) {
		return 1;
	}
	return std::clamp(index, 0, kMaxPinnedGifts - 1);
}

[[nodiscard]] inline const GiftOrbitSlot &OrbitSlotFor(int slotIndex) {
	return OrbitSlots()[std::clamp(slotIndex, 0, kMaxPinnedGifts - 1)];
}

[[nodiscard]] inline GiftOrbitPlacement CalculateGiftOrbit(
		int slotIndex,
		float64 progress,
		const QRect &userpicRect,
		int topBarWidth,
		int leftSafeEdge,
		int rightSafeEdge,
		int titleTopY,
		float64 floatTimeSec = -1.) {
	const auto &slot = OrbitSlotFor(slotIndex);
	const auto acx = userpicRect.x() + userpicRect.width() * 0.5;
	const auto acy = userpicRect.y() + userpicRect.height() * 0.5;
	const auto radius = std::max(userpicRect.width(), 1) * 0.5;
	const auto halfIcon = BaseGiftIconSize() * slot.depthScale * 0.5;

	auto targetX = acx + slot.dxFactor * radius;
	auto targetY = acy + slot.dyFactor * radius;

	// Keep upper-row collectibles safely clear of back/close buttons and
	// outer wings smoothly tucked in when the side profile panel is narrow.
	const auto edgePad = halfIcon + style::ConvertFloatScale(10.);
	const auto buttonBandBottom = style::ConvertFloatScale(48.);
	const auto minX = (targetY < buttonBandBottom)
		? std::max(edgePad, float64(leftSafeEdge) + halfIcon + style::ConvertFloatScale(6.))
		: edgePad;
	const auto maxX = (targetY < buttonBandBottom)
		? std::min(
			float64(topBarWidth) - edgePad,
			float64(rightSafeEdge) - halfIcon - style::ConvertFloatScale(6.))
		: (float64(topBarWidth) - edgePad);

	if (maxX > minX) {
		if (slot.dxFactor < 0.) {
			const auto availLeft = std::max(0., acx - minX);
			const auto desiredLeft = std::abs(slot.dxFactor) * radius;
			if (desiredLeft > availLeft) {
				targetX = acx - availLeft;
			}
		} else {
			const auto availRight = std::max(0., maxX - acx);
			const auto desiredRight = std::abs(slot.dxFactor) * radius;
			if (desiredRight > availRight) {
				targetX = acx + availRight;
			}
		}
		targetX = std::clamp(targetX, minX, maxX);
	}

	// Keep gifts clear of top window edge and display name below avatar.
	const auto minY = halfIcon + style::ConvertFloatScale(6.);
	const auto maxY = std::max(
		minY,
		float64(titleTopY) - halfIcon - style::ConvertFloatScale(6.));
	targetY = std::clamp(targetY, minY, maxY);

	// Guarantee zero overlap with circular avatar + story outline ring.
	const auto minAvatarDist = radius + halfIcon + style::ConvertFloatScale(11.);
	const auto dxFromCenter = targetX - acx;
	const auto dyFromCenter = targetY - acy;
	const auto distFromCenter = std::hypot(dxFromCenter, dyFromCenter);
	if (distFromCenter > 0.001 && distFromCenter < minAvatarDist) {
		const auto push = minAvatarDist / distFromCenter;
		targetX = std::clamp(acx + dxFromCenter * push, minX, std::max(minX, maxX));
		targetY = std::clamp(acy + dyFromCenter * push, minY, maxY);
	}

	// Staggered iOS scroll-collapse: outer ring tucks in first, inner last.
	constexpr auto kDelayFraction = 0.18;
	constexpr auto kMaxDelayFraction = 1.30 * kDelayFraction;
	constexpr auto kIntervalFraction = 1. - kMaxDelayFraction;
	const auto delay = slot.collapseDelay * kDelayFraction;
	const auto collapse = (progress >= 1. - delay)
		? 1.
		: std::clamp(
			(progress - kMaxDelayFraction + delay) / kIntervalFraction,
			0.,
			1.);

	auto pos = QPointF(targetX, targetY);
	auto scale = slot.depthScale;
	if (collapse < 1.) {
		const auto easeX = 1. - std::pow(1. - collapse, 2.2);
		const auto easeY = 1. - std::pow(1. - collapse, 1.8);
		pos = QPointF(
			acx + (targetX - acx) * easeX,
			acy + (targetY - acy) * easeY);
		scale *= (0.42 + 0.58 * collapse);
	}

	// Subtle iOS organic floating/parallax breathing drift when active.
	if (floatTimeSec >= 0. && collapse > 0.05) {
		const auto ampY = style::ConvertFloatScale(2.4) * slot.depthScale * collapse;
		const auto ampX = style::ConvertFloatScale(1.3) * slot.depthScale * collapse;
		const auto driftY = std::sin(
			floatTimeSec * slot.floatFreqY + slot.floatPhase) * ampY;
		const auto driftX = std::cos(
			floatTimeSec * slot.floatFreqX + slot.floatPhase * 1.27) * ampX;
		const auto breathe = 1. + 0.022 * std::sin(
			floatTimeSec * 0.85 + slot.floatPhase + 0.7) * collapse;
		pos += QPointF(driftX, driftY);
		scale *= breathe;
	}

	const auto alpha = std::clamp(
		progress * (0.25 + 0.75 * collapse),
		0.,
		1.);
	return {
		.center = pos,
		.scale = scale,
		.alpha = alpha,
		.depthScale = slot.depthScale,
	};
}

[[nodiscard]] inline QImage CreateGiftSpotlightGlow(
		int diameter,
		QColor centerColor,
		QColor edgeColor) {
	if (diameter <= 0 || !centerColor.isValid()) {
		return QImage();
	}
	const auto effectiveEdge = edgeColor.isValid() ? edgeColor : centerColor;
	const auto ratio = style::DevicePixelRatio();
	auto result = QImage(
		QSize(diameter, diameter) * ratio,
		QImage::Format_ARGB32_Premultiplied);
	result.setDevicePixelRatio(ratio);
	result.fill(Qt::transparent);

	auto p = QPainter(&result);
	auto hq = PainterHighQualityEnabler(p);
	const auto half = diameter * 0.5;
	auto gradient = QRadialGradient(QPointF(half, half), half);
	gradient.setStops({
		{ 0.00, anim::with_alpha(Ui::BlendColors(centerColor, Qt::white, 0.24), 0.56) },
		{ 0.24, anim::with_alpha(centerColor, 0.40) },
		{ 0.54, anim::with_alpha(effectiveEdge, 0.16) },
		{ 0.80, anim::with_alpha(effectiveEdge, 0.035) },
		{ 1.00, anim::with_alpha(effectiveEdge, 0.0) },
	});
	p.setPen(Qt::NoPen);
	p.setBrush(gradient);
	p.drawRect(QRectF(0, 0, diameter, diameter));
	return result;
}

[[nodiscard]] inline QImage CreateIosCoverGradient(
		QSize size,
		QColor centerColor,
		QColor edgeColor,
		QPoint offset) {
	if (size.isEmpty() || !centerColor.isValid() || !edgeColor.isValid()) {
		return QImage();
	}
	const auto ratio = style::DevicePixelRatio();
	auto result = QImage(size * ratio, QImage::Format_ARGB32_Premultiplied);
	result.setDevicePixelRatio(ratio);
	result.fill(Qt::transparent);

	auto p = QPainter(&result);
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);

	const auto center = QPointF(rect::center(QRect(offset, size)));
	const auto mainRadius = std::max(size.width() * 0.55, size.height() * 0.62);
	auto base = QRadialGradient(center, mainRadius);
	base.setStops({
		{ 0.00, Ui::BlendColors(centerColor, Qt::white, 0.06) },
		{ 0.34, centerColor },
		{ 0.78, Ui::BlendColors(centerColor, edgeColor, 0.76) },
		{ 1.00, edgeColor },
	});
	p.setBrush(base);
	p.drawRect(QRect(QPoint(), size));

	// Subtle iOS radial vignette: gentle outer darkening for button/text contrast.
	const auto vigRadius = std::hypot(size.width() * 0.65, size.height() * 0.68);
	auto vignette = QRadialGradient(center, vigRadius);
	vignette.setStops({
		{ 0.00, QColor(0, 0, 0, 0) },
		{ 0.62, QColor(0, 0, 0, 0) },
		{ 0.88, QColor(0, 0, 0, 18) },
		{ 1.00, QColor(0, 0, 0, 38) },
	});
	p.setBrush(vignette);
	p.drawRect(QRect(QPoint(), size));
	return result;
}

struct CoverPatternPoint {
	QPointF basePosition;
	float64 size = 0.;
	float64 startTime = 0.;
	float64 endTime = 0.;
};

[[nodiscard]] inline std::vector<CoverPatternPoint> GenerateIosCoverPattern(
		const QRect &userpicRect) {
	auto points = std::vector<CoverPatternPoint>();
	points.reserve(24);

	const auto aw = float64(userpicRect.width());
	const auto ah = float64(userpicRect.height());
	const auto acx = float64(userpicRect.x()) + aw * 0.5;
	const auto acy = float64(userpicRect.y()) + ah * 0.5;
	const auto r0 = aw * 0.5;

	const auto addRing = [&](
			float64 rx,
			float64 ry,
			std::initializer_list<float64> anglesDeg,
			float64 baseSize,
			float64 startTime,
			float64 endTime) {
		auto idx = 0;
		for (const auto deg : anglesDeg) {
			const auto rad = deg * (M_PI / 180.);
			const auto x = acx + std::cos(rad) * rx;
			const auto y = acy + std::sin(rad) * ry;
			const auto sizeMod = (idx % 2 == 0) ? 1.0 : 0.90;
			const auto stagger = (idx % 3) * 0.03;
			points.push_back({
				.basePosition = QPointF(x, y),
				.size = style::ConvertFloatScale(baseSize * sizeMod),
				.startTime = std::clamp(startTime + stagger, 0., 0.85),
				.endTime = std::clamp(endTime + stagger, 0.25, 0.98),
			});
			++idx;
		}
	};

	// Ring 1: tight inner halo around the circular avatar.
	addRing(
		r0 + style::ConvertFloatScale(30.),
		r0 + style::ConvertFloatScale(25.),
		{ -90., -36., +34., +146., -144. },
		19.5,
		0.00,
		0.38);

	// Ring 2: balanced mid constellation.
	addRing(
		r0 + style::ConvertFloatScale(62.),
		r0 + style::ConvertFloatScale(48.),
		{ -122., -58., -8., +26., +62., +118., +154., -172. },
		17.5,
		0.10,
		0.62);

	// Ring 3: outer radial scatter fading smoothly toward the edges.
	addRing(
		r0 + style::ConvertFloatScale(102.),
		r0 + style::ConvertFloatScale(70.),
		{ -148., -32., -4., +28., +152., -176. },
		15.5,
		0.16,
		0.76);

	// Ring 4: wide-sheet wing accents.
	addRing(
		r0 + style::ConvertFloatScale(142.),
		r0 + style::ConvertFloatScale(78.),
		{ -164., -16., +14., +166. },
		14.0,
		0.20,
		0.84);

	return points;
}

[[nodiscard]] inline float64 ComputePatternPointAlpha(
		const QPointF &pos,
		const QRect &userpicRect,
		float64 progress,
		float64 collapseProgress) {
	const auto aw = std::max(float64(userpicRect.width()), 1.);
	const auto ah = std::max(float64(userpicRect.height()), 1.);
	const auto acx = userpicRect.x() + aw * 0.5;
	const auto acy = userpicRect.y() + ah * 0.5;

	const auto dx = pos.x() - acx;
	const auto dy = (pos.y() - acy) * 1.15;
	const auto dist = std::hypot(dx, dy);

	// Smooth radial alpha fade outward from avatar center.
	const auto innerR = aw * 0.58;
	const auto outerR = aw * 2.55;
	const auto t = std::clamp((dist - innerR) / (outerR - innerR), 0., 1.);
	const auto radialAlpha = std::pow(1. - t, 1.48);

	// Gentle bottom dissolve so title/status/actions stay crisp.
	const auto bottomStart = userpicRect.y() + ah + style::ConvertFloatScale(4.);
	const auto bottomFade = (pos.y() > bottomStart)
		? (1. - std::clamp(
			(pos.y() - bottomStart) / style::ConvertFloatScale(44.),
			0.,
			1.))
		: 1.;

	// Soft top-edge dissolve.
	const auto topFade = (pos.y() < style::ConvertFloatScale(18.))
		? std::clamp(pos.y() / style::ConvertFloatScale(18.), 0.2, 1.)
		: 1.;

	return progress * collapseProgress * radialAlpha * bottomFade * topFade * 0.52;
}

struct CollectiblePillContent {
	QString title;
	QString numberSuffix;
	QColor centerColor;
	QColor edgeColor;
	QColor textColor;
	QImage iconPreview;
	std::unique_ptr<Ui::Text::CustomEmoji> customEmoji;
	bool reserveIconSlot = false;
	bool enableGlare = false;
};

class CollectibleGiftPill final : public Ui::RpWidget {
public:
	explicit CollectibleGiftPill(not_null<QWidget*> parent)
	: RpWidget(parent)
	, _glareTimer([=] { startGlare(); }) {
		setAttribute(Qt::WA_TransparentForMouseEvents);
		hide();
	}

	void setContent(CollectiblePillContent content) {
		_title = std::move(content.title);
		_numberSuffix = std::move(content.numberSuffix);
		if (_numberSuffix.isEmpty()) {
			const auto hashPos = _title.lastIndexOf(u" #"_q);
			if (hashPos > 0) {
				_numberSuffix = _title.mid(hashPos);
				_title = _title.left(hashPos);
			}
		}
		_centerColor = content.centerColor.isValid()
			? content.centerColor
			: st::windowActiveTextFg->c;
		_edgeColor = content.edgeColor.isValid()
			? content.edgeColor
			: _centerColor.darker(120);
		_textColor = content.textColor.isValid()
			? content.textColor
			: QColor(255, 255, 255);
		_customEmoji = std::move(content.customEmoji);
		_reserveIconSlot = content.reserveIconSlot;
		_enableGlare = content.enableGlare;
		setIconPreview(content.iconPreview);
		recomputeMetrics();
		_plateCache = QImage();
		update();
	}

	void setIconPreview(const QImage &frame) {
		const auto hadIcon = hasIcon();
		const auto iconPx = style::ConvertScale(18);
		const auto ratio = style::DevicePixelRatio();
		if (frame.isNull()) {
			_iconPreview = QImage();
			_sourceIconKey = 0;
			if (hadIcon != hasIcon()) {
				recomputeMetrics();
				_plateCache = QImage();
			}
			return;
		}
		if (frame.cacheKey() == _sourceIconKey && !_iconPreview.isNull()) {
			return;
		}
		_sourceIconKey = frame.cacheKey();
		const auto targetPx = QSize(iconPx, iconPx) * ratio;
		_iconPreview = frame.scaled(
			targetPx,
			Qt::KeepAspectRatio,
			Qt::SmoothTransformation);
		_iconPreview.setDevicePixelRatio(ratio);
		if (hadIcon != hasIcon()) {
			recomputeMetrics();
			_plateCache = QImage();
		}
		update();
	}

	void trackWidget(not_null<QWidget*> pointTo) {
		_trackLifetime.destroy();
		auto widget = pointTo.get();
		const auto parent = parentWidget();
		const auto refresh = [=, weak = base::make_weak(pointTo)] {
			const auto strong = weak.get();
			if (!strong || !parent) {
				return;
			}
			pointAt(
				Ui::MapFrom(parent, strong, strong->rect()),
				parent->rect(),
				false);
		};
		refresh();
		while (widget && widget != parent) {
			base::install_event_filter(widget, [=](not_null<QEvent*> e) {
				if (e->type() == QEvent::Resize
					|| e->type() == QEvent::Move
					|| e->type() == QEvent::ZOrderChange) {
					refresh();
					raise();
				}
				return base::EventFilterResult::Continue;
			}, _trackLifetime);
			widget = widget->parentWidget();
		}
	}

	void clearTracking() {
		_trackLifetime.destroy();
	}

	void pointAt(QRect anchor, QRect within, bool preferBelow = false) {
		const auto margin = style::ConvertScale(8);
		const auto gap = style::ConvertScale(3);
		const auto aboveY = anchor.y() - height() - gap + _shadowPad;
		const auto belowY = anchor.y() + anchor.height() + gap - _shadowPad;
		const auto fitsAbove = (aboveY >= within.y() + margin - _shadowPad);
		const auto fitsBelow = (belowY + height() <= within.y() + within.height() - margin + _shadowPad);

		const auto placeBelow = preferBelow
			? (fitsBelow || !fitsAbove)
			: (!fitsAbove && fitsBelow);
		if (_arrowTop != placeBelow) {
			_arrowTop = placeBelow;
			_plateCache = QImage();
		}

		const auto desiredX = anchor.center().x() - width() / 2;
		const auto clampedX = std::clamp(
			desiredX,
			within.x() + margin - _shadowPad,
			std::max(
				within.x() + margin - _shadowPad,
				within.x() + within.width() - width() - margin + _shadowPad));
		const auto targetY = placeBelow ? belowY : aboveY;
		setGeometry(clampedX, targetY, width(), height());

		const auto arrowX = std::clamp(
			anchor.center().x() - x(),
			_shadowPad + _pillSize.height() / 2 + _arrowSize,
			std::max(
				_shadowPad + _pillSize.height() / 2 + _arrowSize,
				width() - _shadowPad - _pillSize.height() / 2 - _arrowSize));
		if (_arrowMiddle != arrowX) {
			_arrowMiddle = arrowX;
			_plateCache = QImage();
			update();
		}
	}

	void setExternalOpacity(float64 opacity) {
		const auto clamped = std::clamp(opacity, 0., 1.);
		if (std::abs(_externalOpacity - clamped) > 0.001) {
			_externalOpacity = clamped;
			update();
		}
	}

	void showAnimated(anim::type animated = anim::type::normal) {
		_hiddenCallback = nullptr;
		raise();
		show();
		if (_shown && !_showAnimation.animating()) {
			update();
			return;
		}
		const auto from = _showAnimation.value(_shown ? 1. : 0.);
		_shown = true;
		if (animated == anim::type::instant || anim::Disabled()) {
			_showAnimation.stop();
			if (_enableGlare) {
				scheduleGlare();
			}
			update();
			return;
		}
		const auto curve = anim::ExpressiveEnabled()
			? anim::transition(anim::expressiveBounce)
			: anim::easeOutBack;
		_showAnimation.start([=] {
			update();
			if (!_showAnimation.animating() && _shown && _enableGlare) {
				scheduleGlare();
			}
		}, from, 1., crl::time(260), curve);
	}

	void hideAnimated(
			anim::type animated = anim::type::normal,
			Fn<void()> onHidden = nullptr) {
		_glareTimer.cancel();
		_glareAnimation.stop();
		_hiddenCallback = std::move(onHidden);
		if (!_shown && !_showAnimation.animating()) {
			hide();
			if (const auto cb = base::take(_hiddenCallback)) {
				cb();
			}
			return;
		}
		const auto from = _showAnimation.value(_shown ? 1. : 0.);
		_shown = false;
		if (animated == anim::type::instant || anim::Disabled()) {
			_showAnimation.stop();
			hide();
			if (const auto cb = base::take(_hiddenCallback)) {
				cb();
			}
			return;
		}
		_showAnimation.start([=] {
			update();
			if (!_showAnimation.animating() && !_shown) {
				hide();
				if (const auto cb = base::take(_hiddenCallback)) {
					cb();
				}
			}
		}, from, 0., crl::time(165), anim::easeOutCubic);
	}

	void finishAnimating() {
		_showAnimation.stop();
		if (!_shown) {
			hide();
		}
	}

	[[nodiscard]] crl::time glaresDuration(int glares) const {
		const auto glareStep = std::max(_glareDuration, crl::time(420));
		return glares * (glareStep + crl::time(1000)) - crl::time(200);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		const auto rawProgress = _showAnimation.value(_shown ? 1. : 0.);
		const auto opacity = std::clamp(rawProgress, 0., 1.) * _externalOpacity;
		if (opacity <= 0.005) {
			return;
		}

		ensurePlateCached();

		auto p = QPainter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setOpacity(opacity);

		// Spring entrance/exit transform (scale + gentle vertical travel).
		const auto scale = _shown
			? (0.86 + 0.14 * rawProgress)
			: (0.91 + 0.09 * std::clamp(rawProgress, 0., 1.));
		const auto slideDir = _arrowTop ? -1. : 1.;
		const auto slideY = (1. - std::clamp(rawProgress, 0., 1.15))
			* style::ConvertFloatScale(5.5)
			* slideDir;
		const auto pivot = QPointF(
			_arrowMiddle > 0 ? float64(_arrowMiddle) : width() * 0.5,
			_arrowTop ? float64(_shadowPad) : float64(height() - _shadowPad));

		p.translate(pivot.x(), pivot.y() + slideY);
		p.scale(scale, scale);
		p.translate(-pivot.x(), -pivot.y());

		p.drawImage(0, 0, _plateCache);

		// Draw live icon preview / collectible custom emoji on the left.
		const auto pillTop = _shadowPad + (_arrowTop ? _arrowSize : 0);
		if (hasIcon()) {
			const auto iconRect = QRect(
				_shadowPad + _padH - style::ConvertScale(2),
				pillTop + (_pillSize.height() - _iconSize) / 2,
				_iconSize,
				_iconSize);
			if (!_iconPreview.isNull()) {
				const auto sz = _iconPreview.size() / _iconPreview.devicePixelRatio();
				const auto drawRect = QRectF(
					iconRect.x() + (iconRect.width() - sz.width()) * 0.5,
					iconRect.y() + (iconRect.height() - sz.height()) * 0.5,
					sz.width(),
					sz.height());
				p.drawImage(drawRect, _iconPreview);
			} else if (_customEmoji && _customEmoji->ready()) {
				const auto emojiSize = st::emojiSize;
				const auto s = float64(_iconSize) / std::max(emojiSize, 1);
				p.save();
				p.translate(iconRect.topLeft());
				p.scale(s, s);
				_customEmoji->paint(p, {
					.textColor = QColor(255, 255, 255),
					.now = crl::now(),
					.paused = anim::Disabled()
						|| PowerSaving::On(PowerSaving::kEmojiStatus),
				});
				p.restore();
			}
		}

		// Subtle animated diagonal glass glare sweep when active.
		if (_glareAnimation.animating()) {
			const auto g = _glareAnimation.value(0.);
			const auto glareW = float64(_pillSize.height()) * 2.2;
			const auto gx = _shadowPad - glareW + (_pillSize.width() + glareW * 2.) * g;
			auto clipPath = buildPillPath();
			p.save();
			p.setClipPath(clipPath);
			auto glare = QLinearGradient(gx, pillTop, gx + glareW, pillTop + _pillSize.height() * 0.45);
			glare.setStops({
				{ 0.0, QColor(255, 255, 255, 0) },
				{ 0.5, QColor(255, 255, 255, 58) },
				{ 1.0, QColor(255, 255, 255, 0) },
			});
			p.setPen(Qt::NoPen);
			p.setBrush(glare);
			p.drawRect(QRectF(_shadowPad, pillTop, _pillSize.width(), _pillSize.height()));
			p.restore();
		}
	}

private:
	[[nodiscard]] bool hasIcon() const {
		return _reserveIconSlot || !_iconPreview.isNull() || (_customEmoji != nullptr);
	}

	void recomputeMetrics() {
		const auto &font = st::infoGiftTooltipFont;
		_iconSize = style::ConvertScale(18);
		_iconGap = style::ConvertScale(5);
		_padH = style::ConvertScale(10);
		_padV = style::ConvertScale(5);
		_arrowSize = style::ConvertScale(5);
		_shadowPad = style::ConvertScale(6);

		const auto titleW = font->width(_title);
		const auto numW = _numberSuffix.isEmpty() ? 0 : font->width(_numberSuffix);
		const auto iconW = hasIcon() ? (_iconSize + _iconGap - style::ConvertScale(2)) : 0;
		const auto contentH = std::max(font->height, hasIcon() ? _iconSize : 0);

		_pillSize = QSize(
			_padH * 2 + iconW + titleW + numW,
			_padV * 2 + contentH);
		_glareDuration = std::clamp(
			crl::time(340 + _pillSize.width()),
			crl::time(380),
			crl::time(720));

		const auto totalW = _pillSize.width() + _shadowPad * 2;
		const auto totalH = _pillSize.height() + _arrowSize + _shadowPad * 2;
		resize(totalW, totalH);
		if (_arrowMiddle <= 0) {
			_arrowMiddle = totalW / 2;
		}
	}

	[[nodiscard]] QPainterPath buildPillPath() const {
		const auto w = float64(_pillSize.width());
		const auto h = float64(_pillSize.height());
		const auto r = h * 0.5;
		const auto ox = float64(_shadowPad);
		const auto oy = float64(_shadowPad + (_arrowTop ? _arrowSize : 0));
		const auto arrow = float64(_arrowSize);
		const auto ax = std::clamp(
			float64(_arrowMiddle),
			ox + r + arrow + 2.,
			std::max(ox + r + arrow + 2., ox + w - r - arrow - 2.));

		auto path = QPainterPath();
		path.moveTo(ox + r, oy);
		if (_arrowTop) {
			path.lineTo(ax - arrow, oy);
			path.quadTo(ax, oy - arrow * 1.15, ax + arrow, oy);
		}
		path.lineTo(ox + w - r, oy);
		path.arcTo(QRectF(ox + w - h, oy, h, h), 90., -180.);
		if (!_arrowTop) {
			path.lineTo(ax + arrow, oy + h);
			path.quadTo(ax, oy + h + arrow * 1.15, ax - arrow, oy + h);
		}
		path.lineTo(ox + r, oy + h);
		path.arcTo(QRectF(ox, oy, h, h), -90., -180.);
		path.closeSubpath();
		return path;
	}

	void ensurePlateCached() {
		const auto ratio = style::DevicePixelRatio();
		const auto targetSize = size() * ratio;
		if (!_plateCache.isNull() && _plateCache.size() == targetSize) {
			return;
		}
		_plateCache = QImage(targetSize, QImage::Format_ARGB32_Premultiplied);
		_plateCache.setDevicePixelRatio(ratio);
		_plateCache.fill(Qt::transparent);

		auto p = QPainter(&_plateCache);
		auto hq = PainterHighQualityEnabler(p);

		const auto pillTop = float64(_shadowPad + (_arrowTop ? _arrowSize : 0));
		const auto path = buildPillPath();

		// Soft ambient drop shadow (3 layered translucent strokes, fast & crisp).
		p.save();
		p.translate(0, style::ConvertFloatScale(1.5));
		for (auto layer = 3; layer >= 1; --layer) {
			const auto spread = style::ConvertFloatScale(layer * 1.3);
			p.setPen(QPen(QColor(0, 0, 0, 14), spread, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
			p.setBrush(Qt::NoBrush);
			p.drawPath(path);
		}
		p.restore();

		// Frosted translucent gradient fill tinted by the gift's backdrop colors.
		auto bgGrad = QLinearGradient(
			_shadowPad,
			pillTop,
			_shadowPad + _pillSize.width(),
			pillTop + _pillSize.height());
		const auto frostedEdge = anim::with_alpha(
			Ui::BlendColors(_edgeColor, Qt::black, 0.14),
			0.86);
		const auto frostedCenter = anim::with_alpha(
			Ui::BlendColors(_centerColor, Qt::white, 0.08),
			0.90);
		bgGrad.setStops({
			{ 0.0, frostedEdge },
			{ 0.5, frostedCenter },
			{ 1.0, frostedEdge },
		});
		p.setPen(Qt::NoPen);
		p.setBrush(bgGrad);
		p.drawPath(path);

		// Frosted top-half specular glass sheen.
		p.save();
		p.setClipPath(path);
		auto sheen = QLinearGradient(0, pillTop, 0, pillTop + _pillSize.height() * 0.55);
		sheen.setStops({
			{ 0.0, QColor(255, 255, 255, 42) },
			{ 1.0, QColor(255, 255, 255, 0) },
		});
		p.setBrush(sheen);
		p.drawRect(QRectF(_shadowPad, pillTop, _pillSize.width(), _pillSize.height() * 0.55));
		p.restore();

		// Delicate luminous glass rim border.
		const auto rimColor = anim::with_alpha(
			Ui::BlendColors(_textColor, Qt::white, 0.55),
			0.48);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(rimColor, style::ConvertFloatScale(1.0)));
		p.drawPath(path);

		// Crisp Title + softly tinted #Number typography.
		const auto &font = st::infoGiftTooltipFont;
		p.setFont(font);
		const auto iconW = hasIcon() ? (_iconSize + _iconGap - style::ConvertScale(2)) : 0;
		const auto textX = _shadowPad + _padH + iconW;
		const auto textY = int(std::round(
			pillTop + (_pillSize.height() - font->height) * 0.5 + font->ascent));

		p.setPen(QColor(255, 255, 255));
		p.drawText(textX, textY, _title);
		if (!_numberSuffix.isEmpty()) {
			const auto titleW = font->width(_title);
			const auto numColor = anim::with_alpha(
				Ui::BlendColors(_textColor, Qt::white, 0.68),
				0.90);
			p.setPen(numColor);
			p.drawText(textX + titleW, textY, _numberSuffix);
		}
	}

	void scheduleGlare() {
		if (!_enableGlare
			|| anim::Disabled()
			|| PowerSaving::On(PowerSaving::kAnimations)) {
			return;
		}
		startGlare();
	}

	void startGlare() {
		if (!_shown
			|| !_enableGlare
			|| anim::Disabled()
			|| PowerSaving::On(PowerSaving::kAnimations)) {
			return;
		}
		_glareAnimation.start([=] {
			update();
			if (!_glareAnimation.animating() && _shown && _enableGlare) {
				_glareTimer.callOnce(crl::time(1000));
			}
		}, 0., 1., _glareDuration, anim::sineInOut);
	}

	QString _title;
	QString _numberSuffix;
	QColor _centerColor;
	QColor _edgeColor;
	QColor _textColor;
	QImage _iconPreview;
	qint64 _sourceIconKey = 0;
	std::unique_ptr<Ui::Text::CustomEmoji> _customEmoji;
	bool _reserveIconSlot = false;
	bool _enableGlare = false;

	QSize _pillSize;
	int _iconSize = 0;
	int _iconGap = 0;
	int _padH = 0;
	int _padV = 0;
	int _arrowSize = 0;
	int _shadowPad = 0;
	int _arrowMiddle = 0;
	bool _arrowTop = false;

	crl::time _glareDuration = crl::time(420);
	base::Timer _glareTimer;
	Ui::Animations::Simple _showAnimation;
	Ui::Animations::Simple _glareAnimation;
	Fn<void()> _hiddenCallback;

	QImage _plateCache;
	bool _shown = false;
	float64 _externalOpacity = 1.;
	rpl::lifetime _trackLifetime;

};

// ============================================================================
// Telegram-iOS 2026 Liquid-Glass 3D Orbiting Gift Drops
// Ported from ProfileOrbit.swift, ProfileGiftSparkles.swift,
// and ProfileGiftDrop.metal in TelegramMessenger/Telegram-iOS.
// ============================================================================

inline constexpr auto kOrbitPi = 3.14159265358979323846;

struct OrbitRingDef {
	float64 radius = 138.;
	float64 tiltDeg = 26.;
	float64 rollDeg = -10.;
	float64 size = 26.;
};

[[nodiscard]] inline const std::array<OrbitRingDef, 3> &OrbitRings() {
	static constexpr auto kRings = std::array<OrbitRingDef, 3>{{
		{ 96.0, 30.0, 14.0, 30.0 },
		{ 138.0, 26.0, -10.0, 26.0 },
		{ 176.0, 22.0, 6.0, 22.0 },
	}};
	return kRings;
}

[[nodiscard]] inline int OrbitRingIndexForGift(int index) {
	static constexpr auto kOrder = std::array<int, 3>{ 1, 0, 2 };
	return kOrder[(index < 0 ? 0 : index) % 3];
}

[[nodiscard]] inline int OrbitLottieRenderSize() {
	return style::ConvertScale(64);
}

[[nodiscard]] inline float64 OrbitCrowdScale(int count) {
	if (count <= 3) {
		return 1.0;
	}
	return std::max(0.5, 0.92 - 0.06 * float64(count - 4));
}

[[nodiscard]] inline QPointF OrbitTether(const QPointF &v) {
	const auto len = std::hypot(v.x(), v.y());
	if (len <= 0.01) {
		return {};
	}
	const auto k = (len - 55.0 * std::tanh(len / 110.0)) / len;
	return QPointF(v.x() * k, v.y() * k);
}

struct OrbitPoint3D {
	float64 x = 0.;
	float64 y = 0.;
	float64 z = 0.;

	[[nodiscard]] QPointF flat() const {
		return QPointF(x, y);
	}
	[[nodiscard]] float64 length() const {
		return std::sqrt(x * x + y * y + z * z);
	}
	[[nodiscard]] OrbitPoint3D operator+(const OrbitPoint3D &o) const {
		return { x + o.x, y + o.y, z + o.z };
	}
	[[nodiscard]] OrbitPoint3D operator-(const OrbitPoint3D &o) const {
		return { x - o.x, y - o.y, z - o.z };
	}
	[[nodiscard]] OrbitPoint3D operator*(float64 k) const {
		return { x * k, y * k, z * k };
	}
};

[[nodiscard]] inline OrbitPoint3D OrbitRingPoint(
		const OrbitRingDef &ring,
		float64 angle,
		const QPointF &center,
		float64 scale) {
	const auto t = ring.tiltDeg * kOrbitPi / 180.0;
	const auto r = ring.rollDeg * kOrbitPi / 180.0;
	const auto rad = ring.radius * scale;
	const auto x = std::cos(angle) * rad;
	const auto y = std::sin(angle) * rad * std::sin(t);
	const auto z = std::sin(angle) * rad * std::cos(t);
	return OrbitPoint3D{
		center.x() + (x * std::cos(r) - y * std::sin(r)),
		center.y() + (x * std::sin(r) + y * std::cos(r)),
		z,
	};
}

[[nodiscard]] inline QPointF OrbitRingTangent(
		const OrbitRingDef &ring,
		float64 angle,
		const QPointF &center,
		float64 scale) {
	const auto ahead = OrbitRingPoint(ring, angle + 0.001, center, scale);
	const auto behind = OrbitRingPoint(ring, angle - 0.001, center, scale);
	return QPointF((ahead.x - behind.x) / 0.002, (ahead.y - behind.y) / 0.002);
}

struct DropSparkleStar {
	QPointF position;
	QPointF velocity;
	float64 size = 0.14;
	float64 phase = 0.;
	float64 rate = 1.6;
	float64 tilt = 0.;
	float64 spin = 0.25;
	float64 weight = 1.0;
	bool front = false;
	bool keep = false;
};

struct DropSparkles {
	std::vector<DropSparkleStar> stars;
	float64 stir = 0.;

	void init(uint64 seed) {
		stars.clear();
		constexpr auto kCount = 8;
		stars.reserve(kCount);
		auto s = seed ^ 0x9E3779B97F4A7C15ULL;
		const auto nextRand = [&] {
			s ^= s >> 12;
			s ^= s << 25;
			s ^= s >> 27;
			const auto v = s * 2685821657736338717ULL;
			return float64(v & 0xFFFFFFULL) / float64(0x1000000ULL);
		};
		for (auto i = 0; i < kCount; ++i) {
			const auto ang = (float64(i) / float64(kCount)) * 2.0 * kOrbitPi
				+ (nextRand() - 0.5) * 0.45;
			const auto dist = 0.44 + nextRand() * 0.36;
			auto star = DropSparkleStar();
			star.position = QPointF(std::cos(ang) * dist, std::sin(ang) * dist);
			star.size = 0.13 + nextRand() * 0.09;
			star.phase = nextRand() * 2.0 * kOrbitPi;
			star.rate = 1.15 + nextRand() * 1.4;
			star.tilt = nextRand() * kOrbitPi;
			star.spin = (nextRand() - 0.5) * 0.7;
			star.weight = 0.7 + nextRand() * 0.6;
			star.front = (i % 2 == 1);
			star.keep = (i < 4);
			stars.push_back(star);
		}
	}

	void step(float64 dt, const QPointF &push, float64 stirInput, float64 grow) {
		const auto clampedDt = std::clamp(dt, 0.0, 1.0 / 30.0);
		stir += (std::clamp(stirInput, 0.0, 1.0) - stir)
			* (1.0 - std::exp(-clampedDt / 0.18));
		const auto big = std::clamp(grow, 0.0, 1.0);
		const auto reach = 0.34 + 0.18 * big;
		auto spread = std::vector<QPointF>(stars.size(), QPointF());
		for (auto i = 0; i < int(stars.size()); ++i) {
			if (!stars[i].keep && big >= 0.5) {
				continue;
			}
			for (auto j = i + 1; j < int(stars.size()); ++j) {
				if (!stars[j].keep && big >= 0.5) {
					continue;
				}
				const auto dx = stars[i].position.x() - stars[j].position.x();
				const auto dy = stars[i].position.y() - stars[j].position.y();
				const auto d = std::max(std::hypot(dx, dy), 0.001);
				if (d >= reach) {
					continue;
				}
				const auto f = (reach - d) / reach * 2.4;
				spread[i] += QPointF(dx / d * f, dy / d * f);
				spread[j] -= QPointF(dx / d * f, dy / d * f);
			}
		}
		constexpr auto kWall = 0.80;
		for (auto i = 0; i < int(stars.size()); ++i) {
			auto &star = stars[i];
			const auto px = star.position.x();
			const auto py = star.position.y();
			const auto r = std::hypot(px, py);
			const auto swirl = 0.08 + 0.9 * stir;
			auto flowX = -py * swirl;
			auto flowY = px * swirl;
			if (stir > 0.02) {
				const auto eddy = std::sin(px * 5.0 + star.phase * 3.0)
					* std::cos(py * 4.0 - star.phase);
				flowX += eddy * 1.2 * stir;
				flowY += std::cos(px * 4.0 + star.phase) * 1.2 * stir;
			}
			const auto drag = 3.0 - 1.8 * stir;
			auto ax = push.x() * star.weight
				+ (flowX - star.velocity.x()) * drag + spread[i].x();
			auto ay = push.y() * star.weight
				+ (flowY - star.velocity.y()) * drag + spread[i].y()
				+ 0.03 * star.weight * (1.0 - stir);
			const auto gift = 0.36 + 0.06 * big;
			if (r < gift && r > 0.001) {
				ax += px / r * (gift - r) * 6.0;
				ay += py / r * (gift - r) * 6.0;
			}
			if (r > kWall) {
				const auto over = r - kWall;
				ax -= px / r * over * 90.0;
				ay -= py / r * over * 90.0;
			}
			star.velocity += QPointF(ax * clampedDt, ay * clampedDt);
			const auto spd = std::hypot(star.velocity.x(), star.velocity.y());
			if (spd > 5.0) {
				star.velocity *= 5.0 / spd;
			}
			star.position += star.velocity * clampedDt;
			const auto out = std::hypot(star.position.x(), star.position.y());
			if (out > 0.88) {
				star.position *= 0.88 / out;
			}
		}
	}
};

struct OrbitSatellite {
	int index = 0;
	int ringIndex = 0;
	float64 angle = 0.;
	float64 speed = 0.35;
	OrbitPoint3D offset;
	OrbitPoint3D offsetVelocity;
	float64 grow = 0.;
	float64 growVelocity = 0.;
	QPointF pull;
	QPointF pullVelocity;
	QPointF velocity;
	QPointF lastPosition;
	bool hasLastPosition = false;
	QPointF squash;
	float64 presence = 0.;
	float64 presenceVelocity = 0.;
	OrbitPoint3D position;
	float64 radius = 24.;
	float64 dim = 0.;
	bool held = false;
	bool hovered = false;
	bool launched = false;
	DropSparkles sparkles;
};

struct OrbitDropSnapshot {
	int index = 0;
	QPointF center;
	float64 z = 0.;
	float64 radius = 24.;
	QPointF pull;
	QPointF squash;
	float64 grow = 0.;
	float64 dim = 0.;
	float64 presence = 1.;
	bool held = false;
	bool isFront = true;
};

class OrbitSimulation final {
public:
	static constexpr auto kCruise = 0.35;
	static constexpr auto kMaxSpeed = 8.0;
	static constexpr auto kReach = 1.18;

	void syncCount(int count, uint64 seedBase) {
		if (count <= 0) {
			_satellites.clear();
			_heldIndex = -1;
			_spinning = false;
			return;
		}
		if (int(_satellites.size()) == count) {
			return;
		}
		_satellites.clear();
		_satellites.reserve(count);
		constexpr auto kBaseAngle = 0.6;
		for (auto i = 0; i < count; ++i) {
			auto sat = OrbitSatellite();
			sat.index = i;
			sat.ringIndex = OrbitRingIndexForGift(i);
			if (i >= 3) {
				sat.angle = _satellites[i - 3].angle + kOrbitPi;
			} else {
				sat.angle = kBaseAngle + (2.0 * kOrbitPi / 3.0) * float64(i % 3);
			}
			sat.speed = kCruise * _direction;
			sat.presence = 0.0;
			sat.sparkles.init(seedBase ^ (uint64(i + 1) * 0xBF58476D1CE4E5B9ULL));
			_satellites.push_back(std::move(sat));
		}
		_heldIndex = -1;
		_spinning = false;
	}

	void setPresenceInstant(float64 value) {
		for (auto &s : _satellites) {
			s.presence = value;
			s.presenceVelocity = 0.;
		}
	}

	void setHovered(int index) {
		for (auto &s : _satellites) {
			s.hovered = (s.index == index);
		}
	}

	[[nodiscard]] int hitTest(
			const QPointF &point,
			const QPointF &center,
			float64 avatarRadius) const {
		const auto onAvatar = std::hypot(
			point.x() - center.x(),
			point.y() - center.y()) < avatarRadius;
		auto bestIdx = -1;
		auto bestZ = -1e9;
		for (const auto &s : _satellites) {
			if (s.presence <= 0.45) {
				continue;
			}
			if (onAvatar && s.position.z < 0.0 && !s.held) {
				continue;
			}
			const auto dist = std::hypot(
				point.x() - s.position.x,
				point.y() - s.position.y);
			if (dist <= std::max(s.radius * kReach, 18.0)
				&& s.position.z > bestZ) {
				bestZ = s.position.z;
				bestIdx = s.index;
			}
		}
		return bestIdx;
	}

	[[nodiscard]] bool beginPress(
			const QPointF &point,
			const QPointF &center,
			float64 avatarRadius) {
		_pressPoint = point;
		_lastDragPoint = point;
		_dragged = false;
		_pressedHitIndex = hitTest(point, center, avatarRadius);
		return (_pressedHitIndex >= 0);
	}

	[[nodiscard]] bool isInteracting() const {
		return (_heldIndex >= 0) || _spinning;
	}

	[[nodiscard]] bool isDraggingDrop() const {
		return (_heldIndex >= 0);
	}

	[[nodiscard]] int heldIndex() const {
		return _heldIndex;
	}

	[[nodiscard]] bool updateDrag(
			const QPointF &point,
			const QPointF &center,
			float64 orbitScale) {
		const auto moved = std::hypot(
			point.x() - _pressPoint.x(),
			point.y() - _pressPoint.y());
		if (!_dragged && moved > 5.0) {
			_dragged = true;
			if (_pressedHitIndex >= 0
				&& _pressedHitIndex < int(_satellites.size())) {
				_heldIndex = _pressedHitIndex;
				_satellites[_heldIndex].held = true;
				_holdOrigin = _satellites[_heldIndex].position.flat();
			} else {
				_spinning = true;
			}
		}
		if (!_dragged) {
			return false;
		}
		if (_heldIndex >= 0 && _heldIndex < int(_satellites.size())) {
			_dragTranslation = point - _pressPoint;
			return true;
		}
		if (_spinning) {
			const auto dx = point.x() - _lastDragPoint.x();
			const auto ref = std::max(138.0 * orbitScale, 40.0);
			const auto deltaAngle = -dx / ref * 1.35;
			_spinVelocity = std::clamp(deltaAngle * 42.0, -kMaxSpeed, kMaxSpeed);
			if (std::abs(_spinVelocity) > 0.25) {
				_direction = (_spinVelocity >= 0.0) ? 1.0 : -1.0;
			}
			for (auto &s : _satellites) {
				s.angle += deltaAngle;
				s.speed = _spinVelocity;
			}
			_lastDragPoint = point;
			return true;
		}
		return false;
	}

	// Returns clicked gift index if this was a short tap (not a drag), else -1.
	int endPress() {
		const auto wasDrag = _dragged;
		const auto clicked = wasDrag ? -1 : _pressedHitIndex;
		if (_heldIndex >= 0 && _heldIndex < int(_satellites.size())) {
			auto &s = _satellites[_heldIndex];
			s.held = false;
			if (wasDrag) {
				s.launched = true;
				s.offsetVelocity = OrbitPoint3D{
					s.velocity.x() * 0.55,
					s.velocity.y() * 0.55,
					0.0,
				};
			}
		}
		_heldIndex = -1;
		_pressedHitIndex = -1;
		_spinning = false;
		_dragged = false;
		_dragTranslation = {};
		return clicked;
	}

	void step(
			float64 rawDt,
			const QPointF &center,
			float64 avatarRadius,
			const QRectF &bounds,
			float64 orbitScale,
			bool reduceMotion,
			float64 appearanceProgress) {
		if (_satellites.empty()) {
			return;
		}
		const auto dt = std::clamp(rawDt, 0.0, 1.0 / 30.0);
		const auto crowd = OrbitCrowdScale(int(_satellites.size()));
		const auto cruise = reduceMotion ? 0.0 : kCruise;

		// Compute formation lag per ring.
		auto lag = std::vector<float64>(_satellites.size(), 0.0);
		for (auto r = 0; r < 3; ++r) {
			auto ringIndices = std::vector<int>();
			for (auto i = 0; i < int(_satellites.size()); ++i) {
				if (_satellites[i].ringIndex == r) {
					ringIndices.push_back(i);
				}
			}
			const auto n = int(ringIndices.size());
			if (n <= 1) {
				continue;
			}
			const auto base = _satellites[ringIndices[0]].angle;
			for (auto k = 1; k < n; ++k) {
				const auto idx = ringIndices[k];
				const auto desired = base + (2.0 * kOrbitPi * k) / float64(n);
				auto diff = std::fmod(_satellites[idx].angle - desired, 2.0 * kOrbitPi);
				if (diff > kOrbitPi) {
					diff -= 2.0 * kOrbitPi;
				} else if (diff < -kOrbitPi) {
					diff += 2.0 * kOrbitPi;
				}
				lag[idx] = diff;
			}
		}

		const auto &rings = OrbitRings();
		for (auto i = 0; i < int(_satellites.size()); ++i) {
			auto &s = _satellites[i];
			const auto &ring = rings[s.ringIndex];
			if (!s.held) {
				if (!_spinning) {
					const auto corr = std::clamp(-0.6 * lag[i], -0.55, 0.55);
					const auto targetSpd = cruise * _direction
						* (1.0 + corr * (cruise > 0.0 ? 1.0 : 0.0));
					s.speed += (targetSpd - s.speed) * (1.0 - std::exp(-dt / 0.9));
				}
				s.speed = std::clamp(s.speed, -kMaxSpeed, kMaxSpeed);
				s.angle += s.speed * dt;
			}

			// Grow spring (held grows ~2.1x, hover lifts subtly to ~1.18x).
			const auto growTarget = s.held ? 1.0 : (s.hovered ? 0.16 : 0.0);
			const auto growDamp = reduceMotion ? (2.0 * std::sqrt(200.0)) : 15.0;
			s.growVelocity += (200.0 * (growTarget - s.grow)
				- growDamp * s.growVelocity) * dt;
			s.grow += s.growVelocity * dt;
			const auto lift = std::clamp(s.grow, 0.0, 1.0);

			// Presence spring.
			const auto pTarget = std::clamp(appearanceProgress, 0.0, 1.0);
			const auto pK = 190.0;
			const auto pC = reduceMotion ? (2.0 * std::sqrt(pK)) : 14.0;
			s.presenceVelocity += (pK * (pTarget - s.presence)
				- pC * s.presenceVelocity) * dt;
			s.presence += s.presenceVelocity * dt;
			if (pTarget <= 0.001) {
				s.presence = std::max(s.presence, 0.0);
			}

			const auto home = OrbitRingPoint(ring, s.angle, center, orbitScale);
			auto offsetTarget = OrbitPoint3D();
			if (s.held) {
				const auto tether = OrbitTether(_dragTranslation);
				const auto raw = _holdOrigin + _dragTranslation * 0.48 + tether * 0.52;
				const auto margin = s.radius * 0.6 + 6.0;
				const auto clampedX = std::clamp(
					raw.x(),
					bounds.left() + margin,
					std::max(bounds.left() + margin, bounds.right() - margin));
				const auto clampedY = std::clamp(
					raw.y(),
					bounds.top() + margin,
					std::max(bounds.top() + margin, bounds.bottom() - margin));
				offsetTarget = OrbitPoint3D{
					clampedX - home.x,
					clampedY - home.y,
					std::max(0.0, 48.0 - home.z),
				};
			}
			const auto k = s.held ? 260.0 : 90.0;
			const auto c = reduceMotion
				? (2.0 * std::sqrt(k))
				: (s.held ? 26.0 : 9.0);
			s.offsetVelocity = s.offsetVelocity
				+ (offsetTarget - s.offset) * (k * dt)
				- s.offsetVelocity * (c * dt);
			s.offset = s.offset + s.offsetVelocity * dt;
			s.position = home + s.offset;

			if (s.launched && s.offset.length() < 3.0 && s.offsetVelocity.length() < 30.0) {
				s.launched = false;
			}

			const auto ringRad = std::max(ring.radius * orbitScale, 1.0);
			const auto depth = home.z / ringRad;
			const auto perspective = 1.0 + 0.32 * depth * (1.0 - lift);
			const auto baseR = ring.size * std::clamp(orbitScale * 1.08, 0.72, 1.05);
			s.radius = baseR * crowd * (1.0 + 1.08 * lift) * perspective
				* std::max(s.presence, 0.0);
			s.dim = (s.position.z < 0.0 && !s.held)
				? std::clamp((-s.position.z / ringRad) * 0.28, 0.0, 0.28)
				: 0.0;
		}

		// Strike / bounce for launched drops.
		if (dt > 0.0) {
			auto dents = std::vector<QPointF>(_satellites.size(), QPointF());
			for (auto a = 0; a < int(_satellites.size()); ++a) {
				auto &sa = _satellites[a];
				if (!sa.launched || sa.held) {
					continue;
				}
				for (auto b = 0; b < int(_satellites.size()); ++b) {
					if (a == b || _satellites[b].held) {
						continue;
					}
					auto &sb = _satellites[b];
					const auto gap = sa.radius + sb.radius + 4.0;
					const auto depth = 1.0 - std::min(
						std::abs(sa.position.z - sb.position.z) / (gap * 1.5),
						1.0);
					if (depth <= 0.0) {
						continue;
					}
					auto dx = sb.position.x - sa.position.x;
					auto dy = sb.position.y - sa.position.y;
					auto dist = std::hypot(dx, dy);
					if (dist < 0.01) {
						dx = 1.0;
						dy = 0.0;
						dist = 0.01;
					}
					const auto overlap = gap - dist;
					if (overlap <= 0.0) {
						continue;
					}
					const auto nx = dx / dist;
					const auto ny = dy / dist;
					const auto rvx = sb.offsetVelocity.x - sa.offsetVelocity.x;
					const auto rvy = sb.offsetVelocity.y - sa.offsetVelocity.y;
					const auto closing = rvx * nx + rvy * ny;
					const auto force = (260.0 * overlap - 40.0 * std::min(closing, 0.0)) * depth;
					pushSatellite(sa, QPointF(-nx * force * 0.5, -ny * force * 0.5), center, orbitScale, dt);
					pushSatellite(sb, QPointF(nx * force * 0.5, ny * force * 0.5), center, orbitScale, dt);
					const auto dent = std::min(overlap / std::max(std::min(sa.radius, sb.radius), 1.0), 0.3);
					dents[a] += QPointF(nx * dent, ny * dent);
					dents[b] -= QPointF(nx * dent, ny * dent);
				}
				if (std::abs(sa.position.z) < avatarRadius) {
					const auto dx = sa.position.x - center.x();
					const auto dy = sa.position.y - center.y();
					const auto dist = std::max(std::hypot(dx, dy), 0.01);
					const auto overlap = avatarRadius + sa.radius * 0.7 - dist;
					if (overlap > 0.0) {
						const auto nx = dx / dist;
						const auto ny = dy / dist;
						const auto closing = sa.offsetVelocity.x * nx + sa.offsetVelocity.y * ny;
						const auto force = 260.0 * overlap - 40.0 * std::min(closing, 0.0);
						pushSatellite(sa, QPointF(nx * force, ny * force), center, orbitScale, dt);
					}
				}
			}
			for (auto i = 0; i < int(_satellites.size()); ++i) {
				auto &s = _satellites[i];
				const auto ks = 1.0 - std::exp(-dt / 0.08);
				s.squash += (dents[i] - s.squash) * ks;
			}
		}

		// Velocity, jelly pull lag, and snow-globe sparkles.
		for (auto &s : _satellites) {
			const auto pos = s.position.flat();
			if (s.hasLastPosition && dt > 0.0) {
				const auto raw = (pos - s.lastPosition) / dt;
				const auto kv = 1.0 - std::exp(-dt / 0.05);
				s.velocity += (raw - s.velocity) * kv;
			}
			s.lastPosition = pos;
			s.hasLastPosition = true;

			const auto pullTarget = s.held
				? QPointF(
					std::clamp(-s.velocity.x() * 0.025, -s.radius * 0.5, s.radius * 0.5),
					std::clamp(-s.velocity.y() * 0.025, -s.radius * 0.5, s.radius * 0.5))
				: QPointF(
					std::clamp(-s.velocity.x() * 0.012, -s.radius * 0.28, s.radius * 0.28),
					std::clamp(-s.velocity.y() * 0.012, -s.radius * 0.28, s.radius * 0.28));
			const auto pk = 160.0;
			const auto pc = reduceMotion ? (2.0 * std::sqrt(pk)) : 14.0;
			s.pullVelocity += (pullTarget - s.pull) * (pk * dt) - s.pullVelocity * (pc * dt);
			s.pull += s.pullVelocity * dt;

			const auto push = QPointF(
				std::clamp(-s.velocity.x() * 0.015, -4.0, 4.0),
				std::clamp(-s.velocity.y() * 0.015, -4.0, 4.0));
			const auto stirInput = std::clamp(
				std::hypot(s.velocity.x(), s.velocity.y()) / 260.0
					+ (s.held ? 0.35 : 0.0),
				0.0,
				1.0);
			if (!reduceMotion) {
				s.sparkles.step(dt, push, stirInput, s.grow);
			}
		}
	}

	[[nodiscard]] std::vector<OrbitDropSnapshot> snapshots() const {
		auto out = std::vector<OrbitDropSnapshot>();
		out.reserve(_satellites.size());
		for (const auto &s : _satellites) {
			if (s.presence <= 0.01 || s.radius <= 0.5) {
				continue;
			}
			const auto z = s.held ? 500.0 : s.position.z;
			out.push_back(OrbitDropSnapshot{
				.index = s.index,
				.center = s.position.flat(),
				.z = z,
				.radius = s.radius,
				.pull = s.pull,
				.squash = s.squash,
				.grow = s.grow,
				.dim = s.dim,
				.presence = std::clamp(s.presence, 0.0, 1.0),
				.held = s.held,
				.isFront = (z >= 0.0) || s.held,
			});
		}
		std::sort(out.begin(), out.end(), [](const auto &a, const auto &b) {
			return a.z < b.z;
		});
		return out;
	}

	[[nodiscard]] const DropSparkles *sparklesFor(int index) const {
		if (index < 0 || index >= int(_satellites.size())) {
			return nullptr;
		}
		return &_satellites[index].sparkles;
	}

	[[nodiscard]] QRect paintBounds(
			const QPointF &center,
			float64 orbitScale) const {
		const auto maxR = 176.0 * orbitScale + 64.0;
		const auto maxY = 176.0 * orbitScale * 0.55 + 72.0;
		return QRect(
			int(std::floor(center.x() - maxR)),
			int(std::floor(center.y() - maxY)),
			int(std::ceil(maxR * 2.0)),
			int(std::ceil(maxY * 2.0)));
	}

private:
	static void pushSatellite(
			OrbitSatellite &s,
			const QPointF &force,
			const QPointF &center,
			float64 orbitScale,
			float64 dt) {
		const auto &ring = OrbitRings()[s.ringIndex];
		const auto tang = OrbitRingTangent(ring, s.angle, center, orbitScale);
		const auto len = std::max(std::hypot(tang.x(), tang.y()), 1.0);
		const auto tx = tang.x() / len;
		const auto ty = tang.y() / len;
		const auto along = force.x() * tx + force.y() * ty;
		s.speed += (along / len * 0.5) * dt;
		const auto ax = force.x() - tx * along * 0.5;
		const auto ay = force.y() - ty * along * 0.5;
		s.offsetVelocity = s.offsetVelocity + OrbitPoint3D{ ax, ay, 0.0 } * dt;
	}

	std::vector<OrbitSatellite> _satellites;
	QPointF _pressPoint;
	QPointF _lastDragPoint;
	QPointF _holdOrigin;
	QPointF _dragTranslation;
	float64 _direction = 1.0;
	float64 _spinVelocity = 0.0;
	int _pressedHitIndex = -1;
	int _heldIndex = -1;
	bool _dragged = false;
	bool _spinning = false;
};

[[nodiscard]] inline QPainterPath BuildLiquidDropPath(
		const QPointF &center,
		float64 radius,
		float64 flow,
		float64 wobble,
		const QPointF &pull,
		const QPointF &squash) {
	constexpr auto kSamples = 40;
	const auto pullLen = std::hypot(pull.x(), pull.y());
	const auto wayX = (pullLen > 0.01) ? (pull.x() / pullLen) : 1.0;
	const auto wayY = (pullLen > 0.01) ? (pull.y() / pullLen) : 0.0;
	const auto sideX = -wayY;
	const auto sideY = wayX;
	const auto stretch = std::min(pullLen / std::max(radius, 1.0), 0.72);
	const auto along = 1.0 + 0.65 * stretch;
	const auto across = 1.0 - 0.16 * stretch;
	const auto dentLen = std::hypot(squash.x(), squash.y());
	const auto dentX = (dentLen > 0.001) ? (squash.x() / dentLen) : 0.0;
	const auto dentY = (dentLen > 0.001) ? (squash.y() / dentLen) : 0.0;

	auto pts = std::array<QPointF, kSamples>();
	for (auto i = 0; i < kSamples; ++i) {
		const auto a = (float64(i) / float64(kSamples)) * 2.0 * kOrbitPi;
		const auto k = 0.050 * std::sin(2.0 * a + 0.90 * flow)
			+ 0.032 * std::sin(3.0 * a - 1.30 * flow + 1.0)
			+ 0.008 * std::sin(4.0 * a + 1.70 * flow + 2.0);
		const auto rEdge = radius * (1.0 + wobble * k);
		auto px = std::cos(a) * rEdge;
		auto py = std::sin(a) * rEdge;
		auto u = px * wayX + py * wayY;
		auto v = px * sideX + py * sideY;
		u *= along;
		v *= across;
		px = u * wayX + v * sideX;
		py = u * wayY + v * sideY;
		if (dentLen > 0.001) {
			const auto bumpAlong = (px * dentX + py * dentY) / std::max(radius, 1.0);
			const auto t = std::clamp((bumpAlong - 0.2) / 0.8, 0.0, 1.0);
			const auto bump = t * t * (3.0 - 2.0 * t);
			px += -dentX * radius * dentLen * 0.55 * bump;
			py += -dentY * radius * dentLen * 0.55 * bump;
		}
		pts[i] = QPointF(center.x() + px, center.y() + py);
	}

	auto path = QPainterPath();
	const auto firstMid = (pts[kSamples - 1] + pts[0]) * 0.5;
	path.moveTo(firstMid);
	for (auto i = 0; i < kSamples; ++i) {
		const auto &curr = pts[i];
		const auto &next = pts[(i + 1) % kSamples];
		path.quadTo(curr, (curr + next) * 0.5);
	}
	path.closeSubpath();
	return path;
}

inline void PaintSparkleStar(
		QPainter &p,
		const QPointF &pos,
		float64 size,
		float64 angle,
		const QColor &tint,
		float64 alpha,
		float64 haloAlpha) {
	if (alpha <= 0.02 || size <= 0.5) {
		return;
	}
	// Soft colored halo.
	const auto haloR = size * 1.45;
	auto halo = QRadialGradient(pos, haloR);
	halo.setStops({
		{ 0.0, anim::with_alpha(tint, haloAlpha) },
		{ 1.0, anim::with_alpha(tint, 0.0) },
	});
	p.setPen(Qt::NoPen);
	p.setBrush(halo);
	p.drawEllipse(pos, haloR, haloR);

	// 4-point crisp sparkling star.
	p.save();
	p.translate(pos);
	p.rotate(angle * 180.0 / kOrbitPi);
	const auto outer = size * 0.55;
	const auto inner = outer * 0.24;
	auto star = QPainterPath();
	star.moveTo(0, -outer);
	star.quadTo(inner, -inner, outer, 0);
	star.quadTo(inner, inner, 0, outer);
	star.quadTo(-inner, inner, -outer, 0);
	star.quadTo(-inner, -inner, 0, -outer);
	star.closeSubpath();
	p.setBrush(QColor(255, 255, 255, int(std::clamp(alpha, 0.0, 1.0) * 255)));
	p.drawPath(star);
	p.restore();
}

inline void PaintLiquidGlassDrop(
		QPainter &p,
		const OrbitDropSnapshot &drop,
		const DropSparkles *sparkles,
		const QImage &stickerFrame,
		const QColor &centerColor,
		const QColor &edgeColor,
		float64 timeSec,
		float64 alphaMul = 1.0) {
	const auto r = drop.radius;
	if (r <= 1.0) {
		return;
	}
	const auto totalAlpha = std::clamp(drop.presence * alphaMul, 0.0, 1.0);
	if (totalAlpha <= 0.01) {
		return;
	}
	const auto tint = centerColor.isValid()
		? centerColor
		: QColor(145, 165, 255);
	const auto edgeTint = edgeColor.isValid()
		? edgeColor
		: tint.darker(135);
	const auto flow = timeSec * 1.15 + drop.index * 1.73;
	const auto wobble = drop.held ? 0.65 : 0.42;
	const auto glow = drop.held ? 0.62 : 0.16;
	const auto path = BuildLiquidDropPath(
		drop.center,
		r,
		flow,
		wobble,
		drop.pull,
		drop.squash);

	p.save();
	auto hq = PainterHighQualityEnabler(p);
	p.setOpacity(totalAlpha);

	// 1. Outer colored halo glow.
	const auto haloRadius = r * (1.42 + 0.25 * glow);
	auto haloGrad = QRadialGradient(drop.center, haloRadius);
	haloGrad.setStops({
		{ 0.0, anim::with_alpha(tint, 0.26 + 0.18 * glow) },
		{ 0.58, anim::with_alpha(tint, 0.12 + 0.10 * glow) },
		{ 1.0, anim::with_alpha(tint, 0.0) },
	});
	p.setPen(Qt::NoPen);
	p.setBrush(haloGrad);
	p.drawEllipse(drop.center, haloRadius, haloRadius);

	// 2. Clipped translucent tinted liquid interior ("smoke").
	p.save();
	p.setClipPath(path);
	const auto shadeMul = 1.0 - drop.dim;
	const auto lightCenter = Ui::BlendColors(tint, Qt::white, 0.24);
	auto smokeGrad = QRadialGradient(
		QPointF(drop.center.x() - r * 0.18, drop.center.y() - r * 0.24),
		r * 1.18);
	smokeGrad.setStops({
		{ 0.0, anim::with_alpha(lightCenter, 0.28 * shadeMul) },
		{ 0.58, anim::with_alpha(tint, 0.46 * shadeMul) },
		{ 1.0, anim::with_alpha(edgeTint, 0.78 * shadeMul) },
	});
	p.fillPath(path, smokeGrad);

	// Subtle bottom-right internal shadow matching ProfileGiftDrop.metal.
	auto shadeGrad = QRadialGradient(
		QPointF(drop.center.x() + r * 0.35, drop.center.y() + r * 0.45),
		r * 0.95);
	shadeGrad.setStops({
		{ 0.0, QColor(0, 0, 0, int(48 * (1.0 - drop.dim * 0.5))) },
		{ 1.0, QColor(0, 0, 0, 0) },
	});
	p.fillPath(path, shadeGrad);

	// 3. Back snow-globe sparkles (behind gift sticker).
	if (sparkles) {
		const auto big = std::clamp(drop.grow, 0.0, 1.0);
		for (const auto &star : sparkles->stars) {
			if (star.front) {
				continue;
			}
			const auto presence = star.keep ? 1.0 : (1.0 - big);
			if (presence < 0.04) {
				continue;
			}
			const auto tw = 0.5 + 0.5 * std::sin(timeSec * star.rate + star.phase);
			const auto sPos = QPointF(
				drop.center.x() + star.position.x() * r,
				drop.center.y() + star.position.y() * r);
			const auto sSize = star.size * r * (0.85 + 0.25 * tw)
				* (star.keep ? (1.0 + 0.5 * big) : 1.0);
			PaintSparkleStar(
				p,
				sPos,
				sSize,
				star.tilt + star.spin * timeSec,
				tint,
				(0.32 + 0.50 * tw) * presence * shadeMul,
				0.34 * tw * presence);
		}
	}

	// 4. Gift sticker centered inside the glass drop.
	if (!stickerFrame.isNull()) {
		const auto drawSize = r * 1.34;
		const auto half = drawSize * 0.5;
		p.setOpacity(totalAlpha * (1.0 - drop.dim * 0.45));
		p.drawImage(
			QRectF(
				drop.center.x() - half,
				drop.center.y() - half,
				drawSize,
				drawSize),
			stickerFrame);
		p.setOpacity(totalAlpha);
	}

	// 5. Front snow-globe sparkles (in front of gift sticker).
	if (sparkles) {
		const auto big = std::clamp(drop.grow, 0.0, 1.0);
		for (const auto &star : sparkles->stars) {
			if (!star.front) {
				continue;
			}
			const auto presence = star.keep ? 1.0 : (1.0 - big);
			if (presence < 0.04) {
				continue;
			}
			const auto tw = 0.5 + 0.5 * std::sin(timeSec * star.rate + star.phase);
			const auto sPos = QPointF(
				drop.center.x() + star.position.x() * r,
				drop.center.y() + star.position.y() * r);
			const auto sSize = star.size * r * (0.85 + 0.25 * tw)
				* (star.keep ? (1.0 + 0.5 * big) : 1.0);
			PaintSparkleStar(
				p,
				sPos,
				sSize,
				star.tilt + star.spin * timeSec,
				tint,
				(0.40 + 0.52 * tw) * presence * shadeMul,
				0.40 * tw * presence);
		}
	}

	// 6. Specular glass highlights (oval top-left + bounce bottom-right).
	const auto specCenter = QPointF(
		drop.center.x() - r * 0.40,
		drop.center.y() - r * 0.50);
	p.save();
	p.translate(specCenter);
	p.rotate(-36.0);
	const auto sx = std::max(r * 0.30, 3.5);
	const auto sy = std::max(r * 0.16, 2.0);
	auto specGrad = QRadialGradient(QPointF(0, 0), sx);
	specGrad.setStops({
		{ 0.0, QColor(255, 255, 255, int(115 * shadeMul)) },
		{ 0.55, QColor(255, 255, 255, int(42 * shadeMul)) },
		{ 1.0, QColor(255, 255, 255, 0) },
	});
	p.scale(1.0, sy / sx);
	p.setPen(Qt::NoPen);
	p.setBrush(specGrad);
	p.drawEllipse(QPointF(0, 0), sx, sx);
	p.restore();

	const auto bounceCenter = QPointF(
		drop.center.x() + r * 0.40,
		drop.center.y() + r * 0.48);
	const auto br = std::max(r * 0.36, 4.0);
	auto bounceGrad = QRadialGradient(bounceCenter, br);
	bounceGrad.setStops({
		{ 0.0, anim::with_alpha(Ui::BlendColors(tint, Qt::white, 0.55), 0.24 * shadeMul) },
		{ 1.0, QColor(255, 255, 255, 0) },
	});
	p.setBrush(bounceGrad);
	p.drawEllipse(bounceCenter, br, br);

	p.restore(); // unclip interior

	// 7. Crisp top-left lit glass rim border.
	auto rimGrad = QLinearGradient(
		drop.center.x() - r * 0.72,
		drop.center.y() - r * 0.92,
		drop.center.x() + r * 0.72,
		drop.center.y() + r * 0.92);
	rimGrad.setStops({
		{ 0.0, QColor(255, 255, 255, int(180 * shadeMul)) },
		{ 0.35, anim::with_alpha(Ui::BlendColors(tint, Qt::white, 0.65), 0.34 * shadeMul) },
		{ 0.72, anim::with_alpha(edgeTint, 0.20 * shadeMul) },
		{ 1.0, QColor(255, 255, 255, int(72 * shadeMul)) },
	});
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(rimGrad, std::clamp(r * 0.065, 1.15, 2.0)));
	p.drawPath(path);

	p.restore();
}

inline void PaintAvatarOrbitRimLight(
		QPainter &p,
		const QRectF &avatarRect,
		const std::vector<OrbitDropSnapshot> &drops,
		const std::vector<QColor> &dropColors,
		float64 alphaMul = 1.0) {
	if (drops.empty() || alphaMul <= 0.02 || avatarRect.isEmpty()) {
		return;
	}
	const auto center = avatarRect.center();
	const auto aR = avatarRect.width() * 0.5;
	p.save();
	auto hq = PainterHighQualityEnabler(p);
	p.setCompositionMode(QPainter::CompositionMode_Plus);
	p.setBrush(Qt::NoBrush);
	for (const auto &d : drops) {
		if (d.index < 0 || d.index >= int(dropColors.size())) {
			continue;
		}
		const auto dx = d.center.x() - center.x();
		const auto dy = d.center.y() - center.y();
		const auto far = std::max(std::hypot(dx, dy), 1.0);
		const auto gap = std::max(far - aR - d.radius, 0.0);
		const auto strength = std::exp(-gap / 32.0) * d.presence * alphaMul
			* (d.held ? 0.85 : 0.45);
		if (strength <= 0.03) {
			continue;
		}
		const auto tint = dropColors[d.index].isValid()
			? dropColors[d.index]
			: QColor(160, 180, 255);
		const auto angleDeg = -std::atan2(dy, dx) * 180.0 / kOrbitPi;
		const auto halfSpan = (std::asin(std::clamp(d.radius / far, 0.0, 1.0)) + 0.48)
			* 180.0 / kOrbitPi;
		const auto penW = std::clamp(style::ConvertFloatScale(2.8), 1.8, 4.0);
		p.setPen(QPen(
			anim::with_alpha(tint, std::clamp(strength, 0.0, 0.85)),
			penW,
			Qt::SolidLine,
			Qt::RoundCap));
		p.drawArc(
			avatarRect.adjusted(-0.5, -0.5, 0.5, 0.5),
			int(std::round((angleDeg - halfSpan) * 16.0)),
			int(std::round(halfSpan * 2.0 * 16.0)));
	}
	p.restore();
}

} // namespace Info::Profile::IosGifts
