#include "settings/detailed_settings_button.h"

#include "base/flat_map.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/wrap/wrap.h"
#include "ui/effects/animation_value.h"
#include "ui/effects/animations.h"
#include "ui/abstract_button.h"
#include "ui/painter.h"
#include "ui/ui_utility.h"

#include "styles/palette.h"
#include "styles/style_settings.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QPoint>
#include <QtGui/QPainterPath>

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <utility>

namespace {

[[nodiscard]] bool IsVerticalLayoutOrWrapper(const QWidget *w) {
	return (dynamic_cast<const Ui::VerticalLayout*>(w) != nullptr)
		|| (dynamic_cast<const Ui::SlideWrap<Ui::RpWidget>*>(w) != nullptr)
		|| (dynamic_cast<const Ui::Wrap<Ui::RpWidget>*>(w) != nullptr);
}

[[nodiscard]] const Ui::AbstractButton *ResolveEdgeButton(
		const QWidget *w,
		bool fromBottom,
		int tolerance) {
	if (!w || w->isHidden() || w->height() <= 0 || w->width() <= 0) {
		return nullptr;
	}
	if (const auto button = dynamic_cast<const Ui::AbstractButton*>(w)) {
		return button;
	}
	if (const auto slide = dynamic_cast<const Ui::SlideWrap<Ui::RpWidget>*>(w)) {
		return ResolveEdgeButton(slide->wrapped(), fromBottom, tolerance);
	}
	if (const auto wrap = dynamic_cast<const Ui::Wrap<Ui::RpWidget>*>(w)) {
		const auto inner = wrap->wrapped();
		if (!inner
			|| inner->isHidden()
			|| inner->height() <= 0
			|| inner->width() <= 0) {
			return nullptr;
		}
		const auto edgeGap = fromBottom
			? (wrap->height() - (inner->y() + inner->height()))
			: inner->y();
		return (edgeGap <= tolerance)
			? ResolveEdgeButton(inner, fromBottom, tolerance)
			: nullptr;
	}
	if (const auto layout = dynamic_cast<const Ui::VerticalLayout*>(w)) {
		const QWidget *edgeChild = nullptr;
		auto bestEdge = fromBottom
			? std::numeric_limits<int>::min()
			: std::numeric_limits<int>::max();
		for (auto i = 0; i < layout->count(); ++i) {
			const auto child = layout->widgetAt(i);
			if (child->isHidden()
				|| child->height() <= 0
				|| child->width() <= 0) {
				continue;
			}
			if (fromBottom) {
				const auto childBottom = child->y() + child->height();
				if (childBottom > bestEdge) {
					bestEdge = childBottom;
					edgeChild = child;
				}
			} else {
				const auto childTop = child->y();
				if (childTop < bestEdge) {
					bestEdge = childTop;
					edgeChild = child;
				}
			}
		}
		if (!edgeChild) {
			return nullptr;
		}
		const auto edgeGap = fromBottom
			? (layout->height() - bestEdge)
			: bestEdge;
		return (edgeGap <= tolerance)
			? ResolveEdgeButton(edgeChild, fromBottom, tolerance)
			: nullptr;
	}
	return nullptr;
}

[[nodiscard]] std::pair<bool, bool> ConnectedButtonNeighbors(
		const QWidget &self) {
	const auto tolerance = style::ConvertScale(2);
	const auto alignTolerance = style::ConvertScale(8);
	const auto minButtonWidth = style::ConvertScale(140);
	const auto minButtonHeight = style::ConvertScale(32);

	const auto isConnectableButton = [&](
			const QWidget *candidate,
			const QWidget *ancestor) {
		const auto button = dynamic_cast<const Ui::AbstractButton*>(candidate);
		if (!button
			|| button == &self
			|| button->isHidden()
			|| button->width() <= minButtonWidth
			|| button->height() < minButtonHeight) {
			return false;
		}
		const auto buttonX = button->mapTo(ancestor, QPoint(0, 0)).x();
		const auto selfX = self.mapTo(ancestor, QPoint(0, 0)).x();
		return (std::abs(buttonX - selfX) <= alignTolerance)
			&& (std::abs(button->width() - self.width()) <= alignTolerance);
	};

	auto connectedTop = false;
	auto connectedBottom = false;
	auto searchingTop = true;
	auto searchingBottom = true;

	const QWidget *current = &self;
	while (current && (searchingTop || searchingBottom)) {
		if (current->isHidden()
			|| current->height() <= 0
			|| current->width() <= 0) {
			break;
		}
		const auto parent = current->parentWidget();
		if (!parent) {
			break;
		}

		const auto curLeft = current->x();
		const auto curRight = current->x() + current->width();
		const auto curTop = current->y();
		const auto curBottom = current->y() + current->height();

		const QWidget *prevWidget = nullptr;
		int prevBottom = std::numeric_limits<int>::min();
		const QWidget *nextWidget = nullptr;
		int nextTop = std::numeric_limits<int>::max();

		for (const auto child : parent->children()) {
			const auto w = qobject_cast<const QWidget*>(child);
			if (!w
				|| w == current
				|| w->isHidden()
				|| w->height() <= 0
				|| w->width() <= 0) {
				continue;
			}
			if (w->x() + w->width() <= curLeft || w->x() >= curRight) {
				continue;
			}
			const auto wTop = w->y();
			const auto wBottom = w->y() + w->height();
			if (wBottom <= curTop + tolerance && wTop < curTop) {
				if (wBottom > prevBottom) {
					prevBottom = wBottom;
					prevWidget = w;
				}
			} else if (wTop >= curBottom - tolerance && wBottom > curBottom) {
				if (wTop < nextTop) {
					nextTop = wTop;
					nextWidget = w;
				}
			}
		}

		const auto canAscend = IsVerticalLayoutOrWrapper(parent);
		if (searchingTop) {
			if (prevWidget) {
				if (curTop - prevBottom <= tolerance) {
					connectedTop = isConnectableButton(
						ResolveEdgeButton(prevWidget, true, tolerance),
						parent);
				}
				searchingTop = false;
			} else if (!canAscend || curTop > tolerance) {
				searchingTop = false;
			}
		}

		if (searchingBottom) {
			if (nextWidget) {
				if (nextTop - curBottom <= tolerance) {
					connectedBottom = isConnectableButton(
						ResolveEdgeButton(nextWidget, false, tolerance),
						parent);
				}
				searchingBottom = false;
			} else if (!canAscend
				|| (parent->height() - curBottom) > tolerance) {
				searchingBottom = false;
			}
		}

		if (!canAscend) {
			break;
		}
		current = parent;
	}

	return { connectedTop, connectedBottom };
}

[[nodiscard]] QPainterPath RoundedRectPath(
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
	const auto scale = std::min({ 1., scaleX, scaleY });
	const auto rtl = tl * scale;
	const auto rtr = tr * scale;
	const auto rbr = br * scale;
	const auto rbl = bl * scale;

	auto path = QPainterPath();
	path.moveTo(box.left() + rtl, box.top());
	if (rtr > 0.) {
		path.lineTo(box.right() - rtr, box.top());
		path.arcTo(
			box.right() - 2. * rtr,
			box.top(),
			2. * rtr,
			2. * rtr,
			90.,
			-90.);
	} else {
		path.lineTo(box.right(), box.top());
	}
	if (rbr > 0.) {
		path.lineTo(box.right(), box.bottom() - rbr);
		path.arcTo(
			box.right() - 2. * rbr,
			box.bottom() - 2. * rbr,
			2. * rbr,
			2. * rbr,
			0.,
			-90.);
	} else {
		path.lineTo(box.right(), box.bottom());
	}
	if (rbl > 0.) {
		path.lineTo(box.left() + rbl, box.bottom());
		path.arcTo(
			box.left(),
			box.bottom() - 2. * rbl,
			2. * rbl,
			2. * rbl,
			270.,
			-90.);
	} else {
		path.lineTo(box.left(), box.bottom());
	}
	if (rtl > 0.) {
		path.lineTo(box.left(), box.top() + rtl);
		path.arcTo(
			box.left(),
			box.top(),
			2. * rtl,
			2. * rtl,
			180.,
			-90.);
	} else {
		path.lineTo(box.left(), box.top());
	}
	path.closeSubpath();
	return path;
}

struct DetailedButtonMorphState {
	Ui::Animations::Simple hover;
	Ui::Animations::Simple press;
	const QWidget *cachedParent = nullptr;
	int cachedY = 0;
	int cachedWidth = 0;
	int cachedHeight = 0;
	int cachedParentHeight = 0;
	int cachedParentChildren = 0;
	qint64 cachedNeighborsMs = -10000;
	std::pair<bool, bool> cachedNeighbors = { false, false };
};

base::flat_map<const DetailedSettingsButton*, DetailedButtonMorphState*> sDetailedButtonMorphs;

[[nodiscard]] qint64 DetailedButtonNowMs() {
	static QElapsedTimer sClock;
	if (!sClock.isValid()) {
		sClock.start();
	}
	return sClock.elapsed();
}

[[nodiscard]] DetailedButtonMorphState *FindDetailedButtonMorph(
		const DetailedSettingsButton *button) {
	const auto i = sDetailedButtonMorphs.find(button);
	return (i != end(sDetailedButtonMorphs)) ? i->second : nullptr;
}

[[nodiscard]] DetailedButtonMorphState *EnsureDetailedButtonMorph(
		DetailedSettingsButton *button) {
	if (const auto existing = FindDetailedButtonMorph(button)) {
		return existing;
	}
	const auto state = button->lifetime().make_state<DetailedButtonMorphState>();
	sDetailedButtonMorphs.emplace(button, state);
	button->lifetime().add([button] {
		sDetailedButtonMorphs.erase(button);
	});
	return state;
}

} // namespace

