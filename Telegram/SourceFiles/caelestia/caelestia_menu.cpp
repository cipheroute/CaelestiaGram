#include "caelestia/caelestia_menu.h"

#include "api/api_common.h"
#include "apiwrap.h"
#include "base/event_filter.h"
#include "base/unixtime.h"
#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_html_export.h"
#include "caelestia/caelestia_innovations.h"
#include "caelestia/caelestia_theme.h"
#include "caelestia/caelestia_tools.h"
#include "core/application.h"
#include "core/file_utilities.h"
#include "data/data_chat_participant_status.h"
#include "data/data_document.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "history/view/controls/history_view_draft_options.h"
#include "lang/lang_instance.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "settings/settings_common.h"
#include "ui/abstract_button.h"
#include "ui/effects/animations.h"
#include "ui/effects/animation_value.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/text/format_values.h"
#include "ui/text/text_entity.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/menu/menu_action.h"
#include "ui/widgets/menu/menu_common.h"
#include "ui/widgets/menu/menu_item_base.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_chat.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QLocale>
#include <QtCore/QPointer>
#include <QtCore/QRegularExpression>
#include <QtCore/QUrl>
#include <QtGui/QClipboard>
#include <QtGui/QFontMetrics>
#include <QtGui/QGuiApplication>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QScreen>
#include <QtWidgets/QApplication>

#include <algorithm>
#include <vector>

namespace Caelestia {
namespace {

constexpr auto kMaxQuickActions = 5;

[[nodiscard]] QString TgLoc(const QString &ru, const QString &en) {
	return Caelestia::Loc(ru, en);
}

class DetailAction final : public Ui::Menu::ItemBase {
public:
	DetailAction(
		not_null<Ui::Menu::Menu*> parent,
		const style::Menu &st,
		const style::icon *icon,
		const QString &title,
		const QString &value);

	bool isEnabled() const override;
	not_null<QAction*> action() const override;

protected:
	int contentHeight() const override;
	void paintEvent(QPaintEvent *e) override;

private:
	const not_null<Ui::Menu::Menu*> _menu;
	const not_null<QAction*> _dummyAction;
	const style::Menu &_st;
	const style::icon *_icon = nullptr;
	const QString _title;
	const QString _value;
	int _height = 0;

};

DetailAction::DetailAction(
	not_null<Ui::Menu::Menu*> parent,
	const style::Menu &st,
	const style::icon *icon,
	const QString &title,
	const QString &value)
: ItemBase(parent, st)
, _menu(parent)
, _dummyAction(Ui::CreateChild<QAction>(parent.get()))
, _st(st)
, _icon(icon)
, _title(title)
, _value(value) {
	_height = _st.itemPadding.top()
		+ _st.itemStyle.font->height
		+ st::normalFont->height
		+ _st.itemPadding.bottom();
	setMinWidth(_st.itemPadding.left()
		+ std::max(
			_st.itemStyle.font->width(_title),
			st::normalFont->width(_value))
		+ _st.itemPadding.right());
	fitToMenuWidth();
	setProperty("caelestia_pill_hover", true);
	enableMouseSelecting();
	setActionTriggered([=] {
		QGuiApplication::clipboard()->setText(_value);
	});
}

bool DetailAction::isEnabled() const {
	return true;
}

not_null<QAction*> DetailAction::action() const {
	return _dummyAction;
}

int DetailAction::contentHeight() const {
	return _height;
}

void DetailAction::paintEvent(QPaintEvent *e) {
	auto p = Painter(this);
	const auto selected = isSelected();
	p.fillRect(rect(), _st.itemBg);
	const auto parent = parentWidget();
	const auto glideRectVar = parent
		? parent->property("caelestia_menu_hover_rect")
		: QVariant();
	const auto glideAlphaVar = parent
		? parent->property("caelestia_menu_hover_alpha")
		: QVariant();
	const auto insetX = style::ConvertScale(6);
	const auto insetY = style::ConvertScale(2);
	const auto pillRect = QRectF(
		insetX,
		insetY,
		width() - 2 * insetX,
		_height - 2 * insetY);
	if (glideRectVar.isValid() && glideAlphaVar.isValid()) {
		const auto alpha = std::clamp(glideAlphaVar.toDouble(), 0., 1.);
		const auto menuPill = glideRectVar.toRectF().translated(-x(), -y());
		const auto bounds = QRectF(0, 0, width(), _height);
		if (alpha > 0.005
			&& !menuPill.isEmpty()
			&& menuPill.intersects(bounds)) {
			auto hq = PainterHighQualityEnabler(p);
			p.save();
			p.setClipRect(
				bounds,
				p.hasClipping() ? Qt::IntersectClip : Qt::ReplaceClip);
			const auto maxR = std::min(menuPill.width(), menuPill.height()) / 2.;
			const auto radius = std::min(float64(style::ConvertScale(14)), maxR);
			auto fill = _st.itemBgOver->c;
			fill.setAlphaF(fill.alphaF() * alpha);
			p.setPen(Qt::NoPen);
			p.setBrush(fill);
			p.drawRoundedRect(menuPill, radius, radius);
			p.restore();
		}
	} else if (selected && pillRect.width() > 0 && pillRect.height() > 0) {
		auto hq = PainterHighQualityEnabler(p);
		const auto maxR = std::min(pillRect.width(), pillRect.height()) / 2.;
		const auto radius = std::min(float64(style::ConvertScale(14)), maxR);
		p.setPen(Qt::NoPen);
		p.setBrush(_st.itemBgOver);
		p.drawRoundedRect(pillRect, radius, radius);
	}
	if (hasRipple()) {
		if (pillRect.width() > 0 && pillRect.height() > 0) {
			auto hq = PainterHighQualityEnabler(p);
			auto clipPath = QPainterPath();
			const auto maxR = std::min(pillRect.width(), pillRect.height()) / 2.;
			const auto radius = std::min(float64(style::ConvertScale(14)), maxR);
			clipPath.addRoundedRect(pillRect, radius, radius);
			p.save();
			p.setClipPath(
				clipPath,
				p.hasClipping() ? Qt::IntersectClip : Qt::ReplaceClip);
			RippleButton::paintRipple(p, 0, 0);
			p.restore();
		} else {
			RippleButton::paintRipple(p, 0, 0);
		}
	}
	if (_icon) {
		_icon->paint(
			p,
			_st.itemIconPosition.x(),
			(_height - _icon->height()) / 2,
			width());
	}
	const auto left = _st.itemPadding.left();
	const auto available = width() - left - _st.itemPadding.right();
	auto top = _st.itemPadding.top();
	p.setFont(_st.itemStyle.font);
	p.setPen(selected ? _st.itemFgOver : _st.itemFg);
	p.drawTextLeft(
		left,
		top,
		width(),
		_st.itemStyle.font->elided(_title, available));
	top += _st.itemStyle.font->height;
	p.setFont(st::normalFont);
	p.setPen(selected ? _st.itemFgShortcutOver : _st.itemFgShortcut);
	p.drawTextLeft(
		left,
		top,
		width(),
		st::normalFont->elided(_value, available));
}

struct QuickEntry {
	QString id;
	std::vector<tr::phrase<>> labels;
	const style::icon *icon = nullptr;
};

[[nodiscard]] const std::vector<QuickEntry> &QuickEntries() {
	static const auto result = std::vector<QuickEntry>{
		{ u"reply"_q, { tr::lng_context_reply_msg }, &st::menuIconReply },
		{ u"delete"_q, { tr::lng_context_delete_msg }, &st::menuIconDelete },
		{
			u"copy"_q,
			{
				tr::lng_context_copy_text,
				tr::lng_context_copy_selected,
				tr::lng_context_copy_image,
			},
			&st::menuIconCopy,
		},
		{ u"edit"_q, { tr::lng_context_edit_msg }, &st::menuIconEdit },
		{
			u"forward"_q,
			{ tr::lng_context_forward_msg },
			&st::menuIconForward,
		},
		{
			u"pin"_q,
			{ tr::lng_context_pin_msg, tr::lng_context_unpin_msg },
			&st::menuIconPin,
		},
		{ u"select"_q, { tr::lng_context_select_msg }, &st::menuIconSelect },
	};
	return result;
}

class QuickRow final : public Ui::Menu::ItemBase {
public:
	QuickRow(
		not_null<Ui::Menu::Menu*> parent,
		const style::Menu &st,
		Fn<void()> hide,
		Fn<void()> hideSubmenus);

