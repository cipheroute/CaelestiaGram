/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ui/widgets/discrete_sliders.h"

#include "ui/effects/animation_value.h"
#include "ui/effects/ripple_animation.h"
#include "ui/painter.h"

#include "styles/style_widgets.h"

#include <algorithm>

namespace Ui {
namespace {

[[nodiscard]] QRectF ComputeExpressiveTabPillRect(
		int outerWidth,
		int outerHeight,
		const style::SettingsSlider &st,
		int rangeLeft,
		int rangeWidth) {
	if (rangeWidth <= 0) {
		return QRectF();
	}
	const auto pillHeight = std::min(
		float64(outerHeight - style::ConvertScale(8)),
		float64(style::ConvertScale(32)));
	if (pillHeight <= 0.) {
		return QRectF();
	}
	const auto labelCenterY = st.labelTop + (st.labelStyle.font->height / 2.);
	const auto edgeMargin = float64(style::ConvertScale(2));
	const auto maxTop = std::max(
		edgeMargin,
		float64(outerHeight) - pillHeight - edgeMargin);
	const auto pillTop = std::clamp(
		labelCenterY - (pillHeight / 2.),
		std::min(edgeMargin, maxTop),
		maxTop);
	const auto maxStrictPad = (st.strictSkip > 0)
		? std::max(
			float64(style::ConvertScale(4)),
			(st.strictSkip / 2.) - float64(style::ConvertScale(2)))
		: float64(style::ConvertScale(10));
	const auto padX = std::min(float64(style::ConvertScale(10)), maxStrictPad);
	const auto minPillWidth = std::min(pillHeight, float64(outerWidth));
	auto pillLeft = std::max(0., float64(rangeLeft) - padX);
	auto pillRight = std::min(
		float64(outerWidth),
		float64(rangeLeft + rangeWidth) + padX);
	if (pillRight - pillLeft < minPillWidth) {
		const auto halfMin = minPillWidth / 2.;
		const auto maxCenter = std::max(halfMin, float64(outerWidth) - halfMin);
		const auto center = std::clamp(
			rangeLeft + (rangeWidth / 2.),
			halfMin,
			maxCenter);
		pillLeft = std::max(0., center - halfMin);
		pillRight = std::min(float64(outerWidth), center + halfMin);
	}
	if (pillRight <= pillLeft) {
		return QRectF();
	}
	return style::rtlrect(
		QRectF(pillLeft, pillTop, pillRight - pillLeft, pillHeight),
		outerWidth);
}

[[nodiscard]] QRect ComputeSectionExpressivePillRect(
		int sectionLeft,
		int sectionWidth,
		int sectionContentWidth,
		int outerWidth,
		int outerHeight,
		const style::SettingsSlider &st) {
	const auto activeWidth = st.barSnapToLabel
		? std::min(sectionWidth, sectionContentWidth)
		: sectionWidth;
	const auto activeLeft = sectionLeft + (sectionWidth - activeWidth) / 2;
	auto rect = ComputeExpressiveTabPillRect(
		outerWidth,
		outerHeight,
		st,
		activeLeft,
		activeWidth).toAlignedRect();
	const auto gap = style::ConvertScale(2);
	if (!rect.isEmpty() && sectionWidth > 2 * gap + 2) {
		const auto minLeft = sectionLeft + gap;
		const auto maxRight = sectionLeft + sectionWidth - gap - 1;
		if (maxRight > minLeft) {
			if (rect.left() < minLeft) {
				rect.setLeft(minLeft);
			}
			if (rect.right() > maxRight) {
				rect.setRight(maxRight);
			}
		}
	}
	return rect;
}

void PaintExpressiveTabPill(
		QPainter &p,
		const QRect &clip,
		int outerWidth,
		int outerHeight,
		const style::SettingsSlider &st,
		int rangeLeft,
		int rangeWidth) {
	if (rangeWidth <= 0 || st.barFgActive->c.alpha() <= 0) {
		return;
	}
	const auto pillRect = ComputeExpressiveTabPillRect(
		outerWidth,
		outerHeight,
		st,
		rangeLeft,
		rangeWidth);
	if (pillRect.isEmpty() || !pillRect.intersects(QRectF(clip))) {
		return;
	}
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	p.setBrush(anim::with_alpha(st.barFgActive->c, 0.16));
	const auto radius = pillRect.height() / 2.;
	p.drawRoundedRect(pillRect, radius, radius);
}

} // namespace

DiscreteSlider::DiscreteSlider(QWidget *parent, bool snapToLabel)
: RpWidget(parent)
, _snapToLabel(snapToLabel) {
	setCursor(style::cur_pointer);
}

DiscreteSlider::~DiscreteSlider() = default;

void DiscreteSlider::setActiveSection(int index) {
	_activeIndex = index;
	activateCallback();
	setSelectedSection(index);
}

void DiscreteSlider::activateCallback() {
	if (_timerId >= 0) {
		killTimer(_timerId);
		_timerId = -1;
	}
	auto ms = crl::now();
	if (ms >= _callbackAfterMs) {
		_sectionActivated.fire_copy(_activeIndex);
	} else {
		_timerId = startTimer(_callbackAfterMs - ms, Qt::PreciseTimer);
	}
}

void DiscreteSlider::timerEvent(QTimerEvent *e) {
	activateCallback();
}

void DiscreteSlider::setActiveSectionFast(int index) {
	setActiveSection(index);
	finishAnimating();
}

void DiscreteSlider::finishAnimating() {
	_a_left.stop();
	_a_width.stop();
	update();
	_callbackAfterMs = 0;
	if (_timerId >= 0) {
		activateCallback();
	}
}

void DiscreteSlider::selectSection(int index) {
	if (index < 0 || index >= _sections.size()) {
		for (auto &other : _sections) {
			if (other.ripple) {
				other.ripple->lastStop();
			}
		}
		_pressed = -1;
		return;
	}
	const auto &section = _sections[index];
	if (section.ripple && !section.ripple->empty()) {
		return;
	}
	for (auto &other : _sections) {
		if (other.ripple) {
			other.ripple->lastStop();
		}
	}
	startRipple(index);
}

int DiscreteSlider::sectionsCount() const {
	return int(_sections.size());
}

int DiscreteSlider::lookupSectionLeft(int index) const {
	Expects(index >= 0 && index < _sections.size());

	return _sections[index].left;
}

void DiscreteSlider::setSelectOnPress(bool selectOnPress) {
	_selectOnPress = selectOnPress;
}

bool DiscreteSlider::paused() const {
	return _paused && _paused();
}

std::vector<DiscreteSlider::Section> &DiscreteSlider::sectionsRef() {
	return _sections;
}

void DiscreteSlider::addSection(const QString &label) {
	_sections.push_back(Section(label, getLabelStyle()));
	resizeToWidth(width());
}

void DiscreteSlider::addSection(
		const TextWithEntities &label,
		Text::MarkedContext context) {
	context.repaint = [this] { update(); };
	_sections.push_back(Section(label, getLabelStyle(), context));
	resizeToWidth(width());
}

void DiscreteSlider::setSections(const std::vector<QString> &labels) {
	Assert(!labels.empty());

	_sections.clear();
	for (const auto &label : labels) {
		_sections.push_back(Section(label, getLabelStyle()));
	}
	refresh();
}

void DiscreteSlider::setSections(
		const std::vector<TextWithEntities> &labels,
		Text::MarkedContext context,
		Fn<bool()> paused) {
	Assert(!labels.empty());

	context.repaint = [this] { update(); };

	_sections.clear();
	for (const auto &label : labels) {
		_sections.push_back(Section(label, getLabelStyle(), context));
	}
	_paused = std::move(paused);
	refresh();
}

void DiscreteSlider::refresh() {
	stopAnimation();
	if (_activeIndex >= _sections.size()) {
		_activeIndex = 0;
	}
	if (_selected >= _sections.size()) {
		_selected = 0;
	}
	resizeToWidth(width());
	update();
}

DiscreteSlider::Range DiscreteSlider::getFinalActiveRange() const {
	const auto raw = (_sections.empty() || _selected < 0)
		? nullptr
		: &_sections[_selected];
	if (!raw) {
		return { 0, 0 };
	}
	const auto width = _snapToLabel
		? std::min(raw->width, raw->contentWidth)
		: raw->width;
	return { raw->left + ((raw->width - width) / 2), width };
}

DiscreteSlider::Range DiscreteSlider::getCurrentActiveRange() const {
	const auto to = getFinalActiveRange();
	return {
		int(base::SafeRound(_a_left.value(to.left))),
		int(base::SafeRound(_a_width.value(to.width))),
	};
}

void DiscreteSlider::enumerateSections(Fn<bool(Section&)> callback) {
	for (auto &section : _sections) {
		if (!callback(section)) {
			return;
		}
	}
}

void DiscreteSlider::enumerateSections(
		Fn<bool(const Section&)> callback) const {
	for (const auto &section : _sections) {
		if (!callback(section)) {
			return;
		}
	}
}

void DiscreteSlider::mousePressEvent(QMouseEvent *e) {
	const auto index = getIndexFromPosition(e->pos());
	if (_selectOnPress) {
		setSelectedSection(index);
	}
	startRipple(index);
	_pressed = index;
}

void DiscreteSlider::mouseMoveEvent(QMouseEvent *e) {
	if (_pressed < 0) {
		return;
	}
	if (_selectOnPress) {
		setSelectedSection(getIndexFromPosition(e->pos()));
	}
}

void DiscreteSlider::mouseReleaseEvent(QMouseEvent *e) {
	const auto pressed = std::exchange(_pressed, -1);
	if (pressed < 0) {
		return;
	}

	const auto index = getIndexFromPosition(e->pos());
	if (pressed < _sections.size()) {
		if (_sections[pressed].ripple) {
			_sections[pressed].ripple->lastStop();
		}
	}
	if (_selectOnPress || index == pressed) {
		setActiveSection(index);
	}
}

void DiscreteSlider::setSelectedSection(int index) {
	if (index >= int(_sections.size())) {
		return;
	}

	if (_selected != index) {
		const auto from = (_a_left.animating() || _a_width.animating())
			? getCurrentActiveRange()
			: getFinalActiveRange();
		_selected = index;
		const auto to = getFinalActiveRange();
		const auto expressive = anim::ExpressiveEnabled();
		const auto duration = expressive
			? std::max<crl::time>(getAnimationDuration(), 280)
			: getAnimationDuration();
		const auto updater = [this] { update(); };
		const auto transition = expressive
			? anim::transition(anim::expressiveSpatial)
			: anim::linear;
		_a_left.start(updater, from.left, to.left, duration, transition);
		_a_width.start(updater, from.width, to.width, duration, transition);
		_callbackAfterMs = crl::now() + duration;
	}
}

int DiscreteSlider::getIndexFromPosition(QPoint pos) {
	const auto count = _sections.size();
	for (auto i = 0; i != count; ++i) {
		if (_sections[i].left + _sections[i].width > pos.x()) {
			return i;
		}
	}
	return count - 1;
}

DiscreteSlider::Section::Section(
	const QString &label,
	const style::TextStyle &st)
: label(st, label)
, contentWidth(Section::label.maxWidth()) {
}

DiscreteSlider::Section::Section(
		const TextWithEntities &label,
		const style::TextStyle &st,
		const Text::MarkedContext &context) {
	this->label.setMarkedText(st, label, kMarkupTextOptions, context);
	contentWidth = Section::label.maxWidth();
}

SettingsSlider::SettingsSlider(
	QWidget *parent,
	const style::SettingsSlider &st)
: DiscreteSlider(parent, st.barSnapToLabel)
, _st(st) {
	if (_st.barRadius > 0) {
		_bar.emplace(_st.barRadius, _st.barFg);
		_barActive.emplace(_st.barRadius, _st.barFgActive);
	}
	setSelectOnPress(_st.ripple.showDuration == 0);
}

const style::SettingsSlider &SettingsSlider::st() const {
	return _st;
}

int SettingsSlider::centerOfSection(int section) const {
	auto result = 0;
	auto index = 0;
	enumerateSections([&](const Section &data) {
		if (index++ == section) {
			result = data.left + (data.width / 2);
			return false;
		}
		return true;
	});
	return result;
}

void SettingsSlider::fitWidthToSections() {
	const auto widths = countSectionsWidths(0);
	resizeToWidth(ranges::accumulate(widths, .0) + _st.padding * 2);
}

void SettingsSlider::setRippleTopRoundRadius(int radius) {
	_rippleTopRoundRadius = radius;
}

const style::TextStyle &SettingsSlider::getLabelStyle() const {
	return _st.labelStyle;
}

int SettingsSlider::getAnimationDuration() const {
	return _st.duration;
}

void SettingsSlider::resizeSections(int newWidth) {
	const auto count = getSectionsCount();
	if (!count) {
		return;
	}

	const auto sectionWidths = countSectionsWidths(newWidth);

	auto skip = 0;
	auto x = _st.padding * 1.;
	auto sectionWidth = sectionWidths.begin();
	enumerateSections([&](Section &section) {
		Expects(sectionWidth != sectionWidths.end());

		section.left = std::floor(x) + skip;
		x += *sectionWidth;
		section.width = int(base::SafeRound(x)) - (section.left - skip);
		skip += _st.barSkip;
		++sectionWidth;
		return true;
	});
	stopAnimation();
}

std::vector<float64> SettingsSlider::countSectionsWidths(int newWidth) const {
	const auto count = getSectionsCount();
	const auto sectionsWidth = newWidth
		- 2 * _st.padding
		- (count - 1) * _st.barSkip;
	const auto sectionWidth = sectionsWidth / float64(count);

	auto result = std::vector<float64>(count, sectionWidth);
	auto labelsWidth = 0;
	auto commonWidth = true;
	enumerateSections([&](const Section &section) {
		labelsWidth += section.contentWidth;
		if (section.contentWidth >= sectionWidth) {
			commonWidth = false;
		}
		return true;
	});
	// If labelsWidth > sectionsWidth we're screwed anyway.
	if (_st.strictSkip || (!commonWidth && labelsWidth <= sectionsWidth)) {
		auto padding = _st.strictSkip
			? (_st.strictSkip / 2.)
			: (sectionsWidth - labelsWidth) / (2. * count);
		auto currentWidth = result.begin();
		enumerateSections([&](const Section &section) {
			Expects(currentWidth != result.end());

			*currentWidth = padding + section.contentWidth + padding;
			++currentWidth;
			return true;
		});
	}
	return result;
}

int SettingsSlider::resizeGetHeight(int newWidth) {
	resizeSections(newWidth);
	return _st.height;
}

void SettingsSlider::startRipple(int sectionIndex) {
	if (!_st.ripple.showDuration) {
		return;
	}
	auto index = 0;
	enumerateSections([this, &index, sectionIndex](Section &section) {
		if (index++ == sectionIndex) {
			if (!section.ripple) {
				auto mask = prepareRippleMask(sectionIndex, section);
				section.ripple = std::make_unique<RippleAnimation>(
					_st.ripple,
					std::move(mask),
					[this] { update(); });
			}
			const auto point = mapFromGlobal(QCursor::pos());
			const auto expressivePill = anim::ExpressiveEnabled()
				&& _st.barSnapToLabel;
			const auto pillRect = expressivePill
				? ComputeSectionExpressivePillRect(
					section.left,
					section.width,
					section.contentWidth,
					width(),
					height(),
					_st)
				: QRect();
			const auto offset = (expressivePill && !pillRect.isEmpty())
				? pillRect.topLeft()
				: QPoint(section.left, 0);
			section.ripple->add(point - offset);
			return false;
		}
		return true;
	});
}

QImage SettingsSlider::prepareRippleMask(
		int sectionIndex,
		const Section &section) {
	if (anim::ExpressiveEnabled() && _st.barSnapToLabel) {
		const auto pillRect = ComputeSectionExpressivePillRect(
			section.left,
			section.width,
			section.contentWidth,
			width(),
			height(),
			_st);
		const auto maskSize = QSize(
			std::max(1, pillRect.width()),
			std::max(1, pillRect.height()));
		return RippleAnimation::RoundRectMask(maskSize, maskSize.height() / 2);
	}
	const auto size = QSize(section.width, height() - _st.rippleBottomSkip);
	if (!_rippleTopRoundRadius
		|| (sectionIndex > 0 && sectionIndex + 1 < getSectionsCount())) {
		return RippleAnimation::RectMask(size);
	}
	return RippleAnimation::MaskByDrawer(size, false, [&](QPainter &p) {
		const auto plusRadius = _rippleTopRoundRadius + 1;
		p.drawRoundedRect(
			0,
			0,
			section.width,
			height() + plusRadius,
			_rippleTopRoundRadius,
			_rippleTopRoundRadius);
		if (sectionIndex > 0) {
			p.fillRect(0, 0, plusRadius, plusRadius, p.brush());
		}
		if (sectionIndex + 1 < getSectionsCount()) {
			p.fillRect(
				section.width - plusRadius,
				0,
				plusRadius,
				plusRadius, p.brush());
		}
	});
}

void SettingsSlider::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);

	const auto clip = e->rect();
	const auto range = DiscreteSlider::getCurrentActiveRange();
	const auto expressivePill = anim::ExpressiveEnabled()
		&& _st.barSnapToLabel;
	if (expressivePill) {
		PaintExpressiveTabPill(
			p,
			clip,
			width(),
			height(),
			_st,
			range.left,
			range.width);
		enumerateSections([&](Section &section) {
			if (!section.ripple) {
				return true;
			}
			const auto activeWidth = _st.barSnapToLabel
				? section.contentWidth
				: section.width;
			const auto activeLeft = section.left
				+ (section.width - activeWidth) / 2;
			const auto divider = std::max(std::min(activeWidth, range.width), 1);
			const auto active = 1.
				- std::clamp(
					std::abs(range.left - activeLeft) / float64(divider),
					0.,
					1.);
			const auto baseColor = anim::color(
				_st.rippleBg,
				_st.rippleBgActive,
				active);
			const auto color = (active > 0.5)
				? anim::with_alpha(baseColor, 0.55)
				: baseColor;
			const auto pillRect = ComputeSectionExpressivePillRect(
				section.left,
				section.width,
				section.contentWidth,
				width(),
				height(),
				_st);
			const auto rx = pillRect.isEmpty() ? section.left : pillRect.x();
			const auto ry = pillRect.isEmpty() ? 0 : pillRect.y();
			section.ripple->paint(
				p,
				rx,
				ry,
				width(),
				&color);
			if (section.ripple->empty()) {
				section.ripple.reset();
			}
			return true;
		});
	}

	const auto drawRect = [&](QRect rect, bool active = false) {
		const auto &bar = active ? _barActive : _bar;
		if (bar) {
			bar->paint(p, rect);
		} else {
			p.fillRect(rect, active ? _st.barFgActive : _st.barFg);
		}
	};
	enumerateSections([&](Section &section) {
		const auto activeWidth = _st.barSnapToLabel
			? section.contentWidth
			: section.width;
		const auto activeLeft = section.left
			+ (section.width - activeWidth) / 2;
		const auto divider = std::max(std::min(activeWidth, range.width), 1);
		const auto active = 1.
			- std::clamp(
				std::abs(range.left - activeLeft) / float64(divider),
				0.,
				1.);
		if (section.ripple && !expressivePill) {
			const auto color = anim::color(
				_st.rippleBg,
				_st.rippleBgActive,
				active);
			section.ripple->paint(p, section.left, 0, width(), &color);
			if (section.ripple->empty()) {
				section.ripple.reset();
			}
		}
		if (!_st.barSnapToLabel) {
			auto from = activeLeft;
			auto tofill = activeWidth;
			if (range.left > from) {
				const auto fill = std::min(tofill, range.left - from);
				drawRect(myrtlrect(from, _st.barTop, fill, _st.barStroke));
				from += fill;
				tofill -= fill;
			}
			if (range.left + activeWidth > from) {
				const auto fill = std::min(
					tofill,
					range.left + activeWidth - from);
				if (fill) {
					drawRect(
						myrtlrect(from, _st.barTop, fill, _st.barStroke),
						true);
					from += fill;
					tofill -= fill;
				}
			}
			if (tofill) {
				drawRect(myrtlrect(from, _st.barTop, tofill, _st.barStroke));
			}
		}
		const auto labelLeft = section.left
			+ (section.width - section.contentWidth) / 2;
		const auto rect = myrtlrect(
			labelLeft,
			_st.labelTop,
			section.contentWidth,
			_st.labelStyle.font->height);
		if (rect.intersects(clip)) {
			p.setPen(anim::pen(_st.labelFg, _st.labelFgActive, active));
			section.label.draw(p, {
				.position = QPoint(labelLeft, _st.labelTop),
				.outerWidth = width(),
				.availableWidth = section.label.maxWidth(),
				.paused = paused(),
			});
		}
		return true;
	});
	if (_st.barSnapToLabel && !expressivePill) {
		const auto add = _st.barStroke / 2;
		const auto from = std::max(range.left - add, 0);
		const auto till = std::min(range.left + range.width + add, width());
		if (from < till) {
			drawRect(
				myrtlrect(from, _st.barTop, till - from, _st.barStroke),
				true);
		}
	}
}

} // namespace Ui