DetailedSettingsButton::DetailedSettingsButton(
	QWidget *parent,
	rpl::producer<QString> title,
	rpl::producer<QString> description,
	Settings::IconDescriptor icon,
	std::optional<rpl::producer<bool>> toggled,
	const style::DetailedSettingsButtonStyle &rowStyle)
: Ui::RippleButton(parent, rowStyle.button.ripple)
, _style(rowStyle)
, _title(0)
, _description(0)
, _toggle(toggled ? std::make_unique<Ui::ToggleView>(
	_style.button.toggle,
	false,
	[this] { rtlupdate(toggleRect()); }) : nullptr)
, _iconForeground(icon.icon)
, _iconBackground(icon.background)
, _iconBackgroundBrush(std::move(icon.backgroundBrush)) {
	std::move(
		title
	) | rpl::on_next([=](const QString &text) {
		_title.setText(
			_style.button.style,
			text,
			kDefaultTextOptions);
		accessibilityNameChanged();
		refreshLayout();
	}, lifetime());
	std::move(
		description
	) | rpl::on_next([=](const QString &text) {
		_description.setText(
			_style.description.style,
			text,
			kDefaultTextOptions);
		refreshLayout();
	}, lifetime());
	if (_toggle) {
		addClickHandler([=] {
			if (!_toggleLocked) {
				_toggle->setChecked(!_toggle->checked(), anim::type::normal);
			}
		});
		std::move(
			*toggled
		) | rpl::on_next([=](bool checked) {
			_toggle->setChecked(checked, anim::type::normal);
		}, lifetime());
		_toggle->checkedChanges() | rpl::on_next([=] {
			accessibilityStateChanged({ .checked = true });
		}, lifetime());
	}
	widthValue() | rpl::on_next([=](int width) {
		if (width > 0) {
			refreshLayout();
		}
	}, lifetime());
}