	enum class DividerPosition {
		None,
		Top,
		Bottom,
	};

	void addButton(
		not_null<QAction*> action,
		const style::icon *icon,
		const QString &label);
	void setDividerPosition(DividerPosition position);

	bool isEnabled() const override;
	not_null<QAction*> action() const override;

protected:
	int contentHeight() const override;
	void paintEvent(QPaintEvent *e) override;

private:
	void layout();
	void updateHovered();
	[[nodiscard]] int dividerHeight() const;

	const not_null<Ui::Menu::Menu*> _menu;
	const not_null<QAction*> _dummyAction;
	const style::Menu &_st;
	const Fn<void()> _hide;
	const Fn<void()> _hideSubmenus;
	std::vector<not_null<Ui::AbstractButton*>> _buttons;
	std::vector<not_null<QAction*>> _actions;
	DividerPosition _divider = DividerPosition::Bottom;
	int _hovered = -1;
	int _pressed = -1;
	Ui::Animations::Simple _glideXAnim;
	Ui::Animations::Simple _glideAlphaAnim;
	float64 _glideX = 0.;
	float64 _glideTargetX = 0.;
	bool _glideShown = false;

};

QuickRow::QuickRow(
	not_null<Ui::Menu::Menu*> parent,
	const style::Menu &st,
	Fn<void()> hide,
	Fn<void()> hideSubmenus)
: ItemBase(parent, st)
, _menu(parent)
, _dummyAction(Ui::CreateChild<QAction>(parent.get()))
, _st(st)
, _hide(std::move(hide))
, _hideSubmenus(std::move(hideSubmenus)) {
	fitToMenuWidth();
	widthValue() | rpl::on_next([=] {
		layout();
	}, lifetime());
	base::install_event_filter(this, qApp, [=](not_null<QEvent*> e) {
		const auto type = e->type();
		if (type == QEvent::MouseMove
			|| type == QEvent::Leave
			|| type == QEvent::Enter) {
			updateHovered();
		} else if (type == QEvent::MouseButtonPress) {
			const auto me = static_cast<QMouseEvent*>(e.get());
			updateHovered();
			if (me->button() == Qt::LeftButton) {
				if (_hovered >= 0) {
					_pressed = _hovered;
					update();
					return base::EventFilterResult::Cancel;
				}
			} else if (_hovered >= 0) {
				return base::EventFilterResult::Cancel;
			}
		} else if (type == QEvent::MouseButtonRelease && _pressed >= 0) {
			const auto me = static_cast<QMouseEvent*>(e.get());
			if (me->button() != Qt::LeftButton) {
				return base::EventFilterResult::Continue;
			}
			updateHovered();
			const auto pressed = std::exchange(_pressed, -1);
			update();
			if (pressed == _hovered) {
				const auto action = _actions[pressed];
				const auto weak = base::make_weak(this);
				action->trigger();
				if (weak) {
					_hide();
				}
			}
			return base::EventFilterResult::Cancel;
		}
		return base::EventFilterResult::Continue;
	});
}

void QuickRow::updateHovered() {
	const auto global = QCursor::pos();
	const auto local = mapFromGlobal(global);
	const auto top = QApplication::widgetAt(global);
	const auto covered = !top || (top != this && !isAncestorOf(top));
	const auto inRow = isVisible() && !covered && rect().contains(local);
	auto hovered = -1;
	if (inRow) {
		for (auto i = 0; i != int(_buttons.size()); ++i) {
			if (_buttons[i]->geometry().contains(local)) {
				hovered = i;
				break;
			}
		}
		if (hovered >= 0 && _hideSubmenus) {
			_hideSubmenus();
		}
		_menu->clearSelection();
	}
	if (_hovered != hovered) {
		if (hovered >= 0 && hovered < int(_buttons.size())) {
			const auto targetX = float64(_buttons[hovered]->x());
			if (!_glideShown) {
				_glideX = _glideTargetX = targetX;
				_glideXAnim.stop();
				_glideShown = true;
				_glideAlphaAnim.start(
					[=] { update(); },
					_glideAlphaAnim.value(0.),
					1.,
					280,
					anim::sineInOut);
			} else {
				const auto fromX = _glideXAnim.value(_glideTargetX);
				_glideTargetX = targetX;
				_glideXAnim.start(
					[=] { update(); },
					fromX,
					targetX,
					260,
					anim::transition(anim::emphasizedDecelerate));
				if (_glideAlphaAnim.value(1.) < 1.) {
					_glideAlphaAnim.start(
						[=] { update(); },
						_glideAlphaAnim.value(1.),
						1.,
						220,
						anim::sineInOut);
				}
			}
		} else if (_glideShown) {
			_glideShown = false;
			_glideAlphaAnim.start(
				[=] { update(); },
				_glideAlphaAnim.value(1.),
				0.,
				260,
				anim::sineInOut);
		}
		_hovered = hovered;
		update();
	}
}

void QuickRow::addButton(
		not_null<QAction*> action,
		const style::icon *icon,
		const QString &label) {
	action->setParent(this);
	const auto button = Ui::CreateChild<Ui::AbstractButton>(this);
	button->setAccessibleName(label);
	button->setPointerCursor(true);
	button->setAttribute(Qt::WA_TransparentForMouseEvents);
	button->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(button);
		icon->paintInCenter(p, button->rect());
	}, button->lifetime());
	_buttons.push_back(button);
	_actions.push_back(action);
	setMinWidth(int(_buttons.size()) * st::caelestiaQuickButtonWidth
		+ style::ConvertScale(28));
	layout();
}

