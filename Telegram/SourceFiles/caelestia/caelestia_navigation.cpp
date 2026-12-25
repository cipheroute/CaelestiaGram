#include "caelestia/caelestia_navigation.h"

#include "base/event_filter.h"
#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_theme.h"
#include "lang/lang_instance.h"
#include "lang/lang_keys.h"
#include "settings/settings_common.h"
#include "ui/effects/animations.h"
#include "ui/effects/animation_value.h"
#include "ui/painter.h"
#include "ui/ui_utility.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/shadow.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "styles/style_info.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_wallet.h"
#include "styles/style_window.h"
#include "styles/style_window_main_menu.h"

#include <QtCore/QPointer>
#include <QtGui/QAction>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QApplication>

namespace Caelestia::Navigation {
namespace {

constexpr auto kProperty = "caelestia_menu_id";
constexpr auto kAnchorProperty = "caelestia_menu_anchor";
const auto kDivider = u"divider"_q;
const auto kSettings = u"settings"_q;

[[nodiscard]] QString TgLoc(const QString &ru, const QString &en) {
	return Caelestia::Loc(ru, en);
}

struct Item {
	QString id;
	QString ru;
	QString en;
	const style::icon *icon = nullptr;
};

[[nodiscard]] QString ItemTitle(const Item &item, bool russian) {
	return russian ? item.ru : item.en;
}

[[nodiscard]] const std::vector<Item> &Items() {
	static const auto result = std::vector<Item>{
		{ u"profile"_q, u"Мой профиль"_q, u"My profile"_q, &st::menuIconProfile },
		{ u"new_group"_q, u"Создать группу"_q, u"New group"_q, &st::menuIconGroups },
		{ u"new_channel"_q, u"Создать канал"_q, u"New channel"_q, &st::menuIconChannel },
		{ u"contacts"_q, u"Контакты"_q, u"Contacts"_q, &st::menuIconUserShow },
		{ u"calls"_q, u"Звонки"_q, u"Calls"_q, &st::menuIconPhone },
		{ u"saved"_q, u"Избранное"_q, u"Saved messages"_q, &st::menuIconSavedMessages },
		{ u"wallet"_q, u"Кошелёк"_q, u"Wallet"_q, &st::walletMenuIcon },
		{ u"settings"_q, u"Настройки"_q, u"Settings"_q, &st::menuIconSettings },
		{ u"ghost"_q, u"Режим призрака"_q, u"Ghost mode"_q, &st::menuIconStealth },
		{ u"streamer"_q, u"Режим стримера"_q, u"Streamer mode"_q, &st::menuIconUserHide },
		{ u"night"_q, u"Ночной режим"_q, u"Night mode"_q, &st::menuIconNightMode },
	};
	return result;
}

[[nodiscard]] const Item *FindItem(const QString &id) {
	for (const auto &item : Items()) {
		if (item.id == id) {
			return &item;
		}
	}
	return nullptr;
}

[[nodiscard]] QStringList Hidden() {
	return String(u"menu_hidden"_q).split(',', Qt::SkipEmptyParts);
}

[[nodiscard]] QStringList Order() {
	auto result = String(u"menu_order"_q).split(',', Qt::SkipEmptyParts);
	const auto hidden = Hidden();
	result.erase(std::remove_if(result.begin(), result.end(), [&](
			const QString &id) {
		return (id != kDivider) && (!FindItem(id) || hidden.contains(id));
	}), result.end());
	auto previous = QString();
	for (const auto &item : Items()) {
		if (!FindItem(item.id)) {
			continue;
		}
		if (!result.contains(item.id) && !hidden.contains(item.id)) {
			const auto after = previous.isEmpty()
				? -1
				: result.indexOf(previous);
			if (after >= 0) {
				result.insert(after + 1, item.id);
			} else {
				result.insert(0, item.id);
			}
		}
		if (result.contains(item.id)) {
			previous = item.id;
		}
	}
	return result;
}

[[nodiscard]] QStringList InsertInOrder(
		QStringList order,
		const QStringList &hidden,
		const QString &targetId) {
	if (order.contains(targetId)
		|| !FindItem(targetId)
		|| hidden.contains(targetId)) {
		return order;
	}
	auto previous = QString();
	for (const auto &item : Items()) {
		if (item.id == targetId) {
			const auto after = previous.isEmpty()
				? -1
				: order.indexOf(previous);
			if (after >= 0) {
				order.insert(after + 1, targetId);
			} else {
				order.insert(0, targetId);
			}
			break;
		}
		if (order.contains(item.id)) {
			previous = item.id;
		}
	}
	return order;
}

void Save(const QStringList &order, const QStringList &hidden) {
	Config::Instance().setString(u"menu_order"_q, order.join(','));
	Config::Instance().setString(u"menu_hidden"_q, hidden.join(','));
}

[[nodiscard]] object_ptr<Ui::RpWidget> MakeDivider(QWidget *parent) {
	auto result = object_ptr<Ui::PlainShadow>(parent);
	result->setProperty(kProperty, kDivider);
	return result;
}

void AddDragHandle(not_null<Ui::RpWidget*> button) {
	const auto handle = Ui::CreateChild<Ui::RpWidget>(button.get());
	const auto &icon = st::usernamesReorderIcon;
	handle->resize(icon.width(), icon.height());
	handle->setAttribute(Qt::WA_TransparentForMouseEvents);
	handle->show();
	handle->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(handle);
		icon.paint(p, 0, 0, handle->width());
	}, handle->lifetime());
	const auto updatePos = [=](QSize size) {
		if (size.width() > 0 && size.height() > 0) {
			handle->moveToRight(
				st::settingsButtonNoIcon.padding.right(),
				(size.height() - handle->height()) / 2,
				size.width());
		}
	};
	updatePos(button->size());
	button->sizeValue() | rpl::on_next(updatePos, handle->lifetime());
}