QString DetailedSettingsButton::accessibilityName() {
	return _title.toString();
}

Ui::AccessibilityState DetailedSettingsButton::accessibilityState() const {
	return { .checkable = bool(_toggle), .checked = toggled() };
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 11, 0)
QAccessible::Role DetailedSettingsButton::accessibilityRole() {
	return _toggle ? QAccessible::Role::Switch : QAccessible::Role::Button;
}
#endif

bool DetailedSettingsButton::toggled() const {
	return _toggle && _toggle->checked();
}

rpl::producer<bool> DetailedSettingsButton::toggledChanges() const {
	return _toggle
		? _toggle->checkedChanges()
		: rpl::never<bool>() | rpl::type_erased;
}

void DetailedSettingsButton::setToggleLocked(bool locked) {
	_toggleLocked = locked;
	if (_toggle) {
		_toggle->setLocked(locked);
	}
}

void DetailedSettingsButton::finishAnimating() {
	if (_toggle) {
		_toggle->finishAnimating();
	}
}

void DetailedSettingsButton::onStateChanged(
		State was,
		StateChangeSource source) {
	const auto wasDisabled = !!(was & StateFlag::Disabled);
	const auto nowDisabled = isDisabled();
	if (!nowDisabled || !isDown()) {
		RippleButton::onStateChanged(was, source);
	}
	if (_toggle) {
		_toggle->setStyle(isOver()
			? _style.button.toggleOver
			: _style.button.toggle);
	}
	if (nowDisabled != wasDisabled) {
		setPointerCursor(!nowDisabled);
	}
	if (const auto morph = EnsureDetailedButtonMorph(this)) {
		if (anim::ExpressiveEnabled()) {
			const auto wasEnabled = !wasDisabled;
			const auto nowEnabled = !nowDisabled;
			const auto overNow = (isOver() || isDown()) && nowEnabled;
			const auto wasOver = (static_cast<bool>(was & StateFlag::Over)
				|| static_cast<bool>(was & StateFlag::Down)) && wasEnabled;
			const auto downNow = isDown() && nowEnabled;
			const auto wasDown = static_cast<bool>(was & StateFlag::Down) && wasEnabled;
			if (overNow != wasOver) {
				morph->hover.start(
					[this] { update(); },
					overNow ? 0. : 1.,
					overNow ? 1. : 0.,
					300,
					anim::transition(anim::expressiveSpatial));
			}
			if (downNow != wasDown) {
				morph->press.start(
					[this] { update(); },
					downNow ? 0. : 1.,
					downNow ? 1. : 0.,
					downNow ? 170 : 280,
					anim::transition(downNow
						? anim::expressiveEffects
						: anim::expressiveSpatial));
			}
		} else {
			morph->hover.stop();
			morph->press.stop();
		}
	}
	update();
}