void QuickRow::layout() {
	if (_buttons.empty()) {
		return;
	}
	const auto hPad = style::ConvertScale(14);
	const auto vPad = style::ConvertScale(5);
	const auto available = std::max(0, width() - 2 * hPad);
	const auto count = int(_buttons.size());
	const auto each = available / count;
	const auto topOffset = (_divider == DividerPosition::Top)
		? dividerHeight()
		: 0;
	const auto height = std::max(1, st::caelestiaQuickHeight - 2 * vPad);
	for (auto i = 0; i != count; ++i) {
		_buttons[i]->setGeometry(
			hPad + i * each,
			topOffset + vPad,
			each,
			height);
	}
}

void QuickRow::setDividerPosition(DividerPosition position) {
	if (_divider != position) {
		_divider = position;
		layout();
		update();
	}
}

bool QuickRow::isEnabled() const {
	return false;
}

not_null<QAction*> QuickRow::action() const {
	return _dummyAction;
}

int QuickRow::dividerHeight() const {
	return (_divider != DividerPosition::None) ? style::ConvertScale(11) : 0;
}

int QuickRow::contentHeight() const {
	return st::caelestiaQuickHeight + dividerHeight();
}

void QuickRow::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	const auto topOffset = (_divider == DividerPosition::Top)
		? dividerHeight()
		: 0;
	const auto dockInsetX = style::ConvertScale(10);
	const auto dockInsetY = style::ConvertScale(2);
	const auto dockRect = QRectF(
		dockInsetX,
		topOffset + dockInsetY,
		std::max(0, width() - 2 * dockInsetX),
		std::max(0, st::caelestiaQuickHeight - 2 * dockInsetY));
	if (dockRect.width() > 2. && dockRect.height() > 2.) {
		auto dockBg = _st.itemFg->c;
		dockBg.setAlphaF(0.045);
		p.setPen(Qt::NoPen);
		p.setBrush(dockBg);
		const auto dockR = std::min(
			float64(style::ConvertScale(14)),
			std::min(dockRect.width(), dockRect.height()) / 2.);
		p.drawRoundedRect(dockRect, dockR, dockR);
	}
	const auto glideAlpha = _glideAlphaAnim.value(_glideShown ? 1. : 0.);
	if (glideAlpha > 0.005 && !_buttons.empty()) {
		const auto curX = _glideXAnim.value(_glideTargetX);
		const auto btnW = float64(_buttons.front()->width());
		const auto btnY = float64(_buttons.front()->y());
		const auto btnH = float64(_buttons.front()->height());
		const auto gap = float64(style::ConvertScale(2));
		const auto pillRect = QRectF(
			curX + gap,
			btnY,
			std::max(0., btnW - 2. * gap),
			btnH);
		if (pillRect.width() > 2. && pillRect.height() > 2.) {
			const auto maxR = std::min(pillRect.width(), pillRect.height()) / 2.;
			const auto radius = std::min(
				float64(style::ConvertScale(11)),
				maxR);
			auto fill = anim::color(
				_st.itemBgOver->c,
				_st.itemFg->c,
				(_pressed >= 0) ? 0.18 : 0.12);
			const auto primary = Caelestia::ThemeManager::Instance().primaryColor();
			if (primary.isValid()) {
				fill = anim::color(fill, primary, (_pressed >= 0) ? 0.26 : 0.18);
			}
			fill.setAlphaF(std::clamp(fill.alphaF() * glideAlpha, 0., 1.));
			p.setBrush(fill);
			if (primary.isValid()) {
				auto rim = primary;
				rim.setAlphaF(0.24 * glideAlpha * glideAlpha);
				p.setPen(QPen(rim, std::max(1., float64(st::lineWidth))));
			} else {
				p.setPen(Qt::NoPen);
			}
			p.drawRoundedRect(pillRect, radius, radius);
		}
	}
	if (_divider == DividerPosition::None) {
		return;
	}
	const auto inset = style::ConvertScale(14);
	const auto lineW = width() - 2 * inset;
	if (lineW > 0) {
		const auto y = (_divider == DividerPosition::Top)
			? style::ConvertScale(5)
			: (st::caelestiaQuickHeight + style::ConvertScale(5));
		auto color = _st.itemFg->c;
		color.setAlphaF(0.08);
		p.fillRect(inset, y, lineW, st::lineWidth, color);
	}
}

[[nodiscard]] QString FormatFullDate(TimeId date) {
	const auto parsed = base::unixtime::parse(date);
	return tr::lng_mediaview_date_time(
		tr::now,
		lt_date,
		QLocale().toString(parsed.date(), u"dd.MM.yyyy"_q),
		lt_time,
		QLocale().toString(parsed.time(), u"HH:mm:ss"_q));
}

