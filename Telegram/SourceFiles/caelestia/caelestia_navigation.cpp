#include "caelestia/caelestia_navigation.h"

#include "caelestia/caelestia_config.h"
#include "lang/lang_instance.h"
#include "lang/lang_keys.h"
#include "settings/settings_common.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/shadow.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/wrap/vertical_layout_reorder.h"
#include "styles/style_info.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_wallet.h"
#include "styles/style_window.h"
#include "styles/style_window_main_menu.h"

namespace Caelestia::Navigation {
namespace {

constexpr auto kProperty = "caelestia_menu_id";
const auto kDivider = u"divider"_q;
const auto kSettings = u"settings"_q;

[[nodiscard]] bool IsRussianLang() {
	const auto &lang = Lang::GetInstance();
	return lang.id().startsWith(u"ru"_q)
		|| lang.baseId().startsWith(u"ru"_q);
}

[[nodiscard]] QString Loc(const QString &ru, const QString &en) {
	return IsRussianLang() ? ru : en;
}

struct Item {
	QString id;
	Fn<QString()> title;
	const style::icon *icon = nullptr;
};

[[nodiscard]] const std::vector<Item> &Items() {
	static const auto result = std::vector<Item>{
		{
			u"profile"_q,
			[] { return Loc(u"Мой профиль"_q, u"My profile"_q); },
			&st::menuIconProfile,
		},
		{
			u"new_group"_q,
			[] { return Loc(u"Создать группу"_q, u"New group"_q); },
			&st::menuIconGroups,
		},
		{
			u"new_channel"_q,
			[] { return Loc(u"Создать канал"_q, u"New channel"_q); },
			&st::menuIconChannel,
		},
		{
			u"contacts"_q,
			[] { return Loc(u"Контакты"_q, u"Contacts"_q); },
			&st::menuIconUserShow,
		},
		{
			u"calls"_q,
			[] { return Loc(u"Звонки"_q, u"Calls"_q); },
			&st::menuIconPhone,
		},
		{
			u"saved"_q,
			[] { return Loc(u"Избранное"_q, u"Saved messages"_q); },
			&st::menuIconSavedMessages,
		},
		{
			u"wallet"_q,
			[] { return Loc(u"Кошелёк"_q, u"Wallet"_q); },
			&st::walletMenuIcon,
		},
		{
			u"settings"_q,
			[] { return Loc(u"Настройки"_q, u"Settings"_q); },
			&st::menuIconSettings,
		},
		{
			u"ghost"_q,
			[] { return Loc(u"Режим призрака"_q, u"Ghost mode"_q); },
			&st::menuIconStealth,
		},
		{
			u"streamer"_q,
			[] { return Loc(u"Режим стримера"_q, u"Streamer mode"_q); },
			&st::menuIconUserHide,
		},
		{
			u"night"_q,
			[] { return Loc(u"Ночной режим"_q, u"Night mode"_q); },
			&st::menuIconNightMode,
		},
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
				result.push_back(item.id);
			}
		}
		if (result.contains(item.id)) {
			previous = item.id;
		}
	}
	return result;
}

void Save(const QStringList &order, const QStringList &hidden) {
	Config::Instance().setString(u"menu_order"_q, order.join(','));
	Config::Instance().setString(u"menu_hidden"_q, hidden.join(','));
}

[[nodiscard]] object_ptr<Ui::RpWidget> MakeDivider(QWidget *parent) {
	return object_ptr<Ui::PlainShadow>(parent);
}

void AddDragHandle(not_null<Ui::RpWidget*> button) {
	const auto handle = Ui::CreateChild<Ui::RpWidget>(button.get());
	const auto &icon = st::usernamesReorderIcon;
	handle->resize(icon.width(), icon.height());
	handle->setAttribute(Qt::WA_TransparentForMouseEvents);
	handle->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(handle);
		icon.paint(p, 0, 0, handle->width());
	}, handle->lifetime());
	button->sizeValue() | rpl::on_next([=](QSize size) {
		handle->moveToRight(
			st::settingsButtonNoIcon.padding.right(),
			(size.height() - handle->height()) / 2,
			size.width());
	}, handle->lifetime());
}

} // namespace