void DetailedSettingsButton::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	const auto disabled = isDisabled();
	const auto down = isDown() && !disabled;
	const auto over = (isOver() || isDown()) && !disabled;
	if (anim::ExpressiveEnabled()
		&& width() > style::ConvertScale(140)
		&& height() >= style::ConvertScale(32)) {
		p.fillRect(e->rect(), st::boxBg);
		const auto insetX = style::ConvertScale(14);
		const auto gapY = style::ConvertScale(1);
		const auto morph = EnsureDetailedButtonMorph(this);
		const auto nowMs = DetailedButtonNowMs();
		const auto parent = parentWidget();
		const auto parentH = parent ? parent->height() : 0;
		const auto parentChildren = parent ? int(parent->children().size()) : 0;
		if (!morph
			|| morph->cachedParent != parent
			|| morph->cachedY != y()
			|| morph->cachedWidth != width()
			|| morph->cachedHeight != height()
			|| morph->cachedParentHeight != parentH
			|| morph->cachedParentChildren != parentChildren
			|| (nowMs - morph->cachedNeighborsMs) >= 250) {
			const auto neighbors = ConnectedButtonNeighbors(*this);
			if (morph) {
				morph->cachedParent = parent;
				morph->cachedY = y();
				morph->cachedWidth = width();
				morph->cachedHeight = height();
				morph->cachedParentHeight = parentH;
				morph->cachedParentChildren = parentChildren;
				morph->cachedNeighborsMs = nowMs;
				morph->cachedNeighbors = neighbors;
			}
		}
		const auto [connectedTop, connectedBottom] = morph
			? morph->cachedNeighbors
			: ConnectedButtonNeighbors(*this);
		const auto topInset = connectedTop ? (gapY / 2) : gapY;
		const auto bottomInset = connectedBottom ? (gapY - gapY / 2) : gapY;
		const auto pillRect = rect().marginsRemoved(
			QMargins(insetX, topInset, insetX, bottomInset));
		if (!pillRect.isEmpty()) {
			const auto hoverVal = std::clamp(
				morph
					? morph->hover.value(over ? 1. : 0.)
					: (over ? 1. : 0.),
				0.,
				1.);
			const auto pressVal = std::clamp(
				morph
					? morph->press.value(down ? 1. : 0.)
					: (down ? 1. : 0.),
				0.,
				1.);
			const auto outerCorner = float64(style::ConvertScale(20));
			const auto innerCorner = float64(style::ConvertScale(4));
			const auto hoverCorner = float64(style::ConvertScale(14));
			const auto pressCorner = float64(style::ConvertScale(8));
			const auto restTop = connectedTop ? innerCorner : outerCorner;
			const auto restBottom = connectedBottom ? innerCorner : outerCorner;
			const auto hoverTop = restTop + (hoverCorner - restTop) * hoverVal;
			const auto hoverBottom = restBottom + (hoverCorner - restBottom) * hoverVal;
			const auto tl = std::max(
				0.,
				hoverTop + (pressCorner - hoverTop) * pressVal);
			const auto tr = tl;
			const auto bl = std::max(
				0.,
				hoverBottom + (pressCorner - hoverBottom) * pressVal);
			const auto br = bl;
			const auto uniformCorners = (std::abs(tl - bl) < 0.01);
			const auto uniformRadius = std::min({
				tl,
				float64(pillRect.width()) / 2.,
				float64(pillRect.height()) / 2.,
			});
			const auto needPath = !uniformCorners || hasRipple();
			const auto plaquePath = needPath
				? RoundedRectPath(QRectF(pillRect), tl, tr, br, bl)
				: QPainterPath();

			const auto restColor = anim::color(
				st::boxBg->c,
				st::windowBgOver->c,
				0.55);
			const auto hoverColor = anim::color(
				restColor,
				st::windowBgOver->c,
				hoverVal);
			const auto plaqueColor = anim::color(
				hoverColor,
				st::windowBgRipple->c,
				pressVal);
			{
				auto hq = PainterHighQualityEnabler(p);
				p.setPen(Qt::NoPen);
				p.setBrush(plaqueColor);
				if (uniformCorners) {
					p.drawRoundedRect(QRectF(pillRect), uniformRadius, uniformRadius);
				} else {
					p.drawPath(plaquePath);
				}
			}
			if (hasRipple()) {
				p.save();
				auto hq = PainterHighQualityEnabler(p);
				p.setClipPath(
					plaquePath,
					p.hasClipping() ? Qt::IntersectClip : Qt::ReplaceClip);
				paintRipple(p, 0, 0);
				p.restore();
			}
		} else {
			paintRipple(p, 0, 0);
		}
	} else {
		p.fillRect(
			e->rect(),
			over ? _style.button.textBgOver : _style.button.textBg);
		paintRipple(p, 0, 0);
	}

	paintIcon(p);

	p.setPen(over
		? _style.button.textFgOver
		: _style.button.textFg);
	if (_toggle) {
		_title.drawLeftElided(
			p,
			_style.button.padding.left(),
			titleTop(),
			_titleWidth,
			width());
	} else {
		_title.drawLeft(
			p,
			_style.button.padding.left(),
			titleTop(),
			_titleWidth,
			width());
	}
	p.setPen(_style.description.textFg);
	if (_descriptionHeight > 0) {
		_description.drawLeft(
			p,
			_style.button.padding.left(),
			_descriptionTop,
			_descriptionWidth,
			width());
	}

	if (_toggle) {
		const auto toggle = toggleRect();
		_toggle->paint(p, toggle.left(), toggle.top(), width());
	}
}