void FillDetails(
		not_null<Ui::PopupMenu*> menu,
		not_null<HistoryItem*> item) {
	const auto add = [&](
			const style::icon *icon,
			const QString &title,
			const QString &value) {
		menu->addAction(base::make_unique_q<DetailAction>(
			menu->menu(),
			menu->st().menu,
			icon,
			title,
			value));
	};
	add(
		&st::menuIconInfo,
		TgLoc(u"ID сообщения"_q, u"Message ID"_q),
		QString::number(item->id.bare));
	add(
		&st::menuIconChats,
		TgLoc(u"ID чата"_q, u"Chat ID"_q),
		QString::number(
			item->history()->peer->id.value & PeerId::kChatTypeMask));
	if (const auto from = item->from()) {
		add(
			&st::menuIconProfile,
			TgLoc(u"ID отправителя"_q, u"Sender ID"_q),
			QString::number(from->id.value & PeerId::kChatTypeMask));
	}
	add(
		&st::menuIconSchedule,
		TgLoc(u"Дата"_q, u"Date"_q),
		FormatFullDate(item->date()));
	if (const auto edited = item->Get<HistoryMessageEdited>()) {
		if (edited->date) {
			add(
				&st::menuIconEdit,
				TgLoc(u"Изменено"_q, u"Edited"_q),
				FormatFullDate(edited->date));
		}
	}
	if (const auto forwarded = item->Get<HistoryMessageForwarded>()) {
		if (forwarded->originalDate) {
			add(
				&st::menuIconForward,
				TgLoc(u"Переслано"_q, u"Forwarded"_q),
				FormatFullDate(forwarded->originalDate));
		}
	}
	if (const auto media = item->media()) {
		if (const auto document = media->document()) {
			if (!document->filename().isEmpty()) {
				add(
					&st::menuIconFile,
					TgLoc(u"Файл"_q, u"File"_q),
					document->filename());
			}
			add(
				&st::menuIconDownload,
				TgLoc(u"Размер"_q, u"Size"_q),
				Ui::FormatSizeText(document->size));
		}
	}
}

enum class DiffKind {
	Same,
	Added,
	Removed,
};

struct DiffToken {
	QString text;
	DiffKind kind = DiffKind::Same;
};

[[nodiscard]] std::vector<DiffToken> BuildDiffTokens(
		const QString &oldText,
		const QString &newText) {
	const auto splitWords = [](const QString &s) {
		return s.split(
			QRegularExpression(u"\\s+"_q),
			Qt::SkipEmptyParts);
	};
	const auto a = splitWords(oldText);
	const auto b = splitWords(newText);
	const auto n = int(a.size());
	const auto m = int(b.size());

	auto dp = std::vector<std::vector<int>>(
		n + 1,
		std::vector<int>(m + 1, 0));
	for (auto i = n - 1; i >= 0; --i) {
		for (auto j = m - 1; j >= 0; --j) {
			if (a[i] == b[j]) {
				dp[i][j] = dp[i + 1][j + 1] + 1;
			} else {
				dp[i][j] = std::max(dp[i + 1][j], dp[i][j + 1]);
			}
		}
	}

	auto tokens = std::vector<DiffToken>();
	auto i = 0;
	auto j = 0;
	while (i < n || j < m) {
		if (i < n && j < m && a[i] == b[j]) {
			tokens.push_back({ a[i], DiffKind::Same });
			++i;
			++j;
		} else if (j < m && (i == n || dp[i][j + 1] >= dp[i + 1][j])) {
			tokens.push_back({ b[j], DiffKind::Added });
			++j;
		} else {
			tokens.push_back({ a[i], DiffKind::Removed });
			++i;
		}
	}
	return tokens;
}

class DiffBlockWidget final : public Ui::RpWidget {
public:
	DiffBlockWidget(QWidget *parent, std::vector<DiffToken> tokens)
	: RpWidget(parent)
	, _tokens(std::move(tokens)) {
	}

protected:
	int resizeGetHeight(int newWidth) override {
		layoutForWidth(newWidth);
		return _contentHeight;
	}

	void paintEvent(QPaintEvent *e) override {
		if (_lastWidth != width()) {
			layoutForWidth(width());
		}
		auto p = QPainter(this);
		p.setRenderHint(QPainter::Antialiasing, true);

		const auto baseFont = st::boxLabel.style.font->f;
		auto boldFont = baseFont;
		boldFont.setBold(true);
		auto strikeFont = baseFont;
		strikeFont.setStrikeOut(true);

		for (const auto &item : _placed) {
			switch (item.kind) {
			case DiffKind::Removed:
				p.setPen(Qt::NoPen);
				p.setBrush(QColor(235, 87, 87, 52));
				p.drawRoundedRect(item.pillRect, 4, 4);
				p.setFont(strikeFont);
				p.setPen(QColor(255, 115, 115));
				break;
			case DiffKind::Added:
				p.setPen(Qt::NoPen);
				p.setBrush(QColor(76, 175, 80, 52));
				p.drawRoundedRect(item.pillRect, 4, 4);
				p.setFont(boldFont);
				p.setPen(QColor(115, 224, 130));
				break;
			case DiffKind::Same:
				p.setFont(baseFont);
				p.setPen(st::boxLabel.textFg->c);
				break;
			}
			p.drawText(
				item.textRect,
				Qt::AlignLeft | Qt::AlignVCenter,
				item.text);
		}
	}

private:
	struct PlacedToken {
		QString text;
		DiffKind kind = DiffKind::Same;
		QRect pillRect;
		QRect textRect;
	};