[[nodiscard]] Ui::AbstractButton *FindRowButton(Ui::RpWidget *row) {
	if (const auto btn = dynamic_cast<Ui::AbstractButton*>(row)) {
		return btn;
	}
	for (auto *child : row->findChildren<QWidget*>()) {
		if (const auto btn = dynamic_cast<Ui::AbstractButton*>(child)) {
			return btn;
		}
	}
	return nullptr;
}

Fn<void()> AttachCleanReorder(
		not_null<Ui::VerticalLayout*> layout,
		Fn<bool(Ui::RpWidget*)> isDraggable,
		Fn<void()> onReordered,
		Fn<void(bool)> onDragState = nullptr) {
	struct ReorderState {
		struct DropShift {
			QPointer<Ui::RpWidget> widget;
			int startShift = 0;
		};

		QPointer<Ui::RpWidget> pressedRow;
		QPointer<Ui::RpWidget> landingRow;
		QRectF sourceRect;
		QPoint pressGlobalPos;
		int fromIndex = -1;
		int fromDraggablePos = -1;
		int targetSlot = -1;
		bool dragging = false;
		Ui::RpWidget *overlay = nullptr;
		Ui::Animations::Simple lineYAnim;
		Ui::Animations::Simple lineAlphaAnim;
		Ui::Animations::Simple alphaAnim;
		Ui::Animations::Simple dropAnim;
		Ui::Animations::Simple landingAnim;
		std::vector<DropShift> dropShifts;
		float64 lineTargetY = 0.;
		bool lineInitialized = false;
		bool showLine = false;
	};
	const auto state = layout->lifetime().make_state<ReorderState>();
	state->overlay = Ui::CreateChild<Ui::RpWidget>(layout.get());
	state->overlay->setAttribute(Qt::WA_TransparentForMouseEvents);
	state->overlay->setAttribute(Qt::WA_NoSystemBackground);
	state->overlay->setGeometry(layout->rect());
	state->overlay->hide();

	layout->sizeValue() | rpl::on_next([=](QSize size) {
		state->overlay->setGeometry(QRect(QPoint(), size));
	}, state->overlay->lifetime());

	const auto clearButtons = [=] {
		for (auto i = 0; i != layout->count(); ++i) {
			if (const auto btn = FindRowButton(layout->widgetAt(i))) {
				btn->clearState();
			}
		}
	};

	const auto collectDraggable = [=] {
		auto result = std::vector<int>();
		for (auto i = 0; i != layout->count(); ++i) {
			const auto w = layout->widgetAt(i);
			if (!w->isHidden() && isDraggable(w)) {
				result.push_back(i);
			}
		}
		return result;
	};

	const auto finishDropAnim = [=] {
		const auto hadDrop = state->dropAnim.animating()
			|| !state->dropShifts.empty()
			|| state->landingAnim.animating()
			|| state->landingRow != nullptr;
		state->dropAnim.stop();
		state->landingAnim.stop();
		state->landingRow = nullptr;
		state->dropShifts.clear();
		for (auto i = 0; i != layout->count(); ++i) {
			layout->setVerticalShift(i, 0);
		}
		if (!hadDrop) {
			return;
		}
		Ui::InvalidateButtonAncestorCache();
		layout->update();
		for (auto i = 0; i != layout->count(); ++i) {
			layout->widgetAt(i)->update();
		}
	};

	const auto finishDrag = [=](bool apply) {
		if (!state->dragging) {
			state->pressedRow = nullptr;
			state->fromIndex = -1;
			return;
		}
		const auto from = state->fromIndex;
		const auto fromPos = state->fromDraggablePos;
		const auto slot = state->targetSlot;
		if (state->pressedRow) {
			state->sourceRect = state->pressedRow->geometry();
		}

		state->dragging = false;
		state->pressedRow = nullptr;
		state->fromIndex = -1;
		state->fromDraggablePos = -1;
		state->targetSlot = -1;
		layout->unsetCursor();
		clearButtons();

		state->alphaAnim.start(
			[=] { state->overlay->update(); },
			state->alphaAnim.value(1.),
			0.,
			200,
			anim::sineInOut);
		if (state->showLine || state->lineAlphaAnim.value(0.) > 0.005) {
			state->lineAlphaAnim.start(
				[=] { state->overlay->update(); },
				state->lineAlphaAnim.value(state->showLine ? 1. : 0.),
				0.,
				180,
				anim::sineInOut);
		}
		state->showLine = false;

		if (apply) {
			const auto draggable = collectDraggable();
			if (from >= 0
				&& from < layout->count()
				&& fromPos >= 0
				&& fromPos < int(draggable.size())
				&& draggable[fromPos] == from
				&& slot >= 0
				&& slot <= int(draggable.size())
				&& slot != fromPos
				&& slot != fromPos + 1) {
				finishDropAnim();
				auto oldTops = base::flat_map<Ui::RpWidget*, int>();
				for (auto i = 0; i != layout->count(); ++i) {
					const auto w = layout->widgetAt(i);
					oldTops.emplace(w.get(), w->y());
				}
				const auto to = (slot < fromPos)
					? draggable[slot]
					: draggable[slot - 1];
				layout->reorderRows(from, to);
				layout->resizeToWidth(layout->width());
				Ui::InvalidateButtonAncestorCache();

				const auto movedRow = layout->widgetAt(to);
				movedRow->lower();
				state->overlay->show();
				state->overlay->raise();

				state->dropShifts.clear();
				for (auto i = 0; i != layout->count(); ++i) {
					if (i == to) {
						continue;
					}
					const auto w = layout->widgetAt(i);
					if (const auto it = oldTops.find(w.get()); it != end(oldTops)) {
						const auto deltaY = it->second - w->y();
						if (deltaY != 0) {
							state->dropShifts.push_back({ w.get(), deltaY });
							layout->setVerticalShift(i, deltaY);
						}
					}
				}
				if (!state->dropShifts.empty()) {
					state->dropAnim.start(
						[=] {
							const auto t = state->dropAnim.value(1.);
							const auto indexOfWidget = [&](Ui::RpWidget *target) {
								if (!target) {
									return -1;
								}
								for (auto i = 0; i != layout->count(); ++i) {
									if (layout->widgetAt(i) == target) {
										return i;
									}
								}
								return -1;
							};
							for (const auto &item : state->dropShifts) {
								const auto idx = indexOfWidget(item.widget.data());
								if (idx >= 0) {
									layout->setVerticalShift(
										idx,
										base::SafeRound(float64(item.startShift) * (1. - t)));
								}
							}
							state->overlay->update();
							if (!state->dropAnim.animating()) {
								for (auto i = 0; i != layout->count(); ++i) {
									layout->setVerticalShift(i, 0);
								}
								state->dropShifts.clear();
								Ui::InvalidateButtonAncestorCache();
								layout->update();
								for (auto i = 0; i != layout->count(); ++i) {
									layout->widgetAt(i)->update();
								}
							}
						},
						0.,
						1.,
						280,
						anim::transition(anim::emphasizedDecelerate));
				} else {
					layout->update();
					for (auto i = 0; i != layout->count(); ++i) {
						layout->widgetAt(i)->update();
					}
				}

				state->landingRow = movedRow;
				state->landingAnim.start(
					[=] { state->overlay->update(); },
					1.,
					0.,
					380,
					anim::easeOutCubic);

				if (onReordered) {
					onReordered();
				}
			}
		}
		crl::on_main(layout, [=] {
			if (onDragState) {
				onDragState(false);
			}
		});
	};

	const auto updateTarget = [=](QPoint globalPos) {
		const auto draggable = collectDraggable();
		auto fromPos = -1;
		for (auto k = 0; k != int(draggable.size()); ++k) {
			if (draggable[k] == state->fromIndex) {
				fromPos = k;
				break;
			}
		}
		if (fromPos < 0 || draggable.empty()) {
			finishDrag(false);
			return;
		}
		if (state->pressedRow) {
			state->sourceRect = state->pressedRow->geometry();
		}
		const auto localY = layout->mapFromGlobal(globalPos).y();
		auto slot = int(draggable.size());
		for (auto k = 0; k != int(draggable.size()); ++k) {
			const auto w = layout->widgetAt(draggable[k]);
			if (localY < w->y() + w->height() / 2) {
				slot = k;
				break;
			}
		}
		state->fromDraggablePos = fromPos;
		state->targetSlot = slot;

		const auto shouldShowLine = (slot != fromPos && slot != fromPos + 1);
		auto targetY = 0.;
		if (slot == 0) {
			targetY = float64(
				layout->widgetAt(draggable.front())->y() + style::ConvertScale(1));
		} else if (slot == int(draggable.size())) {
			const auto last = layout->widgetAt(draggable.back());
			targetY = float64(
				last->y() + last->height() - style::ConvertScale(1));
		} else {
			const auto prev = layout->widgetAt(draggable[slot - 1]);
			const auto next = layout->widgetAt(draggable[slot]);
			targetY = 0.5 * float64(prev->y() + prev->height() + next->y());
		}

		if (shouldShowLine != state->showLine) {
			if (shouldShowLine) {
				state->lineTargetY = targetY;
				state->lineYAnim.stop();
				state->lineInitialized = true;
				state->lineAlphaAnim.start(
					[=] { state->overlay->update(); },
					state->lineAlphaAnim.value(0.),
					1.,
					200,
					anim::sineInOut);
			} else {
				state->lineAlphaAnim.start(
					[=] { state->overlay->update(); },
					state->lineAlphaAnim.value(1.),
					0.,
					180,
					anim::sineInOut);
			}
			state->showLine = shouldShowLine;
		} else if (shouldShowLine && std::abs(targetY - state->lineTargetY) > 0.5) {
			const auto fromY = state->lineYAnim.value(state->lineTargetY);
			state->lineTargetY = targetY;
			state->lineYAnim.start(
				[=] { state->overlay->update(); },
				fromY,
				targetY,
				240,
				anim::transition(anim::emphasizedDecelerate));
		}
		state->overlay->update();
	};

	state->overlay->paintRequest() | rpl::on_next([=] {
		const auto sourceAlpha = state->alphaAnim.value(state->dragging ? 1. : 0.);
		const auto lineAlpha = state->lineAlphaAnim.value(state->showLine ? 1. : 0.);
		const auto landingAlpha = state->landingAnim.value(0.);
		if (!state->dragging
			&& sourceAlpha <= 0.005
			&& lineAlpha <= 0.005
			&& landingAlpha <= 0.005) {
			state->overlay->hide();
			state->landingRow = nullptr;
			state->lineInitialized = false;
			return;
		}
		auto p = QPainter(state->overlay);
		PainterHighQualityEnabler hq(p);
		auto primary = Caelestia::ThemeManager::Instance().primaryColor();
		if (!primary.isValid()) {
			primary = st::windowBgActive->c;
		}
		const auto drawRowOutline = [&](const QRectF &rowRect, float64 fillA, float64 borderA) {
			const auto insetX = float64(style::ConvertScale(14));
			const auto insetY = float64(style::ConvertScale(2));
			const auto cardRect = rowRect.marginsRemoved(
				QMarginsF(insetX, insetY, insetX, insetY));
			if (cardRect.width() > 2. && cardRect.height() > 2.) {
				const auto radius = std::min(
					float64(style::ConvertScale(12)),
					cardRect.height() / 2.);
				auto fill = primary;
				fill.setAlphaF(fillA);
				auto border = primary;
				border.setAlphaF(borderA);
				p.setBrush(fill);
				p.setPen(QPen(border, std::max(1., float64(style::ConvertScale(1.5)))));
				p.drawRoundedRect(cardRect, radius, radius);
			}
		};
		if (sourceAlpha > 0.005) {
			const auto rowRect = state->pressedRow
				? QRectF(state->pressedRow->geometry())
				: state->sourceRect;
			if (!rowRect.isEmpty()) {
				drawRowOutline(rowRect, 0.08 * sourceAlpha, 0.48 * sourceAlpha);
			}
		}
		if (landingAlpha > 0.005
			&& state->landingRow
			&& state->landingRow->parentWidget() == layout
			&& state->landingRow->isVisible()) {
			drawRowOutline(
				QRectF(state->landingRow->geometry()),
				0.10 * landingAlpha,
				0.42 * landingAlpha);
		}
		if (lineAlpha > 0.005 && state->lineInitialized) {
			const auto y = state->lineYAnim.value(state->lineTargetY);
			const auto insetX = float64(style::ConvertScale(18));
			const auto fullW = std::max(
				0.,
				float64(state->overlay->width()) - 2. * insetX);
			const auto scaleX = 0.88 + 0.12 * lineAlpha;
			const auto lineW = fullW * scaleX;
			const auto leftX = insetX + (fullW - lineW) * 0.5;
			if (lineW > 4.) {
				const auto glowH = float64(style::ConvertScale(5));
				auto glow = primary;
				glow.setAlphaF(0.18 * lineAlpha);
				p.setPen(Qt::NoPen);
				p.setBrush(glow);
				p.drawRoundedRect(
					QRectF(leftX, y - glowH / 2., lineW, glowH),
					glowH / 2.,
					glowH / 2.);

				const auto barH = float64(style::ConvertScale(3));
				auto bar = primary;
				bar.setAlphaF(0.95 * lineAlpha);
				p.setBrush(bar);
				p.drawRoundedRect(
					QRectF(leftX, y - barH / 2., lineW, barH),
					barH / 2.,
					barH / 2.);

				const auto dotR = float64(style::ConvertScale(3)) * lineAlpha;
				p.drawEllipse(QPointF(leftX, y), dotR, dotR);
			}
		}
	}, state->overlay->lifetime());

	layout->shownValue() | rpl::on_next([=](bool shown) {
		if (!shown) {
			if (state->pressedRow) {
				finishDrag(false);
			}
			finishDropAnim();
		}
	}, layout->lifetime());

	base::install_event_filter(layout, qApp, [=](not_null<QEvent*> e) {
		const auto type = e->type();
		if (type == QEvent::WindowDeactivate
			|| type == QEvent::ApplicationDeactivate) {
			if (state->pressedRow) {
				finishDrag(false);
			}
			return base::EventFilterResult::Continue;
		}
		if (type == QEvent::MouseButtonPress) {
			if (!layout->isVisible()) {
				return base::EventFilterResult::Continue;
			}
			const auto me = static_cast<QMouseEvent*>(e.get());
			if (me->button() != Qt::LeftButton) {
				return base::EventFilterResult::Continue;
			}
			const auto globalPos = me->globalPosition().toPoint();
			const auto hit = QApplication::widgetAt(globalPos);
			if (!hit || (hit != layout && !layout->isAncestorOf(hit))) {
				return base::EventFilterResult::Continue;
			}
			const auto localPos = layout->mapFromGlobal(globalPos);
			if (!layout->rect().contains(localPos)) {
				return base::EventFilterResult::Continue;
			}
			for (auto i = 0; i != layout->count(); ++i) {
				const auto w = layout->widgetAt(i);
				if (!w->isHidden()
					&& isDraggable(w)
					&& w->geometry().contains(localPos)) {
					state->pressedRow = w;
					state->pressGlobalPos = globalPos;
					state->fromIndex = i;
					state->dragging = false;
					break;
				}
			}
			return base::EventFilterResult::Continue;
		}
		if (type == QEvent::MouseMove) {
			if (!state->pressedRow) {
				return base::EventFilterResult::Continue;
			}
			const auto me = static_cast<QMouseEvent*>(e.get());
			if (!(me->buttons() & Qt::LeftButton)) {
				finishDrag(state->dragging);
				return base::EventFilterResult::Continue;
			}
			const auto globalPos = me->globalPosition().toPoint();
			if (!state->dragging) {
				const auto threshold = std::max(10, QApplication::startDragDistance());
				if (std::abs(globalPos.y() - state->pressGlobalPos.y()) <= threshold) {
					return base::EventFilterResult::Continue;
				}
				finishDropAnim();
				state->dragging = true;
				state->sourceRect = state->pressedRow->geometry();
				clearButtons();
				if (onDragState) {
					onDragState(true);
				}
				layout->setCursor(Qt::ClosedHandCursor);
				state->overlay->setGeometry(layout->rect());
				state->overlay->show();
				state->overlay->raise();
				state->alphaAnim.start(
					[=] { state->overlay->update(); },
					state->alphaAnim.value(0.),
					1.,
					220,
					anim::sineInOut);
			}
			updateTarget(globalPos);
			return base::EventFilterResult::Continue;
		}
		if (type == QEvent::MouseButtonRelease) {
			if (!state->pressedRow) {
				return base::EventFilterResult::Continue;
			}
			const auto me = static_cast<QMouseEvent*>(e.get());
			if (me->button() != Qt::LeftButton) {
				return base::EventFilterResult::Continue;
			}
			if (state->dragging) {
				finishDrag(true);
				return base::EventFilterResult::Continue;
			}
			state->pressedRow = nullptr;
			state->fromIndex = -1;
			return base::EventFilterResult::Continue;
		}
		return base::EventFilterResult::Continue;
	});

	return [=] {
		if (state->pressedRow) {
			finishDrag(false);
		}
		finishDropAnim();
	};
}

} // namespace

