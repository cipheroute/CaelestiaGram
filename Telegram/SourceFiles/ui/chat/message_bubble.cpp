/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ui/chat/message_bubble.h"

#include "caelestia/caelestia_theme.h"
#include "ui/chat/chat_style.h"
#include "ui/chat/torn_edge.h"
#include "ui/image/image_prepare.h"
#include "ui/cached_round_corners.h"
#include "ui/painter.h"

#include "styles/style_chat.h"
#include "styles/style_chat_style.h"

#include <QtGui/QBrush>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>
#include <QtGui/QTransform>

#include <algorithm>
#include <cmath>

namespace Ui {
namespace {

using Corner = BubbleCornerRounding;

[[nodiscard]] bool UsePatternBubble(const SimpleBubble &args) {
	return !args.selected
		&& args.outbg
		&& args.pattern
		&& !args.patternViewport.isEmpty()
		&& !args.pattern->pixmap.size().isEmpty();
}

[[nodiscard]] float64 PatternBubbleOpacity(
		const SimpleBubble &args,
		float64 wasOpacity) {
	return args.st->msgOutBg()->c.alphaF() * wasOpacity;
}

void PaintBubblePiece(
		QPainter &p,
		const SimpleBubble &args,
		QRect geometry,
		bool fromTop,
		bool tillBottom) {
	auto simple = args;
	simple.geometry = geometry;
	simple.rounding = BubbleRoundingForPiece(
		args.rounding,
		fromTop,
		tillBottom);
	simple.shadowed = args.shadowed && tillBottom;
	PaintBubble(p, simple);
}

void PaintBubblePiece(
		QPainter &p,
		const SimpleBubble &args,
		QRect geometry,
		bool selected,
		bool fromTop,
		bool tillBottom) {
	auto simple = args;
	simple.selected = selected;
	PaintBubblePiece(p, simple, geometry, fromTop, tillBottom);
}

template <
	typename FillBg, // fillBg(QRect rect)
	typename FillSh, // fillSh(QRect rect)
	typename FillCorner, // fillCorner(int x, int y, int index, Corner size)
	typename PaintTail> // paintTail(QPoint bottomPosition) -> tailWidth
void PaintBubbleGeneric(
		const SimpleBubble &args,
		FillBg &&fillBg,
		FillSh &&fillSh,
		FillCorner &&fillCorner,
		PaintTail &&paintTail) {
	using namespace Images;

	const auto topLeft = args.rounding.topLeft;
	const auto topRight = args.rounding.topRight;
	const auto bottomWithTailLeft = args.rounding.bottomLeft;
	const auto bottomWithTailRight = args.rounding.bottomRight;
	if (topLeft == Corner::None
		&& topRight == Corner::None
		&& bottomWithTailLeft == Corner::None
		&& bottomWithTailRight == Corner::None) {
		fillBg(args.geometry);
		return;
	}
	const auto bottomLeft = (bottomWithTailLeft == Corner::Tail)
		? Corner::None
		: bottomWithTailLeft;
	const auto bottomRight = (bottomWithTailRight == Corner::Tail)
		? Corner::None
		: bottomWithTailRight;
	const auto rect = args.geometry;
	const auto small = BubbleRadiusSmall();
	const auto large = BubbleRadiusLarge();
	const auto cornerSize = [&](Corner corner) {
		return (corner == Corner::Large)
			? large
			: (corner == Corner::Small)
			? small
			: 0;
	};
	const auto verticalSkip = [&](Corner left, Corner right) {
		return std::max(cornerSize(left), cornerSize(right));
	};
	const auto top = verticalSkip(topLeft, topRight);
	const auto bottom = verticalSkip(bottomLeft, bottomRight);
	if (top) {
		const auto left = cornerSize(topLeft);
		const auto right = cornerSize(topRight);
		if (left) {
			fillCorner(rect.left(), rect.top(), kTopLeft, topLeft);
			if (const auto add = top - left) {
				fillBg({ rect.left(), rect.top() + left, left, add });
			}
		}
		if (const auto fill = rect.width() - left - right; fill > 0) {
			fillBg({ rect.left() + left, rect.top(), fill, top });
		}
		if (right) {
			fillCorner(
				rect.left() + rect.width() - right,
				rect.top(),
				kTopRight,
				topRight);
			if (const auto add = top - right) {
				fillBg({
					rect.left() + rect.width() - right,
					rect.top() + right,
					right,
					add,
				});
			}
		}
	}
	if (const auto fill = rect.height() - top - bottom; fill > 0) {
		fillBg({ rect.left(), rect.top() + top, rect.width(), fill });
	}
	if (bottom) {
		const auto left = cornerSize(bottomLeft);
		const auto right = cornerSize(bottomRight);
		if (left) {
			fillCorner(
				rect.left(),
				rect.top() + rect.height() - left,
				kBottomLeft,
				bottomLeft);
			if (const auto add = bottom - left) {
				fillBg({
					rect.left(),
					rect.top() + rect.height() - bottom,
					left,
					add,
				});
			}
		}
		if (const auto fill = rect.width() - left - right; fill > 0) {
			fillBg({
				rect.left() + left,
				rect.top() + rect.height() - bottom,
				fill,
				bottom,
			});
		}
		if (right) {
			fillCorner(
				rect.left() + rect.width() - right,
				rect.top() + rect.height() - right,
				kBottomRight,
				bottomRight);
			if (const auto add = bottom - right) {
				fillBg({
					rect.left() + rect.width() - right,
					rect.top() + rect.height() - bottom,
					right,
					add,
				});
			}
		}
	}
	const auto leftTail = (bottomWithTailLeft == Corner::Tail)
		? paintTail({ rect.x(), rect.y() + rect.height() })
		: 0;
	const auto rightTail = (bottomWithTailRight == Corner::Tail)
		? paintTail({ rect.x() + rect.width(), rect.y() + rect.height() })
		: 0;
	if (!args.shadowed) {
		return;
	}
	const auto shLeft = rect.x() + cornerSize(bottomLeft) - leftTail;
	const auto shWidth = rect.x()
		+ rect.width()
		- cornerSize(bottomRight)
		+ rightTail
		- shLeft;
	if (shWidth > 0) {
		fillSh({ shLeft, rect.y() + rect.height(), shWidth, st::msgShadow });
	}
}

struct BubblePathGeometry {
	float64 tl = 0.;
	float64 tr = 0.;
	float64 br = 0.;
	float64 bl = 0.;
	Corner bottomLeft = Corner::None;
	Corner bottomRight = Corner::None;
	bool needClampedPath = false;
};

[[nodiscard]] BubblePathGeometry ComputeBubblePathGeometry(
		const SimpleBubble &args,
		bool expressive) {
	const auto rect = args.geometry;
	const auto small = BubbleRadiusSmall();
	const auto large = BubbleRadiusLarge();
	const auto mapCorner = [&](Corner c) -> Corner {
		return (expressive && c == Corner::Tail) ? Corner::Small : c;
	};
	const auto topLeft = mapCorner(args.rounding.topLeft);
	const auto topRight = mapCorner(args.rounding.topRight);
	const auto bottomLeft = mapCorner(args.rounding.bottomLeft);
	const auto bottomRight = mapCorner(args.rounding.bottomRight);
	const auto cornerPx = [&](Corner c) -> int {
		return (c == Corner::Large)
			? large
			: (c == Corner::Small)
			? small
			: 0;
	};
	const auto tl = cornerPx(topLeft);
	const auto tr = cornerPx(topRight);
	const auto bl = cornerPx(bottomLeft);
	const auto br = cornerPx(bottomRight);
	const auto needClampedPath = rect.width() > 0
		&& rect.height() > 0
		&& (std::max(tl, tr) + std::max(bl, br) > rect.height()
			|| tl + tr > rect.width()
			|| bl + br > rect.width());
	if (rect.width() <= 0 || rect.height() <= 0) {
		return {
			.bottomLeft = bottomLeft,
			.bottomRight = bottomRight,
		};
	}
	const auto scaleX = std::min(
		(tl + tr > 0) ? (float64(rect.width()) / (tl + tr)) : 1.,
		(bl + br > 0) ? (float64(rect.width()) / (bl + br)) : 1.);
	const auto scaleY = std::min(
		(tl + bl > 0) ? (float64(rect.height()) / (tl + bl)) : 1.,
		(tr + br > 0) ? (float64(rect.height()) / (tr + br)) : 1.);
	const auto scale = std::min({ 1., scaleX, scaleY });
	return {
		.tl = tl * scale,
		.tr = tr * scale,
		.br = br * scale,
		.bl = bl * scale,
		.bottomLeft = bottomLeft,
		.bottomRight = bottomRight,
		.needClampedPath = needClampedPath,
	};
}

[[nodiscard]] QPainterPath BuildBubblePath(
		const QRectF &box,
		const BubblePathGeometry &geom,
		float64 shrink = 0.) {
	const auto srtl = std::max(0., geom.tl - shrink);
	const auto srtr = std::max(0., geom.tr - shrink);
	const auto srbr = std::max(0., geom.br - shrink);
	const auto srbl = std::max(0., geom.bl - shrink);
	auto path = QPainterPath();
	path.moveTo(box.left() + srtl, box.top());
	if (srtr > 0.) {
		path.lineTo(box.right() - srtr, box.top());
		path.arcTo(
			box.right() - 2. * srtr,
			box.top(),
			2. * srtr,
			2. * srtr,
			90.,
			-90.);
	} else {
		path.lineTo(box.right(), box.top());
	}
	if (srbr > 0.) {
		path.lineTo(box.right(), box.bottom() - srbr);
		path.arcTo(
			box.right() - 2. * srbr,
			box.bottom() - 2. * srbr,
			2. * srbr,
			2. * srbr,
			0.,
			-90.);
	} else {
		path.lineTo(box.right(), box.bottom());
	}
	if (srbl > 0.) {
		path.lineTo(box.left() + srbl, box.bottom());
		path.arcTo(
			box.left(),
			box.bottom() - 2. * srbl,
			2. * srbl,
			2. * srbl,
			270.,
			-90.);
	} else {
		path.lineTo(box.left(), box.bottom());
	}
	if (srtl > 0.) {
		path.lineTo(box.left(), box.top() + srtl);
		path.arcTo(
			box.left(),
			box.top(),
			2. * srtl,
			2. * srtl,
			180.,
			-90.);
	} else {
		path.lineTo(box.left(), box.top());
	}
	path.closeSubpath();
	return path;
}

void PaintPatternBubble(QPainter &p, const SimpleBubble &args) {
	const auto wasOpacity = p.opacity();
	const auto opacity = PatternBubbleOpacity(args, wasOpacity);
	const auto pattern = args.pattern;
	const auto expressive = Caelestia::ThemeManager::Instance().expressiveBubbles();
	if (expressive
		&& args.geometry.width() > 0
		&& args.geometry.height() > 0) {
		const auto factor = pattern->pixmap.devicePixelRatio();
		const auto logicalSize = QSizeF(pattern->pixmap.size()) / factor;
		if (logicalSize.width() > 0. && logicalSize.height() > 0.) {
			const auto geom = ComputeBubblePathGeometry(args, true);
			auto brush = QBrush(pattern->pixmap);
			auto transform = QTransform::fromTranslate(
				args.patternViewport.x(),
				args.patternViewport.y());
			if (args.patternViewport.size() * factor
					!= pattern->pixmap.size()) {
				transform.scale(
					args.patternViewport.width() / logicalSize.width(),
					args.patternViewport.height() / logicalSize.height());
			}
			brush.setTransform(transform);
			p.save();
			auto hq = PainterHighQualityEnabler(p);
			p.setOpacity(opacity);
			p.setPen(Qt::NoPen);
			p.setBrush(brush);
			p.drawPath(BuildBubblePath(QRectF(args.geometry), geom));
			p.restore();
			return;
		}
	}
	const auto shadowOpacity = opacity * args.st->msgOutShadow()->c.alphaF();
	const auto &tail = (args.rounding.bottomRight == Corner::Tail)
		? pattern->tailRight
		: pattern->tailLeft;
	const auto tailShift = (args.rounding.bottomRight == Corner::Tail
		? QPoint(0, tail.height())
		: QPoint(tail.width(), tail.height())) / int(tail.devicePixelRatio());
	const auto fillBg = [&](const QRect &rect) {
		const auto fill = rect.intersected(args.patternViewport);
		if (!fill.isEmpty()) {
			PaintPatternBubblePart(
				p,
				args.patternViewport,
				pattern->pixmap,
				fill);
		}
	};
	const auto fillSh = [&](const QRect &rect) {
		p.setOpacity(shadowOpacity);
		fillBg(rect);
		p.setOpacity(opacity);
	};
	const auto fillPattern = [&](
			int x,
			int y,
			const QImage &mask,
			QImage &cache) {
		PaintPatternBubblePart(
			p,
			args.patternViewport,
			pattern->pixmap,
			QRect(QPoint(x, y), mask.size() / int(mask.devicePixelRatio())),
			mask,
			cache);
	};
	const auto fillCorner = [&](int x, int y, int index, Corner size) {
		auto &corner = (size == Corner::Large)
			? pattern->cornersLarge[index]
			: pattern->cornersSmall[index];
		auto &cache = (size == Corner::Large)
			? (index < 2
				? pattern->cornerTopLargeCache
				: pattern->cornerBottomLargeCache)
			: (index < 2
				? pattern->cornerTopSmallCache
				: pattern->cornerBottomSmallCache);
		fillPattern(x, y, corner, cache);
	};
	const auto paintTail = [&](QPoint bottomPosition) {
		const auto position = bottomPosition - tailShift;
		fillPattern(position.x(), position.y(), tail, pattern->tailCache);
		return tail.width() / int(tail.devicePixelRatio());
	};

	p.setOpacity(opacity);
	PaintBubbleGeneric(args, fillBg, fillSh, fillCorner, paintTail);
	p.setOpacity(wasOpacity);
}

void PaintSolidBubble(QPainter &p, const SimpleBubble &args) {
	const auto &st = args.st->messageStyle(args.outbg, args.selected);
	const auto &bg = st.msgBg;
	const auto expressive = Caelestia::ThemeManager::Instance().expressiveBubbles();
	const auto sh = (expressive || args.rounding.bottomRight == Corner::None)
		? nullptr
		: &st.msgShadow;
	const auto &tail = (args.rounding.bottomRight == Corner::Tail)
		? st.tailRight
		: st.tailLeft;
	const auto tailShift = (args.rounding.bottomRight == Corner::Tail)
		? QPoint(0, tail.height())
		: QPoint(tail.width(), tail.height());

	const auto rect = args.geometry;
	const auto geom = ComputeBubblePathGeometry(args, expressive);
	if (rect.width() > 0
		&& rect.height() > 0
		&& (expressive || geom.needClampedPath)) {
		const auto box = QRectF(rect);
		const auto path = BuildBubblePath(box, geom);
		{
			p.save();
			auto hq = PainterHighQualityEnabler(p);
			p.setPen(Qt::NoPen);
			if (expressive && args.outbg && !args.selected) {
				const auto &theme = Caelestia::ThemeManager::Instance();
				const auto base = bg->c;
				const auto top = anim::color(base, theme.primaryColor(), 0.14);
				QLinearGradient grad(box.left(), box.top(), box.left(), box.bottom());
				grad.setColorAt(0.0, top);
				grad.setColorAt(1.0, base);
				p.setBrush(grad);
			} else if (expressive
					&& !args.outbg
					&& !args.selected
					&& Caelestia::ThemeManager::Instance().cleanChatSurface()) {
				const auto &theme = Caelestia::ThemeManager::Instance();
				p.setBrush(anim::color(
					theme.surfaceContainerColor(),
					st::windowBgOver->c,
					0.65));
			} else {
				p.setBrush(bg);
			}
			p.drawPath(path);
			p.restore();
		}

		auto leftTail = 0;
		auto rightTail = 0;
		if (geom.bottomLeft == Corner::Tail) {
			const auto pos = QPoint(rect.x(), rect.y() + rect.height());
			tail.paint(p, pos - tailShift, args.outerWidth);
			leftTail = tail.width();
		}
		if (geom.bottomRight == Corner::Tail) {
			const auto pos = QPoint(rect.x() + rect.width(), rect.y() + rect.height());
			tail.paint(p, pos - tailShift, args.outerWidth);
			rightTail = tail.width();
		}
		if (args.shadowed && sh) {
			const auto shLeft = rect.x() + int(std::floor(geom.bl)) - leftTail;
			const auto shWidth = rect.x()
				+ rect.width()
				- int(std::floor(geom.br))
				+ rightTail
				- shLeft;
			if (shWidth > 0) {
				p.fillRect(
					QRect(shLeft, rect.y() + rect.height(), shWidth, st::msgShadow),
					*sh);
			}
		}
		return;
	}

	PaintBubbleGeneric(args, [&](const QRect &rect) {
		p.fillRect(rect, bg);
	}, [&](const QRect &rect) {
		p.fillRect(rect, *sh);
	}, [&](int x, int y, int index, Corner size) {
		auto &corners = (size == Corner::Large)
			? st.msgBgCornersLarge
			: st.msgBgCornersSmall;
		p.drawPixmap(x, y, corners.p[index]);
	}, [&](const QPoint &bottomPosition) {
		tail.paint(p, bottomPosition - tailShift, args.outerWidth);
		return tail.width();
	});
}

} // namespace

std::unique_ptr<BubblePattern> PrepareBubblePattern(
		not_null<const style::palette*> st) {
	auto result = std::make_unique<Ui::BubblePattern>();
	result->cornersSmall = Images::CornersMask(BubbleRadiusSmall());
	result->cornersLarge = Images::CornersMask(BubbleRadiusLarge());
	const auto addShadow = [&](QImage &bottomCorner) {
		auto result = QImage(
			bottomCorner.width(),
			(bottomCorner.height()
				+ st::msgShadow * int(bottomCorner.devicePixelRatio())),
			QImage::Format_ARGB32_Premultiplied);
		result.fill(Qt::transparent);
		result.setDevicePixelRatio(bottomCorner.devicePixelRatio());
		auto p = QPainter(&result);
		p.setOpacity(st->msgInShadow()->c.alphaF());
		p.drawImage(0, st::msgShadow, bottomCorner);
		p.setOpacity(1.);
		p.drawImage(0, 0, bottomCorner);
		p.end();

		bottomCorner = std::move(result);
	};
	addShadow(result->cornersSmall[2]);
	addShadow(result->cornersSmall[3]);
	result->cornerTopSmallCache = QImage(
		result->cornersSmall[0].size(),
		QImage::Format_ARGB32_Premultiplied);
	result->cornerTopLargeCache = QImage(
		result->cornersLarge[0].size(),
		QImage::Format_ARGB32_Premultiplied);
	result->cornerBottomSmallCache = QImage(
		result->cornersSmall[2].size(),
		QImage::Format_ARGB32_Premultiplied);
	result->cornerBottomLargeCache = QImage(
		result->cornersLarge[2].size(),
		QImage::Format_ARGB32_Premultiplied);
	return result;
}

void FinishBubblePatternOnMain(not_null<BubblePattern*> pattern) {
	pattern->tailLeft = st::historyBubbleTailOutLeft.instance(Qt::white);
	pattern->tailRight = st::historyBubbleTailOutRight.instance(Qt::white);
	pattern->tailCache = QImage(
		pattern->tailLeft.size(),
		QImage::Format_ARGB32_Premultiplied);
}

BubbleRounding BubbleRoundingForPiece(
		BubbleRounding rounding,
		bool fromTop,
		bool tillBottom) {
	if (!fromTop) {
		rounding.topLeft = rounding.topRight = Corner::None;
	}
	if (!tillBottom) {
		rounding.bottomLeft = rounding.bottomRight = Corner::None;
	}
	return rounding;
}

void PaintBubble(QPainter &p, const SimpleBubble &args) {
	if (UsePatternBubble(args)) {
		PaintPatternBubble(p, args);
	} else {
		PaintSolidBubble(p, args);
	}
}

void PaintBubble(QPainter &p, const ComplexBubble &args) {
	if (args.selection.empty()) {
		PaintBubble(p, args.simple);
		return;
	}
	const auto rect = args.simple.geometry;
	const auto left = rect.x();
	const auto width = rect.width();
	const auto top = rect.y();
	const auto bottom = top + rect.height();
	auto from = top;
	for (const auto &selected : args.selection) {
		if (selected.top > from) {
			PaintBubblePiece(
				p,
				args.simple,
				QRect(left, from, width, selected.top - from),
				false,
				(from <= top),
				false);
		}
		PaintBubblePiece(
			p,
			args.simple,
			QRect(left, selected.top, width, selected.height),
			true,
			(selected.top <= top),
			(selected.top + selected.height >= bottom));
		from = selected.top + selected.height;
	}
	if (from < bottom) {
		PaintBubblePiece(
			p,
			args.simple,
			QRect(left, from, width, bottom - from),
			false,
			false,
			true);
	}
}

void PaintBubble(QPainter &p, const BubbleWithGaps &args) {
	if (args.gaps.empty()) {
		PaintBubble(p, args.simple);
		return;
	}
	const auto rect = args.simple.geometry;
	const auto left = rect.x();
	const auto width = rect.width();
	const auto top = rect.y();
	const auto bottom = top + rect.height();
	const auto pattern = UsePatternBubble(args.simple);
	const auto paintStrip = [&](
			const QImage &mask,
			QImage &patternCache,
			QImage &solidCache,
			QColor &solidColor,
			int y) {
		const auto target = QRect(
			left,
			y,
			width,
			mask.height() / int(mask.devicePixelRatio()));
		if (pattern) {
			const auto wasOpacity = p.opacity();
			p.setOpacity(PatternBubbleOpacity(args.simple, wasOpacity));
			PaintPatternBubblePart(
				p,
				args.simple.patternViewport,
				args.simple.pattern->pixmap,
				target,
				mask,
				patternCache);
			p.setOpacity(wasOpacity);
		} else {
			const auto &st = args.simple.st->messageStyle(
				args.simple.outbg,
				args.simple.selected);
			const auto color = st.msgBg->c;
			if (solidCache.size() != mask.size() || solidColor != color) {
				if (solidCache.size() != mask.size()) {
					solidCache = QImage(
						mask.size(),
						QImage::Format_ARGB32_Premultiplied);
					solidCache.setDevicePixelRatio(mask.devicePixelRatio());
				}
				style::colorizeImage(mask, color, &solidCache);
				solidColor = color;
			}
			p.drawImage(target, solidCache);
		}
	};
	const auto torn = args.torn;
	const auto stripHeight = torn->maskTop.height()
		/ int(torn->maskTop.devicePixelRatio());
	auto from = top;
	for (const auto &gap : args.gaps) {
		const auto gapTop = gap.top;
		const auto gapBottom = gap.top + gap.height;
		if (gapTop > from) {
			PaintBubblePiece(
				p,
				args.simple,
				QRect(left, from, width, gapTop - from),
				(from <= top),
				false);
			paintStrip(
				torn->maskBottom,
				torn->patternCacheBottom,
				torn->solidCacheBottom,
				torn->solidColorBottom,
				gapTop);
		}
		if (gapBottom < bottom) {
			paintStrip(
				torn->maskTop,
				torn->patternCacheTop,
				torn->solidCacheTop,
				torn->solidColorTop,
				gapBottom - stripHeight);
		}
		from = gapBottom;
	}
	if (from < bottom) {
		PaintBubblePiece(
			p,
			args.simple,
			QRect(left, from, width, bottom - from),
			false,
			true);
	}
}

void PaintPatternBubblePart(
		QPainter &p,
		const QRect &viewport,
		const QPixmap &pixmap,
		const QRect &target) {
	const auto factor = pixmap.devicePixelRatio();
	if (viewport.size() * factor == pixmap.size()) {
		const auto fill = target.intersected(viewport);
		if (fill.isEmpty()) {
			return;
		}
		p.drawPixmap(fill, pixmap, QRect(
			(fill.topLeft() - viewport.topLeft()) * factor,
			fill.size() * factor));
	} else {
		const auto to = viewport;
		const auto from = QRect(QPoint(), pixmap.size());
		const auto deviceRect = QRect(
			QPoint(),
			QSize(p.device()->width(), p.device()->height()));
		const auto clip = (target != deviceRect);
		if (clip) {
			p.setClipRect(target);
		}
		p.drawPixmap(to, pixmap, from);
		if (clip) {
			p.setClipping(false);
		}
	}
}

void PaintPatternBubblePart(
		QPainter &p,
		const QRect &viewport,
		const QPixmap &pixmap,
		const QRect &target,
		const QImage &mask,
		QImage &cache) {
	Expects(mask.bytesPerLine() == mask.width() * 4);
	Expects(mask.format() == QImage::Format_ARGB32_Premultiplied);

	if (cache.size() != mask.size()) {
		cache = QImage(
			mask.size(),
			QImage::Format_ARGB32_Premultiplied);
	}
	cache.setDevicePixelRatio(mask.devicePixelRatio());
	Assert(cache.bytesPerLine() == cache.width() * 4);
	memcpy(cache.bits(), mask.constBits(), mask.sizeInBytes());

	auto q = QPainter(&cache);
	q.setCompositionMode(QPainter::CompositionMode_SourceIn);
	PaintPatternBubblePart(
		q,
		viewport.translated(-target.topLeft()),
		pixmap,
		QRect(QPoint(), cache.size() / int(cache.devicePixelRatio())));
	q.end();

	p.drawImage(target, cache);
}

void PaintPatternBubblePart(
		QPainter &p,
		const QRect &viewport,
		const QPixmap &pixmap,
		const QRect &target,
		Fn<void(QPainter&)> paintContent,
		QImage &cache) {
	Expects(paintContent != nullptr);

	const auto targetOrigin = target.topLeft();
	const auto targetSize = target.size();
	if (cache.size() != targetSize * style::DevicePixelRatio()) {
		cache = QImage(
			target.size() * style::DevicePixelRatio(),
			QImage::Format_ARGB32_Premultiplied);
		cache.setDevicePixelRatio(style::DevicePixelRatio());
	}
	cache.fill(Qt::transparent);
	auto q = QPainter(&cache);
	q.translate(-targetOrigin);
	paintContent(q);
	q.translate(targetOrigin);
	q.setCompositionMode(QPainter::CompositionMode_SourceIn);
	PaintPatternBubblePart(
		q,
		viewport.translated(-targetOrigin),
		pixmap,
		QRect(QPoint(), targetSize));
	q.end();

	p.drawImage(target, cache);
}

} // namespace Ui