	void layoutForWidth(int availableWidth) {
		_lastWidth = availableWidth;
		_placed.clear();
		if (availableWidth <= 0 || _tokens.empty()) {
			_contentHeight = 0;
			return;
		}

		const auto baseFont = st::boxLabel.style.font->f;
		auto boldFont = baseFont;
		boldFont.setBold(true);
		auto strikeFont = baseFont;
		strikeFont.setStrikeOut(true);

		const auto fmBase = QFontMetrics(baseFont);
		const auto fmBold = QFontMetrics(boldFont);
		const auto fmStrike = QFontMetrics(strikeFont);

		constexpr auto kPadX = 5;
		constexpr auto kPadY = 2;
		constexpr auto kLineGap = 4;
		const auto spaceW = std::max(4, fmBase.horizontalAdvance(u' '));
		const auto lineTextH = std::max({
			fmBase.height(),
			fmBold.height(),
			fmStrike.height(),
		});
		const auto pillH = lineTextH + kPadY * 2;
		const auto lineStep = pillH + kLineGap;

		auto x = 0;
		auto y = 0;
		for (const auto &token : _tokens) {
			const auto &fm = (token.kind == DiffKind::Added)
				? fmBold
				: (token.kind == DiffKind::Removed)
				? fmStrike
				: fmBase;
			const auto textW = fm.horizontalAdvance(token.text);
			const auto isPill = (token.kind != DiffKind::Same);
			const auto boxW = textW + (isPill ? kPadX * 2 : 0);

			if (x > 0 && x + boxW > availableWidth) {
				x = 0;
				y += lineStep;
			}
			const auto pillRect = QRect(x, y, boxW, pillH);
			const auto textRect = isPill
				? QRect(x + kPadX, y + kPadY, textW, lineTextH)
				: QRect(x, y + kPadY, textW, lineTextH);
			_placed.push_back({
				.text = token.text,
				.kind = token.kind,
				.pillRect = pillRect,
				.textRect = textRect,
			});
			x += boxW + spaceW;
		}
		_contentHeight = y + pillH;
	}

	std::vector<DiffToken> _tokens;
	std::vector<PlacedToken> _placed;
	int _lastWidth = -1;
	int _contentHeight = 0;

};

struct DeletedSummary {
	MsgId id = 0;
	TimeId date = 0;
	QString preview;
};

[[nodiscard]] DeletedSummary ParseDeletedMessage(
		MsgId id,
		const QByteArray &bytes) {
	auto summary = DeletedSummary{ .id = id };
	if (bytes.isEmpty() || (bytes.size() % sizeof(mtpPrime)) != 0) {
		summary.preview = TgLoc(u"[Сообщение]"_q, u"[Message]"_q);
		return summary;
	}
	auto buffer = mtpBuffer(bytes.size() / sizeof(mtpPrime));
	memcpy(buffer.data(), bytes.constData(), bytes.size());
	auto from = buffer.constData();
	auto message = MTPMessage();
	if (!message.read(from, from + buffer.size())) {
		summary.preview = TgLoc(u"[Сообщение]"_q, u"[Message]"_q);
		return summary;
	}
	message.match([&](const MTPDmessage &data) {
		summary.date = data.vdate().v;
		summary.preview = qs(data.vmessage());
		if (summary.preview.isEmpty() && data.vmedia()) {
			summary.preview = TgLoc(u"[Медиа]"_q, u"[Media]"_q);
		}
	}, [&](const MTPDmessageService &data) {
		summary.date = data.vdate().v;
		summary.preview = TgLoc(u"[Системное сообщение]"_q, u"[System message]"_q);
	}, [&](const MTPDmessageEmpty &) {
		summary.preview = TgLoc(u"[Пустое сообщение]"_q, u"[Empty message]"_q);
	});
	if (summary.preview.isEmpty()) {
		summary.preview = TgLoc(u"[Сообщение]"_q, u"[Message]"_q);
	}
	return summary;
}

void CloseSubmenusOutside(not_null<Ui::PopupMenu*> menu) {
	if (menu->property("caelestia_close_submenus_installed").toBool()) {
		return;
	}
	menu->setProperty("caelestia_close_submenus_installed", true);
	const auto weak = base::make_weak(menu.get());
	base::install_event_filter(menu.get(), qApp, [=](not_null<QEvent*> e) {
		const auto type = e->type();
		if (type != QEvent::MouseMove
			&& type != QEvent::HoverMove
			&& type != QEvent::Enter) {
			return base::EventFilterResult::Continue;
		}
		const auto strong = weak.get();
		if (!strong || !strong->isVisible()) {
			return base::EventFilterResult::Continue;
		}
		const auto cursor = QCursor::pos();
		if (!strong->geometry().contains(cursor)) {
			return base::EventFilterResult::Continue;
		}
		const auto inner = strong->menu();
		if (QRect(inner->mapToGlobal(QPoint()), inner->size()).contains(cursor)) {
			return base::EventFilterResult::Continue;
		}
		auto submenus = std::vector<QPointer<Ui::PopupMenu>>();
		for (const auto widget : QApplication::topLevelWidgets()) {
			const auto popup = dynamic_cast<Ui::PopupMenu*>(widget);
			if (!popup || popup == strong || !popup->isVisible()) {
				continue;
			}
			if (popup->geometry().contains(cursor)) {
				return base::EventFilterResult::Continue;
			}
			submenus.emplace_back(popup);
		}
		for (const auto &popup : submenus) {
			if (popup && popup->isVisible()) {
				popup->hideMenu(true);
			}
		}
		return base::EventFilterResult::Continue;
	});
}

} // namespace