void ApplyMenuLayout(
		not_null<Ui::VerticalLayout*> menu,
		not_null<QWidget*> holder) {
	auto tagged = base::flat_map<QString, Ui::RpWidget*>();
	auto first = -1;
	auto lastTagged = -1;
	for (auto i = 0; i != menu->count(); ++i) {
		const auto widget = menu->widgetAt(i);
		const auto id = widget->property(kProperty).toString();
		if (!id.isEmpty()) {
			tagged.emplace(id, widget.get());
			if (first < 0) {
				first = i;
			}
			lastTagged = i;
		}
	}
	if (first < 0) {
		return;
	}
	auto middleUntagged = std::vector<Ui::RpWidget*>();
	for (auto i = first + 1; i < lastTagged; ++i) {
		const auto widget = menu->widgetAt(i);
		if (widget->property(kProperty).toString().isEmpty()) {
			widget->setProperty(kAnchorProperty, true);
			middleUntagged.push_back(widget.get());
		}
	}
	const auto refreshMenu = [=] {
		if (menu->width() > 0) {
			menu->resizeToWidth(menu->width());
		}
		Ui::InvalidateButtonAncestorCache();
		menu->update();
		for (auto i = 0; i != menu->count(); ++i) {
			menu->widgetAt(i)->update();
		}
	};

	for (const auto &id : Hidden()) {
		if (id == kSettings) {
			continue;
		}
		const auto i = tagged.find(id);
		if (i != end(tagged)) {
			if (auto detached = menu->detachRow(i->second)) {
				const auto raw = detached.release();
				raw->hide();
				raw->setParent(holder);
			}
			tagged.erase(i);
		}
	}
	const auto indexOf = [=](not_null<Ui::RpWidget*> widget) {
		for (auto i = 0; i != menu->count(); ++i) {
			if (menu->widgetAt(i) == widget) {
				return i;
			}
		}
		return -1;
	};
	auto position = first;
	const auto order = Order();
	const auto profileFirst = !middleUntagged.empty()
		&& !order.isEmpty()
		&& (order.front() == u"profile"_q)
		&& (tagged.find(u"profile"_q) != end(tagged));
	auto orderStart = 0;
	if (profileFirst) {
		const auto it = tagged.find(u"profile"_q);
		const auto index = indexOf(it->second);
		if (index >= 0) {
			menu->reorderRows(index, position++);
		}
		tagged.erase(it);
		orderStart = 1;
	}
	for (const auto anchor : middleUntagged) {
		const auto index = indexOf(anchor);
		if (index >= 0) {
			menu->reorderRows(index, position++);
		}
	}
	for (auto k = orderStart; k != order.size(); ++k) {
		const auto &id = order[k];
		if (id == kDivider) {
			menu->insert(
				position++,
				MakeDivider(menu),
				style::margins(0, st::mainMenuSkip, 0, st::mainMenuSkip));
			continue;
		}
		const auto i = tagged.find(id);
		if (i == end(tagged)) {
			continue;
		}
		const auto index = indexOf(i->second);
		if (index >= 0) {
			menu->reorderRows(index, position++);
		}
		tagged.erase(i);
	}
	refreshMenu();

	const auto collectOrder = [=] {
		auto result = QStringList();
		for (auto i = 0; i != menu->count(); ++i) {
			const auto w = menu->widgetAt(i);
			if (!w->isHidden()) {
				const auto id = w->property(kProperty).toString();
				if (!id.isEmpty()) {
					result.push_back(id);
				}
			}
		}
		return result;
	};

	struct MenuContextState {
		base::unique_qptr<Ui::PopupMenu> popup;
		Fn<void(Ui::RpWidget*)> installContextFilter;
		Fn<void()> finishReorderAnim;
		QPointer<Ui::RpWidget> transitionGhost;
		Fn<void()> finishTransition;
	};
	const auto ctxState = menu->lifetime().make_state<MenuContextState>();
	const auto finishActiveTransition = [=] {
		if (const auto fn = base::take(ctxState->finishTransition)) {
			fn();
		}
	};
	const auto spawnTransition = [=](
			int atPos,
			int rowH,
			int snapY,
			bool isButtonRow,
			QPixmap snap,
			float64 from,
			float64 to,
			crl::time duration,
			Fn<void(QPointer<Ui::RpWidget>)> onComplete) {
		finishActiveTransition();
		const auto clampedPos = std::clamp(atPos, 0, menu->count());
		const auto menuW = std::max(1, menu->width());
		const auto ghost = menu->insert(
			clampedPos,
			object_ptr<Ui::RpWidget>(menu));
		ctxState->transitionGhost = ghost;
		if (isButtonRow) {
			ghost->setProperty("caelestia_transition_row", true);
		}
		ghost->setAttribute(Qt::WA_TransparentForMouseEvents);
		ghost->setAttribute(Qt::WA_NoSystemBackground);
		const auto startH = std::max(0, int(base::SafeRound(rowH * from)));
		ghost->resize(menuW, startH);
		ghost->show();

		const auto anim = ghost->lifetime().make_state<Ui::Animations::Simple>();
		const auto weakGhost = QPointer<Ui::RpWidget>(ghost);
		ghost->paintRequest() | rpl::on_next([=] {
			if (!weakGhost) {
				return;
			}
			const auto t = std::clamp(anim->value(to), 0., 1.);
			const auto opacity = (from > to)
				? std::pow(t, 1.15)
				: std::clamp(t * 1.15, 0., 1.);
			if (opacity <= 0.005 || weakGhost->height() <= 0) {
				return;
			}
			const auto scale = 0.94 + 0.06 * t;
			auto p = QPainter(weakGhost);
			PainterHighQualityEnabler hq(p);
			p.setClipRect(weakGhost->rect());
			p.setOpacity(opacity);
			const auto logicalW = snap.width() / snap.devicePixelRatio();
			const auto logicalH = snap.height() / snap.devicePixelRatio();
			const auto targetCenter = QPointF(
				weakGhost->width() / 2.,
				weakGhost->height() / 2. + snapY * (1. - t) * 0.5);
			p.translate(targetCenter);
			p.scale(scale, scale);
			p.drawPixmap(
				QRectF(-logicalW / 2., -logicalH / 2., logicalW, logicalH),
				snap,
				QRectF(snap.rect()));
		}, ghost->lifetime());

		const auto complete = [=] {
			if (weakGhost) {
				anim->stop();
			}
			onComplete(weakGhost);
		};
		ctxState->finishTransition = complete;

		anim->start(
			[=] {
				if (!weakGhost) {
					return;
				}
				const auto t = std::clamp(anim->value(to), 0., 1.);
				const auto h = std::max(0, int(base::SafeRound(rowH * t)));
				weakGhost->resize(std::max(1, menu->width()), h);
				weakGhost->update();
				if (!anim->animating()) {
					crl::on_main(menu, [=] {
						finishActiveTransition();
					});
				}
			},
			from,
			to,
			duration,
			anim::transition(anim::emphasizedDecelerate));
	};
	const auto showContextMenu = [=](Ui::RpWidget *target, QPoint globalPos) {
		const auto id = target ? target->property(kProperty).toString() : QString();
		const auto hidden = Hidden();
		if ((id.isEmpty() || id == kSettings) && hidden.isEmpty()) {
			return false;
		}
		ctxState->popup = base::make_unique_q<Ui::PopupMenu>(
			menu,
			st::popupMenuWithIcons);
		const auto rowButton = target ? FindRowButton(target) : nullptr;
		if (const auto extra = rowButton
				? rowButton->findChild<QAction*>(
					u"caelestia_context_extra"_q,
					Qt::FindDirectChildrenOnly)
				: nullptr) {
			const auto isGroups = extra->property("caelestia_is_groups").toBool();
			ctxState->popup->addAction(
				(isGroups
					? tr::lng_menu_my_groups
					: tr::lng_menu_my_channels)(tr::now),
				[=] { extra->trigger(); },
				isGroups ? &st::menuIconGroups : &st::menuIconChannel);
			ctxState->popup->addSeparator();
		}
		if (!id.isEmpty() && id != kSettings) {
			const auto weakTarget = QPointer<Ui::RpWidget>(target);
			ctxState->popup->addAction(
				TgLoc(u"Скрыть пункт"_q, u"Hide item"_q),
				[=] {
					if (!weakTarget) {
						return;
					}
					const auto currentTarget = weakTarget.data();
					if (ctxState->finishReorderAnim) {
						ctxState->finishReorderAnim();
					}
					finishActiveTransition();
					auto order = collectOrder();
					auto nextHidden = Hidden();
					if (id == kDivider) {
						auto ordIdx = 0;
						for (auto i = 0; i != menu->count(); ++i) {
							const auto w = menu->widgetAt(i);
							if (w == currentTarget) {
								if (ordIdx < order.size()) {
									order.removeAt(ordIdx);
								}
								break;
							}
							if (!w->isHidden()
								&& !w->property(kProperty).toString().isEmpty()) {
								++ordIdx;
							}
						}
					} else {
						order.removeAll(id);
						if (!nextHidden.contains(id)) {
							nextHidden.push_back(id);
						}
					}
					const auto targetIdx = indexOf(currentTarget);
					const auto rowH = currentTarget->height()
						+ ((id == kDivider) ? 2 * st::mainMenuSkip : 0);
					const auto snapY = (id == kDivider) ? st::mainMenuSkip : 0;
					const auto snap = (!anim::Disabled()
							&& currentTarget->width() > 0
							&& currentTarget->height() > 0)
						? Ui::GrabWidget(currentTarget)
						: QPixmap();
					Save(order, nextHidden);
					if (auto detached = menu->detachRow(currentTarget)) {
						if (id == kDivider) {
							detached.destroy();
						} else {
							const auto raw = detached.release();
							raw->hide();
							raw->setParent(holder);
						}
					}
					if (anim::Disabled()
						|| targetIdx < 0
						|| rowH <= 0
						|| snap.isNull()) {
						refreshMenu();
						return;
					}
					spawnTransition(
						targetIdx,
						rowH,
						snapY,
						id != kDivider,
						snap,
						1.0,
						0.0,
						240,
						[=](QPointer<Ui::RpWidget> ghost) {
							if (ghost) {
								delete ghost.data();
							}
							refreshMenu();
						});
				},
				&st::menuIconDelete);
		}
		if (!hidden.isEmpty()) {
			if (!ctxState->popup->empty()) {
				ctxState->popup->addSeparator();
			}
			for (const auto &hiddenId : hidden) {
				if (const auto item = FindItem(hiddenId)) {
					ctxState->popup->addAction(
						TgLoc(u"Показать: "_q, u"Show: "_q)
							+ ItemTitle(*item, IsRussianUi()),
						[=] {
							if (ctxState->finishReorderAnim) {
								ctxState->finishReorderAnim();
							}
							finishActiveTransition();
							auto nextHidden = Hidden();
							nextHidden.removeAll(hiddenId);
							const auto nextOrder = InsertInOrder(
								collectOrder(),
								nextHidden,
								hiddenId);
							Save(nextOrder, nextHidden);
							const auto slot = nextOrder.indexOf(hiddenId);
							QPointer<Ui::RpWidget> restoredChild;
							auto restoredPos = menu->count();
							for (auto *child : holder->findChildren<Ui::RpWidget*>(
									QString(),
									Qt::FindDirectChildrenOnly)) {
								if (child->property(kProperty).toString() == hiddenId) {
									auto insertPos = menu->count();
									if (hiddenId == u"profile"_q && slot == 0) {
										for (auto i = 0; i != menu->count(); ++i) {
											const auto w = menu->widgetAt(i);
											if (!w->property(kProperty).toString().isEmpty()
												|| w->property(kAnchorProperty).toBool()) {
												insertPos = i;
												break;
											}
										}
									} else if (slot >= 0 && slot + 1 < nextOrder.size()) {
										auto taggedSeen = 0;
										for (auto i = 0; i != menu->count(); ++i) {
											const auto w = menu->widgetAt(i);
											if (!w->isHidden()
												&& !w->property(kProperty).toString().isEmpty()) {
												if (taggedSeen == slot) {
													insertPos = i;
													break;
												}
												++taggedSeen;
											}
										}
									} else {
										for (auto i = menu->count(); i > 0; --i) {
											if (!menu->widgetAt(i - 1)->property(kProperty).toString().isEmpty()) {
												insertPos = i;
												break;
											}
										}
									}
									child->show();
									menu->insert(insertPos, object_ptr<Ui::RpWidget>::fromRaw(child));
									if (hiddenId == u"wallet"_q) {
										if (const auto wrap = dynamic_cast<Ui::SlideWrap<Ui::SettingsButton>*>(child)) {
											wrap->toggle(wrap->toggled(), anim::type::instant);
										}
									}
									if (ctxState->installContextFilter) {
										ctxState->installContextFilter(child);
									}
									restoredChild = child;
									restoredPos = insertPos;
									break;
								}
							}
							refreshMenu();
							if (!restoredChild
								|| anim::Disabled()
								|| restoredChild->isHidden()
								|| restoredChild->width() <= 0
								|| restoredChild->height() <= 0) {
								return;
							}
							const auto rowH = restoredChild->height();
							const auto snap = Ui::GrabWidget(restoredChild);
							if (snap.isNull()) {
								return;
							}
							if (auto d = menu->detachRow(restoredChild.data())) {
								const auto raw = d.release();
								raw->hide();
								raw->setParent(holder);
							}
							spawnTransition(
								restoredPos,
								rowH,
								0,
								true,
								snap,
								0.0,
								1.0,
								260,
								[=](QPointer<Ui::RpWidget> ghost) {
									auto pos = menu->count();
									if (ghost) {
										for (auto i = 0; i != menu->count(); ++i) {
											if (menu->widgetAt(i) == ghost.data()) {
												pos = i;
												break;
											}
										}
										delete ghost.data();
									}
									if (restoredChild
										&& restoredChild->parentWidget() == holder) {
										restoredChild->show();
										menu->insert(
											std::clamp(pos, 0, menu->count()),
											object_ptr<Ui::RpWidget>::fromRaw(
												restoredChild.data()));
										if (hiddenId == u"wallet"_q) {
											if (const auto wrap = dynamic_cast<Ui::SlideWrap<Ui::SettingsButton>*>(
													restoredChild.data())) {
												wrap->toggle(
													wrap->toggled(),
													anim::type::instant);
											}
										}
										if (ctxState->installContextFilter) {
											ctxState->installContextFilter(
												restoredChild.data());
										}
									}
									refreshMenu();
								});
						},
						item->icon);
				}
			}
		}
		if (ctxState->popup->empty()) {
			ctxState->popup = nullptr;
			return false;
		}
		ctxState->popup->popup(globalPos);
		return true;
	};

	ctxState->installContextFilter = [=](Ui::RpWidget *row) {
		const auto id = row->property(kProperty).toString();
		if (id.isEmpty()) {
			return;
		}
		const auto target = FindRowButton(row)
			? static_cast<Ui::RpWidget*>(FindRowButton(row))
			: row;
		if (target->property("caelestia_ctx_installed").toBool()) {
			return;
		}
		target->setProperty("caelestia_ctx_installed", true);
		base::install_event_filter(target, [=](not_null<QEvent*> e) {
			if (e->type() == QEvent::ContextMenu) {
				const auto ce = static_cast<QContextMenuEvent*>(e.get());
				if (showContextMenu(row, ce->globalPos())) {
					return base::EventFilterResult::Cancel;
				}
			}
			return base::EventFilterResult::Continue;
		});
	};

	for (auto i = 0; i != menu->count(); ++i) {
		ctxState->installContextFilter(menu->widgetAt(i));
	}

	ctxState->finishReorderAnim = AttachCleanReorder(
		menu,
		[](Ui::RpWidget *w) {
			return !w->property(kProperty).toString().isEmpty();
		},
		[=] { Save(collectOrder(), Hidden()); },
		[=](bool active) {
			if (active) {
				finishActiveTransition();
			}
		});
}