void ApplyMenuLayout(
		not_null<Ui::VerticalLayout*> menu,
		not_null<QWidget*> holder) {
	auto tagged = base::flat_map<QString, Ui::RpWidget*>();
	auto first = -1;
	for (auto i = 0; i != menu->count(); ++i) {
		const auto widget = menu->widgetAt(i);
		const auto id = widget->property(kProperty).toString();
		if (!id.isEmpty()) {
			tagged.emplace(id, widget.get());
			if (first < 0) {
				first = i;
			}
		}
	}
	if (first < 0) {
		return;
	}
	for (const auto &id : Hidden()) {
		if (id == kSettings) {
			continue;
		}
		const auto i = tagged.find(id);
		if (i != end(tagged)) {
			i->second->hide();
			i->second->setParent(holder);
			tagged.erase(i);
		}
	}
	const auto indexOf = [&](not_null<Ui::RpWidget*> widget) {
		for (auto i = 0; i != menu->count(); ++i) {
			if (menu->widgetAt(i) == widget) {
				return i;
			}
		}
		return -1;
	};
	auto position = first;
	for (const auto &id : Order()) {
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
}

void FillSettings(not_null<Ui::VerticalLayout*> container) {
	const auto rebuild = std::make_shared<Fn<void()>>();
	*rebuild = [=] {
		container->clear();
		auto order = Order();
		auto hidden = Hidden();

		Ui::AddSubsectionTitle(container, rpl::single(Loc(u"Пункты меню"_q, u"Menu items"_q)));
		const auto list = container->add(
			object_ptr<Ui::VerticalLayout>(container));
		const auto dragging = list->lifetime().make_state<bool>(false);
		for (const auto &id : order) {
			const auto item = FindItem(id);
			const auto button = list->add(item
				? Settings::CreateButtonWithIcon(
					list,
					rpl::single(item->title()),
					st::settingsButton,
					{ item->icon })
				: Settings::CreateButtonWithIcon(
					list,
					rpl::single(Loc(u"Разделитель"_q, u"Divider"_q)),
					st::settingsButton,
					{ &st::menuIconRemove }));
			button->setProperty(kProperty, id);
			AddDragHandle(button);
			button->setClickedCallback([=] {
				if (*dragging) {
					return;
				}
				auto order = Order();
				auto hidden = Hidden();
				const auto index = [&] {
					for (auto i = 0; i != list->count(); ++i) {
						if (list->widgetAt(i) == button) {
							return i;
						}
					}
					return -1;
				}();
				if (index >= 0 && index < order.size()) {
					if (id == kSettings) {
						return;
					}
					order.removeAt(index);
					if (id != kDivider) {
						hidden.push_back(id);
					}
					Save(order, hidden);
					crl::on_main(container, [=] { (*rebuild)(); });
				}
			});
		}
		const auto reorder = list->lifetime().make_state<
			Ui::VerticalLayoutReorder>(list);
		reorder->updates(
		) | rpl::on_next([=](Ui::VerticalLayoutReorder::Single data) {
			using State = Ui::VerticalLayoutReorder::State;
			if (data.state == State::Started) {
				*dragging = true;
				return;
			}
			crl::on_main(list, [=] {
				*dragging = false;
			});
			if (data.state != State::Applied) {
				return;
			}
			auto order = QStringList();
			for (auto i = 0; i != list->count(); ++i) {
				order.push_back(
					list->widgetAt(i)->property(kProperty).toString());
			}
			Save(order, Hidden());
		}, list->lifetime());
		reorder->start();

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
			auto order = Order();
			order.push_back(kDivider);
			Save(order, Hidden());
			crl::on_main(container, [=] { (*rebuild)(); });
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
				container->add(Settings::CreateButtonWithIcon(
					container,
					rpl::single(item->title()),
					st::settingsButton,
					{ item->icon }
				))->setClickedCallback([=] {
					auto order = Order();
					auto hidden = Hidden();
					hidden.removeAll(id);
					order.push_back(id);
					Save(order, hidden);
					crl::on_main(container, [=] { (*rebuild)(); });
				});
			}
			Ui::AddDividerText(
				container,
				rpl::single(Loc(
					u"Нажмите на скрытый пункт, чтобы вернуть его в меню."_q,
					u"Click a hidden item to restore it to the menu."_q)));
		}
		container->resizeToWidth(container->width());
	};
	(*rebuild)();
}

} // namespace Caelestia::Navigation