void AddMessageMenuActions(
		not_null<Ui::PopupMenu*> menu,
		not_null<HistoryItem*> item,
		not_null<Window::SessionController*> controller) {
	if (!item->isRegular()) {
		return;
	}
	const auto itemId = item->fullId();
	const auto session = &item->history()->session();

	if (Bool(u"menu_repeat"_q)
		&& item->allowsForward()
		&& Data::CanSendAnything(item->history())) {
		menu->addAction(TgLoc(u"Повторить"_q, u"Repeat"_q), [=] {
			if (const auto item = session->data().message(itemId)) {
				session->api().forwardMessages(
					Data::ResolvedForwardDraft{
						.items = { item },
						.options = Data::ForwardOptions::NoSenderNames,
					},
					Api::SendAction(item->history()));
			}
		}, &st::menuIconRestore);
	}

	if (item->history()->peer->isForum() && item->allowsForward()) {
		menu->addAction(TgLoc(u"Ответить в теме"_q, u"Reply in topic"_q), [=] {
			HistoryView::Controls::ShowReplyToChatBox(
				controller->uiShow(),
				FullReplyTo{ .messageId = itemId });
		}, &st::menuIconReply);
	}

	if (!session->data().caelestiaEditsFor(itemId).empty()) {
		menu->addAction(TgLoc(u"История изменений"_q, u"Edit history"_q), [=] {
			ShowEditHistoryBox(controller, itemId);
		}, &st::menuIconEdit);
	}

	{
		const auto existingDue = FindSnoozeDueAt(session->uniqueId(), itemId);
		const auto snoozeLabel = [&] {
			if (!existingDue) {
				return TgLoc(u"Напомнить позже"_q, u"Remind later"_q);
			}
			const auto dt = QDateTime::fromSecsSinceEpoch(*existingDue);
			const auto today = QDateTime::currentDateTime().date();
			const auto fmt = (dt.date() == today)
				? dt.toString(u"HH:mm"_q)
				: dt.toString(u"dd.MM HH:mm"_q);
			return TgLoc(u"Напоминание (%1)"_q, u"Reminder (%1)"_q).arg(fmt);
		}();
		const auto snoozeAction = menu->addAction(
			snoozeLabel,
			[] {},
			&st::menuIconSchedule);
		snoozeAction->setMenu(Ui::CreateChild<QMenu>(menu->menu().get()));
		const auto sub = menu->ensureSubmenu(
			snoozeAction,
			st::popupMenuWithIcons);
		if (existingDue) {
			sub->addAction(TgLoc(u"Снять напоминание"_q, u"Cancel reminder"_q), [=] {
				CancelSnooze(session->uniqueId(), itemId);
			}, &st::menuIconDelete);
			sub->addSeparator();
		}
		sub->addAction(TgLoc(u"Через 15 мин"_q, u"In 15 min"_q), [=] {
			ScheduleSnooze(session, itemId, 15 * 60);
		});
		sub->addAction(TgLoc(u"Через 1 час"_q, u"In 1 hour"_q), [=] {
			ScheduleSnooze(session, itemId, 60 * 60);
		});
		sub->addAction(TgLoc(u"Через 3 часа"_q, u"In 3 hours"_q), [=] {
			ScheduleSnooze(session, itemId, 3 * 60 * 60);
		});
		sub->addAction(TgLoc(u"Завтра"_q, u"Tomorrow"_q), [=] {
			ScheduleSnooze(session, itemId, 24 * 60 * 60);
		});
	}

	if (const auto media = item->media()) {
		if (const auto document = media->document()) {
			if ((document->isVoiceMessage() || document->isVideoMessage())
				&& !String(u"whisper_command"_q).trimmed().isEmpty()) {
				menu->addAction(TgLoc(u"Расшифровать (Whisper)"_q, u"Transcribe (Whisper)"_q), [=] {
					if (const auto current = session->data().message(itemId)) {
						RunLocalWhisperTranscribe(controller, current);
					}
				}, &st::menuIconInfo);
			}
			if (document->isVideoMessage()) {
				const auto weak = base::make_weak(controller.get());
				menu->addAction(TgLoc(u"Сохранить кружок как MP4"_q, u"Save video note as MP4"_q), [=] {
					const auto strong = weak.get();
					if (!strong) {
						return;
					}
					const auto current = session->data().message(itemId);
					const auto currentMedia = current ? current->media() : nullptr;
					const auto currentDoc = currentMedia
						? currentMedia->document()
						: nullptr;
					if (!currentDoc) {
						return;
					}
					const auto path = currentDoc->filepath(true);
					if (path.isEmpty() || !QFileInfo::exists(path)) {
						strong->showToast(TgLoc(
							u"Сначала дождитесь загрузки кружка"_q,
							u"Wait for video note to download first"_q));
						return;
					}
					FileDialog::GetWritePath(
						Core::App().getFileDialogParent(),
						TgLoc(u"Сохранить кружок как MP4"_q, u"Save video note as MP4"_q),
						u"MP4 Video (*.mp4);;"_q + FileDialog::AllFilesFilter(),
						u"video_note.mp4"_q,
						crl::guard(strong, [=](QString &&result) {
							if (result.isEmpty()) {
								return;
							}
							if (QFile::exists(result)) {
								QFile::remove(result);
							}
							if (QFile::copy(path, result)) {
								strong->showToast(TgLoc(u"Кружок сохранён"_q, u"Video note saved"_q));
							} else {
								strong->showToast(TgLoc(u"Не удалось сохранить файл"_q, u"Failed to save file"_q));
							}
						}));
				}, &st::menuIconDownload);
			}
		}
	}

	if (!item->history()->peer->isUser() || item->from()) {
		const auto fromId = item->from() ? item->from()->id : PeerId(0);
		menu->addAction(TgLoc(u"Все сообщения пользователя"_q, u"All messages from user"_q), [=] {
			if (const auto current = session->data().message(itemId)) {
				const auto from = fromId
					? session->data().peerLoaded(fromId)
					: current->from().get();
				controller->searchMessages(
					QString(),
					current->history(),
					from);
			}
		}, &st::menuIconSearch);
	}

	if (const auto text = item->originalText().text.trimmed(); !text.isEmpty()) {
		menu->addAction(TgLoc(u"Найти в браузере"_q, u"Search in browser"_q), [=] {
			const auto encoded = QString::fromUtf8(
				QUrl::toPercentEncoding(text));
			const auto engine = Int(u"search_engine"_q, 0);
			const auto base = (engine == 1)
				? u"https://duckduckgo.com/?q="_q
				: (engine == 2)
				? u"https://yandex.ru/search/?text="_q
				: u"https://www.google.com/search?q="_q;
			File::OpenUrl(base + encoded);
		}, &st::menuIconSearch);
	}

	if (Bool(u"menu_details"_q)) {
		const auto action = menu->addAction(
			TgLoc(u"Подробности"_q, u"Details"_q),
			[] {},
			&st::menuIconInfo);
		action->setMenu(Ui::CreateChild<QMenu>(menu->menu().get()));
		FillDetails(
			menu->ensureSubmenu(action, st::popupMenuWithIcons),
			item);
	}

	menu->addAction(TgLoc(u"Закрепить в блокноте чата"_q, u"Pin to chat scratchpad"_q), [=] {
		if (const auto current = session->data().message(itemId)) {
			Caelestia::PinMessageToScratchpad(
				current->history()->peer->id.value,
				current->id,
				current->originalText().text);
			controller->showToast(TgLoc(u"Закреплено в блокноте"_q, u"Pinned to scratchpad"_q));
		}
	}, &st::menuIconPin);

	{
		const auto &original = item->originalText();
		auto hasCodeOrDiagram = false;
		for (const auto &entity : original.entities) {
			if (entity.type() == EntityType::Pre
				|| entity.type() == EntityType::Code) {
				hasCodeOrDiagram = true;
				break;
			}
		}
		if (!hasCodeOrDiagram) {
			const auto &t = original.text;
			hasCodeOrDiagram = t.contains(u"{"_q)
				|| t.contains(u"mermaid"_q, Qt::CaseInsensitive)
				|| t.contains(u"flowchart"_q, Qt::CaseInsensitive);
		}
		if (hasCodeOrDiagram) {
			menu->addAction(TgLoc(u"Код: Diff / JSON / Mermaid"_q, u"Code: Diff / JSON / Mermaid"_q), [=] {
				if (const auto current = session->data().message(itemId)) {
					Caelestia::ShowCodeDiffBox(controller, current);
				}
			}, &st::menuIconInfo);
		}
	}

	AddExportSingleHtmlAction(menu, controller, item);
}