int DetailedSettingsButton::resizeGetHeight(int newWidth) {
	_titleWidth = textAvailableWidth(newWidth);
	_descriptionWidth
		= std::max(1, _titleWidth - _style.descriptionRightSkip);
	_descriptionTop = descriptionTopValue();
	_descriptionHeight = _description.countHeight(_descriptionWidth);
	return _descriptionTop
		+ _descriptionHeight
		+ _style.descriptionBottomSkip;
}

void DetailedSettingsButton::refreshLayout() {
	Ui::PostponeCall(crl::guard(this, [=] {
		const auto current = widthNoMargins();
		if (current > 0) {
			resizeToWidth(current);
		}
		update();
	}));
}

int DetailedSettingsButton::titleTop() const {
	return _style.button.padding.top();
}

int DetailedSettingsButton::titleHeight() const {
	return _toggle ? _style.button.height : _title.countHeight(_titleWidth);
}

int DetailedSettingsButton::descriptionTopValue() const {
	return titleTop() + titleHeight() + _style.descriptionTopSkip;
}

int DetailedSettingsButton::firstDescriptionLineBottom() const {
	const auto top = (_descriptionTop > 0)
		? _descriptionTop
		: descriptionTopValue();
	return top + std::max(
		_style.description.style.lineHeight,
		_style.description.style.font->height);
}

