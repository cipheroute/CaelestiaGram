/*
This file is part of CaelestiaGram.
*/
#pragma once

#include "base/basic_types.h"
#include "base/timer.h"
#include <QtCore/QFileSystemWatcher>
#include <QtCore/QMargins>
#include <QtCore/QString>
#include <QtGui/QColor>
#include <rpl/producer.h>
#include <rpl/variable.h>
#include <memory>
#include <optional>

class QWidget;

namespace Caelestia {

struct SchemeInfo {
	QString name;
	QString flavour;
	bool dark = true;
	QColor primary;
	QColor surface;
	QColor surfaceContainer;
	bool loadedFromFile = false;
};

class ThemeManager final {
public:
	static ThemeManager &Instance();

	void start();
	void reloadSchemeNow();
	void applyNow();
	void setAdaptiveAccentOverride(std::optional<QColor> seed);

	[[nodiscard]] SchemeInfo currentScheme() const;
	[[nodiscard]] rpl::producer<SchemeInfo> schemeChanges() const;

	[[nodiscard]] bool liveSchemeSync() const;
	void setLiveSchemeSync(bool enabled);

	[[nodiscard]] bool floatingPanels() const;
	void setFloatingPanels(bool enabled);

	[[nodiscard]] bool cleanChatSurface() const;
	void setCleanChatSurface(bool enabled);

	[[nodiscard]] bool pillComposer() const;
	void setPillComposer(bool enabled);

	[[nodiscard]] bool expressiveBubbles() const;
	void setExpressiveBubbles(bool enabled);

	[[nodiscard]] bool expressiveMotion() const;
	void setExpressiveMotion(bool enabled);

	[[nodiscard]] bool pillDialogs() const;
	void setPillDialogs(bool enabled);

	void setCaelestiaSettingsOpen(bool open);
	[[nodiscard]] bool caelestiaSettingsOpen() const;
	[[nodiscard]] rpl::producer<bool> caelestiaSettingsOpenChanges() const;

	void setTelegramSettingsOpen(bool open);
	[[nodiscard]] bool telegramSettingsOpen() const;
	[[nodiscard]] rpl::producer<bool> telegramSettingsOpenChanges() const;

	[[nodiscard]] rpl::producer<> layoutChanges() const;

	[[nodiscard]] QColor surfaceColor() const;
	[[nodiscard]] QColor surfaceBrightColor() const;
	[[nodiscard]] QColor surfaceContainerLowColor() const;
	[[nodiscard]] QColor surfaceContainerColor() const;
	[[nodiscard]] QColor surfaceContainerHighColor() const;
	[[nodiscard]] QColor surfaceContainerHighestColor() const;
	[[nodiscard]] QColor primaryColor() const;
	[[nodiscard]] QColor onPrimaryColor() const;
	[[nodiscard]] QColor primaryContainerColor() const;
	[[nodiscard]] QColor onPrimaryContainerColor() const;
	[[nodiscard]] QColor secondaryContainerColor() const;
	[[nodiscard]] QColor onSecondaryContainerColor() const;
	[[nodiscard]] QColor tertiaryColor() const;
	[[nodiscard]] QColor outlineVariantColor() const;

private:
	ThemeManager();
	~ThemeManager();

	struct Impl;
	std::unique_ptr<Impl> _impl;

};

void AttachCardOverlay(
	not_null<QWidget*> parent,
	int radiusDp = 28,
	QMargins insetDp = {});

} // namespace Caelestia