void ShowEditHistoryBox(
		not_null<Window::SessionController*> controller,
		FullMsgId itemId) {
	const auto session = &controller->session();
	const auto item = session->data().message(itemId);
	if (!item) {
		return;
	}
	const auto list = session->data().caelestiaEditsFor(itemId);
	const auto current = item->originalText().text;
	const auto showDiff = Bool(u"edit_history_diff"_q, true);

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(TgLoc(u"История изменений"_q, u"Edit history"_q)));
		box->setWidth(st::boxWideWidth);

		const auto addPlain = [&](const QString &title, const QString &text) {
			box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(title),
					st::boxTitle),
				st::boxRowPadding + QMargins(0, 8, 0, 2));
			const auto label = box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(text),
					st::boxLabel));
			label->setSelectable(true);
		};

		const auto addDiff = [&](
				const QString &title,
				const QString &prev,
				const QString &next) {
			box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(title),
					st::boxTitle),
				st::boxRowPadding + QMargins(0, 8, 0, 2));
			box->addRow(
				object_ptr<DiffBlockWidget>(
					box,
					BuildDiffTokens(prev, next)));
		};

		if (showDiff && !list.empty()) {
			addPlain(
				FormatFullDate(list.front().first),
				list.front().second);
			for (auto i = size_t(1); i < list.size(); ++i) {
				addDiff(
					FormatFullDate(list[i].first),
					list[i - 1].second,
					list[i].second);
			}
			addDiff(TgLoc(u"Текущая версия"_q, u"Current version"_q), list.back().second, current);
		} else {
			for (const auto &[date, text] : list) {
				addPlain(FormatFullDate(date), text);
			}
			addPlain(TgLoc(u"Текущая версия"_q, u"Current version"_q), current);
		}

		box->addButton(rpl::single(TgLoc(u"Закрыть"_q, u"Close"_q)), [=] { box->closeBox(); });
	}));
}

void ShowDeletedLogBox(not_null<Window::SessionController*> controller) {
	if (Caelestia::DecoyModeActive()) {
		controller->show(Box([=](not_null<Ui::GenericBox*> box) {
			box->setTitle(rpl::single(TgLoc(u"Журнал удалённых сообщений"_q, u"Deleted messages log"_q)));
			box->setWidth(st::boxWideWidth);
			box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(TgLoc(u"Нет сохранённых удалённых сообщений"_q, u"No saved deleted messages"_q)),
					st::boxLabel),
				st::boxRowPadding);
			box->addButton(rpl::single(TgLoc(u"Закрыть"_q, u"Close"_q)), [=] { box->closeBox(); });
		}));
		return;
	}
	const auto session = &controller->session();
	const auto peers = session->data().caelestiaAllDeletedPeers();

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(TgLoc(u"Журнал удалённых сообщений"_q, u"Deleted messages log"_q)));
		box->setWidth(st::boxWideWidth);

		if (peers.empty()) {
			box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(TgLoc(u"Сохранённых удалённых сообщений нет"_q, u"No saved deleted messages"_q)),
					st::boxLabel),
				st::boxRowPadding);
		} else {
			for (const auto peerId : peers) {
				const auto &stored = session->data().caelestiaDeletedFor(peerId);
				if (stored.empty()) {
					continue;
				}
				const auto peer = session->data().peerLoaded(peerId);
				const auto name = peer
					? peer->name()
					: QString::number(peerId.value & PeerId::kChatTypeMask);
				const auto countText = QString::number(stored.size())
					+ TgLoc(u" сообщ."_q, u" msgs"_q);
				const auto button = box->addRow(
					object_ptr<Ui::SettingsButton>(
						box,
						rpl::single(name),
						st::settingsButtonNoIcon),
					QMargins());
				Settings::CreateRightLabel(
					button,
					rpl::single(countText),
					st::settingsButtonNoIcon,
					rpl::single(name));
				button->setClickedCallback([=] {
					controller->show(Box([=](not_null<Ui::GenericBox*> inner) {
						inner->setTitle(rpl::single(name));
						inner->setWidth(st::boxWideWidth);
						const auto &entries = session->data().caelestiaDeletedFor(
							peerId);
						auto lastId = MsgId(0);
						for (auto it = entries.rbegin();
							it != entries.rend();
							++it) {
							if (!lastId) {
								lastId = it->first;
							}
							const auto parsed = ParseDeletedMessage(
								it->first,
								it->second);
							const auto header = parsed.date
								? FormatFullDate(parsed.date)
								: (u"ID "_q + QString::number(parsed.id.bare));
							inner->addRow(
								object_ptr<Ui::FlatLabel>(
									inner,
									rpl::single(header),
									st::boxTitle),
								st::boxRowPadding + QMargins(0, 6, 0, 2));
							const auto msgLabel = inner->addRow(
								object_ptr<Ui::FlatLabel>(
									inner,
									rpl::single(parsed.preview),
									st::boxLabel),
								st::boxRowPadding);
							msgLabel->setSelectable(true);
						}
						inner->addLeftButton(rpl::single(TgLoc(u"Перейти"_q, u"Jump to chat"_q)), [=] {
							inner->closeBox();
							box->closeBox();
							controller->showPeerHistory(
								peerId,
								Window::SectionShow::Way::ClearStack,
								lastId ? lastId : ShowAtUnreadMsgId);
						});
						inner->addButton(rpl::single(TgLoc(u"Закрыть"_q, u"Close"_q)), [=] {
							inner->closeBox();
						});
					}));
				});
			}
		}

		box->addButton(rpl::single(TgLoc(u"Закрыть"_q, u"Close"_q)), [=] { box->closeBox(); });
	}));
}

