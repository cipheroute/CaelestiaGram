/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "tray.h"

#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_streamer.h"

#include "core/application.h"
#include "core/core_settings.h"
#include "core/version.h"
#include "lang/lang_keys.h"
#include "platform/platform_notifications_manager.h"
#include "platform/platform_specific.h"
#include "tray_accounts_menu.h"

#include <QtWidgets/QApplication>

namespace Core {

QString TrayIconToolTip() {
	const auto counter = Core::App().unreadBadge();
	return (counter > 0)
		? u"%1 (%2)"_q.arg(AppName.utf16()).arg(counter)
		: AppName.utf16();
}

Tray::Tray() {
}

void Tray::create() {
	rebuildMenu();
	using WorkMode = Settings::WorkMode;
	if (Core::App().settings().workMode() != WorkMode::WindowOnly) {
		_tray.createIcon();
	}

	Core::App().settings().workModeValue(
	) | rpl::combine_previous(
	) | rpl::on_next([=](WorkMode previous, WorkMode state) {
		const auto wasHasIcon = (previous != WorkMode::WindowOnly);
		const auto nowHasIcon = (state != WorkMode::WindowOnly);
		if (wasHasIcon != nowHasIcon) {
			if (nowHasIcon) {
				_tray.createIcon();
			} else {
				_tray.destroyIcon();
			}
		}
	}, _tray.lifetime());

	Core::App().settings().trayIconMonochromeChanges(
	) | rpl::on_next([=] {
		updateIconCounters();
	}, _tray.lifetime());

	Core::App().passcodeLockChanges(
	) | rpl::on_next([=] {
		rebuildMenu();
	}, _tray.lifetime());

	TrayAccountsMenu::SetupChangesSubscription(
		[=] { rebuildMenu(); },
		_tray.lifetime());

	Caelestia::GhostActiveValue(
	) | rpl::skip(1) | rpl::on_next([=] {
		updateMenuText();
	}, _tray.lifetime());

	Caelestia::Streamer::ActiveValue(
	) | rpl::skip(1) | rpl::on_next([=] {
		updateMenuText();
	}, _tray.lifetime());

	Caelestia::Config::Instance().intChanges(
		u"behavior_preset"_q
	) | rpl::skip(1) | rpl::on_next([=] {
		updateMenuText();
	}, _tray.lifetime());

	Caelestia::Config::Instance().intChanges(
		u"caelestia_language"_q
	) | rpl::skip(1) | rpl::on_next([=] {
		updateMenuText();
	}, _tray.lifetime());

	_tray.iconClicks(
	) | rpl::on_next([=] {
		const auto skipTrayClick = (_lastTrayClickTime > 0)
			&& (crl::now() - _lastTrayClickTime
				< QApplication::doubleClickInterval());
		if (!skipTrayClick) {
			_activeForTrayIconAction = Core::App().isActiveForTrayMenu();
			_minimizeMenuItemClicks.fire({});
			_lastTrayClickTime = crl::now();
		}
	}, _tray.lifetime());
}

void Tray::rebuildMenu() {
	_tray.destroyMenu();
	_tray.createMenu();

	{
		auto minimizeText = _textUpdates.events(
		) | rpl::map([=] {
			_activeForTrayIconAction = Core::App().isActiveForTrayMenu();
			return _activeForTrayIconAction
				? tr::lng_minimize_to_tray(tr::now)
				: tr::lng_open_from_tray(tr::now);
		});

		_tray.addAction(
			std::move(minimizeText),
			[=] { _minimizeMenuItemClicks.fire({}); });
	}

	if (!Core::App().passcodeLocked()) {
		auto notificationsText = _textUpdates.events(
		) | rpl::map([=] {
			return Core::App().settings().desktopNotify()
				? tr::lng_disable_notifications_from_tray(tr::now)
				: tr::lng_enable_notifications_from_tray(tr::now);
		});

		_tray.addAction(
			std::move(notificationsText),
			[=] { toggleSoundNotifications(); });

		auto ghostText = _textUpdates.events(
		) | rpl::map([=] {
			return Caelestia::GhostActive()
				? Caelestia::Loc(u"✓ Режим призрака"_q, u"✓ Ghost mode"_q)
				: Caelestia::Loc(u"Режим призрака"_q, u"Ghost mode"_q);
		});

		_tray.addAction(
			std::move(ghostText),
			[=] { Caelestia::SetGhostAll(!Caelestia::GhostActive()); });

		auto streamerText = _textUpdates.events(
		) | rpl::map([=] {
			return Caelestia::Streamer::Active()
				? Caelestia::Loc(u"✓ Режим стримера"_q, u"✓ Streamer mode"_q)
				: Caelestia::Loc(u"Режим стримера"_q, u"Streamer mode"_q);
		});

		_tray.addAction(
			std::move(streamerText),
			[=] { Caelestia::Streamer::Toggle(); });

		auto presetText = _textUpdates.events(
		) | rpl::map([=] {
			const auto preset = Caelestia::Int(u"behavior_preset"_q, 0);
			const auto name = (preset == 1)
				? Caelestia::Loc(u"Призрак"_q, u"Ghost"_q)
				: (preset == 2)
				? Caelestia::Loc(u"Стример"_q, u"Streamer"_q)
				: (preset == 3)
				? Caelestia::Loc(u"Фокус"_q, u"Focus"_q)
				: Caelestia::Loc(u"Обычный"_q, u"Normal"_q);
			return Caelestia::Loc(u"Профиль: "_q, u"Profile: "_q) + name;
		});

		_tray.addAction(
			std::move(presetText),
			[=] {
				const auto next = (Caelestia::Int(u"behavior_preset"_q, 0) + 1) % 4;
				Caelestia::ApplyBehaviorPreset(next);
			});
	}

	_tray.addAction(tr::lng_quit_from_tray(), [] { Core::Quit(); });

	TrayAccountsMenu::Fill(_tray);

	updateMenuText();
}

void Tray::updateMenuText() {
	_textUpdates.fire({});
}

void Tray::updateIconCounters() {
	_tray.updateIcon();
}

rpl::producer<> Tray::aboutToShowRequests() const {
	return _tray.aboutToShowRequests();
}

rpl::producer<> Tray::showFromTrayRequests() const {
	return rpl::merge(
		_tray.showFromTrayRequests(),
		_minimizeMenuItemClicks.events() | rpl::filter([=] {
			return !_activeForTrayIconAction;
		})
	);
}

rpl::producer<> Tray::hideToTrayRequests() const {
	auto triggers = rpl::merge(
		_tray.hideToTrayRequests(),
		_minimizeMenuItemClicks.events() | rpl::filter([=] {
			return _activeForTrayIconAction;
		})
	);
	if (_tray.hasTrayMessageSupport()) {
		return std::move(triggers) | rpl::map([=]() -> rpl::empty_value {
			_tray.showTrayMessage();
			return {};
		});
	} else {
		return triggers;
	}
}

void Tray::toggleSoundNotifications() {
	auto soundNotifyChanged = false;
	auto flashBounceNotifyChanged = false;
	auto &settings = Core::App().settings();
	settings.setDesktopNotify(!settings.desktopNotify());
	if (settings.desktopNotify()) {
		if (settings.rememberedSoundNotifyFromTray()
			&& !settings.soundNotify()) {
			settings.setSoundNotify(true);
			settings.setRememberedSoundNotifyFromTray(false);
			soundNotifyChanged = true;
		}
		if (settings.rememberedFlashBounceNotifyFromTray()
			&& !settings.flashBounceNotify()) {
			settings.setFlashBounceNotify(true);
			settings.setRememberedFlashBounceNotifyFromTray(false);
			flashBounceNotifyChanged = true;
		}
	} else {
		if (settings.soundNotify()) {
			settings.setSoundNotify(false);
			settings.setRememberedSoundNotifyFromTray(true);
			soundNotifyChanged = true;
		} else {
			settings.setRememberedSoundNotifyFromTray(false);
		}
		if (settings.flashBounceNotify()) {
			settings.setFlashBounceNotify(false);
			settings.setRememberedFlashBounceNotifyFromTray(true);
			flashBounceNotifyChanged = true;
		} else {
			settings.setRememberedFlashBounceNotifyFromTray(false);
		}
	}
	Core::App().saveSettingsDelayed();
	using Change = Window::Notifications::ChangeType;
	auto &notifications = Core::App().notifications();
	notifications.notifySettingsChanged(Change::DesktopEnabled);
	if (soundNotifyChanged) {
		notifications.notifySettingsChanged(Change::SoundEnabled);
	}
	if (flashBounceNotifyChanged) {
		notifications.notifySettingsChanged(Change::FlashBounceEnabled);
	}
}

bool Tray::has() const {
	return _tray.hasIcon() && Platform::TrayIconSupported();
}

} // namespace Core