void FillSettings(not_null<Ui::VerticalLayout*> container) {
	const auto rebuildState = container->lifetime().make_state<
		std::shared_ptr<Fn<void()>>
	>(std::make_shared<Fn<void()>>());
	const auto weakRebuild = std::weak_ptr<Fn<void()>>(*rebuildState);
	*(*rebuildState) = [container, weakRebuild] {
		container->clear();
		auto order = Order();
		auto hidden = Hidden();

		Ui::AddSubsectionTitle(container, rpl::single(Loc(u"Пункты меню"_q, u"Menu items"_q)));
		const auto list = container->add(
			object_ptr<Ui::VerticalLayout>(container));
		const auto dragging = list->lifetime().make_state<bool>(false);
		const auto busy = list->lifetime().make_state<bool>(false);
		for (const auto &id : order) {
			const auto item = FindItem(id);
			auto rawBtn = item
				? Settings::CreateButtonWithIcon(
					list,
					rpl::single(ItemTitle(*item, IsRussianUi())),
					st::settingsButton,
					{ item->icon })
				: Settings::CreateButtonWithIcon(
					list,
					rpl::single(Loc(u"Разделитель"_q, u"Divider"_q)),
					st::settingsButton,
					{ &st::menuIconRemove });
			const auto button = rawBtn.data();
			const auto wrap = list->add(
				object_ptr<Ui::SlideWrap<Ui::RpWidget>>(
					list,
					std::move(rawBtn)));
			wrap->setProperty(kProperty, id);
			wrap->setDuration(220);
			wrap->finishAnimating();
			AddDragHandle(button);
			button->setClickedCallback([=] {
				if (*dragging || *busy) {
					return;
				}
				auto order = Order();
				auto hidden = Hidden();
				const auto index = [&] {
					for (auto i = 0; i != list->count(); ++i) {
						if (list->widgetAt(i) == wrap) {
							return i;
						}
					}
					return -1;
				}();
				if (index >= 0 && index < order.size()) {
					if (id == kSettings) {
						return;
					}
					*busy = true;
					order.removeAt(index);
					if (id != kDivider) {
						hidden.push_back(id);
					}
					Save(order, hidden);
					wrap->setFinishedCallback([=] {
						crl::on_main(container, [=] {
							if (const auto strong = weakRebuild.lock()) {
								(*strong)();
							}
						});
					});
					wrap->toggle(false, anim::type::normal);
				}
			});
		}
		AttachCleanReorder(
			list,
			[](Ui::RpWidget*) { return true; },
			[=] {
				auto order = QStringList();
				for (auto i = 0; i != list->count(); ++i) {
					order.push_back(
						list->widgetAt(i)->property(kProperty).toString());
				}
				Save(order, Hidden());
			},
			[=](bool active) { *dragging = active; });

		container->add(Settings::CreateButtonWithIcon(
			container,
			rpl::single(Loc(u"Добавить разделитель"_q, u"Add divider"_q)),
			st::settingsButtonActive,
			{
				&st::settingsIconAdd,
				Settings::IconType::Round,
				&st::windowBgActive,
			}
		))->setClickedCallback([=] {
			if (*busy) {
				return;
			}
			*busy = true;
			auto order = Order();
			order.push_back(kDivider);
			Save(order, Hidden());
			crl::on_main(container, [=] {
				if (const auto strong = weakRebuild.lock()) {
					(*strong)();
				}
			});
		});
		Ui::AddDividerText(
			container,
			rpl::single(Loc(
				u"Перетаскивайте пункты для изменения порядка, нажмите чтобы скрыть."_q,
				u"Drag items to reorder, click to hide."_q)));

		if (!hidden.isEmpty()) {
			Ui::AddSubsectionTitle(container, rpl::single(Loc(u"Скрытые пункты"_q, u"Hidden items"_q)));
			for (const auto &id : hidden) {
				const auto item = FindItem(id);
				if (!item) {
					continue;
				}
				auto rawBtn = Settings::CreateButtonWithIcon(
					container,
					rpl::single(ItemTitle(*item, IsRussianUi())),
					st::settingsButton,
					{ item->icon });
				const auto button = rawBtn.data();
				const auto wrap = container->add(
					object_ptr<Ui::SlideWrap<Ui::RpWidget>>(
						container,
						std::move(rawBtn)));
				wrap->setDuration(220);
				wrap->finishAnimating();
				button->setClickedCallback([=] {
					if (*busy) {
						return;
					}
					*busy = true;
					auto order = Order();
					auto hidden = Hidden();
					hidden.removeAll(id);
					order = InsertInOrder(order, hidden, id);
					Save(order, hidden);
					wrap->setFinishedCallback([=] {
						crl::on_main(container, [=] {
							if (const auto strong = weakRebuild.lock()) {
								(*strong)();
							}
						});
					});
					wrap->toggle(false, anim::type::normal);
				});
			}
			Ui::AddDividerText(
				container,
				rpl::single(Loc(
					u"Нажмите на скрытый пункт, чтобы вернуть его в меню."_q,
					u"Click a hidden item to restore it to the menu."_q)));
		}
		container->resizeToWidth(container->width());
		Ui::InvalidateButtonAncestorCache();
		container->update();
	};
	(*(*rebuildState))();
}

} // namespace Caelestia::Navigation