QStringList QuickActionIds() {
	auto result = QStringList();
	for (const auto &entry : QuickEntries()) {
		result.push_back(entry.id);
	}
	return result;
}

QString QuickActionTitle(const QString &id) {
	for (const auto &entry : QuickEntries()) {
		if (entry.id == id) {
			return entry.labels.front()(tr::now);
		}
	}
	return id;
}

const style::icon *QuickActionIcon(const QString &id) {
	for (const auto &entry : QuickEntries()) {
		if (entry.id == id) {
			return entry.icon;
		}
	}
	return nullptr;
}

void ApplyQuickActions(
		not_null<Ui::PopupMenu*> menu,
		std::optional<QPoint> globalPos) {
	CloseSubmenusOutside(menu);
	auto hidden = QStringList();
	if (!Bool(u"menu_copy_photo"_q)) {
		hidden.push_back(tr::lng_context_copy_image(tr::now));
	}
	if (!Bool(u"menu_save"_q)) {
		hidden.push_back(tr::lng_context_save_image(tr::now));
		hidden.push_back(tr::lng_context_save_video(tr::now));
		hidden.push_back(tr::lng_context_save_audio(tr::now));
		hidden.push_back(tr::lng_context_save_audio_file(tr::now));
		hidden.push_back(tr::lng_context_save_file(tr::now));
	}
	if (!hidden.isEmpty()) {
		const auto &actions = menu->actions();
		for (auto i = int(actions.size()); i != 0;) {
			const auto action = actions[--i];
			if (!action->isSeparator()
				&& !action->menu()
				&& hidden.contains(action->text())) {
				menu->removeAction(i);
			}
		}
	}
	if (!Bool(u"menu_quick_row"_q)) {
		return;
	}
	const auto ids = String(u"menu_quick_items"_q).split(
		',',
		Qt::SkipEmptyParts);
	struct Found {
		QAction *action = nullptr;
		const style::icon *icon = nullptr;
		QString label;
	};
	auto found = std::vector<Found>();
	for (const auto &id : ids) {
		if (found.size() >= kMaxQuickActions) {
			break;
		}
		const auto entry = ranges::find(QuickEntries(), id, &QuickEntry::id);
		if (entry == end(QuickEntries())) {
			continue;
		}
		for (const auto action : menu->actions()) {
			if (action->isSeparator() || action->menu()) {
				continue;
			}
			const auto text = action->text();
			const auto matches = ranges::any_of(entry->labels, [&](
					const tr::phrase<> &label) {
				return text == label(tr::now);
			});
			if (matches) {
				const auto icon = (text == tr::lng_context_unpin_msg(tr::now))
					? &st::menuIconUnpin
					: entry->icon;
				found.push_back({ action.get(), icon, text });
				break;
			}
		}
	}
	if (found.empty()) {
		return;
	}
	const auto weak = base::make_weak(menu.get());
	auto row = base::make_unique_q<QuickRow>(
		menu->menu(),
		menu->st().menu,
		[=] {
			if (const auto strong = weak.get()) {
				strong->hideMenu();
			}
		},
		[=] {
			const auto strong = weak.get();
			if (!strong) {
				return;
			}
			for (const auto widget : QApplication::topLevelWidgets()) {
				const auto popup = dynamic_cast<Ui::PopupMenu*>(widget);
				if (popup && popup != strong && popup->isVisible()) {
					popup->hideMenu(true);
				}
			}
		});
	for (const auto &entry : found) {
		row->addButton(entry.action, entry.icon, entry.label);
	}
	for (const auto &entry : found) {
		const auto &actions = menu->actions();
		const auto i = ranges::find_if(actions, [&](not_null<QAction*> a) {
			return a.get() == entry.action;
		});
		if (i != end(actions)) {
			menu->removeAction(int(i - begin(actions)));
		}
	}
	auto previousSeparator = true;
	for (auto i = 0; i < int(menu->actions().size());) {
		const auto separator = menu->actions()[i]->isSeparator();
		if (separator && previousSeparator) {
			menu->removeAction(i);
			continue;
		}
		previousSeparator = separator;
		++i;
	}
	while (!menu->empty() && menu->actions().back()->isSeparator()) {
		menu->removeAction(int(menu->actions().size()) - 1);
	}
	const auto pos = globalPos.value_or(QCursor::pos());
	const auto innerH = std::max(
		menu->menu()->height(),
		int(menu->actions().size()) * style::ConvertScale(36));
	const auto menuH = innerH
		+ st::caelestiaQuickHeight
		+ style::ConvertScale(9)
		+ menu->st().scrollPadding.top()
		+ menu->st().scrollPadding.bottom()
		+ style::ConvertScale(56);
	auto spaceAbove = 0;
	auto spaceBelow = 0;
	auto haveBounds = false;
	if (const auto parent = menu->parentWidget()) {
		if (const auto topWin = parent->window(); topWin && topWin->height() > 0) {
			const auto localY = pos.y() - topWin->pos().y();
			if (localY >= 0 && localY <= topWin->height()) {
				spaceAbove = localY;
				spaceBelow = topWin->height() - localY;
				haveBounds = true;
			}
		}
	}
	if (!haveBounds) {
		if (const auto screen = QGuiApplication::screenAt(pos)) {
			const auto avail = screen->availableGeometry();
			spaceAbove = pos.y() - avail.top();
			spaceBelow = avail.bottom() - pos.y();
			haveBounds = true;
		}
	}
	const auto placeAtBottom = haveBounds
		&& (spaceBelow < menuH)
		&& (spaceAbove > spaceBelow);
	if (placeAtBottom) {
		row->setDividerPosition(menu->empty()
			? QuickRow::DividerPosition::None
			: QuickRow::DividerPosition::Top);
		menu->addAction(std::move(row));
	} else {
		row->setDividerPosition(menu->empty()
			? QuickRow::DividerPosition::None
			: QuickRow::DividerPosition::Bottom);
		menu->insertAction(0, std::move(row));
	}
}

} // namespace Caelestia