int DetailedSettingsButton::textAvailableWidth(int outerw) const {
	const auto toggleWidth = _toggle
		? _style.button.toggleSkip + _toggle->getSize().width()
		: 0;
	return std::max(
		1,
		outerw
			- _style.button.padding.left()
			- _style.button.padding.right()
			- toggleWidth);
}

QRect DetailedSettingsButton::toggleRect() const {
	const auto toggle = _toggle->getSize();
	const auto anchorBottom = firstDescriptionLineBottom();
	return QRect(
		width() - _style.button.toggleSkip - toggle.width(),
		(anchorBottom - toggle.height()) / 2,
		toggle.width(),
		toggle.height());
}

QRect DetailedSettingsButton::iconAreaRect() const {
	const auto size = iconSize();
	return QRect(
		_style.button.iconLeft,
		titleTop(),
		size,
		size);
}

QRect DetailedSettingsButton::iconRect() const {
	const auto area = iconAreaRect();
	const auto padding = _style.iconPadding;
	const auto width = std::max(1, area.width() - (2 * padding));
	const auto height = std::max(1, area.height() - (2 * padding));
	return QRect(
		area.x() + padding,
		area.y() + padding,
		width,
		height);
}

QRect DetailedSettingsButton::iconForegroundRect(QRect iconRect) const {
	const auto padding = _style.iconForegroundPadding;
	const auto width = std::max(1, iconRect.width() - (2 * padding));
	const auto height = std::max(1, iconRect.height() - (2 * padding));
	return QRect(
		iconRect.x() + padding,
		iconRect.y() + padding,
		width,
		height);
}

int DetailedSettingsButton::iconSize() const {
	const auto result = firstDescriptionLineBottom() - titleTop();
	return std::max(1, result);
}

void DetailedSettingsButton::paintIcon(QPainter &p) const {
	if (!_iconForeground && !_iconBackground && !_iconBackgroundBrush) {
		return;
	}
	const auto rect = iconRect();
	if (_iconBackground) {
		p.setPen(Qt::NoPen);
		p.setBrush(*_iconBackground);
		{
			auto hq = PainterHighQualityEnabler(p);
			p.drawRoundedRect(rect, _style.iconRadius, _style.iconRadius);
		}
	} else if (_iconBackgroundBrush) {
		p.setPen(Qt::NoPen);
		p.setBrush(*_iconBackgroundBrush);
		{
			auto hq = PainterHighQualityEnabler(p);
			p.drawRoundedRect(rect, _style.iconRadius, _style.iconRadius);
		}
	}
	if (_iconForeground) {
		const auto source = _iconForeground->size();
		if (!source.isEmpty()) {
			const auto foreground = iconForegroundRect(rect);
			if (!_toggle
				&& source.width() <= foreground.width()
				&& source.height() <= foreground.height()) {
				const auto x = foreground.x()
					+ (foreground.width() - source.width()) / 2;
				const auto y = foreground.y()
					+ (foreground.height() - source.height()) / 2;
				_iconForeground->paint(p, x, y, width());
				return;
			}
			const auto scale = std::min(
				double(foreground.width()) / source.width(),
				double(foreground.height()) / source.height());
			const auto shiftX = (foreground.width()
				- (source.width() * scale)) / 2.;
			const auto shiftY = (foreground.height()
				- (source.height() * scale)) / 2.;
			p.save();
			p.setRenderHint(QPainter::SmoothPixmapTransform);
			p.translate(foreground.x() + shiftX, foreground.y() + shiftY);
			p.scale(scale, scale);
			_iconForeground->paint(p, 0, 0, source.width());
			p.restore();
		}
	}
}

not_null<DetailedSettingsButton*> AddDetailedSettingsButton(
		not_null<Ui::VerticalLayout*> container,
		rpl::producer<QString> title,
		rpl::producer<QString> description,
		Settings::IconDescriptor icon,
		rpl::producer<bool> toggled,
		const style::DetailedSettingsButtonStyle &rowStyle) {
	return container->add(object_ptr<DetailedSettingsButton>(
		container,
		std::move(title),
		std::move(description),
		std::move(icon),
		std::move(toggled),
		rowStyle));
}
