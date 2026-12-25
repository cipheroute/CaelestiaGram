/*
This file is part of CaelestiaGram.
*/
#include "settings/sections/settings_caelestia.h"

#include "base/event_filter.h"
#include "base/timer.h"
#include "boxes/connection_box.h"
#include "caelestia/caelestia_bar_preview.h"
#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_e2ee.h"
#include "caelestia/caelestia_innovations.h"
#include "caelestia/caelestia_menu.h"
#include "caelestia/caelestia_navigation.h"
#include "caelestia/caelestia_streamer.h"
#include "caelestia/caelestia_theme.h"
#include "caelestia/caelestia_tools.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "core/file_utilities.h"
#include "core/ui_integration.h"
#include "data/data_chat_filters.h"
#include "data/data_session.h"
#include "lang/lang_instance.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "main/main_session_settings.h"
#include "settings/sections/settings_folders.h"
#include "settings/sections/settings_main.h"
#include "settings/settings_builder.h"
#include "settings/settings_common.h"
#include "settings/settings_common_session.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"
#include "ui/boxes/confirm_box.h"
#include "ui/effects/animation_value.h"
#include "ui/effects/animations.h"
#include "ui/filter_icons.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/search_field_controller.h"
#include "ui/text/text_entity.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtCore/QSet>
#include "window/window_session_controller.h"

#include <QtGui/QClipboard>
#include <QtGui/QFontDatabase>
#include <QtGui/QFontMetricsF>
#include <QtGui/QGuiApplication>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>
#include <rpl/combine.h>

#include <algorithm>
#include <any>
#include <array>
#include <cmath>
#include <memory>
#include <utility>

namespace Settings {
namespace {

using namespace Builder;

[[nodiscard]] bool IsRussianLang() {
	return Caelestia::IsRussianUi();
}

[[nodiscard]] QString Loc(const QString &ru, const QString &en) {
	return IsRussianLang() ? ru : en;
}

[[nodiscard]] rpl::producer<QString> LocValue(QString ru, QString en) {
	return rpl::single(
		rpl::empty
	) | rpl::then(
		rpl::merge(
			Lang::GetInstance().updated(),
			Caelestia::Config::Instance().changes(
			) | rpl::filter([](const QString &key) {
				return key == u"caelestia_language"_q;
			}) | rpl::to_empty
		)
	) | rpl::map([ru = std::move(ru), en = std::move(en)] {
		return IsRussianLang() ? ru : en;
	});
}

constexpr auto kMaxBarItems = 16;

struct CaelestiaBarConfig {
	bool enabled = true;
	bool showFolderTitles = false;
	bool scrollMode = false;
	QStringList items = {
		u"caelestia_settings"_q,
		u"archive"_q,
		u"saved"_q,
	};
};

[[nodiscard]] QString CaelestiaConfigPath() {
	return QDir::homePath()
		+ u"/.local/share/CaelestiaGram/caelestia_config.json"_q;
}

[[nodiscard]] CaelestiaBarConfig DefaultCaelestiaBarConfig() {
	return CaelestiaBarConfig{};
}

[[nodiscard]] bool IsValidCaelestiaBarItemId(const QString &id) {
	if (id == u"caelestia_settings"_q
		|| id == u"archive"_q
		|| id == u"saved"_q
		|| id == u"unread"_q
		|| id == u"contacts"_q
		|| id == u"new_chat"_q
		|| id == u"settings"_q) {
		return true;
	}
	if (id.startsWith(u"folder:"_q)) {
		bool ok = false;
		const auto filterId = id.mid(7).toInt(&ok);
		return ok && filterId != 0;
	}
	return false;
}

struct CachedCaelestiaBarConfig {
	bool loaded = false;
	bool existed = false;
	qint64 fileSize = -1;
	QDateTime lastModified;
	CaelestiaBarConfig cfg;
};

CachedCaelestiaBarConfig &BarConfigCache() {
	static CachedCaelestiaBarConfig sCache;
	return sCache;
}

[[nodiscard]] CaelestiaBarConfig LoadCaelestiaBarConfig() {
	const auto path = CaelestiaConfigPath();
	const auto info = QFileInfo(path);
	const auto exists = info.exists();
	const auto fileSize = exists ? info.size() : qint64(-1);
	const auto lastModified = exists ? info.lastModified() : QDateTime();
	auto &cache = BarConfigCache();
	if (cache.loaded
		&& cache.existed == exists
		&& (!exists
			|| (cache.fileSize == fileSize
				&& cache.lastModified == lastModified))) {
		return cache.cfg;
	}
	auto result = DefaultCaelestiaBarConfig();
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		cache = CachedCaelestiaBarConfig{
			.loaded = true,
			.existed = exists,
			.fileSize = fileSize,
			.lastModified = lastModified,
			.cfg = result,
		};
		return result;
	}
	const auto doc = QJsonDocument::fromJson(file.readAll());
	if (!doc.isObject()) {
		cache = CachedCaelestiaBarConfig{
			.loaded = true,
			.existed = exists,
			.fileSize = fileSize,
			.lastModified = lastModified,
			.cfg = result,
		};
		return result;
	}
	const auto root = doc.object();
	const auto barIt = root.constFind(QLatin1String("caelestiaBar"));
	if (barIt == root.constEnd() || !barIt->isObject()) {
		cache = CachedCaelestiaBarConfig{
			.loaded = true,
			.existed = exists,
			.fileSize = fileSize,
			.lastModified = lastModified,
			.cfg = result,
		};
		return result;
	}
	const auto barObj = barIt->toObject();
	const auto enabledIt = barObj.constFind(QLatin1String("enabled"));
	if (enabledIt != barObj.constEnd() && enabledIt->isBool()) {
		result.enabled = enabledIt->toBool();
	}
	const auto titlesIt = barObj.constFind(QLatin1String("showFolderTitles"));
	if (titlesIt != barObj.constEnd() && titlesIt->isBool()) {
		result.showFolderTitles = titlesIt->toBool();
	}
	const auto scrollIt = barObj.constFind(QLatin1String("scrollMode"));
	if (scrollIt != barObj.constEnd() && scrollIt->isBool()) {
		result.scrollMode = scrollIt->toBool();
	}
	const auto itemsIt = barObj.constFind(QLatin1String("items"));
	if (itemsIt != barObj.constEnd() && itemsIt->isArray()) {
		QStringList loaded;
		QSet<QString> seen;
		for (const auto &val : itemsIt->toArray()) {
			if (!val.isString()) {
				continue;
			}
			auto id = val.toString().trimmed();
			if (id == u"new_chat"_q) {
				id = u"contacts"_q;
			}
			if (!IsValidCaelestiaBarItemId(id) || seen.contains(id)) {
				continue;
			}
			seen.insert(id);
			loaded.push_back(id);
			if (loaded.size() >= kMaxBarItems) {
				break;
			}
		}
		result.items = std::move(loaded);
	}
	cache = CachedCaelestiaBarConfig{
		.loaded = true,
		.existed = exists,
		.fileSize = fileSize,
		.lastModified = lastModified,
		.cfg = result,
	};
	return result;
}

void SaveCaelestiaBarConfig(const CaelestiaBarConfig &cfg) {
	const auto path = CaelestiaConfigPath();
	QDir().mkpath(QFileInfo(path).absolutePath());
	QJsonObject root;
	{
		QFile existing(path);
		if (existing.open(QIODevice::ReadOnly)) {
			const auto doc = QJsonDocument::fromJson(existing.readAll());
			if (doc.isObject()) {
				root = doc.object();
			}
		}
	}
	QJsonObject barObj;
	barObj.insert(QLatin1String("enabled"), cfg.enabled);
	barObj.insert(QLatin1String("showFolderTitles"), cfg.showFolderTitles);
	barObj.insert(QLatin1String("scrollMode"), cfg.scrollMode);
	QJsonArray arr;
	QSet<QString> seen;
	QStringList normalizedItems;
	for (const auto &id : cfg.items) {
		if (!IsValidCaelestiaBarItemId(id) || seen.contains(id)) {
			continue;
		}
		seen.insert(id);
		arr.push_back(id);
		normalizedItems.push_back(id);
		if (arr.size() >= kMaxBarItems) {
			break;
		}
	}
	barObj.insert(QLatin1String("items"), arr);
	root.insert(QLatin1String("caelestiaBar"), barObj);

	QSaveFile save(path);
	const auto saved = save.open(QIODevice::WriteOnly)
		&& (save.write(QJsonDocument(root).toJson(QJsonDocument::Indented)) >= 0)
		&& save.commit();
	if (saved) {
		const auto info = QFileInfo(path);
		BarConfigCache() = CachedCaelestiaBarConfig{
			.loaded = true,
			.existed = info.exists(),
			.fileSize = info.exists() ? info.size() : qint64(-1),
			.lastModified = info.exists() ? info.lastModified() : QDateTime(),
			.cfg = CaelestiaBarConfig{
				.enabled = cfg.enabled,
				.showFolderTitles = cfg.showFolderTitles,
				.scrollMode = cfg.scrollMode,
				.items = std::move(normalizedItems),
			},
		};
	} else {
		BarConfigCache().loaded = false;
	}
	Caelestia::Set(
		u"caelestia_bar_rev"_q,
		Caelestia::Int(u"caelestia_bar_rev"_q) + 1);
}

struct CachedFontFamily {
	QString family;
	bool fixedPitch = false;
};

struct FontCatalogCache {
	bool familiesLoaded = false;
	int fixedChecked = 0;
	std::vector<CachedFontFamily> entries;
};

FontCatalogCache &FontCatalog() {
	static FontCatalogCache sCatalog;
	return sCatalog;
}

void EnsureFontFamiliesLoaded() {
	auto &catalog = FontCatalog();
	if (catalog.familiesLoaded) {
		return;
	}
	auto families = QFontDatabase::families();
	std::sort(families.begin(), families.end(), [](const QString &a, const QString &b) {
		return a.compare(b, Qt::CaseInsensitive) < 0;
	});
	catalog.entries.clear();
	catalog.entries.reserve(families.size());
	for (auto &family : families) {
		catalog.entries.push_back(CachedFontFamily{
			.family = std::move(family),
			.fixedPitch = false,
		});
	}
	catalog.fixedChecked = 0;
	catalog.familiesLoaded = true;
}

bool WarmUpFontCatalogStep(int maxCount) {
	EnsureFontFamiliesLoaded();
	auto &catalog = FontCatalog();
	const auto total = int(catalog.entries.size());
	const auto limit = std::min(total, catalog.fixedChecked + maxCount);
	for (auto i = catalog.fixedChecked; i < limit; ++i) {
		catalog.entries[i].fixedPitch = QFontDatabase::isFixedPitch(
			catalog.entries[i].family);
	}
	catalog.fixedChecked = limit;
	return (catalog.fixedChecked >= total);
}

const std::vector<CachedFontFamily> &EnsureFontCatalogReady() {
	EnsureFontFamiliesLoaded();
	auto &catalog = FontCatalog();
	const auto total = int(catalog.entries.size());
	for (auto i = catalog.fixedChecked; i < total; ++i) {
		catalog.entries[i].fixedPitch = QFontDatabase::isFixedPitch(
			catalog.entries[i].family);
	}
	catalog.fixedChecked = total;
	return catalog.entries;
}

[[nodiscard]] QString FormatCounterText(int count, bool limitReached = false) {
	const auto clamped = std::clamp(count, 0, kMaxBarItems);
	return limitReached
		? Loc(
			u"Выбрано %1 / %2 элементов (максимум %2)"_q,
			u"Selected %1 / %2 items (max %2)"_q).arg(clamped).arg(kMaxBarItems)
		: Loc(
			u"Выбрано %1 / %2 элементов"_q,
			u"Selected %1 / %2 items"_q).arg(clamped).arg(kMaxBarItems);
}

class CaelestiaHeroCard final : public Ui::RpWidget {
public:
	explicit CaelestiaHeroCard(QWidget *parent);

protected:
	int resizeGetHeight(int newWidth) override;
	void paintEvent(QPaintEvent *) override;

private:
	struct LayoutMetrics {
		QRectF cardRect;
		QRectF innerRect;
		float64 logoSize = 0.;
		float64 logoGap = 0.;
		float64 titleGap = 0.;
		float64 titleHeight = 0.;
		float64 subtitleHeight = 0.;
		float64 textBlockHeight = 0.;
		float64 headerHeight = 0.;
		float64 rowGap = 0.;
		float64 bottomRowHeight = 0.;
		QFont titleFont;
		QFont subtitleFont;
		QFont chipFont;
		int totalHeight = 0;
	};

	[[nodiscard]] LayoutMetrics computeLayout(
		int totalWidth,
		int overrideHeight = -1) const;

	QImage _logo;
	QImage _scaledLogo;
	int _scaledLogoPx = 0;

};

CaelestiaHeroCard::CaelestiaHeroCard(QWidget *parent)
: Ui::RpWidget(parent)
, _logo(u":/gui/art/logo_256.png"_q) {
	resize(width(), computeLayout(st::boxWideWidth).totalHeight);

	auto &manager = Caelestia::ThemeManager::Instance();
	manager.schemeChanges(
	) | rpl::on_next([this](const Caelestia::SchemeInfo &) {
		update();
	}, lifetime());

	style::PaletteChanged(
	) | rpl::on_next([this] {
		update();
	}, lifetime());
}

auto CaelestiaHeroCard::computeLayout(
		int totalWidth,
		int overrideHeight) const -> LayoutMetrics {
	const auto kSubtitle = u"Material Design 3 Expressive \u00B7 Caelestia Shell"_q;
	const auto insetX = float64(style::ConvertScale(12));
	const auto padX = float64(style::ConvertScale(16));
	const auto padY = float64(style::ConvertScale(16));

	auto result = LayoutMetrics{
		.logoSize = float64(style::ConvertScale(48)),
		.logoGap = float64(style::ConvertScale(14)),
		.titleGap = float64(style::ConvertScale(2)),
		.rowGap = float64(style::ConvertScale(14)),
		.bottomRowHeight = float64(style::ConvertScale(26)),
		.titleFont = st::separatePanelTitleFont->f,
		.subtitleFont = st::settingsExperimentalAbout.style.font->f,
		.chipFont = st::settingsExperimentalAbout.style.font->bold()->f,
	};
	result.titleFont.setWeight(QFont::Bold);

	const auto safeWidth = std::max(totalWidth, style::ConvertScale(240));
	const auto cardW = std::max(0., float64(safeWidth) - 2. * insetX);
	const auto textW = std::max(
		1.,
		cardW - 2. * padX - result.logoSize - result.logoGap);

	result.titleHeight = QFontMetricsF(result.titleFont).height();
	const auto subtitleBounds = QFontMetricsF(result.subtitleFont).boundingRect(
		QRectF(0., 0., textW, 1000.),
		Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
		kSubtitle);
	result.subtitleHeight = std::ceil(subtitleBounds.height());
	result.textBlockHeight = result.titleHeight
		+ result.titleGap
		+ result.subtitleHeight;
	result.headerHeight = std::max(result.logoSize, result.textBlockHeight);
	result.totalHeight = int(std::ceil(
		padY
		+ result.headerHeight
		+ result.rowGap
		+ result.bottomRowHeight
		+ padY));
	const auto cardH = (overrideHeight >= 0)
		? float64(overrideHeight)
		: float64(result.totalHeight);
	result.cardRect = QRectF(insetX, 0., cardW, cardH);
	result.innerRect = result.cardRect.marginsRemoved(
		QMarginsF(padX, padY, padX, padY));
	return result;
}

int CaelestiaHeroCard::resizeGetHeight(int newWidth) {
	return computeLayout(newWidth).totalHeight;
}

void CaelestiaHeroCard::paintEvent(QPaintEvent *) {
	const auto kTitle = u"CaelestiaGram"_q;
	const auto kSubtitle = u"Material Design 3 Expressive \u00B7 Caelestia Shell"_q;

	const auto m = computeLayout(width(), height());
	if (m.cardRect.width() < 2. || m.cardRect.height() < 2.) {
		return;
	}

	const auto &manager = Caelestia::ThemeManager::Instance();
	const auto info = manager.currentScheme();

	QPainter p(this);
	PainterHighQualityEnabler hq(p);

	const auto radius = std::min(
		float64(style::ConvertScale(24)),
		std::min(m.cardRect.width(), m.cardRect.height()) / 2.);
	p.setPen(Qt::NoPen);
	p.setBrush(manager.surfaceContainerHighColor());
	p.drawRoundedRect(m.cardRect, radius, radius);

	p.setPen(QPen(manager.outlineVariantColor(), 1.0));
	p.setBrush(Qt::NoBrush);
	p.drawRoundedRect(m.cardRect.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);

	if (!_logo.isNull()) {
		const auto logoTop = m.innerRect.top()
			+ std::max(0., (m.headerHeight - m.logoSize) / 2.);
		const auto logoRect = QRectF(
			m.innerRect.left(),
			logoTop,
			m.logoSize,
			m.logoSize);
		const auto dpr = devicePixelRatioF();
		const auto targetPx = std::max(
			1,
			int(std::round(m.logoSize * dpr)));
		if (_scaledLogo.isNull() || _scaledLogoPx != targetPx) {
			_scaledLogo = _logo.scaled(
				targetPx,
				targetPx,
				Qt::KeepAspectRatio,
				Qt::SmoothTransformation);
			_scaledLogoPx = targetPx;
		}
		p.drawImage(logoRect, _scaledLogo);
	}

	const auto textLeft = m.innerRect.left() + m.logoSize + m.logoGap;
	const auto textW = std::max(1., m.innerRect.right() - textLeft);
	const auto textTop = m.innerRect.top()
		+ std::max(0., (m.headerHeight - m.textBlockHeight) / 2.);

	p.setFont(m.titleFont);
	p.setPen(st::windowFg->c);
	p.drawText(
		QRectF(textLeft, textTop, textW, m.titleHeight),
		Qt::AlignLeft | Qt::AlignVCenter,
		kTitle);

	p.setFont(m.subtitleFont);
	p.setPen(st::windowSubTextFg->c);
	p.drawText(
		QRectF(
			textLeft,
			textTop + m.titleHeight + m.titleGap,
			textW,
			m.subtitleHeight + 1.),
		Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
		kSubtitle);

	const auto bottomY = m.innerRect.bottom() - m.bottomRowHeight;
	const auto swatchSize = float64(style::ConvertScale(18));
	const auto swatchGap = float64(style::ConvertScale(6));
	const auto swatches = std::array<QColor, 5>{
		manager.primaryColor(),
		manager.primaryContainerColor(),
		manager.secondaryContainerColor(),
		manager.tertiaryColor(),
		manager.surfaceContainerHighestColor(),
	};
	const auto swatchesTotalW = swatches.size() * swatchSize
		+ (swatches.size() - 1) * swatchGap;
	const auto swatchesLeft = m.innerRect.right() - swatchesTotalW;
	const auto swatchY = bottomY + (m.bottomRowHeight - swatchSize) / 2.;

	auto swatchBorder = manager.outlineVariantColor();
	swatchBorder.setAlphaF(0.65);
	for (auto i = 0; i < int(swatches.size()); ++i) {
		const auto sx = swatchesLeft + i * (swatchSize + swatchGap);
		const auto swatchRect = QRectF(sx, swatchY, swatchSize, swatchSize);
		p.setPen(QPen(swatchBorder, 1.0));
		p.setBrush(swatches[i]);
		p.drawEllipse(swatchRect.adjusted(0.5, 0.5, -0.5, -0.5));
	}

	const auto chipGap = float64(style::ConvertScale(10));
	const auto maxChipW = std::max(
		0.,
		swatchesLeft - chipGap - m.innerRect.left());
	const auto schemeName = info.name.isEmpty() ? u"caelestia"_q : info.name;
	const auto modeLabel = info.dark ? Loc(u"Тёмная"_q, u"Dark"_q) : Loc(u"Светлая"_q, u"Light"_q);
	const auto sourceSuffix = info.loadedFromFile ? QString() : Loc(u" (резервная)"_q, u" (fallback)"_q);
	const auto chipText = schemeName + u" \u00B7 "_q + modeLabel + sourceSuffix;

	const auto chipMetrics = QFontMetricsF(m.chipFont);
	const auto chipPadX = float64(style::ConvertScale(12));
	const auto desiredChipW = chipMetrics.horizontalAdvance(chipText)
		+ 2. * chipPadX;
	const auto chipW = std::min(maxChipW, desiredChipW);
	if (chipW > 2. * chipPadX) {
		const auto chipRect = QRectF(
			m.innerRect.left(),
			bottomY,
			chipW,
			m.bottomRowHeight);
		const auto chipRadius = chipRect.height() / 2.;
		p.setPen(Qt::NoPen);
		p.setBrush(manager.secondaryContainerColor());
		p.drawRoundedRect(chipRect, chipRadius, chipRadius);

		p.setFont(m.chipFont);
		p.setPen(manager.onSecondaryContainerColor());
		const auto textRect = chipRect.marginsRemoved(
			QMarginsF(chipPadX, 0., chipPadX, 0.));
		const auto elided = chipMetrics.elidedText(
			chipText,
			Qt::ElideRight,
			textRect.width());
		p.drawText(textRect, Qt::AlignCenter, elided);
	}
}

void BindSmoothToggle(
		not_null<Ui::SettingsButton*> button,
		Fn<bool()> getter,
		Fn<void(bool)> setter) {
	struct PendingState {
		bool active = false;
		bool value = false;
		bool scheduled = false;
	};
	const auto pending = std::make_shared<PendingState>();
	const auto flush = [pending, getter, setter] {
		if (!pending->active) {
			return;
		}
		const auto value = pending->value;
		pending->active = false;
		pending->scheduled = false;
		if (!getter || value != getter()) {
			setter(value);
		}
	};
	button->lifetime().add([flush] {
		flush();
	});
	button->toggledChanges(
	) | rpl::on_next([pending, getter, flush](bool on) {
		if (!pending->active && getter && on == getter()) {
			return;
		}
		pending->active = true;
		pending->value = on;
		if (!pending->scheduled) {
			pending->scheduled = true;
			crl::on_main([flush] {
				flush();
			});
		}
	}, button->lifetime());
}

void AddConfigToggle(
		SectionBuilder &builder,
		const QString &id,
		const QString &key,
		const QString &title,
		const QStringList &keywords,
		bool fallback = false,
		rpl::producer<bool> shown = nullptr) {
	const auto button = builder.addButton({
		.id = id,
		.title = rpl::single(title),
		.st = &st::settingsButtonNoIcon,
		.toggled = Caelestia::Config::Instance().boolChanges(key, fallback),
		.keywords = keywords,
		.shown = std::move(shown),
	});
	if (button) {
		BindSmoothToggle(
			button,
			[key, fallback] { return Caelestia::Bool(key, fallback); },
			[key](bool on) { Caelestia::Config::Instance().setBool(key, on); });
	}
}

void AddConfigSelector(
		SectionBuilder &builder,
		const QString &id,
		const QString &key,
		const QString &title,
		const std::vector<std::pair<int, QString>> &options,
		const QStringList &keywords,
		int fallback = 0,
		rpl::producer<bool> shown = nullptr) {
	const auto controller = builder.controller();
	const auto labelFor = [options](int value) {
		for (const auto &[optVal, optLabel] : options) {
			if (optVal == value) {
				return optLabel;
			}
		}
		return options.empty() ? QString() : options.front().second;
	};
	auto allKeywords = keywords;
	for (const auto &[optVal, optLabel] : options) {
		allKeywords.push_back(optLabel);
	}
	builder.addButton({
		.id = id,
		.title = rpl::single(title),
		.st = &st::settingsButtonNoIcon,
		.label = Caelestia::Config::Instance().intChanges(
			key,
			fallback
		) | rpl::map(labelFor),
		.onClick = [controller, title, key, options, fallback] {
			if (!controller) {
				return;
			}
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				box->setTitle(rpl::single(title));
				const auto current = Caelestia::Int(key, fallback);
				const auto group = std::make_shared<Ui::RadiobuttonGroup>(
					current);
				for (const auto &[optVal, optLabel] : options) {
					box->addRow(
						object_ptr<Ui::Radiobutton>(
							box,
							group,
							optVal,
							optLabel,
							st::defaultBoxCheckbox),
						st::boxRowPadding + QMargins(0, 4, 0, 4));
				}
				group->setChangedCallback([=](int value) {
					Caelestia::Config::Instance().setInt(key, value);
					box->closeBox();
				});
				box->addButton(rpl::single(Loc(u"Закрыть"_q, u"Close"_q)), [=] { box->closeBox(); });
			}));
		},
		.keywords = std::move(allKeywords),
		.shown = std::move(shown),
	});
}

class PreviewCanvas final : public Ui::RpWidget {
public:
	PreviewCanvas(
		QWidget *parent,
		int height,
		Fn<void(QPainter &p, QRect rect)> paint)
	: Ui::RpWidget(parent)
	, _paint(std::move(paint)) {
		resize(width(), height);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		QPainter p(this);
		auto hq = PainterHighQualityEnabler(p);
		if (_paint) {
			_paint(p, rect());
		}
	}

private:
	Fn<void(QPainter &p, QRect rect)> _paint;

};

void AddConfigPreviewSelector(
		SectionBuilder &builder,
		const QString &id,
		const QString &key,
		const QString &title,
		const std::vector<std::pair<int, QString>> &options,
		const QStringList &keywords,
		int fallback,
		int previewHeight,
		Fn<void(QPainter &p, QRect rect, int selectedValue)> paintPreview,
		rpl::producer<bool> shown = nullptr) {
	const auto controller = builder.controller();
	const auto labelFor = [options](int value) {
		for (const auto &[optVal, optLabel] : options) {
			if (optVal == value) {
				return optLabel;
			}
		}
		return options.empty() ? QString() : options.front().second;
	};
	auto allKeywords = keywords;
	for (const auto &[optVal, optLabel] : options) {
		allKeywords.push_back(optLabel);
	}
	builder.addButton({
		.id = id,
		.title = rpl::single(title),
		.st = &st::settingsButtonNoIcon,
		.label = Caelestia::Config::Instance().intChanges(
			key,
			fallback
		) | rpl::map(labelFor),
		.onClick = [controller, title, key, options, fallback, previewHeight, paintPreview] {
			if (!controller) {
				return;
			}
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				box->setTitle(rpl::single(title));
				box->setWidth(st::boxWidth);
				const auto current = std::make_shared<int>(
					Caelestia::Int(key, fallback));
				const auto preview = box->addRow(
					object_ptr<PreviewCanvas>(
						box,
						previewHeight,
						[=](QPainter &p, QRect rect) {
							if (paintPreview) {
								paintPreview(p, rect, *current);
							}
						}),
					st::boxRowPadding + QMargins(0, 4, 0, 10));
				const auto group = std::make_shared<Ui::RadiobuttonGroup>(
					*current);
				for (const auto &[optVal, optLabel] : options) {
					box->addRow(
						object_ptr<Ui::Radiobutton>(
							box,
							group,
							optVal,
							optLabel,
							st::defaultBoxCheckbox),
						st::boxRowPadding + QMargins(0, 4, 0, 4));
				}
				group->setChangedCallback([=](int value) {
					*current = value;
					Caelestia::Config::Instance().setInt(key, value);
					preview->update();
				});
				box->addButton(rpl::single(Loc(u"Закрыть"_q, u"Close"_q)), [=] { box->closeBox(); });
			}));
		},
		.keywords = std::move(allKeywords),
		.shown = std::move(shown),
	});
}

class AppearancePreviewWidget final : public Ui::RpWidget {
public:
	explicit AppearancePreviewWidget(QWidget *parent)
	: Ui::RpWidget(parent) {
		resize(width(), 112);
		Caelestia::Config::Instance().changes(
		) | rpl::filter([](const QString &key) {
			return key == u"avatar_corners"_q
				|| key == u"single_corner_radius"_q
				|| key == u"remove_message_tail"_q
				|| key == u"name_accent"_q
				|| key == u"disable_colorful_replies"_q;
		}) | rpl::on_next([=] {
			update();
		}, lifetime());
	}

protected:
	void paintEvent(QPaintEvent *) override {
		QPainter p(this);
		auto hq = PainterHighQualityEnabler(p);

		const auto boxRect = rect().marginsRemoved(
			QMargins(st::boxRowPadding.left(), 4, st::boxRowPadding.right(), 6));
		p.setPen(QPen(st::windowBgRipple->c, 1));
		p.setBrush(st::windowBgOver);
		p.drawRoundedRect(boxRect, 14, 14);

		const auto corners = std::clamp(
			Caelestia::Int(u"avatar_corners"_q, 28),
			0,
			28);
		const auto singleRadius = Caelestia::Bool(
			u"single_corner_radius"_q,
			true);
		const auto noTail = Caelestia::Bool(u"remove_message_tail"_q);
		const auto nameAccent = Caelestia::Bool(u"name_accent"_q);
		const auto plainReply = Caelestia::Bool(u"disable_colorful_replies"_q);

		const auto avSize = 40;
		const auto avRect = QRect(
			boxRect.x() + 14,
			boxRect.y() + (boxRect.height() - avSize) / 2,
			avSize,
			avSize);
		const auto avRadius = (corners >= 26)
			? (avSize / 2.0)
			: (singleRadius ? corners * 0.72 : corners * 0.5);
		p.setPen(Qt::NoPen);
		p.setBrush(st::windowBgActive);
		p.drawRoundedRect(avRect, avRadius, avRadius);
		p.setPen(st::windowFgActive);
		p.setFont(st::semiboldFont);
		p.drawText(avRect, Qt::AlignCenter, u"CG"_q);

		const auto bubbleX = avRect.right() + 12;
		const auto bubbleW = std::max(140, boxRect.right() - 14 - bubbleX);
		const auto bubbleRect = QRect(
			bubbleX,
			boxRect.y() + 12,
			bubbleW,
			boxRect.height() - 24);
		p.setPen(Qt::NoPen);
		p.setBrush(st::msgInBg);
		const auto br = 12.0;
		if (noTail) {
			p.drawRoundedRect(bubbleRect, br, br);
		} else {
			QPainterPath path;
			path.addRoundedRect(bubbleRect, br, br);
			path.moveTo(bubbleRect.left(), bubbleRect.bottom() - 12);
			path.lineTo(bubbleRect.left() - 6, bubbleRect.bottom());
			path.lineTo(bubbleRect.left() + 8, bubbleRect.bottom());
			path.closeSubpath();
			p.drawPath(path);
		}

		p.setFont(st::semiboldFont);
		p.setPen(nameAccent ? st::windowBgActive : st::windowActiveTextFg);
		p.drawText(
			QRect(bubbleRect.x() + 10, bubbleRect.y() + 6, bubbleRect.width() - 20, 18),
			Qt::AlignLeft | Qt::AlignVCenter,
			Loc(u"Алиса"_q, u"Alice"_q));

		const auto replyRect = QRect(
			bubbleRect.x() + 10,
			bubbleRect.y() + 26,
			bubbleRect.width() - 20,
			22);
		p.setPen(Qt::NoPen);
		p.setBrush(plainReply
			? anim::with_alpha(st::windowSubTextFg->c, 0.14)
			: anim::with_alpha(st::windowBgActive->c, 0.18));
		p.drawRoundedRect(replyRect, 5, 5);
		p.setBrush(plainReply ? st::windowSubTextFg : st::windowBgActive);
		p.drawRoundedRect(
			QRect(replyRect.x(), replyRect.y(), 3, replyRect.height()),
			1.5,
			1.5);
		p.setPen(st::windowSubTextFg);
		p.setFont(st::normalFont);
		p.drawText(
			QRect(replyRect.x() + 8, replyRect.y(), replyRect.width() - 12, replyRect.height()),
			Qt::AlignLeft | Qt::AlignVCenter,
			Loc(u"Ответ на сообщение"_q, u"Reply to message"_q));

		p.setPen(st::historyTextInFg);
		p.drawText(
			QRect(bubbleRect.x() + 10, replyRect.bottom() + 4, bubbleRect.width() - 20, 20),
			Qt::AlignLeft | Qt::AlignVCenter,
			Loc(u"Превью стиля чата"_q, u"Chat style preview"_q));
	}
};

class FontSearchClearButton final : public Ui::AbstractButton {
public:
	explicit FontSearchClearButton(QWidget *parent)
	: Ui::AbstractButton(parent) {
		const auto sz = style::ConvertScale(28);
		resize(sz, sz);
		setPointerCursor(true);
		hide();
	}

	void setShownAnimated(bool shown) {
		if (_shown == shown) {
			return;
		}
		_shown = shown;
		if (shown) {
			show();
		}
		if (anim::Disabled()) {
			_showAnim.stop();
			if (!shown) {
				hide();
			}
			update();
			return;
		}
		_showAnim.start(
			[this] {
				update();
				if (!_showAnim.animating() && !_shown) {
					hide();
				}
			},
			_shown ? 0.0 : 1.0,
			_shown ? 1.0 : 0.0,
			180,
			anim::easeOutCubic);
	}

protected:
	void onStateChanged(State was, StateChangeSource source) override {
		Ui::AbstractButton::onStateChanged(was, source);
		const auto over = isOver() || isDown();
		if (over != _hover) {
			_hover = over;
			_hoverAnim.start(
				[this] { update(); },
				_hover ? 0.0 : 1.0,
				_hover ? 1.0 : 0.0,
				140,
				anim::easeOutCubic);
		}
	}

	void paintEvent(QPaintEvent *) override {
		const auto t = std::clamp(_showAnim.value(_shown ? 1.0 : 0.0), 0.0, 1.0);
		if (t <= 0.01) {
			return;
		}
		QPainter p(this);
		auto hq = PainterHighQualityEnabler(p);
		const auto &theme = Caelestia::ThemeManager::Instance();
		const auto hoverT = std::clamp(_hoverAnim.value(_hover ? 1.0 : 0.0), 0.0, 1.0);
		const auto scale = 0.62 + 0.38 * t;
		const auto c = QRectF(rect()).center();

		p.setOpacity(t);
		p.translate(c);
		p.scale(scale, scale);
		p.translate(-c);

		const auto bg = anim::color(
			anim::with_alpha(st::windowSubTextFg->c, 0.14),
			theme.primaryContainerColor().isValid()
				? theme.primaryContainerColor()
				: anim::with_alpha(st::windowBgActive->c, 0.24),
			hoverT);
		p.setPen(Qt::NoPen);
		p.setBrush(bg);
		const auto r = float64(style::ConvertScale(11));
		p.drawEllipse(c, r, r);

		const auto fg = anim::color(
			st::windowSubTextFg->c,
			theme.onPrimaryContainerColor().isValid()
				? theme.onPrimaryContainerColor()
				: st::windowFg->c,
			hoverT);
		const auto half = float64(style::ConvertScale(4));
		p.setPen(QPen(fg, 1.6, Qt::SolidLine, Qt::RoundCap));
		p.drawLine(QPointF(c.x() - half, c.y() - half), QPointF(c.x() + half, c.y() + half));
		p.drawLine(QPointF(c.x() + half, c.y() - half), QPointF(c.x() - half, c.y() + half));
	}

private:
	bool _shown = false;
	bool _hover = false;
	Ui::Animations::Simple _showAnim;
	Ui::Animations::Simple _hoverAnim;

};

class FontSearchPill final : public Ui::RpWidget {
public:
	explicit FontSearchPill(QWidget *parent)
	: Ui::RpWidget(parent)
	, _field(Ui::CreateChild<Ui::InputField>(
		this,
		st::defaultMultiSelectSearchField,
		rpl::single(Loc(u"Поиск шрифта..."_q, u"Search font..."_q))))
	, _clear(Ui::CreateChild<FontSearchClearButton>(this)) {
		resize(width(), style::ConvertScale(42));
		_field->setMaxLength(80);
		_field->show();

		_field->focusedChanges(
		) | rpl::on_next([this](bool focused) {
			if (_focused == focused) {
				return;
			}
			_focused = focused;
			if (anim::Disabled()) {
				_focusAnim.stop();
				update();
			} else {
				_focusAnim.start(
					[this] { update(); },
					_focused ? 0.0 : 1.0,
					_focused ? 1.0 : 0.0,
					220,
					anim::easeOutCubic);
			}
		}, lifetime());

		_field->changes(
		) | rpl::on_next([this] {
			_clear->setShownAnimated(!_field->getLastText().isEmpty());
		}, lifetime());

		_clear->setClickedCallback([this] {
			_field->setText(QString());
			_field->setFocusFast();
		});

		style::PaletteChanged(
		) | rpl::on_next([this] {
			update();
		}, lifetime());
	}

	[[nodiscard]] not_null<Ui::InputField*> field() const {
		return _field;
	}

protected:
	void resizeEvent(QResizeEvent *) override {
		const auto leftPad = style::ConvertScale(40);
		const auto rightPad = style::ConvertScale(38);
		const auto fieldW = std::max(40, width() - leftPad - rightPad);
		_field->resizeToWidth(fieldW);
		const auto fieldY = std::max(0, (height() - _field->height()) / 2);
		_field->moveToLeft(leftPad, fieldY);
		_clear->moveToRight(
			style::ConvertScale(8),
			(height() - _clear->height()) / 2);
	}

	void mousePressEvent(QMouseEvent *) override {
		_field->setFocusFast();
	}

	void paintEvent(QPaintEvent *) override {
		QPainter p(this);
		auto hq = PainterHighQualityEnabler(p);
		const auto &theme = Caelestia::ThemeManager::Instance();
		const auto focusT = std::clamp(_focusAnim.value(_focused ? 1.0 : 0.0), 0.0, 1.0);

		const auto baseBg = theme.surfaceContainerHighColor().isValid()
			? theme.surfaceContainerHighColor()
			: st::windowBgOver->c;
		const auto focusBg = theme.surfaceContainerHighestColor().isValid()
			? theme.surfaceContainerHighestColor()
			: st::windowBgOver->c;
		const auto primary = theme.primaryColor().isValid()
			? theme.primaryColor()
			: st::windowBgActive->c;
		const auto idleBorder = theme.outlineVariantColor().isValid()
			? anim::with_alpha(theme.outlineVariantColor(), 0.55)
			: anim::with_alpha(st::windowSubTextFg->c, 0.22);

		const auto pillRect = QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0);
		const auto radius = pillRect.height() / 2.0;

		p.setPen(QPen(
			anim::color(idleBorder, primary, focusT),
			1.0 + 0.9 * focusT));
		p.setBrush(anim::color(baseBg, focusBg, focusT * 0.55));
		p.drawRoundedRect(pillRect, radius, radius);

		const auto &icon = st::menuIconSearch;
		const auto iconX = style::ConvertScale(13);
		const auto iconY = (height() - icon.height()) / 2;
		const auto iconColor = anim::color(st::windowSubTextFg->c, primary, focusT);
		icon.paint(p, iconX, iconY, width(), iconColor);
	}

private:
	not_null<Ui::InputField*> _field;
	not_null<FontSearchClearButton*> _clear;
	bool _focused = false;
	Ui::Animations::Simple _focusAnim;

};

class FontPickerRow final : public Ui::AbstractButton {
public:
	FontPickerRow(
		QWidget *parent,
		const QString &family,
		const QString &label,
		const QString &query,
		bool initiallySelected,
		std::shared_ptr<float64> revealProgress)
	: Ui::AbstractButton(parent)
	, _family(family)
	, _label(label)
	, _query(query)
	, _selected(initiallySelected)
	, _revealProgress(std::move(revealProgress)) {
		resize(width(), style::ConvertScale(44));
		setPointerCursor(true);
	}

	void setSelectedAnimated(bool selected) {
		if (_selected == selected) {
			return;
		}
		_selected = selected;
		if (anim::Disabled()) {
			_selectAnim.stop();
			update();
			return;
		}
		_selectAnim.start(
			[this] { update(); },
			_selected ? 0.0 : 1.0,
			_selected ? 1.0 : 0.0,
			220,
			anim::easeOutCubic);
	}

	[[nodiscard]] const QString &family() const {
		return _family;
	}

protected:
	void onStateChanged(State was, StateChangeSource source) override {
		Ui::AbstractButton::onStateChanged(was, source);
		const auto over = isOver() || isDown();
		if (over != _hovered) {
			_hovered = over;
			if (anim::Disabled()) {
				_hoverAnim.stop();
				update();
			} else {
				_hoverAnim.start(
					[this] { update(); },
					_hovered ? 0.0 : 1.0,
					_hovered ? 1.0 : 0.0,
					160,
					anim::easeOutCubic);
			}
		}
	}

	void paintEvent(QPaintEvent *) override {
		QPainter p(this);
		auto hq = PainterHighQualityEnabler(p);

		const auto revealT = _revealProgress
			? std::clamp(*_revealProgress, 0.0, 1.0)
			: 1.0;
		if (revealT < 1.0) {
			p.setOpacity(revealT);
			p.translate(0.0, (1.0 - revealT) * float64(style::ConvertScale(5)));
		}

		const auto &theme = Caelestia::ThemeManager::Instance();
		const auto primary = theme.primaryColor().isValid()
			? theme.primaryColor()
			: st::windowBgActive->c;
		const auto primaryCont = theme.primaryContainerColor().isValid()
			? theme.primaryContainerColor()
			: anim::with_alpha(primary, 0.22);
		const auto onPrimary = theme.onPrimaryColor().isValid()
			? theme.onPrimaryColor()
			: st::windowFgActive->c;
		const auto hoverFill = theme.surfaceContainerHighColor().isValid()
			? theme.surfaceContainerHighColor()
			: st::windowBgOver->c;

		// Inset rounded row card cleanly separated from edges & scrollbar
		const auto leftInset = float64(style::ConvertScale(12));
		const auto rightInset = float64(style::ConvertScale(16));
		const auto vInset = float64(style::ConvertScale(2));
		const auto cardRect = QRectF(
			leftInset,
			vInset,
			std::max(40.0, float64(width()) - leftInset - rightInset),
			std::max(24.0, float64(height()) - 2.0 * vInset));
		const auto radius = float64(style::ConvertScale(12));

		const auto hoverT = std::clamp(_hoverAnim.value(_hovered ? 1.0 : 0.0), 0.0, 1.0);
		const auto selectT = std::clamp(_selectAnim.value(_selected ? 1.0 : 0.0), 0.0, 1.0);

		if (hoverT > 0.005 || selectT > 0.005) {
			const auto hoveredBg = anim::with_alpha(hoverFill, hoverT * 0.92);
			const auto selectedBg = anim::with_alpha(primaryCont, 0.68);
			const auto fill = anim::color(hoveredBg, selectedBg, selectT);
			p.setBrush(fill);
			p.setPen(selectT > 0.02
				? QPen(anim::with_alpha(primary, 0.48 * selectT), 1.3)
				: Qt::NoPen);
			p.drawRoundedRect(cardRect.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
		}

		const auto innerPadX = float64(style::ConvertScale(14));
		const auto radioSize = float64(style::ConvertScale(18));
		const auto radioX = cardRect.right() - innerPadX - radioSize;
		const auto radioY = cardRect.center().y() - radioSize / 2.0;
		const auto textLeft = cardRect.left() + innerPadX;
		const auto textW = std::max(0.0, radioX - textLeft - float64(style::ConvertScale(12)));

		QFont font = _family.isEmpty()
			? QFontDatabase::systemFont(QFontDatabase::FixedFont)
			: QFont(_family);
		font.setPixelSize(style::ConvertScale(14));
		p.setFont(font);
		const auto fm = QFontMetricsF(font);
		const auto elided = fm.elidedText(_label, Qt::ElideRight, textW);
		const auto textColor = anim::color(
			st::windowFg->c,
			theme.onPrimaryContainerColor().isValid()
				? theme.onPrimaryContainerColor()
				: st::windowFg->c,
			selectT);

		const auto matchIdx = _query.isEmpty()
			? -1
			: elided.indexOf(_query, 0, Qt::CaseInsensitive);
		if (matchIdx >= 0 && matchIdx < elided.size()) {
			const auto matchLen = std::min(_query.size(), elided.size() - matchIdx);
			const auto prefix = elided.left(matchIdx);
			const auto matchPart = elided.mid(matchIdx, matchLen);
			const auto suffix = elided.mid(matchIdx + matchLen);

			const auto prefixW = fm.horizontalAdvance(prefix);
			const auto matchW = fm.horizontalAdvance(matchPart);
			const auto highlightH = std::min(cardRect.height() - 8.0, fm.height() + 4.0);
			const auto highlightRect = QRectF(
				textLeft + prefixW - 2.0,
				cardRect.center().y() - highlightH / 2.0,
				matchW + 4.0,
				highlightH);
			p.setPen(Qt::NoPen);
			p.setBrush(anim::with_alpha(primary, 0.18));
			p.drawRoundedRect(highlightRect, 5.0, 5.0);

			auto curX = textLeft;
			if (!prefix.isEmpty()) {
				p.setPen(textColor);
				p.drawText(
					QRectF(curX, cardRect.top(), prefixW + 2.0, cardRect.height()),
					Qt::AlignVCenter | Qt::AlignLeft,
					prefix);
				curX += prefixW;
			}
			p.setPen(primary);
			p.drawText(
				QRectF(curX, cardRect.top(), matchW + 2.0, cardRect.height()),
				Qt::AlignVCenter | Qt::AlignLeft,
				matchPart);
			curX += matchW;
			if (!suffix.isEmpty()) {
				p.setPen(textColor);
				p.drawText(
					QRectF(curX, cardRect.top(), std::max(0.0, textLeft + textW - curX), cardRect.height()),
					Qt::AlignVCenter | Qt::AlignLeft,
					suffix);
			}
		} else {
			p.setPen(textColor);
			p.drawText(
				QRectF(textLeft, cardRect.top(), textW, cardRect.height()),
				Qt::AlignVCenter | Qt::AlignLeft,
				elided);
		}

		// Crisp MD3 radio / check indicator
		const auto radioRect = QRectF(radioX, radioY, radioSize, radioSize);
		const auto ringColor = anim::color(
			anim::with_alpha(st::windowSubTextFg->c, 0.65),
			primary,
			std::max(selectT, hoverT * 0.45));
		p.setPen(QPen(ringColor, 1.8));
		p.setBrush(selectT > 0.01 ? anim::with_alpha(primary, selectT) : Qt::NoBrush);
		p.drawEllipse(radioRect.adjusted(0.9, 0.9, -0.9, -0.9));

		if (selectT > 0.08) {
			p.save();
			p.setOpacity(p.opacity() * selectT);
			const auto cx = radioRect.center().x();
			const auto cy = radioRect.center().y();
			const auto s = radioSize * 0.28 * (0.7 + 0.3 * selectT);
			QPainterPath check;
			check.moveTo(cx - s * 1.05, cy + s * 0.05);
			check.lineTo(cx - s * 0.20, cy + s * 0.90);
			check.lineTo(cx + s * 1.15, cy - s * 0.80);
			p.setPen(QPen(onPrimary, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
			p.setBrush(Qt::NoBrush);
			p.drawPath(check);
			p.restore();
		}
	}

private:
	QString _family;
	QString _label;
	QString _query;
	bool _selected = false;
	bool _hovered = false;
	std::shared_ptr<float64> _revealProgress;
	Ui::Animations::Simple _hoverAnim;
	Ui::Animations::Simple _selectAnim;

};

class FontEmptyStateCard final : public Ui::RpWidget {
public:
	explicit FontEmptyStateCard(QWidget *parent)
	: Ui::RpWidget(parent) {
		resize(width(), style::ConvertScale(104));
	}

protected:
	void paintEvent(QPaintEvent *) override {
		QPainter p(this);
		auto hq = PainterHighQualityEnabler(p);
		const auto &theme = Caelestia::ThemeManager::Instance();
		const auto cardBg = theme.surfaceContainerColor().isValid()
			? theme.surfaceContainerColor()
			: st::windowBgOver->c;
		const auto borderCol = theme.outlineVariantColor().isValid()
			? anim::with_alpha(theme.outlineVariantColor(), 0.45)
			: anim::with_alpha(st::windowSubTextFg->c, 0.20);
		const auto r = QRectF(rect()).marginsRemoved(
			QMarginsF(style::ConvertScale(14), 6., style::ConvertScale(16), 6.));
		p.setPen(QPen(borderCol, 1.0));
		p.setBrush(cardBg);
		p.drawRoundedRect(r, style::ConvertScale(14), style::ConvertScale(14));

		const auto &icon = st::menuIconSearch;
		icon.paint(
			p,
			int(std::round(r.center().x() - icon.width() / 2.0)),
			int(std::round(r.top() + style::ConvertScale(14))),
			width(),
			anim::with_alpha(st::windowSubTextFg->c, 0.72));

		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRectF(r.left() + 12., r.top() + style::ConvertScale(42), r.width() - 24., style::ConvertScale(20)),
			Qt::AlignCenter,
			Loc(u"Шрифты не найдены"_q, u"No matching fonts"_q));

		p.setFont(st::settingsExperimentalAbout.style.font);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRectF(r.left() + 14., r.top() + style::ConvertScale(64), r.width() - 28., style::ConvertScale(22)),
			Qt::AlignCenter,
			Loc(u"Измените запрос или отключите фильтр моноширинных"_q, u"Try another query or disable monospace-only filter"_q));
	}
};

void ShowMonoFontPickerBox(not_null<Window::SessionController*> controller) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(u"Моноширинный шрифт кода"_q, u"Monospace code font"_q)));
		box->setWidth(st::boxWidth);

		struct State {
			QString current = Caelestia::String(u"mono_font_family"_q);
			bool onlyFixed = true;
			int matchCount = 0;
			QPointer<PreviewCanvas> preview;
			QPointer<Ui::RpWidget> countBadge;
			QPointer<Ui::VerticalLayout> listContainer;
			std::vector<QPointer<FontPickerRow>> rows;
			std::shared_ptr<float64> revealProgress = std::make_shared<float64>(1.0);
			Ui::Animations::Simple revealAnim;
		};
		const auto state = box->lifetime().make_state<State>();

		state->preview = box->addRow(
			object_ptr<PreviewCanvas>(
				box,
				style::ConvertScale(82),
				[=](QPainter &p, QRect rect) {
					const auto &theme = Caelestia::ThemeManager::Instance();
					const auto card = rect.marginsRemoved(QMargins(0, 2, 0, 6));
					const auto cardBg = theme.surfaceContainerHighColor().isValid()
						? theme.surfaceContainerHighColor()
						: st::windowBgOver->c;
					const auto borderCol = theme.outlineVariantColor().isValid()
						? anim::with_alpha(theme.outlineVariantColor(), 0.55)
						: st::windowBgRipple->c;
					p.setPen(QPen(borderCol, 1.0));
					p.setBrush(cardBg);
					p.drawRoundedRect(card, style::ConvertScale(14), style::ConvertScale(14));

					QFont font = state->current.isEmpty()
						? QFontDatabase::systemFont(QFontDatabase::FixedFont)
						: QFont(state->current);
					font.setPixelSize(style::ConvertScale(13));
					p.setFont(font);
					p.setPen(st::windowFg);
					p.drawText(
						card.adjusted(14, 10, -14, -30),
						Qt::AlignLeft | Qt::AlignVCenter,
						u"const auto x = 42; // 0O 1lI !="_q);
					p.setFont(st::normalFont);
					p.setPen(st::windowSubTextFg);
					p.drawText(
						card.adjusted(14, 40, -14, -8),
						Qt::AlignLeft | Qt::AlignVCenter,
						state->current.isEmpty()
							? (Loc(u"Системный ("_q, u"System ("_q) + font.family() + u")"_q)
							: state->current);
				}),
			st::boxRowPadding + QMargins(0, 4, 0, 8));

		const auto searchPill = box->addRow(
			object_ptr<FontSearchPill>(box),
			st::boxRowPadding + QMargins(0, 0, 0, 8));
		const auto searchField = searchPill->field();
		box->setFocusCallback([=] { searchField->setFocusFast(); });

		// Filter checkbox + live match count badge row
		const auto filterRow = box->addRow(
			object_ptr<Ui::RpWidget>(box),
			st::boxRowPadding + QMargins(0, 0, 0, 6));
		const auto fixedCheck = Ui::CreateChild<Ui::Checkbox>(
			filterRow,
			Loc(u"Только моноширинные"_q, u"Monospace only"_q),
			true,
			st::defaultBoxCheckbox);
		const auto countBadge = Ui::CreateChild<Ui::RpWidget>(filterRow);
		state->countBadge = countBadge;
		countBadge->resize(style::ConvertScale(78), style::ConvertScale(24));
		countBadge->paintRequest(
		) | rpl::on_next([=] {
			QPainter p(countBadge);
			auto hq = PainterHighQualityEnabler(p);
			const auto &theme = Caelestia::ThemeManager::Instance();
			const auto primary = theme.primaryColor().isValid()
				? theme.primaryColor()
				: st::windowBgActive->c;
			const auto bg = theme.secondaryContainerColor().isValid()
				? theme.secondaryContainerColor()
				: anim::with_alpha(primary, 0.16);
			const auto fg = theme.onSecondaryContainerColor().isValid()
				? theme.onSecondaryContainerColor()
				: primary;
			const auto text = Loc(u"%1 шт."_q, u"%1 found"_q).arg(state->matchCount);
			auto f = st::semiboldFont->f;
			f.setPixelSize(std::max(10, style::ConvertScale(11)));
			p.setFont(f);
			const auto textW = QFontMetricsF(f).horizontalAdvance(text);
			const auto pillW = std::min(
				float64(countBadge->width()),
				textW + float64(style::ConvertScale(16)));
			const auto r = QRectF(
				float64(countBadge->width()) - pillW,
				0.0,
				pillW,
				float64(countBadge->height()));
			p.setPen(Qt::NoPen);
			p.setBrush(bg);
			p.drawRoundedRect(r, r.height() / 2.0, r.height() / 2.0);
			p.setPen(fg);
			p.drawText(r, Qt::AlignCenter, text);
		}, countBadge->lifetime());

		filterRow->resize(filterRow->width(), std::max(fixedCheck->height(), countBadge->height()) + 4);
		filterRow->sizeValue(
		) | rpl::on_next([=](QSize sz) {
			fixedCheck->moveToLeft(0, (sz.height() - fixedCheck->height()) / 2);
			countBadge->moveToRight(0, (sz.height() - countBadge->height()) / 2);
		}, filterRow->lifetime());

		state->listContainer = box->addRow(
			object_ptr<Ui::VerticalLayout>(box),
			QMargins(0, 0, 0, 6));

		const auto rebuildList = [=](bool animateReveal) {
			if (!state->listContainer) {
				return;
			}
			state->listContainer->clear();
			state->rows.clear();
			const auto query = searchField->getLastText().trimmed();
			const auto &catalog = EnsureFontCatalogReady();

			const auto addItem = [&](const QString &family, const QString &label) {
				const auto row = state->listContainer->add(
					object_ptr<FontPickerRow>(
						state->listContainer,
						family,
						label,
						query,
						state->current == family,
						state->revealProgress));
				state->rows.emplace_back(row);
				row->setClickedCallback([=] {
					state->current = family;
					Caelestia::Config::Instance().setString(
						u"mono_font_family"_q,
						family);
					if (state->preview) {
						state->preview->update();
					}
					for (const auto &r : state->rows) {
						if (r) {
							r->setSelectedAnimated(r->family() == state->current);
						}
					}
				});
			};

			auto count = 0;
			const auto systemLabel = Loc(
				u"Системный (по умолчанию)"_q,
				u"System (default)"_q);
			if (query.isEmpty()
				|| u"системный (по умолчанию)"_q.contains(query, Qt::CaseInsensitive)
				|| u"system (default)"_q.contains(query, Qt::CaseInsensitive)) {
				addItem(QString(), systemLabel);
				++count;
			}
			for (const auto &entry : catalog) {
				if (state->onlyFixed && !entry.fixedPitch) {
					continue;
				}
				if (!query.isEmpty()
					&& !entry.family.contains(query, Qt::CaseInsensitive)) {
					continue;
				}
				addItem(entry.family, entry.family);
				++count;
			}
			state->matchCount = count;
			if (count == 0) {
				state->listContainer->add(
					object_ptr<FontEmptyStateCard>(state->listContainer));
			}
			if (state->countBadge) {
				state->countBadge->update();
			}
			state->listContainer->resizeToWidth(box->width());

			if (animateReveal && !anim::Disabled() && count > 0) {
				*state->revealProgress = 0.0;
				state->revealAnim.start(
					[=](float64 value) {
						*state->revealProgress = value;
						if (state->listContainer) {
							for (const auto &r : state->rows) {
								if (r) {
									r->update();
								}
							}
						}
					},
					0.0,
					1.0,
					180,
					anim::easeOutCubic);
			} else {
				state->revealAnim.stop();
				*state->revealProgress = 1.0;
			}
		};

		searchField->changes() | rpl::on_next([=] {
			rebuildList(true);
		}, searchField->lifetime());
		fixedCheck->checkedChanges() | rpl::on_next([=](bool checked) {
			state->onlyFixed = checked;
			rebuildList(true);
		}, fixedCheck->lifetime());

		rebuildList(false);

		box->addButton(rpl::single(Loc(u"Сбросить"_q, u"Reset"_q)), [=] {
			state->current.clear();
			Caelestia::Config::Instance().setString(
				u"mono_font_family"_q,
				QString());
			if (state->preview) {
				state->preview->update();
			}
			for (const auto &r : state->rows) {
				if (r) {
					r->setSelectedAnimated(r->family().isEmpty());
				}
			}
		});
		box->addButton(rpl::single(Loc(u"Закрыть"_q, u"Close"_q)), [=] { box->closeBox(); });
	}));
}

void AddSectionLink(
		SectionBuilder &builder,
		const QString & /*id*/,
		const QString &title,
		Type targetSection,
		not_null<const style::icon*> icon,
		const QStringList &keywords,
		rpl::producer<QString> label = nullptr) {
	const auto controller = builder.controller();
	const auto showOther = builder.showOther();
	builder.addButton({
		.title = rpl::single(title),
		.icon = { icon },
		.label = std::move(label),
		.onClick = [controller, showOther, targetSection] {
			if (showOther) {
				showOther(targetSection);
			} else if (controller) {
				controller->showSettings(targetSection);
			}
		},
		.keywords = keywords,
	});
}

void BuildHubContent(SectionBuilder &builder) {
	const auto controller = builder.controller();

	builder.addSkip();
	builder.add([](const WidgetContext &ctx) {
		return SectionBuilder::WidgetToAdd{
			.widget = object_ptr<CaelestiaHeroCard>(ctx.container),
			.align = style::al_justify,
		};
	}, [] {
		return SearchEntry{
			.id = u"caelestia/scheme-status"_q,
			.title = u"CaelestiaGram"_q,
			.keywords = {
				u"caelestia"_q,
				u"md3"_q,
				u"material"_q,
				u"theme"_q,
				u"colors"_q,
			},
			.icon = { &st::menuIconPalette },
		};
	});

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/quick-title"_q,
		.title = rpl::single(Loc(u"Быстрые действия"_q, u"Quick actions"_q)),
		.keywords = { u"quick"_q, u"ghost"_q, u"streamer"_q, u"preset"_q },
	});

	if (const auto ghostMaster = builder.addButton({
		.id = u"caelestia/hub-ghost"_q,
		.title = rpl::single(Loc(u"Режим призрака"_q, u"Ghost mode"_q)),
		.icon = { &st::menuIconStealth },
		.toggled = Caelestia::GhostActiveValue(),
		.keywords = { u"ghost"_q, u"призрак"_q, u"ayugram"_q },
	})) {
		BindSmoothToggle(
			ghostMaster,
			[] { return Caelestia::GhostActive(); },
			[](bool on) { Caelestia::SetGhostAll(on); });
	}

	if (const auto streamerMaster = builder.addButton({
		.id = u"caelestia/hub-streamer"_q,
		.title = rpl::single(Loc(u"Режим стримера"_q, u"Streamer mode"_q)),
		.icon = { &st::menuIconLock },
		.toggled = Caelestia::Streamer::ActiveValue(),
		.keywords = { u"streamer"_q, u"стример"_q, u"privacy"_q },
	})) {
		BindSmoothToggle(
			streamerMaster,
			[] { return Caelestia::Streamer::Active(); },
			[](bool on) { Caelestia::Streamer::SetEnabled(on); });
	}

	const auto presetLabel = [](int preset) -> QString {
		switch (preset) {
		case 0: return Loc(u"Обычный"_q, u"Normal"_q);
		case 1: return Loc(u"Призрак"_q, u"Ghost"_q);
		case 2: return Loc(u"Стример"_q, u"Streamer"_q);
		case 3: return Loc(u"Фокус"_q, u"Focus"_q);
		default: return Loc(u"Обычный"_q, u"Normal"_q);
		}
	};
	builder.addButton({
		.id = u"caelestia/hub-preset"_q,
		.title = rpl::single(Loc(u"Профиль поведения"_q, u"Behavior profile"_q)),
		.icon = { &st::menuIconNotifications },
		.label = Caelestia::Config::Instance().intChanges(
			u"behavior_preset"_q,
			0
		) | rpl::map(presetLabel),
		.onClick = [controller, presetLabel] {
			if (!controller) {
				return;
			}
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				box->setTitle(rpl::single(Loc(u"Профиль поведения"_q, u"Behavior profile"_q)));
				const auto current = Caelestia::Int(u"behavior_preset"_q, 0);
				const auto group = std::make_shared<Ui::RadiobuttonGroup>(
					current);
				for (auto i = 0; i <= 3; ++i) {
					box->addRow(
						object_ptr<Ui::Radiobutton>(
							box,
							group,
							i,
							presetLabel(i),
							st::defaultBoxCheckbox),
						st::boxRowPadding + QMargins(0, 4, 0, 4));
				}
				group->setChangedCallback([=](int value) {
					Caelestia::ApplyBehaviorPreset(value);
					box->closeBox();
				});
				box->addButton(rpl::single(Loc(u"Закрыть"_q, u"Close"_q)), [=] { box->closeBox(); });
			}));
		},
		.keywords = { u"preset"_q, u"focus"_q, u"фокус"_q, u"профиль"_q },
	});

	builder.addButton({
		.id = u"caelestia/hub-palette"_q,
		.title = rpl::single(Loc(u"Палитра команд"_q, u"Command palette"_q)),
		.icon = { &st::menuIconSearch },
		.label = rpl::single(u"Ctrl+Shift+P"_q),
		.onClick = [controller] {
			if (controller) {
				Caelestia::ShowCommandPalette(controller);
			}
		},
		.keywords = { u"command"_q, u"palette"_q, u"палитра"_q },
	});

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/hub-visual-title"_q,
		.title = rpl::single(Loc(u"Оформление и рабочее пространство"_q, u"Appearance & workspace"_q)),
		.keywords = { u"theme"_q, u"appearance"_q, u"navigation"_q, u"feed"_q, u"tabs"_q },
	});

	AddSectionLink(
		builder,
		u"caelestia/link-appearance"_q,
		Loc(u"Внешний вид и тема"_q, u"Appearance & theme"_q),
		CaelestiaAppearanceId(),
		&st::menuIconPalette,
		{ u"theme"_q, u"appearance"_q, u"внешний вид"_q, u"аватарки"_q },
		Caelestia::Config::Instance().intChanges(
			u"window_opacity"_q,
			100
		) | rpl::map([](int opacity) {
			return (opacity < 100)
				? u"MD3 · %1%"_q.arg(opacity)
				: u"MD3"_q;
		}));
	AddSectionLink(
		builder,
		u"caelestia/link-navigation"_q,
		Loc(u"Панель, папки и навигация"_q, u"Panel, folders & navigation"_q),
		CaelestiaNavigationId(),
		&st::menuIconShowInFolder,
		{ u"bar"_q, u"navigation"_q, u"папки"_q, u"меню"_q },
		Caelestia::Config::Instance().boolChanges(
			u"chat_tabs_bar"_q,
			true
		) | rpl::map([](bool tabs) {
			return tabs ? Loc(u"Вкладки"_q, u"Tabs"_q) : Loc(u"Стандарт"_q, u"Standard"_q);
		}));
	builder.addButton({
		.id = u"caelestia/hub-feed"_q,
		.title = rpl::single(Loc(u"Лента каналов"_q, u"Channel feed"_q)),
		.icon = { &st::menuIconChannel },
		.label = rpl::single(u"Ctrl+Shift+F"_q),
		.onClick = [controller] {
			if (controller) {
				Caelestia::ShowChannelFeedBox(controller);
			}
		},
		.keywords = { u"feed"_q, u"лента"_q, u"каналы"_q },
	});
	builder.addButton({
		.id = u"caelestia/hub-tabs"_q,
		.title = rpl::single(Loc(u"Открытые чаты (Вкладки)"_q, u"Open chats (Tabs)"_q)),
		.icon = { &st::menuIconDiscussion },
		.label = rpl::single(u"Ctrl+Shift+B"_q),
		.onClick = [controller] {
			if (controller) {
				Caelestia::ShowOpenChatTabsBox(controller);
			}
		},
		.keywords = { u"tabs"_q, u"вкладки"_q, u"чаты"_q },
	});
	builder.addDividerText(rpl::single(
		Loc(u"Палитра Material Design 3, настройка Caelestia Bar, папок и бокового меню."_q, u"Material Design 3 palette, Caelestia Bar, folders and drawer setup."_q)));

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/hub-comm-title"_q,
		.title = rpl::single(Loc(u"Приватность и общение"_q, u"Privacy & messaging"_q)),
		.keywords = { u"privacy"_q, u"ghost"_q, u"chats"_q, u"media"_q, u"translate"_q },
	});

	auto privacyBadge = Caelestia::Config::Instance().changes(
	) | rpl::map([] {
		QStringList active;
		if (Caelestia::GhostActive()) {
			active.push_back(Loc(u"Призрак"_q, u"Ghost"_q));
		}
		if (Caelestia::Streamer::Active()) {
			active.push_back(Loc(u"Стример"_q, u"Streamer"_q));
		}
		if (Caelestia::Bool(u"ayu_keep_deleted"_q)) {
			active.push_back(Loc(u"Удалённые"_q, u"Deleted"_q));
		}
		return active.isEmpty() ? Loc(u"Стандарт"_q, u"Standard"_q) : active.join(u" · "_q);
	});
	AddSectionLink(
		builder,
		u"caelestia/link-privacy"_q,
		Loc(u"Приватность и защита"_q, u"Privacy & protection"_q),
		CaelestiaPrivacyId(),
		&st::menuIconStealth,
		{ u"privacy"_q, u"ghost"_q, u"deleted"_q, u"streamer"_q, u"призрак"_q },
		rpl::single(QString()) | rpl::then(std::move(privacyBadge)) | rpl::map([](const QString &) {
			QStringList active;
			if (Caelestia::GhostActive()) {
				active.push_back(Loc(u"Призрак"_q, u"Ghost"_q));
			}
			if (Caelestia::Streamer::Active()) {
				active.push_back(Loc(u"Стример"_q, u"Streamer"_q));
			}
			if (Caelestia::Bool(u"ayu_keep_deleted"_q)) {
				active.push_back(Loc(u"Удалённые"_q, u"Deleted"_q));
			}
			return active.isEmpty() ? Loc(u"Стандарт"_q, u"Standard"_q) : active.join(u" · "_q);
		}));
	AddSectionLink(
		builder,
		u"caelestia/link-chats"_q,
		Loc(u"Чаты, ввод и меню"_q, u"Chats, input & menu"_q),
		CaelestiaChatsId(),
		&st::menuIconDiscussion,
		{ u"chats"_q, u"чаты"_q, u"math"_q, u"snippets"_q, u"контекст"_q },
		Caelestia::Config::Instance().intChanges(
			u"undo_send_seconds"_q,
			0
		) | rpl::map([](int sec) {
			return (sec > 0) ? Loc(u"Отмена %1с"_q, u"Undo %1s"_q).arg(sec) : Loc(u"Настроено"_q, u"Configured"_q);
		}));
	AddSectionLink(
		builder,
		u"caelestia/link-media"_q,
		Loc(u"Медиа, стикеры и ускорение"_q, u"Media, stickers & boost"_q),
		CaelestiaMediaId(),
		&st::menuIconChannel,
		{ u"media"_q, u"boost"_q, u"stickers"_q, u"hd"_q, u"whisper"_q },
		Caelestia::Config::Instance().intChanges(
			u"download_boost"_q,
			0
		) | rpl::map([](int boost) {
			if (boost == 1) return Loc(u"Ускорение x2"_q, u"Boost x2"_q);
			if (boost >= 2) return Loc(u"Экстрим"_q, u"Extreme"_q);
			return Loc(u"Обычная"_q, u"Normal"_q);
		}));
	AddSectionLink(
		builder,
		u"caelestia/link-translate"_q,
		Loc(u"Перевод и текст"_q, u"Translation & text"_q),
		CaelestiaTranslateId(),
		&st::menuIconTranslate,
		{ u"translate"_q, u"перевод"_q, u"google"_q, u"zalgo"_q },
		Caelestia::Config::Instance().intChanges(
			u"translate_provider"_q,
			0
		) | rpl::map([](int p) {
			switch (p) {
			case 1: return u"Google"_q;
			case 2: return u"Lingva"_q;
			case 3: return Loc(u"Яндекс"_q, u"Yandex"_q);
			case 4: return u"DeepL"_q;
			default: return u"Telegram"_q;
			}
		}));
	AddSectionLink(
		builder,
		u"caelestia/link-profiles"_q,
		Loc(u"Профили и информация"_q, u"Profiles & info"_q),
		CaelestiaProfilesId(),
		&st::menuIconInfo,
		{ u"profile"_q, u"id"_q, u"dc"_q, u"phone"_q, u"members"_q },
		Caelestia::Config::Instance().boolChanges(
			u"show_id_dc"_q,
			true
		) | rpl::map([](bool show) {
			return show ? u"ID / DC"_q : Loc(u"Стандарт"_q, u"Standard"_q);
		}));
	builder.addDividerText(rpl::single(
		Loc(u"Режим призрака, журнал удалённых, режим стримера, жесты, ускорение загрузки и переводчик."_q, u"Ghost mode, deleted messages log, streamer mode, gestures, download boost and translator."_q)));

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/hub-sys-title"_q,
		.title = rpl::single(Loc(u"Умные функции и система"_q, u"Smart features & system"_q)),
		.keywords = { u"ai"_q, u"ollama"_q, u"e2ee"_q, u"system"_q, u"backup"_q },
	});

	{
		const auto languageLabel = [](int mode) -> QString {
			switch (mode) {
			case 1: return u"Русский"_q;
			case 2: return u"English"_q;
			default: return Loc(u"Как в Telegram"_q, u"Same as Telegram"_q);
			}
		};
		builder.addButton({
			.id = u"caelestia/hub-language"_q,
			.title = rpl::single(Loc(u"Язык Caelestia"_q, u"Caelestia language"_q)),
			.icon = { &st::menuIconTranslate },
			.label = Caelestia::Config::Instance().intChanges(
				u"caelestia_language"_q,
				0
			) | rpl::map(languageLabel),
			.onClick = [controller, languageLabel] {
				if (!controller) {
					return;
				}
				controller->show(Box([=](not_null<Ui::GenericBox*> box) {
					box->setTitle(rpl::single(Loc(
						u"Язык настроек Caelestia"_q,
						u"Caelestia settings language"_q)));
					const auto current = Caelestia::UiLanguageMode();
					const auto group = std::make_shared<Ui::RadiobuttonGroup>(
						current);
					for (auto i = 0; i <= 2; ++i) {
						box->addRow(
							object_ptr<Ui::Radiobutton>(
								box,
								group,
								i,
								languageLabel(i),
								st::defaultBoxCheckbox),
							st::boxRowPadding + QMargins(0, 4, 0, 4));
					}
					group->setChangedCallback([=](int value) {
						Caelestia::Config::Instance().setInt(
							u"caelestia_language"_q,
							value);
						box->closeBox();
					});
					box->addButton(
						rpl::single(Loc(u"Закрыть"_q, u"Close"_q)),
						[=] { box->closeBox(); });
				}));
			},
			.keywords = {
				u"language"_q,
				u"lang"_q,
				u"english"_q,
				u"russian"_q,
				u"язык"_q,
				u"русский"_q,
				u"английский"_q,
			},
		});
	}

	AddSectionLink(
		builder,
		u"caelestia/link-innovations"_q,
		Loc(u"AI, шифрование и инновации"_q, u"AI, encryption & innovations"_q),
		CaelestiaInnovationsId(),
		&st::menuIconSearch,
		{ u"ai"_q, u"ollama"_q, u"e2ee"_q, u"decoy"_q, u"undo"_q, u"ducking"_q },
		Caelestia::Config::Instance().boolChanges(
			u"e2ee_enabled"_q,
			false
		) | rpl::map([](bool e2ee) {
			return e2ee ? Loc(u"E2EE вкл"_q, u"E2EE on"_q) : u"AI · E2EE"_q;
		}));
	AddSectionLink(
		builder,
		u"caelestia/link-system"_q,
		Loc(u"Система, резервные копии и IPC"_q, u"System, backups & IPC"_q),
		CaelestiaSystemId(),
		&st::menuIconSettings,
		{ u"system"_q, u"backup"_q, u"ipc"_q, u"sound"_q, u"reset"_q },
		Caelestia::Config::Instance().boolChanges(
			u"ipc_status_export"_q,
			true
		) | rpl::map([](bool ipc) {
			return ipc ? Loc(u"IPC вкл"_q, u"IPC on"_q) : Loc(u"Локально"_q, u"Local"_q);
		}));
	builder.addDividerText(rpl::single(
		Loc(u"Локальный AI (Ollama), прозрачное E2EE-шифрование, PipeWire Audio Ducking и экспорт настроек."_q, u"Local AI (Ollama), transparent E2EE encryption, PipeWire Audio Ducking and settings export."_q)));

	builder.addSkip();
}

void BuildAppearanceContent(SectionBuilder &builder) {
	auto &manager = Caelestia::ThemeManager::Instance();
	const auto controller = builder.controller();

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/theme-engine"_q,
		.title = rpl::single(Loc(u"Движок тем Caelestia MD3"_q, u"Caelestia MD3 theme engine"_q)),
		.keywords = { u"caelestia"_q, u"md3"_q, u"material"_q, u"theme"_q },
	});

	builder.addButton({
		.id = u"caelestia/reload-scheme"_q,
		.title = rpl::single(Loc(u"Обновить палитру сейчас (scheme.json)"_q, u"Reload palette now (scheme.json)"_q)),
		.icon = { &st::menuIconChangeColors },
		.onClick = [] {
			Caelestia::ThemeManager::Instance().reloadSchemeNow();
		},
		.keywords = { u"reload"_q, u"scheme.json"_q, u"sync"_q, u"обновить"_q },
	});

	const auto addThemeToggle = [&](
			QString id,
			QString title,
			QStringList keywords,
			Fn<bool()> getter,
			Fn<void(bool)> setter) {
		const auto focusOrShow = std::make_shared<rpl::event_stream<>>();
		auto toggled = rpl::single(
			rpl::empty
		) | rpl::then(
			rpl::merge(
				manager.layoutChanges(),
				manager.schemeChanges() | rpl::to_empty,
				focusOrShow->events())
		) | rpl::map(getter) | rpl::distinct_until_changed();
		const auto button = builder.addButton({
			.id = std::move(id),
			.title = rpl::single(std::move(title)),
			.st = &st::settingsButtonNoIcon,
			.toggled = std::move(toggled),
			.keywords = std::move(keywords),
		});
		if (button) {
			base::install_event_filter(button, [=](not_null<QEvent*> e) {
				if (e->type() == QEvent::Show
					|| e->type() == QEvent::WindowActivate) {
					focusOrShow->fire({});
				}
				return base::EventFilterResult::Continue;
			});
			BindSmoothToggle(button, getter, setter);
		}
	};

	addThemeToggle(
		u"caelestia/live-sync"_q,
		Loc(u"Автосинхронизация с системной темой"_q, u"Auto-sync with system theme"_q),
		{ u"live"_q, u"sync"_q, u"scheme.json"_q, u"синхронизация"_q },
		[] { return Caelestia::ThemeManager::Instance().liveSchemeSync(); },
		[](bool enabled) {
			Caelestia::ThemeManager::Instance().setLiveSchemeSync(enabled);
		});
	addThemeToggle(
		u"caelestia/floating-panels"_q,
		Loc(u"Плавающие панели интерфейса"_q, u"Floating UI panels"_q),
		{ u"floating"_q, u"panels"_q, u"cards"_q, u"панели"_q },
		[] { return Caelestia::ThemeManager::Instance().floatingPanels(); },
		[](bool enabled) {
			Caelestia::ThemeManager::Instance().setFloatingPanels(enabled);
		});
	AddConfigSelector(
		builder,
		u"caelestia/panel-edge-style"_q,
		u"panel_edge_style"_q,
		Loc(u"Границы плавающих панелей"_q, u"Floating panel borders"_q),
		{
			{ 0, Loc(u"Тень (Hyprland)"_q, u"Shadow (Hyprland)"_q) },
			{ 1, Loc(u"Тонкая обводка"_q, u"Thin border"_q) },
			{ 2, Loc(u"Без границ"_q, u"No borders"_q) },
		},
		{ u"border"_q, u"shadow"_q, u"hyprland"_q, u"границы"_q, u"тень"_q, u"обводка"_q },
		0,
		rpl::single(rpl::empty) | rpl::then(
			manager.layoutChanges()
		) | rpl::map([] {
			return Caelestia::ThemeManager::Instance().floatingPanels();
		}) | rpl::distinct_until_changed());
	addThemeToggle(
		u"caelestia/clean-chat"_q,
		Loc(u"Чистая поверхность чата"_q, u"Clean chat surface"_q),
		{ u"clean"_q, u"chat"_q, u"surface"_q, u"поверхность"_q },
		[] { return Caelestia::ThemeManager::Instance().cleanChatSurface(); },
		[](bool enabled) {
			Caelestia::ThemeManager::Instance().setCleanChatSurface(enabled);
		});
	addThemeToggle(
		u"caelestia/pill-composer"_q,
		Loc(u"Капсульное поле ввода"_q, u"Capsule input field"_q),
		{ u"pill"_q, u"composer"_q, u"rounded"_q, u"ввод"_q },
		[] { return Caelestia::ThemeManager::Instance().pillComposer(); },
		[](bool enabled) {
			Caelestia::ThemeManager::Instance().setPillComposer(enabled);
		});
	addThemeToggle(
		u"caelestia/expressive-bubbles"_q,
		Loc(u"Выразительные пузыри сообщений"_q, u"Expressive message bubbles"_q),
		{ u"expressive"_q, u"bubbles"_q, u"corners"_q, u"пузыри"_q },
		[] { return Caelestia::ThemeManager::Instance().expressiveBubbles(); },
		[](bool enabled) {
			Caelestia::ThemeManager::Instance().setExpressiveBubbles(enabled);
		});
	addThemeToggle(
		u"caelestia/expressive-motion"_q,
		Loc(u"Пружинные анимации интерфейса"_q, u"Spring UI animations"_q),
		{ u"expressive"_q, u"motion"_q, u"spring"_q, u"анимации"_q },
		[] { return Caelestia::ThemeManager::Instance().expressiveMotion(); },
		[](bool enabled) {
			Caelestia::ThemeManager::Instance().setExpressiveMotion(enabled);
		});
	addThemeToggle(
		u"caelestia/pill-dialogs"_q,
		Loc(u"Карточки-капсулы в списке чатов"_q, u"Capsule cards in chat list"_q),
		{ u"pill"_q, u"dialogs"_q, u"chats"_q, u"карточки"_q },
		[] { return Caelestia::ThemeManager::Instance().pillDialogs(); },
		[](bool enabled) {
			Caelestia::ThemeManager::Instance().setPillDialogs(enabled);
		});
	builder.addDividerText(rpl::single(
		Loc(u"Палитра автоматически подхватывается из ~/.local/state/caelestia/scheme.json при смене обоев и темы Caelestia Shell."_q, u"Palette is automatically picked up from ~/.local/state/caelestia/scheme.json when Caelestia Shell wallpaper or theme changes."_q)));

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/appearance-ui"_q,
		.title = rpl::single(Loc(u"Интерфейс и сообщения"_q, u"Interface & messages"_q)),
		.keywords = { u"avatar"_q, u"tail"_q, u"emoji"_q, u"stories"_q },
	});

	builder.add([](const WidgetContext &ctx) {
		return SectionBuilder::WidgetToAdd{
			.widget = object_ptr<AppearancePreviewWidget>(ctx.container),
			.align = style::al_justify,
		};
	});

	AddConfigPreviewSelector(
		builder,
		u"caelestia/avatar-corners"_q,
		u"avatar_corners"_q,
		Loc(u"Скругление аватарок"_q, u"Avatar corner radius"_q),
		{
			{ 0, Loc(u"Квадратные (0px)"_q, u"Square (0px)"_q) },
			{ 8, Loc(u"Слегка (8px)"_q, u"Slightly rounded (8px)"_q) },
			{ 14, Loc(u"Скруглённые (14px)"_q, u"Rounded (14px)"_q) },
			{ 22, Loc(u"Почти круг (22px)"_q, u"Almost circle (22px)"_q) },
			{ 28, Loc(u"Круглые (28px)"_q, u"Circle (28px)"_q) },
		},
		{ u"avatar"_q, u"corners"_q, u"аватарки"_q },
		28,
		88,
		[](QPainter &p, QRect rect, int value) {
			const auto card = rect.marginsRemoved(QMargins(0, 2, 0, 2));
			p.setPen(QPen(st::windowBgRipple->c, 1));
			p.setBrush(st::windowBgOver);
			p.drawRoundedRect(card, 12, 12);

			const auto single = Caelestia::Bool(u"single_corner_radius"_q, true);
			const auto size = 48;
			const auto gap = 18;
			const auto totalW = size * 3 + gap * 2;
			const auto startX = card.x() + (card.width() - totalW) / 2;
			const auto y = card.y() + (card.height() - size) / 2;
			const QColor colors[3] = {
				st::windowBgActive->c,
				QColor(80, 175, 130),
				QColor(215, 130, 75),
			};
			const QString labels[3] = { Loc(u"А"_q, u"A"_q), Loc(u"ГР"_q, u"GR"_q), Loc(u"КН"_q, u"CH"_q) };
			for (int i = 0; i < 3; ++i) {
				const auto av = QRect(startX + i * (size + gap), y, size, size);
				const auto r = (value >= 26)
					? (size / 2.0)
					: (single ? value * 0.85 : value * 0.6);
				p.setPen(Qt::NoPen);
				p.setBrush(colors[i]);
				p.drawRoundedRect(av, r, r);
				p.setPen(Qt::white);
				p.setFont(st::semiboldFont);
				p.drawText(av, Qt::AlignCenter, labels[i]);
			}
		});
	AddConfigToggle(
		builder,
		u"caelestia/single-corner-radius"_q,
		u"single_corner_radius"_q,
		Loc(u"Единый радиус углов аватарок"_q, u"Uniform avatar corner radius"_q),
		{ u"avatar"_q, u"radius"_q },
		true);
	AddConfigToggle(
		builder,
		u"caelestia/remove-message-tail"_q,
		u"remove_message_tail"_q,
		Loc(u"Убрать хвостики у сообщений"_q, u"Remove message tails"_q),
		{ u"tail"_q, u"хвостики"_q, u"bubbles"_q });
	AddConfigToggle(
		builder,
		u"caelestia/name-accent"_q,
		u"name_accent"_q,
		Loc(u"Акцентный цвет имени отправителя"_q, u"Accent color for sender name"_q),
		{ u"name"_q, u"accent"_q, u"цвет"_q });
	AddConfigToggle(
		builder,
		u"caelestia/disable-colorful-replies"_q,
		u"disable_colorful_replies"_q,
		Loc(u"Отключить цветные блоки ответов"_q, u"Disable colored reply blocks"_q),
		{ u"replies"_q, u"ответы"_q, u"colorful"_q });
	AddConfigToggle(
		builder,
		u"caelestia/wide-posts"_q,
		u"wide_posts"_q,
		Loc(u"Широкие посты в каналах"_q, u"Wide channel posts"_q),
		{ u"wide"_q, u"широкие"_q, u"посты"_q });
	AddConfigToggle(
		builder,
		u"caelestia/wide-bubbles"_q,
		u"wide_bubbles"_q,
		Loc(u"Широкие баблы во всех чатах"_q, u"Wide bubbles in all chats"_q),
		{ u"wide"_q, u"bubbles"_q, u"широкие"_q, u"баблы"_q, u"сообщения"_q });
	AddConfigSelector(
		builder,
		u"caelestia/bubble-max-width"_q,
		u"bubble_max_width"_q,
		Loc(u"Макс. ширина бабла"_q, u"Max bubble width"_q),
		{
			{ 0, Loc(u"Авто (на всю ширину)"_q, u"Auto (full width)"_q) },
			{ 560, u"560 px"_q },
			{ 720, u"720 px"_q },
			{ 900, u"900 px"_q },
			{ 1200, u"1200 px"_q },
		},
		{ u"width"_q, u"wide"_q, u"bubbles"_q, u"ширина"_q, u"баблы"_q },
		0,
		rpl::combine(
			Caelestia::Config::Instance().boolChanges(u"wide_bubbles"_q),
			Caelestia::Config::Instance().boolChanges(u"wide_posts"_q)
		) | rpl::map([](bool bubbles, bool posts) {
			return bubbles || posts;
		}) | rpl::distinct_until_changed());
	AddConfigToggle(
		builder,
		u"caelestia/sender-mini-avatars"_q,
		u"sender_mini_avatars"_q,
		Loc(u"Мини-аватарки отправителей в списке чатов"_q, u"Mini sender avatars in chat list"_q),
		{ u"mini"_q, u"аватарки"_q, u"группы"_q });
	AddConfigToggle(
		builder,
		u"caelestia/online-indicator"_q,
		u"online_indicator"_q,
		Loc(u"Индикатор онлайна на аватарках в чате"_q, u"Online indicator on chat avatars"_q),
		{ u"online"_q, u"онлайн"_q, u"индикатор"_q },
		true);
	AddConfigToggle(
		builder,
		u"caelestia/system-emoji"_q,
		u"system_emoji"_q,
		Loc(u"Системные эмодзи вместо набора Telegram"_q, u"System emoji instead of Telegram set"_q),
		{ u"emoji"_q, u"эмодзи"_q, u"системные"_q });
	AddConfigToggle(
		builder,
		u"caelestia/compact-chats"_q,
		u"compact_chats"_q,
		Loc(u"Компактный 1-строчный список чатов"_q, u"Compact 1-line chat list"_q),
		{ u"compact"_q, u"компактный"_q, u"список"_q });
	AddConfigPreviewSelector(
		builder,
		u"caelestia/window-opacity"_q,
		u"window_opacity"_q,
		Loc(u"Прозрачность окна"_q, u"Window opacity"_q),
		{
			{ 100, Loc(u"100% (Без прозрачности)"_q, u"100% (Opaque)"_q) },
			{ 95, u"95%"_q },
			{ 90, u"90%"_q },
			{ 85, u"85%"_q },
			{ 80, u"80%"_q },
			{ 70, u"70%"_q },
		},
		{ u"opacity"_q, u"прозрачность"_q, u"blur"_q },
		100,
		96,
		[](QPainter &p, QRect rect, int value) {
			const auto card = rect.marginsRemoved(QMargins(0, 2, 0, 2));
			p.save();
			QPainterPath clip;
			clip.addRoundedRect(card, 12, 12);
			p.setClipPath(clip);
			const auto tile = 14;
			for (int y = card.top(); y < card.bottom(); y += tile) {
				for (int x = card.left(); x < card.right(); x += tile) {
					const auto odd = (((x - card.left()) / tile) + ((y - card.top()) / tile)) % 2;
					p.fillRect(x, y, tile, tile, odd ? QColor(58, 62, 74) : QColor(86, 92, 108));
				}
			}
			const auto win = card.marginsRemoved(QMargins(24, 14, 24, 14));
			p.setOpacity(std::clamp(value, 50, 100) / 100.0);
			p.setPen(QPen(st::windowBgActive->c, 1.5));
			p.setBrush(st::windowBg);
			p.drawRoundedRect(win, 10, 10);
			p.setPen(st::windowFg);
			p.setFont(st::semiboldFont);
			p.drawText(
				win,
				Qt::AlignCenter,
				Loc(u"Окно CaelestiaGram — %1%"_q, u"CaelestiaGram window — %1%"_q).arg(value));
			p.restore();
		});
	builder.addButton({
		.id = u"caelestia/mono-font"_q,
		.title = rpl::single(Loc(u"Моноширинный шрифт кода"_q, u"Monospace code font"_q)),
		.st = &st::settingsButtonNoIcon,
		.label = Caelestia::Config::Instance().stringChanges(
			u"mono_font_family"_q
		) | rpl::map([](const QString &v) {
			return v.isEmpty() ? Loc(u"Системный"_q, u"System"_q) : v;
		}),
		.onClick = [controller] {
			if (controller) {
				ShowMonoFontPickerBox(controller);
			}
		},
		.keywords = { u"font"_q, u"monospace"_q, u"шрифт"_q },
	});
	AddConfigToggle(
		builder,
		u"caelestia/hide-status"_q,
		u"hide_status"_q,
		Loc(u"Скрыть эмодзи-статус в боковом меню"_q, u"Hide emoji status in side menu"_q),
		{ u"status"_q, u"статус"_q });
	AddConfigToggle(
		builder,
		u"caelestia/hide-stories"_q,
		u"hide_stories"_q,
		Loc(u"Скрыть панель историй"_q, u"Hide stories bar"_q),
		{ u"stories"_q, u"истории"_q });
	{
		const auto session = builder.session();
		const auto archiveBtn = builder.addButton({
			.id = u"caelestia/hide-archive"_q,
			.title = rpl::single(Loc(u"Скрыть архив из списка чатов"_q, u"Hide Archive from chat list"_q)),
			.st = &st::settingsButtonNoIcon,
			.toggled = rpl::single(
				session->settings().archiveInMainMenu()
			) | rpl::then(
				session->settings().archiveInMainMenuChanges()
			) | rpl::distinct_until_changed(),
			.keywords = { u"archive"_q, u"архив"_q },
		});
		if (archiveBtn) {
			BindSmoothToggle(
				archiveBtn,
				[session] { return session->settings().archiveInMainMenu(); },
				[session](bool hidden) {
					session->settings().setArchiveInMainMenu(hidden);
					session->saveSettingsDelayed();
				});
		}
	}

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/unread-indicators"_q,
		.title = rpl::single(Loc(u"Индикатор непрочитанных"_q, u"Unread indicators"_q)),
		.keywords = {
			u"unread"_q,
			u"badge"_q,
			u"dot"_q,
			u"непрочитанные"_q,
			u"индикатор"_q,
			u"точка"_q,
		},
	});
	AddConfigToggle(
		builder,
		u"caelestia/hide-unread-all"_q,
		u"hide_unread_all"_q,
		Loc(u"Убрать отовсюду (кроме личных чатов)"_q, u"Hide everywhere (except private chats)"_q),
		{ u"unread"_q, u"all"_q, u"непрочитанные"_q, u"отовсюду"_q });
	AddConfigToggle(
		builder,
		u"caelestia/hide-unread-logo"_q,
		u"hide_unread_logo"_q,
		Loc(u"Убрать с логотипа (другие аккаунты)"_q, u"Hide on logo (other accounts)"_q),
		{ u"unread"_q, u"logo"_q, u"лого"_q, u"точка"_q },
		true);
	AddConfigToggle(
		builder,
		u"caelestia/hide-unread-accounts"_q,
		u"hide_unread_accounts"_q,
		Loc(u"Убрать с других аккаунтов"_q, u"Hide on other accounts"_q),
		{ u"unread"_q, u"accounts"_q, u"аккаунты"_q });
	AddConfigToggle(
		builder,
		u"caelestia/hide-unread-archive"_q,
		u"hide_unread_archive"_q,
		Loc(u"Убрать с архива"_q, u"Hide on Archive"_q),
		{ u"unread"_q, u"archive"_q, u"архив"_q });
	AddConfigToggle(
		builder,
		u"caelestia/hide-unread-groups"_q,
		u"hide_unread_groups"_q,
		Loc(u"Убрать с групп"_q, u"Hide on groups"_q),
		{ u"unread"_q, u"groups"_q, u"группы"_q, u"чаты"_q });
	AddConfigToggle(
		builder,
		u"caelestia/hide-unread-channels"_q,
		u"hide_unread_channels"_q,
		Loc(u"Убрать с каналов"_q, u"Hide on channels"_q),
		{ u"unread"_q, u"channels"_q, u"каналы"_q });
	AddConfigToggle(
		builder,
		u"caelestia/hide-unread-bots"_q,
		u"hide_unread_bots"_q,
		Loc(u"Убрать с ботов"_q, u"Hide on bots"_q),
		{ u"unread"_q, u"bots"_q, u"боты"_q });
	AddConfigToggle(
		builder,
		u"caelestia/hide-unread-folders"_q,
		u"hide_unread_folders"_q,
		Loc(u"Убрать с папок"_q, u"Hide on folders"_q),
		{ u"unread"_q, u"folders"_q, u"папки"_q });
	AddConfigToggle(
		builder,
		u"caelestia/hide-unread-jump-down"_q,
		u"hide_unread_jump_down"_q,
		Loc(u"Убрать с кнопки прокрутки вниз"_q, u"Hide on scroll-to-bottom button"_q),
		{ u"unread"_q, u"scroll"_q, u"кнопка"_q, u"вниз"_q });
	AddConfigToggle(
		builder,
		u"caelestia/hide-unread-topbar"_q,
		u"hide_unread_topbar"_q,
		Loc(u"Убрать с кнопки «Назад»"_q, u"Hide on Back button"_q),
		{ u"unread"_q, u"back"_q, u"назад"_q });
	AddConfigToggle(
		builder,
		u"caelestia/hide-unread-tray"_q,
		u"hide_unread_tray"_q,
		Loc(u"Убрать с иконки в трее и на панели задач"_q, u"Hide on tray and taskbar icon"_q),
		{ u"unread"_q, u"tray"_q, u"трей"_q, u"задач"_q });
	builder.addDividerText(rpl::single(
		Loc(u"Скрывает точки и счётчики непрочитанных сообщений в выбранных местах. Индикаторы в личных чатах не затрагиваются."_q, u"Hides unread dots and counters in selected places. Indicators on private chats are never affected."_q)));

	builder.addSkip();
}

void BuildNavigationContent(SectionBuilder &builder) {
	const auto controller = builder.controller();

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/folders-title"_q,
		.title = rpl::single(Loc(u"Папки и вкладки"_q, u"Folders & tabs"_q)),
		.keywords = { u"folders"_q, u"папки"_q, u"tabs"_q },
	});

	AddConfigSelector(
		builder,
		u"caelestia/folder-title-style"_q,
		u"folder_title_style"_q,
		Loc(u"Стиль вкладок папок"_q, u"Folder tab style"_q),
		{
			{ 0, Loc(u"Иконки и текст"_q, u"Icons and text"_q) },
			{ 1, Loc(u"Только текст"_q, u"Text only"_q) },
			{ 2, Loc(u"Только иконки"_q, u"Icons only"_q) },
		},
		{ u"folders"_q, u"title"_q, u"иконки"_q },
		0);
	AddConfigSelector(
		builder,
		u"caelestia/folder-counter"_q,
		u"folder_counter"_q,
		Loc(u"Счётчик непрочитанных в папках"_q, u"Folder unread counter"_q),
		{
			{ 0, Loc(u"Все чаты"_q, u"All chats"_q) },
			{ 1, Loc(u"Только со звуком"_q, u"Unmuted only"_q) },
		},
		{ u"counter"_q, u"muted"_q, u"счётчик"_q },
		0);
	AddConfigToggle(
		builder,
		u"caelestia/hide-all-chats"_q,
		u"hide_all_chats"_q,
		Loc(u"Скрыть вкладку «Все чаты»"_q, u"Hide «All chats» tab"_q),
		{ u"all chats"_q, u"все чаты"_q });
	{
		const auto showOther = builder.showOther();
		builder.addButton({
			.id = u"caelestia/local-folders"_q,
			.title = rpl::single(Loc(
				u"Локальные папки (без лимитов)"_q,
				u"Local folders (unlimited)"_q)),
			.icon = { &st::menuIconShowInFolder },
			.onClick = [controller, showOther] {
				if (showOther) {
					showOther(Settings::FoldersId());
				} else if (controller) {
					controller->showSettings(Settings::FoldersId());
				}
			},
			.keywords = {
				u"local"_q,
				u"folders"_q,
				u"unlimited"_q,
				u"локальные"_q,
				u"папки"_q,
				u"лимиты"_q,
			},
		});
	}
	AddConfigToggle(
		builder,
		u"caelestia/chat-tabs-bar"_q,
		u"chat_tabs_bar"_q,
		Loc(u"Полоса вкладок открытых чатов над чатом"_q, u"Open chat tabs bar above chat"_q),
		{ u"tabs"_q, u"вкладки"_q, u"панель"_q },
		true);

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/drawer-title"_q,
		.title = rpl::single(Loc(u"Боковое меню"_q, u"Side menu"_q)),
		.keywords = { u"drawer"_q, u"menu"_q, u"боковое меню"_q },
	});

	builder.add([](const WidgetContext &ctx) {
		auto holder = object_ptr<Ui::VerticalLayout>(ctx.container);
		Caelestia::Navigation::FillSettings(holder.data());
		const auto raw = holder.data();
		ctx.container->widthValue(
		) | rpl::on_next([raw](int w) {
			if (w > 0) {
				raw->resizeToWidth(w);
			}
		}, raw->lifetime());
		return SectionBuilder::WidgetToAdd{
			.widget = std::move(holder),
			.align = style::al_justify,
		};
	}, [] {
		return SearchEntry{
			.id = u"caelestia/drawer-order"_q,
			.title = Loc(u"Порядок пунктов бокового меню"_q, u"Side menu item order"_q),
			.keywords = {
				u"drawer"_q,
				u"order"_q,
				u"меню"_q,
				u"боковое меню"_q,
				u"порядок"_q,
			},
			.icon = { &st::menuIconSettings },
		};
	});

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/bar-title"_q,
		.title = rpl::single(u"Caelestia Bar"_q),
		.keywords = { u"caelestia"_q, u"bar"_q, u"dock"_q, u"folders"_q },
	});

	struct BarUiState {
		CaelestiaBarConfig cfg = LoadCaelestiaBarConfig();
		rpl::event_stream<bool> masterStream;
		rpl::event_stream<bool> barShownStream;
		rpl::event_stream<bool> showFolderTitlesStream;
		rpl::event_stream<bool> scrollModeStream;
		std::vector<std::pair<QString, std::shared_ptr<rpl::event_stream<bool>>>> builtinStreams;
		std::vector<std::pair<QString, std::shared_ptr<rpl::event_stream<bool>>>> folderStreams;
		rpl::event_stream<QString> counterStream;
		bool updating = false;
		bool saveScheduled = false;
	};
	const auto state = std::make_shared<BarUiState>();

	const auto scheduleBarSave = [state] {
		if (state->saveScheduled) {
			return;
		}
		state->saveScheduled = true;
		crl::on_main([state] {
			if (!state->saveScheduled) {
				return;
			}
			state->saveScheduled = false;
			SaveCaelestiaBarConfig(state->cfg);
		});
	};

	const auto refreshCounter = [state](bool limitHit = false) {
		state->counterStream.fire(
			FormatCounterText(int(state->cfg.items.size()), limitHit));
	};

	const auto toggleBarItem = [state, refreshCounter, scheduleBarSave, controller](
			const QString &itemId,
			bool enabled,
			const std::shared_ptr<rpl::event_stream<bool>> &stream,
			not_null<Ui::SettingsButton*> button) {
		if (state->updating) {
			return;
		}
		const auto idx = state->cfg.items.indexOf(itemId);
		if (enabled) {
			if (idx >= 0) {
				return;
			}
			if (state->cfg.items.size() >= kMaxBarItems) {
				refreshCounter(true);
				if (controller) {
					controller->showToast(
						Loc(
							u"Максимум %1 элементов в баре — сначала отключите один"_q,
							u"Maximum %1 items in bar — disable one first"_q).arg(kMaxBarItems));
				}
				const auto weak = base::make_weak(button.get());
				crl::on_main(button.get(), [state, stream, weak] {
					if (weak) {
						state->updating = true;
						stream->fire(false);
						state->updating = false;
					}
				});
				return;
			}
			state->cfg.items.push_back(itemId);
		} else {
			if (idx < 0) {
				return;
			}
			state->cfg.items.removeAt(idx);
		}
		refreshCounter(false);
		scheduleBarSave();
	};

	{
		const auto masterBtn = builder.addButton({
			.id = u"caelestia/bar-enabled"_q,
			.title = rpl::single(u"Caelestia Bar"_q),
			.st = &st::settingsButtonNoIcon,
			.toggled = state->masterStream.events_starting_with(bool(state->cfg.enabled)),
			.keywords = { u"caelestia"_q, u"bar"_q, u"dock"_q },
		});
		if (masterBtn) {
			masterBtn->lifetime().add([state] {
				if (state->saveScheduled) {
					state->saveScheduled = false;
					SaveCaelestiaBarConfig(state->cfg);
				}
			});
			BindSmoothToggle(
				masterBtn,
				[state] { return state->cfg.enabled; },
				[state, scheduleBarSave](bool enabled) {
					if (state->updating || state->cfg.enabled == enabled) {
						return;
					}
					state->cfg.enabled = enabled;
					state->barShownStream.fire_copy(enabled);
					scheduleBarSave();
				});
		}
	}

	const auto session = builder.session();
	builder.scope([&] {
		builder.addDividerText(
			state->counterStream.events_starting_with(
				FormatCounterText(int(state->cfg.items.size()))));
		builder.addSkip();

		{
			const auto titlesBtn = builder.addButton({
				.id = u"caelestia/bar-show-folder-titles"_q,
				.title = rpl::single(Loc(
					u"Показывать название и эмодзи папок в баре"_q,
					u"Show folder titles & emoji in bar"_q)),
				.st = &st::settingsButtonNoIcon,
				.toggled = state->showFolderTitlesStream.events_starting_with(
					bool(state->cfg.showFolderTitles)),
				.keywords = { u"bar"_q, u"folder"_q, u"titles"_q, u"emoji"_q, u"название"_q, u"эмодзи"_q, u"папки"_q },
			});
			if (titlesBtn) {
				BindSmoothToggle(
					titlesBtn,
					[state] { return state->cfg.showFolderTitles; },
					[state, scheduleBarSave](bool enabled) {
						if (state->updating || state->cfg.showFolderTitles == enabled) {
							return;
						}
						state->cfg.showFolderTitles = enabled;
						scheduleBarSave();
					});
			}
		}

		{
			const auto scrollModeLabel = [](bool scroll) {
				return scroll
					? Loc(u"Перелистывание (прокрутка)"_q, u"Scrollable (swipe)"_q)
					: Loc(u"Точки (компактный)"_q, u"Dots (compact)"_q);
			};
			builder.addButton({
				.id = u"caelestia/bar-overflow-mode"_q,
				.title = rpl::single(Loc(
					u"Режим переполнения бара"_q,
					u"Bar overflow mode"_q)),
				.st = &st::settingsButtonNoIcon,
				.label = state->scrollModeStream.events_starting_with(
					bool(state->cfg.scrollMode)
				) | rpl::map(scrollModeLabel),
				.onClick = [controller, state, scrollModeLabel, scheduleBarSave] {
					if (!controller) {
						return;
					}
					controller->show(Box([=](not_null<Ui::GenericBox*> box) {
						box->setTitle(rpl::single(Loc(
							u"Режим переполнения бара"_q,
							u"Bar overflow mode"_q)));
						const auto current = state->cfg.scrollMode ? 1 : 0;
						const auto group = std::make_shared<Ui::RadiobuttonGroup>(current);
						box->addRow(
							object_ptr<Ui::Radiobutton>(
								box,
								group,
								0,
								scrollModeLabel(false),
								st::defaultBoxCheckbox),
							st::boxRowPadding + QMargins(0, 4, 0, 4));
						box->addRow(
							object_ptr<Ui::Radiobutton>(
								box,
								group,
								1,
								scrollModeLabel(true),
								st::defaultBoxCheckbox),
							st::boxRowPadding + QMargins(0, 4, 0, 4));
						group->setChangedCallback([=](int value) {
							const auto scroll = (value == 1);
							if (state->cfg.scrollMode != scroll) {
								state->cfg.scrollMode = scroll;
								state->scrollModeStream.fire_copy(scroll);
								scheduleBarSave();
							}
							box->closeBox();
						});
						box->addButton(
							rpl::single(Loc(u"Закрыть"_q, u"Close"_q)),
							[=] { box->closeBox(); });
					}));
				},
				.keywords = { u"bar"_q, u"overflow"_q, u"scroll"_q, u"swipe"_q, u"dots"_q, u"прокрутка"_q, u"точки"_q },
			});
		}

		builder.addSkip();

		struct BuiltinItemSpec {
			QString id;
			QString title;
			not_null<const style::icon*> icon;
			QStringList keywords;
		};
		const auto builtinSpecs = std::vector<BuiltinItemSpec>{
			{ u"caelestia_settings"_q, Loc(u"Настройки Caelestia"_q, u"Caelestia Settings"_q), &st::menuIconPalette, { u"caelestia"_q, u"settings"_q } },
			{ u"archive"_q, Loc(u"Архив"_q, u"Archive"_q), &st::menuIconArchive, { u"archive"_q, u"архив"_q } },
			{ u"saved"_q, Loc(u"Избранное"_q, u"Saved messages"_q), &st::menuIconSavedMessages, { u"saved"_q, u"избранное"_q } },
			{ u"unread"_q, Loc(u"Только непрочитанные"_q, u"Unread only"_q), &st::menuIconMarkUnread, { u"unread"_q, u"непрочитанные"_q } },
			{ u"contacts"_q, Loc(u"Контакты"_q, u"Contacts"_q), &st::menuIconGroups, { u"contacts"_q, u"контакты"_q } },
			{ u"settings"_q, Loc(u"Настройки Telegram"_q, u"Telegram Settings"_q), &st::menuIconSettings, { u"settings"_q, u"telegram"_q } },
		};

		for (const auto &spec : builtinSpecs) {
			const auto stream = std::make_shared<rpl::event_stream<bool>>();
			state->builtinStreams.emplace_back(spec.id, stream);
			const auto initial = state->cfg.items.contains(spec.id);
			const auto button = builder.addButton({
				.id = u"caelestia/bar-item-"_q + spec.id,
				.title = rpl::single(spec.title),
				.icon = { spec.icon },
				.toggled = stream->events_starting_with(bool(initial)),
				.keywords = spec.keywords,
			});
			if (button) {
				const auto itemId = spec.id;
				button->toggledChanges(
				) | rpl::on_next([toggleBarItem, itemId, stream, button](bool on) {
					toggleBarItem(itemId, on, stream, button);
				}, button->lifetime());
			}
		}

		builder.addSkip();
		builder.addSubsectionTitle({
			.id = u"caelestia/bar-folders"_q,
			.title = rpl::single(Loc(u"Папки в баре"_q, u"Folders in bar"_q)),
			.keywords = { u"folders"_q, u"папки"_q, u"bar"_q },
		});

		builder.add([state, session, toggleBarItem](const WidgetContext &ctx) {
			auto holder = object_ptr<Ui::VerticalLayout>(ctx.container);
			const auto rawHolder = holder.data();
			const auto container = ctx.container;
			const auto rebuildFolders = [=] {
				rawHolder->clear();
				state->folderStreams.clear();
				const auto &list = session->data().chatsFilters().list();
				auto added = 0;
				for (const auto &filter : list) {
					if (filter.id() == 0) {
						continue;
					}
					const auto itemId = u"folder:"_q + QString::number(filter.id());
					auto titleEntities = filter.title().text;
					if (titleEntities.text.trimmed().isEmpty()) {
						titleEntities = TextWithEntities{
							Loc(u"Папка "_q, u"Folder "_q) + QString::number(filter.id()),
						};
					}
					const auto filterIcon = Ui::LookupFilterIcon(
						Ui::ComputeFilterIcon(filter)).normal;
					const auto stream = std::make_shared<rpl::event_stream<bool>>();
					state->folderStreams.emplace_back(itemId, stream);
					const auto initial = state->cfg.items.contains(itemId);

					const auto repaintTarget = std::make_shared<QPointer<Ui::SettingsButton>>();
					const auto btn = rawHolder->add(object_ptr<Ui::SettingsButton>(
						rawHolder,
						rpl::single(std::move(titleEntities)),
						st::settingsButton,
						Core::TextContext({
							.session = session,
							.repaint = [repaintTarget] {
								if (*repaintTarget) {
									(*repaintTarget)->update();
								}
							},
							.customEmojiLoopLimit = filter.staticTitle() ? -1 : 0,
						})));
					*repaintTarget = btn;
					btn->setAllowTextLines();

					const auto iconWidget = Ui::CreateChild<Ui::RpWidget>(btn);
					const auto iconBoxSize = style::ConvertScale(24);
					iconWidget->setAttribute(Qt::WA_TransparentForMouseEvents);
					iconWidget->resize(iconBoxSize, iconBoxSize);
					iconWidget->show();
					btn->sizeValue(
					) | rpl::on_next([iconWidget, left = st::settingsButton.iconLeft](QSize sz) {
						iconWidget->moveToLeft(
							left,
							(sz.height() - iconWidget->height()) / 2,
							sz.width());
					}, iconWidget->lifetime());
					iconWidget->paintRequest(
					) | rpl::on_next([iconWidget, filterIcon] {
						auto p = QPainter(iconWidget);
						auto hq = PainterHighQualityEnabler(p);
						const auto box = QRectF(iconWidget->rect());
						const auto rawW = float64(filterIcon->width());
						const auto rawH = float64(filterIcon->height());
						const auto inner = std::max(
							1.0,
							std::max(rawW, rawH) - float64(style::ConvertScale(8)));
						const auto target = float64(style::ConvertScale(21));
						const auto scale = std::min(1.0, target / inner);
						p.translate(box.center());
						p.scale(scale, scale);
						p.translate(-rawW / 2.0, -rawH / 2.0);
						filterIcon->paint(
							p,
							0,
							0,
							iconWidget->width(),
							st::menuIconColor->c);
					}, iconWidget->lifetime());

					btn->toggleOn(stream->events_starting_with(bool(initial)));
					btn->toggledChanges(
					) | rpl::on_next([toggleBarItem, itemId, stream, btn](bool on) {
						toggleBarItem(itemId, on, stream, btn);
					}, btn->lifetime());
					++added;
				}
				if (!added) {
					Ui::AddDividerText(
						rawHolder,
						rpl::single(Loc(u"Нет пользовательских папок Telegram"_q, u"No custom Telegram folders"_q)));
				}
				const auto w = (rawHolder->width() > 0)
					? rawHolder->width()
					: (container->width() > 0 ? container->width() : st::boxWideWidth);
				rawHolder->resizeToWidth(w);
			};
			rebuildFolders();
			container->widthValue(
			) | rpl::on_next([rawHolder](int w) {
				if (w > 0) {
					rawHolder->resizeToWidth(w);
				}
			}, rawHolder->lifetime());
			session->data().chatsFilters().changed(
			) | rpl::on_next([=] {
				rebuildFolders();
			}, rawHolder->lifetime());
			return SectionBuilder::WidgetToAdd{
				.widget = std::move(holder),
				.align = style::al_justify,
			};
		}, [] {
			return SearchEntry{
				.id = u"caelestia/bar-folders-list"_q,
				.title = Loc(u"Папки в баре"_q, u"Folders in bar"_q),
				.keywords = { u"folders"_q, u"папки"_q, u"bar"_q },
				.icon = { &st::menuIconShowInFolder },
			};
		});

		builder.addSkip();
		builder.addButton({
			.id = u"caelestia/bar-order"_q,
			.title = rpl::single(Loc(u"Порядок элементов Caelestia Bar"_q, u"Caelestia Bar item order"_q)),
			.icon = { &st::menuIconSettings },
			.onClick = [controller, state, session] {
				if (!controller) {
					return;
				}
				controller->show(Box([=](not_null<Ui::GenericBox*> box) {
					box->setTitle(rpl::single(Loc(u"Порядок Caelestia Bar"_q, u"Caelestia Bar order"_q)));
					box->setWidth(st::boxWideWidth);
					box->addRow(
						object_ptr<Caelestia::CaelestiaBarPreviewWidget>(
							box,
							session,
							state->cfg.items,
							state->cfg.showFolderTitles,
							state->cfg.scrollMode,
							[state](QStringList newOrder) {
								state->cfg.items = std::move(newOrder);
								SaveCaelestiaBarConfig(state->cfg);
							}),
						QMargins(0, 6, 0, 8));
					box->addButton(
						rpl::single(Loc(u"Готово"_q, u"Done"_q)),
						[=] { box->closeBox(); });
				}));
			},
			.keywords = { u"order"_q, u"bar"_q, u"порядок"_q, u"drag"_q, u"preview"_q },
		});
		builder.addButton({
			.id = u"caelestia/bar-reset"_q,
			.title = rpl::single(Loc(u"Сбросить бар по умолчанию"_q, u"Reset bar to default"_q)),
			.icon = { &st::menuIconChangeColors },
			.onClick = [state, refreshCounter] {
				state->cfg = DefaultCaelestiaBarConfig();
				state->saveScheduled = false;
				SaveCaelestiaBarConfig(state->cfg);
				state->updating = true;
				state->masterStream.fire(bool(state->cfg.enabled));
				state->barShownStream.fire(bool(state->cfg.enabled));
				state->showFolderTitlesStream.fire(bool(state->cfg.showFolderTitles));
				state->scrollModeStream.fire(bool(state->cfg.scrollMode));
				for (const auto &[id, stream] : state->builtinStreams) {
					stream->fire(state->cfg.items.contains(id));
				}
				for (const auto &[id, stream] : state->folderStreams) {
					stream->fire(state->cfg.items.contains(id));
				}
				state->updating = false;
				refreshCounter(false);
			},
			.keywords = { u"reset"_q, u"bar"_q, u"сброс"_q },
		});
	}, state->barShownStream.events_starting_with(bool(state->cfg.enabled)));

	builder.addSkip();
}

void BuildGhostContent(SectionBuilder &builder) {
	const auto controller = builder.controller();

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/ghost-title"_q,
		.title = rpl::single(Loc(u"Режим призрака"_q, u"Ghost mode"_q)),
		.keywords = { u"ghost"_q, u"призрак"_q, u"ayugram"_q },
	});

	if (const auto ghostMaster = builder.addButton({
		.id = u"caelestia/ghost-master"_q,
		.title = rpl::single(Loc(u"Режим призрака"_q, u"Ghost mode"_q)),
		.icon = { &st::menuIconStealth },
		.toggled = Caelestia::GhostActiveValue(),
		.keywords = { u"ghost"_q, u"призрак"_q, u"ayugram"_q },
	})) {
		BindSmoothToggle(
			ghostMaster,
			[] { return Caelestia::GhostActive(); },
			[](bool on) { Caelestia::SetGhostAll(on); });
	}

	AddConfigToggle(builder, u"caelestia/ghost-read"_q, u"ayu_ghost_read"_q, Loc(u"Не читать сообщения"_q, u"Don't read messages"_q), { u"ghost"_q, u"read"_q });
	AddConfigToggle(builder, u"caelestia/ghost-stories"_q, u"ayu_ghost_stories"_q, Loc(u"Не смотреть истории"_q, u"Don't view stories"_q), { u"ghost"_q, u"stories"_q });
	AddConfigToggle(builder, u"caelestia/ghost-online"_q, u"ayu_ghost_online"_q, Loc(u"Скрывать статус онлайн"_q, u"Hide online status"_q), { u"ghost"_q, u"online"_q });
	AddConfigToggle(builder, u"caelestia/ghost-typing"_q, u"ayu_ghost_typing"_q, Loc(u"Не отправлять статус набора"_q, u"Don't send typing status"_q), { u"ghost"_q, u"typing"_q });

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/ghost-behavior-title"_q,
		.title = rpl::single(Loc(u"Поведение и исключения"_q, u"Behavior & exceptions"_q)),
		.keywords = { u"ghost"_q, u"offline"_q, u"исключения"_q },
	});

	AddConfigToggle(builder, u"caelestia/ghost-offline"_q, u"ayu_ghost_offline"_q, Loc(u"Авто-офлайн после действия"_q, u"Auto-offline after action"_q), { u"ghost"_q, u"offline"_q });
	AddConfigToggle(builder, u"caelestia/ghost-read-after"_q, u"ayu_ghost_read_after"_q, Loc(u"Читать после отправки сообщения"_q, u"Read after sending message"_q), { u"ghost"_q, u"read"_q });

	builder.addButton({
		.id = u"caelestia/ghost-filter"_q,
		.title = rpl::single(Loc(u"Исключения чатов для Призрака"_q, u"Ghost chat exceptions"_q)),
		.st = &st::settingsButtonNoIcon,
		.onClick = [controller] {
			if (controller) {
				Caelestia::ShowPeerFilterBox(
					controller,
					Loc(u"Исключения для Призрака"_q, u"Ghost exceptions"_q),
					u"ghost_filter_mode"_q,
					u"ghost_filter_peers"_q);
			}
		},
		.keywords = { u"ghost"_q, u"whitelist"_q, u"blacklist"_q, u"исключения"_q },
	});
	builder.addDividerText(rpl::single(
		Loc(u"При включённом режиме призрака собеседники не видят статус «прочитано», набор текста и ваш онлайн."_q, u"When Ghost mode is enabled, others won't see read receipts, typing status, or your online status."_q)));

	builder.addSkip();
}

void BuildDeletedContent(SectionBuilder &builder) {
	const auto controller = builder.controller();
	const auto session = builder.session();

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/deleted-title"_q,
		.title = rpl::single(Loc(u"Сохранение сообщений и правок"_q, u"Saving messages & edits"_q)),
		.keywords = { u"deleted"_q, u"удалённые"_q, u"edits"_q },
	});

	AddConfigToggle(builder, u"caelestia/keep-deleted"_q, u"ayu_keep_deleted"_q, Loc(u"Сохранять удалённые сообщения"_q, u"Save deleted messages"_q), { u"deleted"_q, u"удалённые"_q });
	AddConfigToggle(builder, u"caelestia/edit-history"_q, u"ayu_edit_history"_q, Loc(u"Сохранять историю изменений"_q, u"Save edit history"_q), { u"edit"_q, u"history"_q });
	AddConfigToggle(
		builder,
		u"caelestia/edit-history-diff"_q,
		u"edit_history_diff"_q,
		Loc(u"Подсветка изменений (Diff) в истории"_q, u"Highlight changes (Diff) in history"_q),
		{ u"diff"_q, u"изменения"_q },
		true,
		Caelestia::Config::Instance().boolChanges(u"ayu_edit_history"_q));
	AddConfigToggle(builder, u"caelestia/save-bots"_q, u"ayu_save_bots"_q, Loc(u"Сохранять сообщения от ботов"_q, u"Save messages from bots"_q), { u"bots"_q, u"боты"_q });

	builder.scope([&] {
		builder.addSkip();
		builder.addDivider();
		builder.addSkip();
		builder.addSubsectionTitle({
			.id = u"caelestia/deleted-display-title"_q,
			.title = rpl::single(Loc(u"Отображение в чате"_q, u"In-chat display"_q)),
			.keywords = { u"deleted"_q, u"mark"_q, u"translucent"_q },
		});

		AddConfigToggle(builder, u"caelestia/translucent-deleted"_q, u"translucent_deleted"_q, Loc(u"Полупрозрачные удалённые сообщения"_q, u"Translucent deleted messages"_q), { u"translucent"_q, u"полупрозрачные"_q });

		AddConfigPreviewSelector(
			builder,
			u"caelestia/deleted-mark"_q,
			u"deleted_mark"_q,
			Loc(u"Пометка удалённых"_q, u"Deleted mark"_q),
			{
				{ 0, Loc(u"Нет"_q, u"None"_q) },
				{ 1, Loc(u"Текст"_q, u"Text"_q) },
				{ 2, Loc(u"Корзина"_q, u"Trash"_q) },
				{ 3, Loc(u"Крестик"_q, u"Cross"_q) },
				{ 4, Loc(u"Глаз"_q, u"Eye"_q) },
			},
			{ u"deleted"_q, u"mark"_q, u"пометка"_q },
			1,
			92,
			[](QPainter &p, QRect rect, int value) {
				const auto card = rect.marginsRemoved(QMargins(0, 2, 0, 2));
				p.setPen(QPen(st::windowBgRipple->c, 1));
				p.setBrush(st::windowBgOver);
				p.drawRoundedRect(card, 12, 12);

				const auto translucent = Caelestia::Bool(u"translucent_deleted"_q);
				p.save();
				if (translucent) {
					p.setOpacity(0.55);
				}
				const auto bubble = QRect(card.x() + 18, card.y() + 16, card.width() - 36, card.height() - 32);
				p.setPen(Qt::NoPen);
				p.setBrush(st::msgInBg);
				p.drawRoundedRect(bubble, 12, 12);
				p.setPen(st::historyTextInFg);
				p.setFont(st::normalFont);
				p.drawText(
					bubble.adjusted(12, 8, -12, -20),
					Qt::AlignLeft | Qt::AlignVCenter,
					Loc(u"Удалённое сообщение"_q, u"Deleted message"_q));

				QString mark;
				switch (value) {
				case 1: mark = Loc(u"удалено"_q, u"deleted"_q); break;
				case 2: mark = u"🗑"_q; break;
				case 3: mark = u"✕"_q; break;
				case 4: mark = u"👁"_q; break;
				default: break;
				}
				const auto footer = mark.isEmpty() ? u"21:47"_q : (mark + u"  21:47"_q);
				p.setPen(st::windowSubTextFg);
				p.setFont(st::normalFont);
				p.drawText(
					bubble.adjusted(12, 0, -12, -8),
					Qt::AlignRight | Qt::AlignBottom,
					footer);
				p.restore();
			});
	}, Caelestia::Config::Instance().boolChanges(u"ayu_keep_deleted"_q));

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/deleted-storage-title"_q,
		.title = rpl::single(Loc(u"Фильтры и локальная база"_q, u"Filters & local database"_q)),
		.keywords = { u"log"_q, u"clear"_q, u"журнал"_q },
	});

	builder.addButton({
		.id = u"caelestia/deleted-filter"_q,
		.title = rpl::single(Loc(u"Исключения чатов для удалённых"_q, u"Deleted log chat exceptions"_q)),
		.st = &st::settingsButtonNoIcon,
		.onClick = [controller] {
			if (controller) {
				Caelestia::ShowPeerFilterBox(
					controller,
					Loc(u"Исключения для удалённых"_q, u"Deleted log exceptions"_q),
					u"deleted_filter_mode"_q,
					u"deleted_filter_peers"_q);
			}
		},
		.keywords = { u"deleted"_q, u"whitelist"_q, u"исключения"_q },
	});

	builder.addButton({
		.id = u"caelestia/deleted-log"_q,
		.title = rpl::single(Loc(u"Журнал удалённых сообщений"_q, u"Deleted messages log"_q)),
		.icon = { &st::menuIconSearch },
		.onClick = [controller] {
			if (controller) {
				Caelestia::ShowDeletedLogBox(controller);
			}
		},
		.keywords = { u"deleted"_q, u"log"_q, u"журнал"_q },
	});

	builder.addButton({
		.id = u"caelestia/clear-deleted"_q,
		.title = rpl::single(Loc(u"Очистить сохранённые удалённые"_q, u"Clear saved deleted messages"_q)),
		.st = &st::settingsAttentionButtonWithIcon,
		.icon = { &st::menuIconDelete },
		.onClick = [controller, session] {
			if (!controller) {
				return;
			}
			controller->show(Ui::MakeConfirmBox({
				.text = Loc(u"Удалить все сохранённые удалённые сообщения с диска?"_q, u"Delete all saved deleted messages from disk?"_q),
				.confirmed = [session](Fn<void()> close) {
					session->data().caelestiaClearDeleted();
					close();
				},
				.confirmText = Loc(u"Очистить"_q, u"Clear"_q),
				.cancelText = Loc(u"Отмена"_q, u"Cancel"_q),
			}));
		},
		.keywords = { u"clear"_q, u"deleted"_q, u"очистить"_q },
	});

	builder.addSkip();
}

class StreamerPreviewWidget final : public Ui::RpWidget {
public:
	explicit StreamerPreviewWidget(QWidget *parent)
	: Ui::RpWidget(parent) {
		resize(width(), 132);
		rpl::merge(
			Caelestia::Config::Instance().changes(
			) | rpl::filter([](const QString &key) {
				return key.startsWith(u"streamer_"_q);
			}) | rpl::to_empty,
			style::PaletteChanged()
		) | rpl::on_next([=] {
			update();
		}, lifetime());
	}

protected:
	void paintEvent(QPaintEvent *) override {
		QPainter p(this);
		auto hq = PainterHighQualityEnabler(p);

		const auto &theme = Caelestia::ThemeManager::Instance();
		const auto cardRect = QRectF(rect()).marginsRemoved(
			QMarginsF(st::boxRowPadding.left(), 4, st::boxRowPadding.right(), 8));
		const auto cardBg = theme.surfaceContainerHighColor().isValid()
			? theme.surfaceContainerHighColor()
			: st::windowBgOver->c;
		const auto cardBorder = theme.outlineVariantColor().isValid()
			? anim::with_alpha(theme.outlineVariantColor(), 0.45)
			: st::windowBgRipple->c;
		p.setPen(QPen(cardBorder, 1.));
		p.setBrush(cardBg);
		p.drawRoundedRect(cardRect, 16., 16.);

		const auto active = Caelestia::Streamer::Active();
		const auto primary = theme.primaryColor().isValid()
			? theme.primaryColor()
			: st::windowBgActive->c;

		// Top status bar
		const auto headerY = cardRect.top() + 12.;
		const auto dotCenter = QPointF(cardRect.left() + 18., headerY + 10.);
		if (active) {
			p.setPen(Qt::NoPen);
			p.setBrush(anim::with_alpha(primary, 0.22));
			p.drawEllipse(dotCenter, 7.5, 7.5);
			p.setBrush(primary);
			p.drawEllipse(dotCenter, 4.0, 4.0);
		} else {
			p.setPen(Qt::NoPen);
			p.setBrush(anim::with_alpha(st::windowSubTextFg->c, 0.55));
			p.drawEllipse(dotCenter, 4.0, 4.0);
		}

		const auto pillText = active
			? Loc(u"Вкл"_q, u"On"_q)
			: Loc(u"Выкл"_q, u"Off"_q);
		const auto pillW = std::max(46, st::semiboldFont->width(pillText) + 20);
		const auto pillRect = QRectF(
			cardRect.right() - 14. - pillW,
			headerY,
			pillW,
			20.);
		p.setPen(Qt::NoPen);
		p.setBrush(active
			? anim::with_alpha(primary, 0.18)
			: anim::with_alpha(st::windowSubTextFg->c, 0.14));
		p.drawRoundedRect(pillRect, 10., 10.);
		p.setFont(st::semiboldFont);
		p.setPen(active ? primary : st::windowSubTextFg->c);
		p.drawText(pillRect, Qt::AlignCenter, pillText);

		const auto titleX = cardRect.left() + 32.;
		const auto titleW = std::max(40., pillRect.left() - 10. - titleX);
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		const auto statusTitle = active
			? Loc(u"Защита активна"_q, u"Stream protection active"_q)
			: Loc(u"Предпросмотр маскировки"_q, u"Masking preview"_q);
		p.drawText(
			QRectF(titleX, headerY, titleW, 20.),
			Qt::AlignLeft | Qt::AlignVCenter,
			st::semiboldFont->elided(statusTitle, int(titleW)));

		// Mini dialog pill row inside preview
		const auto rowRect = QRectF(
			cardRect.left() + 12.,
			headerY + 28.,
			cardRect.width() - 24.,
			64.);
		const auto rowBg = theme.surfaceContainerHighestColor().isValid()
			? theme.surfaceContainerHighestColor()
			: st::boxBg->c;
		p.setPen(Qt::NoPen);
		p.setBrush(rowBg);
		p.drawRoundedRect(rowRect, 14., 14.);

		const auto avSize = 42.;
		const auto avRect = QRectF(
			rowRect.left() + 12.,
			rowRect.top() + (rowRect.height() - avSize) / 2.,
			avSize,
			avSize);
		const auto hideAvatar = active && Caelestia::Bool(u"streamer_private_avatar"_q);
		const auto hideName = active && Caelestia::Bool(u"streamer_private_name"_q);
		const auto hideText = active && Caelestia::Bool(u"streamer_private_text"_q);

		if (hideAvatar) {
			Caelestia::Streamer::PaintAvatar(p, avRect, 774019283ULL, false);
		} else {
			p.setPen(Qt::NoPen);
			p.setBrush(primary);
			p.drawEllipse(avRect);
			p.setPen(theme.onPrimaryColor().isValid()
				? theme.onPrimaryColor()
				: st::windowFgActive->c);
			p.setFont(st::semiboldFont);
			p.drawText(avRect, Qt::AlignCenter, u"A"_q);
		}

		const auto textX = avRect.right() + 12.;
		const auto textW = std::max(60., rowRect.right() - 14. - textX);
		const auto nameY = rowRect.top() + 12.;
		const auto previewY = rowRect.top() + 34.;

		if (hideName) {
			Caelestia::Streamer::PaintRedactedBar(
				p,
				QRectF(textX, nameY + 4., textW * 0.44, 10.),
				st::windowFg->c,
				0.26,
				0.14);
			Caelestia::Streamer::PaintRedactedBar(
				p,
				QRectF(rowRect.right() - 42., nameY + 5., 28., 8.),
				st::windowSubTextFg->c,
				0.18,
				0.10);
		} else {
			p.setFont(st::semiboldFont);
			p.setPen(st::windowFg);
			p.drawText(
				QRectF(textX, nameY, textW - 40., 18.),
				Qt::AlignLeft | Qt::AlignVCenter,
				Loc(u"Алиса"_q, u"Alice"_q));
			p.setFont(st::normalFont);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				QRectF(rowRect.right() - 46., nameY, 34., 18.),
				Qt::AlignRight | Qt::AlignVCenter,
				u"19:30"_q);
		}

		if (hideText) {
			Caelestia::Streamer::PaintRedactedBar(
				p,
				QRectF(textX, previewY + 4., textW * 0.68, 9.),
				st::windowSubTextFg->c,
				0.22,
				0.11);
		} else {
			p.setFont(st::normalFont);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				QRectF(textX, previewY, textW, 18.),
				Qt::AlignLeft | Qt::AlignVCenter,
				st::normalFont->elided(
					Loc(u"Увидимся в 7 вечера!"_q, u"See you at 7pm!"_q),
					int(textW)));
		}
	}

};

void BuildStreamerContent(SectionBuilder &builder) {
	const auto controller = builder.controller();

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/streamer-title"_q,
		.title = rpl::single(Loc(u"Режим стримера"_q, u"Streamer mode"_q)),
		.keywords = { u"streamer"_q, u"стример"_q, u"obs"_q },
	});

	builder.add([](const WidgetContext &ctx) {
		return SectionBuilder::WidgetToAdd{
			.widget = object_ptr<StreamerPreviewWidget>(ctx.container),
			.align = style::al_justify,
		};
	});

	if (const auto streamerBtn = builder.addButton({
		.id = u"caelestia/streamer-enabled"_q,
		.title = rpl::single(Loc(u"Режим стримера"_q, u"Streamer mode"_q)),
		.icon = { &st::menuIconLock },
		.toggled = Caelestia::Streamer::ActiveValue(),
		.keywords = { u"streamer"_q, u"стример"_q },
	})) {
		BindSmoothToggle(
			streamerBtn,
			[] { return Caelestia::Streamer::Active(); },
			[](bool on) { Caelestia::Streamer::SetEnabled(on); });
	}

	AddConfigToggle(builder, u"caelestia/streamer-notif-off"_q, u"streamer_notifications_off"_q, Loc(u"Отключать уведомления в режиме стримера"_q, u"Mute notifications in streamer mode"_q), { u"notifications"_q, u"streamer"_q }, true);
	AddConfigToggle(builder, u"caelestia/streamer-everywhere"_q, u"streamer_everywhere"_q, Loc(u"Скрывать текст сообщений внутри чатов"_q, u"Hide message text inside chats"_q), { u"text"_q, u"streamer"_q });
	AddConfigToggle(builder, u"caelestia/streamer-profile"_q, u"streamer_profile"_q, Loc(u"Скрывать личные данные в своём профиле"_q, u"Hide details in own profile"_q), { u"profile"_q, u"bio"_q, u"профиль"_q }, true);

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/streamer-auto-title"_q,
		.title = rpl::single(Loc(u"Авто-включение при записи и демонстрации"_q, u"Auto-enable on recording & screen share"_q)),
		.keywords = { u"obs"_q, u"portal"_q, u"hyprland"_q },
	});

	AddConfigToggle(builder, u"caelestia/streamer-auto-obs"_q, u"streamer_auto_obs"_q, Loc(u"Авто-включение при запуске OBS / wf-recorder"_q, u"Auto-enable on OBS / wf-recorder launch"_q), { u"obs"_q, u"auto"_q });
	AddConfigToggle(builder, u"caelestia/streamer-auto-portal"_q, u"streamer_auto_portal"_q, Loc(u"Авто-включение при захвате экрана (xdg-desktop-portal)"_q, u"Auto-enable on screen capture (xdg-desktop-portal)"_q), { u"portal"_q, u"screencast"_q });
	builder.addButton({
		.id = u"caelestia/streamer-hypr-mon"_q,
		.title = rpl::single(Loc(u"Монитор Hyprland для авто-стримера"_q, u"Hyprland monitor for auto-streamer"_q)),
		.st = &st::settingsButtonNoIcon,
		.label = Caelestia::Config::Instance().stringChanges(
			u"streamer_hypr_monitor"_q
		) | rpl::map([](const QString &v) {
			return v.isEmpty() ? Loc(u"Не задан"_q, u"Not set"_q) : v;
		}),
		.onClick = [controller] {
			if (!controller) {
				return;
			}
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				box->setTitle(rpl::single(Loc(u"Монитор Hyprland (напр. DP-1)"_q, u"Hyprland monitor (e.g. DP-1)"_q)));
				const auto field = box->addRow(
					object_ptr<Ui::InputField>(
						box,
						st::defaultInputField,
						rpl::single(Loc(u"DP-1 или индекс монитора"_q, u"DP-1 or monitor index"_q)),
						Caelestia::String(u"streamer_hypr_monitor"_q)));
				box->setFocusCallback([=] { field->setFocusFast(); });
				box->addButton(rpl::single(Loc(u"Сохранить"_q, u"Save"_q)), [=] {
					Caelestia::Config::Instance().setString(
						u"streamer_hypr_monitor"_q,
						field->getLastText().trimmed());
					box->closeBox();
				});
				box->addButton(rpl::single(Loc(u"Отмена"_q, u"Cancel"_q)), [=] { box->closeBox(); });
			}));
		},
		.keywords = { u"hyprland"_q, u"monitor"_q, u"монитор"_q },
	});
	builder.addButton({
		.id = u"caelestia/streamer-hypr-ws"_q,
		.title = rpl::single(Loc(u"Воркспейс Hyprland для авто-стримера"_q, u"Hyprland workspace for auto-streamer"_q)),
		.st = &st::settingsButtonNoIcon,
		.label = Caelestia::Config::Instance().stringChanges(
			u"streamer_hypr_workspace"_q
		) | rpl::map([](const QString &v) {
			return v.isEmpty() ? Loc(u"Не задан"_q, u"Not set"_q) : v;
		}),
		.onClick = [controller] {
			if (!controller) {
				return;
			}
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				box->setTitle(rpl::single(Loc(u"Воркспейс Hyprland (напр. 5)"_q, u"Hyprland workspace (e.g. 5)"_q)));
				const auto field = box->addRow(
					object_ptr<Ui::InputField>(
						box,
						st::defaultInputField,
						rpl::single(Loc(u"Имя или номер воркспейса"_q, u"Workspace name or number"_q)),
						Caelestia::String(u"streamer_hypr_workspace"_q)));
				box->setFocusCallback([=] { field->setFocusFast(); });
				box->addButton(rpl::single(Loc(u"Сохранить"_q, u"Save"_q)), [=] {
					Caelestia::Config::Instance().setString(
						u"streamer_hypr_workspace"_q,
						field->getLastText().trimmed());
					box->closeBox();
				});
				box->addButton(rpl::single(Loc(u"Отмена"_q, u"Cancel"_q)), [=] { box->closeBox(); });
			}));
		},
		.keywords = { u"hyprland"_q, u"workspace"_q, u"воркспейс"_q },
	});

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/streamer-mask-title"_q,
		.title = rpl::single(Loc(u"Маскировка элементов в списке чатов"_q, u"Mask items in chat list"_q)),
		.keywords = { u"mask"_q, u"private"_q, u"groups"_q, u"channels"_q },
	});

	AddConfigToggle(builder, u"caelestia/streamer-priv-name"_q, u"streamer_private_name"_q, Loc(u"Скрывать имена в ЛС"_q, u"Hide names in DMs"_q), { u"private"_q, u"name"_q }, true);
	AddConfigToggle(builder, u"caelestia/streamer-priv-avatar"_q, u"streamer_private_avatar"_q, Loc(u"Скрывать аватарки в ЛС"_q, u"Hide avatars in DMs"_q), { u"private"_q, u"avatar"_q }, true);
	AddConfigToggle(builder, u"caelestia/streamer-priv-text"_q, u"streamer_private_text"_q, Loc(u"Скрывать превью текста в ЛС"_q, u"Hide message preview in DMs"_q), { u"private"_q, u"text"_q }, true);
	AddConfigToggle(builder, u"caelestia/streamer-grp-name"_q, u"streamer_groups_name"_q, Loc(u"Скрывать названия групп"_q, u"Hide group titles"_q), { u"groups"_q, u"name"_q }, true);
	AddConfigToggle(builder, u"caelestia/streamer-grp-avatar"_q, u"streamer_groups_avatar"_q, Loc(u"Скрывать аватарки групп"_q, u"Hide group avatars"_q), { u"groups"_q, u"avatar"_q }, true);
	AddConfigToggle(builder, u"caelestia/streamer-ch-text"_q, u"streamer_channels_text"_q, Loc(u"Скрывать превью текста в каналах"_q, u"Hide message preview in channels"_q), { u"channels"_q, u"text"_q }, true);

	builder.addSkip();
}

void BuildPrivacyContent(SectionBuilder &builder) {
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/privacy-modes-title"_q,
		.title = rpl::single(Loc(u"Режимы невидимости и записи"_q, u"Invisibility & recording modes"_q)),
		.keywords = { u"ghost"_q, u"deleted"_q, u"streamer"_q, u"призрак"_q },
	});

	AddSectionLink(
		builder,
		u"caelestia/link-ghost"_q,
		Loc(u"Режим призрака"_q, u"Ghost mode"_q),
		CaelestiaGhostId(),
		&st::menuIconStealth,
		{ u"ghost"_q, u"призрак"_q, u"read"_q, u"online"_q },
		Caelestia::GhostActiveValue() | rpl::map([](bool on) {
			return on ? Loc(u"Вкл"_q, u"On"_q) : Loc(u"Выкл"_q, u"Off"_q);
		}));
	AddSectionLink(
		builder,
		u"caelestia/link-deleted"_q,
		Loc(u"Удалённые сообщения и правки"_q, u"Deleted messages & edits"_q),
		CaelestiaDeletedId(),
		&st::menuIconDelete,
		{ u"deleted"_q, u"удалённые"_q, u"edits"_q, u"журнал"_q },
		Caelestia::Config::Instance().boolChanges(
			u"ayu_keep_deleted"_q
		) | rpl::map([](bool on) {
			return on ? Loc(u"Вкл"_q, u"On"_q) : Loc(u"Выкл"_q, u"Off"_q);
		}));
	AddSectionLink(
		builder,
		u"caelestia/link-streamer"_q,
		Loc(u"Режим стримера и авто-скрытие"_q, u"Streamer mode & auto-hide"_q),
		CaelestiaStreamerId(),
		&st::menuIconLock,
		{ u"streamer"_q, u"стример"_q, u"obs"_q, u"hyprland"_q },
		Caelestia::Streamer::ActiveValue() | rpl::map([](bool on) {
			return on ? Loc(u"Вкл"_q, u"On"_q) : Loc(u"Выкл"_q, u"Off"_q);
		}));
	builder.addDividerText(rpl::single(
		Loc(u"Тонкая настройка невидимости, локального архива удалённых сообщений и маскировки на стриме."_q, u"Fine-tuning invisibility, local archive of deleted messages and stream masking."_q)));

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/premium-privacy-title"_q,
		.title = rpl::single(Loc(u"Безопасность, реклама и анти-трекинг"_q, u"Security, ads & anti-tracking"_q)),
		.keywords = { u"ads"_q, u"premium"_q, u"utm"_q, u"tracking"_q, u"ai"_q },
	});

	AddConfigToggle(builder, u"caelestia/premium-no-ads"_q, u"premium_no_ads"_q, Loc(u"Скрывать спонсорские посты и рекламу"_q, u"Hide sponsored posts & ads"_q), { u"ads"_q, u"реклама"_q }, true);
	AddConfigToggle(builder, u"caelestia/local-premium"_q, u"local_premium"_q, Loc(u"Локальный Telegram Premium"_q, u"Local Telegram Premium"_q), { u"premium"_q });
	AddConfigToggle(builder, u"caelestia/disable-ai"_q, u"disable_telegram_ai"_q, Loc(u"Скрыть кнопку Telegram AI в поле ввода"_q, u"Hide Telegram AI button in input field"_q), { u"ai"_q });
	AddConfigToggle(builder, u"caelestia/capture-protection"_q, u"capture_protection"_q, Loc(u"Защита от скриншотов в медиа-вьювере"_q, u"Screenshot protection in media viewer"_q), { u"capture"_q, u"screenshot"_q });
	AddConfigToggle(builder, u"caelestia/url-clean-tracking"_q, u"url_clean_tracking"_q, Loc(u"Очищать трекинг-метки (utm, si, fbclid) в ссылках"_q, u"Strip tracking tags (utm, si, fbclid) from links"_q), { u"url"_q, u"utm"_q, u"tracking"_q }, true);
	AddConfigToggle(builder, u"caelestia/noforwards-bypass"_q, u"noforwards_bypass"_q, Loc(u"Разрешить сохранение и копирование при запрете (noforwards)"_q, u"Allow saving & copying when restricted (noforwards)"_q), { u"noforwards"_q, u"сохранение"_q, u"bypass"_q });

	builder.addSkip();
}

void BuildChatsContent(SectionBuilder &builder) {
	const auto controller = builder.controller();

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/chats-display"_q,
		.title = rpl::single(Loc(u"Отображение сообщений"_q, u"Message display"_q)),
		.keywords = { u"seconds"_q, u"edited"_q, u"forwards"_q, u"polls"_q },
	});

	AddConfigToggle(builder, u"caelestia/time-seconds"_q, u"time_with_seconds"_q, Loc(u"Время сообщений с секундами"_q, u"Message timestamps with seconds"_q), { u"time"_q, u"seconds"_q, u"время"_q });
	AddConfigToggle(builder, u"caelestia/edited-icon"_q, u"edited_icon"_q, Loc(u"Иконка карандаша вместо слова «изменено»"_q, u"Pencil icon instead of «edited»"_q), { u"edited"_q, u"иконка"_q });
	AddConfigToggle(builder, u"caelestia/forward-count"_q, u"forward_count"_q, Loc(u"Счётчик пересылок под постами"_q, u"Forwards counter under posts"_q), { u"forward"_q, u"пересылки"_q }, true);
	AddConfigToggle(builder, u"caelestia/no-rounding"_q, u"disable_number_rounding"_q, Loc(u"Точные числа без округления (1243 вместо 1.2K)"_q, u"Exact numbers without rounding (1243 instead of 1.2K)"_q), { u"numbers"_q, u"rounding"_q });
	AddConfigToggle(builder, u"caelestia/poll-results"_q, u"poll_results_before_voting"_q, Loc(u"Результаты опросов до голосования"_q, u"Poll results before voting"_q), { u"poll"_q, u"опрос"_q }, true);
	AddConfigToggle(builder, u"caelestia/auto-reveal-spoilers"_q, u"auto_reveal_spoilers"_q, Loc(u"Автоматически открывать спойлеры"_q, u"Auto-reveal spoilers"_q), { u"spoiler"_q, u"спойлер"_q, u"спойлеры"_q, u"reveal"_q });
	AddConfigToggle(builder, u"caelestia/inline-math"_q, u"inline_math"_q, Loc(u"Вычислять математику в вводе (2+2=)"_q, u"Evaluate math in input (2+2=)"_q), { u"math"_q, u"калькулятор"_q }, true);
	AddConfigToggle(builder, u"caelestia/hide-share"_q, u"hide_share_button"_q, Loc(u"Скрыть кнопку «Поделиться» рядом с постами"_q, u"Hide «Share» button next to posts"_q), { u"share"_q, u"поделиться"_q });
	AddConfigToggle(builder, u"caelestia/hide-react-priv"_q, u"hide_reactions_private"_q, Loc(u"Скрыть реакции в ЛС"_q, u"Hide reactions in DMs"_q), { u"reactions"_q, u"реакции"_q });
	AddConfigToggle(builder, u"caelestia/hide-react-grp"_q, u"hide_reactions_groups"_q, Loc(u"Скрыть реакции в группах"_q, u"Hide reactions in groups"_q), { u"reactions"_q, u"реакции"_q });
	AddConfigToggle(builder, u"caelestia/hide-react-ch"_q, u"hide_reactions_channels"_q, Loc(u"Скрыть реакции в каналах"_q, u"Hide reactions in channels"_q), { u"reactions"_q, u"реакции"_q });
	AddConfigToggle(builder, u"caelestia/hide-send-as"_q, u"hide_send_as"_q, Loc(u"Скрыть кнопку «Отправить от имени»"_q, u"Hide «Send as» button"_q), { u"send as"_q });
	AddConfigToggle(builder, u"caelestia/no-greeting"_q, u"disable_greeting_sticker"_q, Loc(u"Заменять приветственный стикер на эмодзи"_q, u"Replace greeting sticker with emoji"_q), { u"greeting"_q, u"sticker"_q });

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/chats-input"_q,
		.title = rpl::single(Loc(u"Ввод, клики и подтверждения"_q, u"Input, clicks & confirmations"_q)),
		.keywords = { u"input"_q, u"confirm"_q, u"snippets"_q, u"click"_q },
	});

	AddConfigToggle(builder, u"caelestia/chars-counter"_q, u"chars_counter"_q, Loc(u"Счётчик символов в поле ввода"_q, u"Character counter in input field"_q), { u"chars"_q, u"счётчик"_q }, true);
	AddConfigToggle(builder, u"caelestia/comma-mention"_q, u"comma_after_mention"_q, Loc(u"Запятая после упоминания (@user, )"_q, u"Comma after mention (@user, )"_q), { u"comma"_q, u"mention"_q });
	AddConfigToggle(builder, u"caelestia/quote-reply"_q, u"quote_reply"_q, Loc(u"Всегда цитировать при ответе"_q, u"Always quote on reply"_q), { u"quote"_q, u"цитата"_q });
	AddConfigToggle(builder, u"caelestia/select-service"_q, u"select_service"_q, Loc(u"Разрешить выделение сервисных сообщений"_q, u"Allow selecting service messages"_q), { u"service"_q, u"выделение"_q }, true);
	AddConfigToggle(builder, u"caelestia/hide-copy-toast"_q, u"hide_copy_toast"_q, Loc(u"Скрыть тост «Скопировано в буфер»"_q, u"Hide «Copied to clipboard» toast"_q), { u"toast"_q, u"copy"_q });

	const auto incomingActionOptions = std::vector<std::pair<int, QString>>{
		{ 0, Loc(u"Ответить"_q, u"Reply"_q) },
		{ 1, Loc(u"Реакция"_q, u"Reaction"_q) },
		{ 3, Loc(u"Копировать"_q, u"Copy"_q) },
		{ 4, Loc(u"Переслать"_q, u"Forward"_q) },
		{ 5, Loc(u"Ничего"_q, u"Nothing"_q) },
	};
	const auto outgoingActionOptions = std::vector<std::pair<int, QString>>{
		{ 0, Loc(u"Ответить"_q, u"Reply"_q) },
		{ 1, Loc(u"Реакция"_q, u"Reaction"_q) },
		{ 2, Loc(u"Редактировать"_q, u"Edit"_q) },
		{ 3, Loc(u"Копировать"_q, u"Copy"_q) },
		{ 4, Loc(u"Переслать"_q, u"Forward"_q) },
		{ 5, Loc(u"Ничего"_q, u"Nothing"_q) },
	};
	AddConfigSelector(builder, u"caelestia/dbl-in"_q, u"double_click_incoming"_q, Loc(u"Двойной клик по входящему"_q, u"Double click on incoming"_q), incomingActionOptions, { u"double click"_q }, 0);
	AddConfigSelector(builder, u"caelestia/dbl-out"_q, u"double_click_outgoing"_q, Loc(u"Двойной клик по исходящему"_q, u"Double click on outgoing"_q), outgoingActionOptions, { u"double click"_q }, 0);
	AddConfigSelector(builder, u"caelestia/rc-in"_q, u"right_click_incoming"_q, Loc(u"Двойной ПКМ по входящему"_q, u"Double right-click on incoming"_q), incomingActionOptions, { u"right click"_q }, 5);
	AddConfigSelector(builder, u"caelestia/rc-out"_q, u"right_click_outgoing"_q, Loc(u"Двойной ПКМ по исходящему"_q, u"Double right-click on outgoing"_q), outgoingActionOptions, { u"right click"_q }, 5);

	AddConfigToggle(builder, u"caelestia/confirm-sticker"_q, u"confirm_sticker"_q, Loc(u"Подтверждать отправку стикера"_q, u"Confirm sending sticker"_q), { u"confirm"_q, u"sticker"_q });
	AddConfigToggle(builder, u"caelestia/confirm-gif"_q, u"confirm_gif"_q, Loc(u"Подтверждать отправку GIF"_q, u"Confirm sending GIF"_q), { u"confirm"_q, u"gif"_q });
	AddConfigToggle(builder, u"caelestia/confirm-voice"_q, u"confirm_voice"_q, Loc(u"Подтверждать отправку голосового"_q, u"Confirm sending voice message"_q), { u"confirm"_q, u"voice"_q });
	AddConfigToggle(builder, u"caelestia/confirm-call"_q, u"confirm_call"_q, Loc(u"Подтверждать исходящий звонок"_q, u"Confirm outgoing call"_q), { u"confirm"_q, u"call"_q });

	AddConfigToggle(builder, u"caelestia/snippets-enabled"_q, u"snippets_enabled"_q, Loc(u"Быстрые шаблоны (/команда)"_q, u"Quick snippets (/command)"_q), { u"snippets"_q, u"шаблоны"_q }, true);
	builder.addButton({
		.id = u"caelestia/snippets-manage"_q,
		.title = rpl::single(Loc(u"Управление шаблонами ответов"_q, u"Manage reply snippets"_q)),
		.icon = { &st::menuIconEdit },
		.onClick = [controller] {
			if (controller) {
				Caelestia::ShowSnippetsBox(controller);
			}
		},
		.keywords = { u"snippets"_q, u"шаблоны"_q },
		.shown = Caelestia::Config::Instance().boolChanges(u"snippets_enabled"_q, true),
	});

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/chats-menu"_q,
		.title = rpl::single(Loc(u"Контекстное меню сообщений"_q, u"Message context menu"_q)),
		.keywords = { u"menu"_q, u"quick"_q, u"details"_q, u"repeat"_q },
	});

	AddConfigToggle(builder, u"caelestia/menu-quick-row"_q, u"menu_quick_row"_q, Loc(u"Верхняя строка быстрых иконок"_q, u"Top quick-icons row"_q), { u"quick"_q, u"row"_q }, true);
	AddConfigToggle(builder, u"caelestia/menu-details"_q, u"menu_details"_q, Loc(u"Пункт «Детали сообщения»"_q, u"«Message details» item"_q), { u"details"_q, u"детали"_q }, true);
	AddConfigToggle(builder, u"caelestia/menu-history"_q, u"menu_history"_q, Loc(u"Пункт «История изменений»"_q, u"«Edit history» item"_q), { u"history"_q, u"история"_q }, true);
	AddConfigToggle(builder, u"caelestia/menu-repeat"_q, u"menu_repeat"_q, Loc(u"Пункт «Повторить сообщение»"_q, u"«Repeat message» item"_q), { u"repeat"_q, u"повторить"_q });
	AddConfigToggle(builder, u"caelestia/menu-copy-photo"_q, u"menu_copy_photo"_q, Loc(u"Показывать «Копировать фото»"_q, u"Show «Copy photo»"_q), { u"copy photo"_q }, true);
	AddConfigToggle(builder, u"caelestia/menu-save"_q, u"menu_save"_q, Loc(u"Показывать «Сохранить в Избранное»"_q, u"Show «Save to Saved Messages»"_q), { u"save"_q }, true);
	AddConfigSelector(
		builder,
		u"caelestia/search-engine"_q,
		u"search_engine"_q,
		Loc(u"Поисковик для пункта «Найти в браузере»"_q, u"Search engine for «Search in browser»"_q),
		{
			{ 0, u"Google"_q },
			{ 1, u"DuckDuckGo"_q },
			{ 2, Loc(u"Яндекс"_q, u"Yandex"_q) },
		},
		{ u"search"_q, u"google"_q, u"duckduckgo"_q },
		0);
	builder.addDividerText(rpl::single(
		Loc(u"Перевод текста прямо в поле ввода перед отправкой: Ctrl+Shift+T."_q, u"Translate text right in the input field before sending: Ctrl+Shift+T."_q)));

	builder.addSkip();
}

void BuildMediaContent(SectionBuilder &builder) {
	const auto controller = builder.controller();

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/media-speed"_q,
		.title = rpl::single(Loc(u"Скорость сети и качество"_q, u"Network speed & quality"_q)),
		.keywords = { u"boost"_q, u"download"_q, u"upload"_q, u"hd"_q },
	});

	AddConfigSelector(
		builder,
		u"caelestia/download-boost"_q,
		u"download_boost"_q,
		Loc(u"Ускорение скачивания (Download Boost)"_q, u"Download Boost"_q),
		{
			{ 0, Loc(u"Выключено"_q, u"Off"_q) },
			{ 1, Loc(u"x2 (быстро)"_q, u"x2 (fast)"_q) },
			{ 2, Loc(u"x4 (максимум)"_q, u"x4 (max)"_q) },
		},
		{ u"download"_q, u"boost"_q, u"скорость"_q },
		0);
	AddConfigToggle(builder, u"caelestia/upload-boost"_q, u"upload_boost"_q, Loc(u"Ускорение выгрузки файлов (Upload Boost)"_q, u"Upload Boost"_q), { u"upload"_q, u"boost"_q });
	AddConfigToggle(builder, u"caelestia/always-hd"_q, u"always_send_hd"_q, Loc(u"Всегда отправлять фото в HD"_q, u"Always send photos in HD"_q), { u"hd"_q, u"фото"_q }, true);
	AddConfigToggle(builder, u"caelestia/prefer-original"_q, u"prefer_original_quality"_q, Loc(u"Оригинальное качество видео по умолчанию"_q, u"Original video quality by default"_q), { u"video"_q, u"original"_q }, true);

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/media-player"_q,
		.title = rpl::single(Loc(u"Плеер и стикеры"_q, u"Player & stickers"_q)),
		.keywords = { u"video"_q, u"pause"_q, u"sticker"_q, u"whisper"_q },
	});

	AddConfigSelector(
		builder,
		u"caelestia/video-seek"_q,
		u"video_seek_step"_q,
		Loc(u"Шаг перемотки видео стрелками"_q, u"Video arrow seek step"_q),
		{
			{ 5, Loc(u"5 секунд"_q, u"5 seconds"_q) },
			{ 10, Loc(u"10 секунд"_q, u"10 seconds"_q) },
			{ 15, Loc(u"15 секунд"_q, u"15 seconds"_q) },
			{ 30, Loc(u"30 секунд"_q, u"30 seconds"_q) },
		},
		{ u"seek"_q, u"перемотка"_q },
		5);
	AddConfigToggle(builder, u"caelestia/pause-video"_q, u"pause_on_minimize_video"_q, Loc(u"Пауза видео при сворачивании окна"_q, u"Pause video on window minimize"_q), { u"pause"_q, u"video"_q });
	AddConfigToggle(builder, u"caelestia/pause-voice"_q, u"pause_on_minimize_voice"_q, Loc(u"Пауза голосовых при сворачивании окна"_q, u"Pause voice messages on minimize"_q), { u"pause"_q, u"voice"_q });
	AddConfigToggle(builder, u"caelestia/pause-round"_q, u"pause_on_minimize_round"_q, Loc(u"Пауза кружков при сворачивании окна"_q, u"Pause video notes on minimize"_q), { u"pause"_q, u"round"_q });
	AddConfigToggle(builder, u"caelestia/no-autoplay-gif"_q, u"autoplay_disable_gif"_q, Loc(u"Отключить автовоспроизведение GIF"_q, u"Disable GIF autoplay"_q), { u"autoplay"_q, u"gif"_q });
	AddConfigToggle(builder, u"caelestia/no-autoplay-round"_q, u"autoplay_disable_round"_q, Loc(u"Отключить автовоспроизведение кружков"_q, u"Disable video notes autoplay"_q), { u"autoplay"_q, u"round"_q });
	AddConfigToggle(builder, u"caelestia/no-autoplay-sticker"_q, u"autoplay_disable_sticker"_q, Loc(u"Отключить автовоспроизведение стикеров"_q, u"Disable sticker autoplay"_q), { u"autoplay"_q, u"sticker"_q });

	AddConfigPreviewSelector(
		builder,
		u"caelestia/sticker-size"_q,
		u"sticker_size"_q,
		Loc(u"Размер стикеров в чате"_q, u"Sticker size in chat"_q),
		{
			{ 8, Loc(u"Маленькие (8)"_q, u"Small (8)"_q) },
			{ 11, Loc(u"Компактные (11)"_q, u"Compact (11)"_q) },
			{ 14, Loc(u"Стандартные (14)"_q, u"Standard (14)"_q) },
			{ 17, Loc(u"Крупные (17)"_q, u"Large (17)"_q) },
			{ 20, Loc(u"Максимальные (20)"_q, u"Max (20)"_q) },
		},
		{ u"sticker"_q, u"size"_q, u"стикеры"_q },
		14,
		152,
		[](QPainter &p, QRect rect, int value) {
			const auto card = rect.marginsRemoved(QMargins(0, 2, 0, 2));
			p.setPen(QPen(st::windowBgRipple->c, 1));
			p.setBrush(st::windowBgOver);
			p.drawRoundedRect(card, 12, 12);

			const auto px = std::clamp(value * 6, 48, 124);
			const auto sticker = QRect(
				card.x() + 18,
				card.bottom() - 12 - px,
				px,
				px);
			p.setPen(QPen(st::windowBgActive->c, 1.5));
			p.setBrush(anim::with_alpha(st::windowBgActive->c, 0.22));
			p.drawRoundedRect(sticker, 14, 14);
			p.setPen(st::windowFg);
			p.setFont(st::semiboldFont);
			p.drawText(sticker, Qt::AlignCenter, u":)"_q);

			const auto bubbleX = sticker.right() + 14;
			const auto bubbleW = std::max(80, card.right() - 16 - bubbleX);
			const auto bubble = QRect(bubbleX, card.bottom() - 46, bubbleW, 34);
			p.setPen(Qt::NoPen);
			p.setBrush(st::msgInBg);
			p.drawRoundedRect(bubble, 10, 10);
			p.setPen(st::historyTextInFg);
			p.setFont(st::normalFont);
			p.drawText(
				bubble.adjusted(10, 0, -10, 0),
				Qt::AlignLeft | Qt::AlignVCenter,
				Loc(u"Масштаб: %1"_q, u"Scale: %1"_q).arg(value));
		});
	AddConfigSelector(
		builder,
		u"caelestia/sticker-time"_q,
		u"sticker_time"_q,
		Loc(u"Время под стикерами"_q, u"Timestamp under stickers"_q),
		{
			{ 0, Loc(u"По умолчанию"_q, u"Default"_q) },
			{ 1, Loc(u"Всегда показывать"_q, u"Always show"_q) },
			{ 2, Loc(u"Скрыть"_q, u"Hide"_q) },
		},
		{ u"sticker"_q, u"time"_q },
		0);
	AddConfigSelector(
		builder,
		u"caelestia/faved-stickers-limit"_q,
		u"faved_stickers_limit"_q,
		Loc(u"Лимит избранных стикеров"_q, u"Favorite stickers limit"_q),
		{
			{ 0, Loc(u"По умолчанию (сервер)"_q, u"Default (server)"_q) },
			{ 20, u"20"_q },
			{ 50, u"50"_q },
			{ 100, u"100"_q },
			{ 500, u"500"_q },
			{ -1, Loc(u"Без лимита (∞)"_q, u"Unlimited (∞)"_q) },
		},
		{ u"sticker"_q, u"stickers"_q, u"faved"_q, u"favorite"_q, u"избранные"_q },
		0);
	AddConfigSelector(
		builder,
		u"caelestia/recent-stickers-limit"_q,
		u"recent_stickers_limit"_q,
		Loc(u"Лимит недавних стикеров"_q, u"Recent stickers limit"_q),
		{
			{ 0, Loc(u"По умолчанию (20)"_q, u"Default (20)"_q) },
			{ 50, u"50"_q },
			{ 100, u"100"_q },
			{ 200, u"200"_q },
			{ 500, u"500"_q },
			{ -1, Loc(u"Без лимита (∞)"_q, u"Unlimited (∞)"_q) },
		},
		{ u"sticker"_q, u"stickers"_q, u"recent"_q, u"недавние"_q, u"200"_q },
		200);
	builder.addDividerText(rpl::single(Loc(
		u"Стикеры сверх серверного лимита Telegram сохраняются локально на этом устройстве."_q,
		u"Stickers beyond Telegram's server limit are saved locally on this device."_q)));
	AddConfigSelector(
		builder,
		u"caelestia/profile-gifts-style"_q,
		u"profile_gifts_style"_q,
		Loc(u"Отображение подарков в профиле"_q, u"Profile gifts display style"_q),
		{
			{ 1, Loc(u"Новый iOS (3D-орбиты и капли)"_q, u"New iOS (3D glass orbits)"_q) },
			{ 0, Loc(u"Классический (Telegram Desktop)"_q, u"Classic (Telegram Desktop)"_q) },
		},
		{ u"gifts"_q, u"ios"_q, u"profile"_q, u"подарки"_q, u"профиль"_q, u"орбиты"_q },
		1);
	AddConfigToggle(builder, u"caelestia/profile-music-cover"_q, u"profile_music_cover"_q, Loc(u"Обложка трека в профиле"_q, u"Track cover in profile"_q), { u"music"_q, u"cover"_q }, true);

	builder.addButton({
		.id = u"caelestia/gif-bot"_q,
		.title = rpl::single(Loc(u"Кастомный GIF-бот (@username)"_q, u"Custom GIF bot (@username)"_q)),
		.st = &st::settingsButtonNoIcon,
		.label = Caelestia::Config::Instance().stringChanges(
			u"gif_bot"_q
		) | rpl::map([](const QString &v) {
			return v.isEmpty() ? Loc(u"По умолчанию (@gif)"_q, u"Default (@gif)"_q) : v;
		}),
		.onClick = [controller] {
			if (!controller) {
				return;
			}
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				box->setTitle(rpl::single(Loc(u"Кастомный GIF-бот"_q, u"Custom GIF bot"_q)));
				const auto field = box->addRow(
					object_ptr<Ui::InputField>(
						box,
						st::defaultInputField,
						rpl::single(u"@gif"_q),
						Caelestia::String(u"gif_bot"_q)));
				box->setFocusCallback([=] { field->setFocusFast(); });
				box->addButton(rpl::single(Loc(u"Сохранить"_q, u"Save"_q)), [=] {
					Caelestia::Config::Instance().setString(
						u"gif_bot"_q,
						field->getLastText().trimmed());
					box->closeBox();
				});
				box->addButton(rpl::single(Loc(u"Отмена"_q, u"Cancel"_q)), [=] { box->closeBox(); });
			}));
		},
		.keywords = { u"gif"_q, u"bot"_q },
	});

	builder.addButton({
		.id = u"caelestia/whisper-cmd"_q,
		.title = rpl::single(Loc(u"Команда локального Whisper (whisper-cli)"_q, u"Local Whisper command (whisper-cli)"_q)),
		.st = &st::settingsButtonNoIcon,
		.label = Caelestia::Config::Instance().stringChanges(
			u"whisper_command"_q
		) | rpl::map([](const QString &v) {
			return v.isEmpty()
				? Loc(u"Не задана"_q, u"Not set"_q)
				: Loc(u"Настроена"_q, u"Configured"_q);
		}),
		.onClick = [controller] {
			if (!controller) {
				return;
			}
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				box->setTitle(rpl::single(Loc(u"Локальная расшифровка (Whisper)"_q, u"Local transcription (Whisper)"_q)));
				const auto field = box->addRow(
					object_ptr<Ui::InputField>(
						box,
						st::defaultInputField,
						rpl::single(u"whisper-cli -m ~/models/ggml-base.bin -l ru -nt {file}"_q),
						Caelestia::String(u"whisper_command"_q)));
				box->setFocusCallback([=] { field->setFocusFast(); });
				box->addButton(rpl::single(Loc(u"Сохранить"_q, u"Save"_q)), [=] {
					Caelestia::Config::Instance().setString(
						u"whisper_command"_q,
						field->getLastText().trimmed());
					box->closeBox();
				});
				box->addButton(rpl::single(Loc(u"Отмена"_q, u"Cancel"_q)), [=] { box->closeBox(); });
			}));
		},
		.keywords = { u"whisper"_q, u"voice"_q, u"расшифровка"_q },
	});
	builder.addButton({
		.id = u"caelestia/whisper-models"_q,
		.title = rpl::single(Loc(u"Модели локального Whisper (скачать tiny/base/small)"_q, u"Local Whisper models (download tiny/base/small)"_q)),
		.st = &st::settingsButtonNoIcon,
		.label = Caelestia::Config::Instance().stringChanges(
			u"whisper_model"_q
		),
		.onClick = [controller] {
			if (controller) {
				Caelestia::ShowWhisperModelsBox(controller);
			}
		},
		.keywords = { u"whisper"_q, u"model"_q, u"модель"_q },
	});

	builder.addSkip();
}

void BuildTranslateContent(SectionBuilder &builder) {
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/translate-title"_q,
		.title = rpl::single(Loc(u"Перевод и обработка текста"_q, u"Translation & text processing"_q)),
		.keywords = { u"translate"_q, u"google"_q, u"zalgo"_q },
	});

	AddConfigSelector(
		builder,
		u"caelestia/translate-provider"_q,
		u"translate_provider"_q,
		Loc(u"Движок перевода"_q, u"Translation engine"_q),
		{
			{ 0, Loc(u"Встроенный Telegram"_q, u"Built-in Telegram"_q) },
			{ 1, Loc(u"Google Translate (без Premium)"_q, u"Google Translate (no Premium)"_q) },
			{ 2, Loc(u"Lingva (открытый прокси Google)"_q, u"Lingva (open Google proxy)"_q) },
			{ 3, Loc(u"Яндекс Переводчик"_q, u"Yandex Translate"_q) },
			{ 4, u"DeepL API"_q },
		},
		{ u"translate"_q, u"google"_q, u"lingva"_q, u"deepl"_q, u"yandex"_q },
		0);
	const auto translateController = builder.controller();
	builder.addButton({
		.id = u"caelestia/translate-deepl-key"_q,
		.title = rpl::single(u"DeepL API Key"_q),
		.st = &st::settingsButtonNoIcon,
		.label = Caelestia::Config::Instance().stringChanges(
			u"translate_deepl_key"_q
		) | rpl::map([](const QString &v) {
			return v.isEmpty() ? Loc(u"Не задан"_q, u"Not set"_q) : u"••••••"_q;
		}),
		.onClick = [translateController] {
			if (!translateController) {
				return;
			}
			translateController->show(Box([=](not_null<Ui::GenericBox*> box) {
				box->setTitle(rpl::single(u"DeepL API Key"_q));
				const auto field = box->addRow(
					object_ptr<Ui::InputField>(
						box,
						st::defaultInputField,
						rpl::single(u"xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx:fx"_q),
						Caelestia::String(u"translate_deepl_key"_q)));
				box->setFocusCallback([=] { field->setFocusFast(); });
				box->addButton(rpl::single(Loc(u"Сохранить"_q, u"Save"_q)), [=] {
					Caelestia::Config::Instance().setString(
						u"translate_deepl_key"_q,
						field->getLastText().trimmed());
					box->closeBox();
				});
				box->addButton(rpl::single(Loc(u"Отмена"_q, u"Cancel"_q)), [=] { box->closeBox(); });
			}));
		},
		.keywords = { u"deepl"_q, u"translate"_q, u"key"_q },
		.shown = Caelestia::Config::Instance().intChanges(
			u"translate_provider"_q,
			0
		) | rpl::map([](int provider) {
			return provider == 4;
		}) | rpl::distinct_until_changed(),
	});
	AddConfigToggle(builder, u"caelestia/translate-follow"_q, u"translate_follow_app"_q, Loc(u"Язык перевода следует за языком клиента"_q, u"Translation language follows client language"_q), { u"translate"_q, u"language"_q });
	AddConfigToggle(builder, u"caelestia/filter-zalgo"_q, u"filter_zalgo"_q, Loc(u"Фильтр Zalgo-текста и невидимых символов"_q, u"Filter Zalgo text & invisible characters"_q), { u"zalgo"_q, u"фильтр"_q }, true);

	{
		auto &settings = Core::App().settings();
		const auto translateStream = std::make_shared<rpl::event_stream<bool>>();
		const auto btnBtn = builder.addButton({
			.id = u"caelestia/translate-button"_q,
			.title = rpl::single(Loc(u"Кнопка «Перевести» в контекстном меню"_q, u"«Translate» button in context menu"_q)),
			.st = &st::settingsButtonNoIcon,
			.toggled = translateStream->events_starting_with(
				bool(settings.translateButtonEnabled())
			) | rpl::distinct_until_changed(),
			.keywords = { u"translate"_q, u"button"_q },
		});
		if (btnBtn) {
			const auto last = std::make_shared<bool>(
				Core::App().settings().translateButtonEnabled());
			const auto syncTranslate = [=] {
				const auto current = Core::App().settings().translateButtonEnabled();
				if (current != *last) {
					*last = current;
					translateStream->fire_copy(current);
				}
			};
			const auto pollTimer = btnBtn->lifetime().make_state<base::Timer>(
				syncTranslate);
			pollTimer->callEach(200);
			base::install_event_filter(btnBtn, [=](not_null<QEvent*> e) {
				if (e->type() == QEvent::Show
					|| e->type() == QEvent::WindowActivate) {
					syncTranslate();
				}
				return base::EventFilterResult::Continue;
			});
			BindSmoothToggle(
				btnBtn,
				[] { return Core::App().settings().translateButtonEnabled(); },
				[last](bool on) {
					*last = on;
					Core::App().settings().setTranslateButtonEnabled(on);
					Core::App().saveSettingsDelayed();
				});
		}

		const auto chatBtn = builder.addButton({
			.id = u"caelestia/translate-chats"_q,
			.title = rpl::single(Loc(u"Панель перевода всего чата"_q, u"Full-chat translation bar"_q)),
			.st = &st::settingsButtonNoIcon,
			.toggled = settings.translateChatEnabledValue(),
			.keywords = { u"translate"_q, u"chat"_q },
		});
		if (chatBtn) {
			BindSmoothToggle(
				chatBtn,
				[] { return Core::App().settings().translateChatEnabled(); },
				[](bool on) {
					Core::App().settings().setTranslateChatEnabled(on);
					Core::App().saveSettingsDelayed();
				});
		}
	}

	builder.addSkip();
}

void BuildProfilesContent(SectionBuilder &builder) {
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/profiles-title"_q,
		.title = rpl::single(Loc(u"Профили, ID и приватность номера"_q, u"Profiles, ID & phone privacy"_q)),
		.keywords = { u"id"_q, u"dc"_q, u"phone"_q, u"members"_q },
	});

	AddConfigSelector(
		builder,
		u"caelestia/show-id-dc"_q,
		u"show_id_dc"_q,
		Loc(u"Показывать ID и DC в профилях"_q, u"Show ID and DC in profiles"_q),
		{
			{ 0, Loc(u"Скрыто"_q, u"Hidden"_q) },
			{ 1, u"Telegram ID"_q },
			{ 2, u"Bot API ID (-100...)"_q },
		},
		{ u"id"_q, u"dc"_q, u"бот"_q },
		1);
	AddConfigToggle(builder, u"caelestia/relative-last-seen"_q, u"relative_last_seen"_q, Loc(u"Относительное время последнего визита (дни)"_q, u"Relative last seen time (days)"_q), { u"last seen"_q, u"визит"_q });
	AddConfigToggle(builder, u"caelestia/full-members"_q, u"full_members"_q, Loc(u"Показывать участников в скрытых супергруппах"_q, u"Show members in hidden supergroups"_q), { u"members"_q, u"участники"_q }, true);
	AddConfigToggle(builder, u"caelestia/hide-phone"_q, u"hide_phone"_q, Loc(u"Скрывать свой номер телефона"_q, u"Hide own phone number"_q), { u"phone"_q, u"номер"_q });
	AddConfigSelector(
		builder,
		u"caelestia/hide-phone-mode"_q,
		u"hide_phone_mode"_q,
		Loc(u"Режим скрытия номера"_q, u"Phone hiding mode"_q),
		{
			{ 0, Loc(u"Спойлер / точки"_q, u"Spoiler / dots"_q) },
			{ 1, Loc(u"Текст «Скрытый номер»"_q, u"«Hidden number» text"_q) },
		},
		{ u"phone"_q, u"spoiler"_q },
		0,
		Caelestia::Config::Instance().boolChanges(u"hide_phone"_q));

	builder.addSkip();
}

void BuildSystemContent(SectionBuilder &builder) {
	const auto controller = builder.controller();
	const auto session = builder.session();

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/system-accounts-network"_q,
		.title = rpl::single(Loc(u"Аккаунты и сеть"_q, u"Accounts & network"_q)),
		.keywords = {
			u"accounts"_q,
			u"multiaccount"_q,
			u"proxy"_q,
			u"network"_q,
			u"аккаунты"_q,
			u"прокси"_q,
			u"сеть"_q,
		},
	});

	AddConfigSelector(
		builder,
		u"caelestia/max-accounts"_q,
		u"max_accounts"_q,
		Loc(u"Лимит аккаунтов"_q, u"Account limit"_q),
		{
			{ 3, u"3"_q },
			{ 6, u"6"_q },
			{ 10, u"10"_q },
			{ 16, u"16"_q },
		},
		{ u"accounts"_q, u"multiaccount"_q, u"limit"_q, u"аккаунты"_q, u"лимит"_q },
		10);

	const auto accountKey = QString::number(session->userId().bare);
	builder.addButton({
		.id = u"caelestia/account-proxy"_q,
		.title = rpl::single(Loc(
			u"Прокси для текущего аккаунта"_q,
			u"Per-account proxy"_q)),
		.icon = { &st::menuIconNetwork },
		.label = Caelestia::Config::Instance().stringChanges(
			u"account_proxies_json"_q
		) | rpl::map([accountKey](const QString &raw) {
			const auto doc = QJsonDocument::fromJson(raw.toUtf8());
			if (doc.isObject()) {
				const auto entry = doc.object().value(accountKey).toObject();
				const auto mode = entry.value(u"mode"_q).toString();
				if (mode == u"disabled"_q) {
					return Loc(u"Напрямую"_q, u"Direct"_q);
				} else if (mode == u"custom"_q) {
					const auto host = entry.value(u"host"_q).toString();
					const auto port = entry.value(u"port"_q).toInt();
					if (!host.isEmpty() && port > 0) {
						return host + u":"_q + QString::number(port);
					}
					return Loc(u"Свой"_q, u"Custom"_q);
				}
			}
			return Loc(u"Глобальный"_q, u"Global"_q);
		}),
		.onClick = [controller, session] {
			if (!controller) {
				return;
			}
			controller->show(
				ProxiesBoxController::CreateOwningBox(&session->account()));
		},
		.keywords = {
			u"proxy"_q,
			u"account"_q,
			u"connection"_q,
			u"network"_q,
			u"прокси"_q,
			u"аккаунт"_q,
			u"сеть"_q,
		},
	});

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/system-updates"_q,
		.title = rpl::single(Loc(u"Обновления"_q, u"Updates"_q)),
		.keywords = { u"update"_q, u"autoupdate"_q, u"release"_q, u"обновление"_q },
	});

	if (const auto autoUpdateBtn = builder.addButton({
			.id = u"caelestia/auto-update"_q,
			.title = rpl::single(Loc(
				u"Автоматическая проверка обновлений"_q,
				u"Automatic update checks"_q)),
			.st = &st::settingsButtonNoIcon,
			.toggled = Caelestia::Config::Instance().boolChanges(
				u"auto_update"_q,
				false),
			.keywords = { u"update"_q, u"auto"_q, u"обновление"_q },
		})) {
		BindSmoothToggle(
			autoUpdateBtn,
			[] { return Caelestia::AutoUpdateEnabled(); },
			[](bool on) { Caelestia::SetAutoUpdateEnabled(on); });
	}

	builder.addButton({
		.id = u"caelestia/check-updates"_q,
		.title = rpl::single(Loc(
			u"Проверить обновления сейчас"_q,
			u"Check for updates now"_q)),
		.st = &st::settingsButtonNoIcon,
		.label = rpl::single(u"v"_q + Caelestia::ReleaseVersion()),
		.onClick = [controller] {
			Caelestia::CheckForUpdates(controller, true);
		},
		.keywords = { u"update"_q, u"check"_q, u"version"_q, u"обновление"_q },
	});

	builder.addDividerText(rpl::single(Loc(
		u"Проверяет релизы на GitHub с проверкой SHA-256. Если выключено — клиент не обращается к серверу обновлений."_q,
		u"Checks GitHub Releases with SHA-256 verification. When disabled, no update requests are made."_q)));

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/system-notif"_q,
		.title = rpl::single(Loc(u"Уведомления и интеграция"_q, u"Notifications & integration"_q)),
		.keywords = { u"notification"_q, u"sound"_q, u"ipc"_q, u"hyprland"_q },
	});

	AddConfigToggle(builder, u"caelestia/no-notif-delay"_q, u"disable_notification_delay"_q, Loc(u"Отключить задержку уведомлений"_q, u"Disable notification delay"_q), { u"delay"_q, u"notifications"_q });
	AddConfigToggle(builder, u"caelestia/ipc-export"_q, u"ipc_status_export"_q, Loc(u"Экспорт статуса в Caelestia / Hyprland JSON"_q, u"Export status to Caelestia / Hyprland JSON"_q), { u"ipc"_q, u"hyprland"_q, u"quickshell"_q }, true);
	AddConfigToggle(builder, u"caelestia/sync-dnd"_q, u"sync_system_dnd"_q, Loc(u"Синхронизировать с системным «Не беспокоить» (DND)"_q, u"Sync with system Do Not Disturb (DND)"_q), { u"dnd"_q, u"mako"_q, u"swaync"_q });
	AddConfigSelector(
		builder,
		u"caelestia/auto-clear-cache"_q,
		u"auto_clear_cache_days"_q,
		Loc(u"Авто-очистка старого кэша"_q, u"Auto-clear old cache"_q),
		{
			{ 0, Loc(u"Выключено"_q, u"Off"_q) },
			{ 1, Loc(u"Старше 1 дня"_q, u"Older than 1 day"_q) },
			{ 7, Loc(u"Старше 7 дней"_q, u"Older than 7 days"_q) },
			{ 30, Loc(u"Старше 30 дней"_q, u"Older than 30 days"_q) },
		},
		{ u"cache"_q, u"кэш"_q, u"очистка"_q },
		0);

	builder.addButton({
		.id = u"caelestia/notify-sound"_q,
		.title = rpl::single(Loc(u"Кастомный звук уведомлений"_q, u"Custom notification sound"_q)),
		.st = &st::settingsButtonNoIcon,
		.label = Caelestia::Config::Instance().stringChanges(
			u"notify_sound"_q
		) | rpl::map([](const QString &v) {
			return v.isEmpty() ? Loc(u"По умолчанию"_q, u"Default"_q) : QFileInfo(v).fileName();
		}),
		.onClick = [controller] {
			if (!controller) {
				return;
			}
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				box->setTitle(rpl::single(Loc(u"Путь к звуковому файлу"_q, u"Path to audio file"_q)));
				const auto field = box->addRow(
					object_ptr<Ui::InputField>(
						box,
						st::defaultInputField,
						rpl::single(u"/path/to/sound.ogg"_q),
						Caelestia::String(u"notify_sound"_q)));
				box->setFocusCallback([=] { field->setFocusFast(); });
				box->addButton(rpl::single(Loc(u"Сохранить"_q, u"Save"_q)), [=] {
					Caelestia::Config::Instance().setString(
						u"notify_sound"_q,
						field->getLastText().trimmed());
					box->closeBox();
				});
				box->addButton(rpl::single(Loc(u"Сбросить"_q, u"Reset"_q)), [=] {
					Caelestia::Config::Instance().setString(
						u"notify_sound"_q,
						QString());
					box->closeBox();
				});
				box->addButton(rpl::single(Loc(u"Отмена"_q, u"Cancel"_q)), [=] { box->closeBox(); });
			}));
		},
		.keywords = { u"sound"_q, u"звук"_q },
	});

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/system-backup"_q,
		.title = rpl::single(Loc(u"Бэкап и сброс настроек"_q, u"Backup & reset settings"_q)),
		.keywords = { u"export"_q, u"import"_q, u"backup"_q, u"reset"_q },
	});

	builder.addButton({
		.id = u"caelestia/export-json"_q,
		.title = rpl::single(Loc(u"Экспорт настроек (в буфер JSON)"_q, u"Export settings (to clipboard JSON)"_q)),
		.icon = { &st::menuIconCopy },
		.onClick = [controller] {
			const auto data = Caelestia::Config::Instance().exportJson();
			QGuiApplication::clipboard()->setText(QString::fromUtf8(data));
			if (controller) {
				controller->showToast(Loc(u"Настройки CaelestiaGram скопированы в буфер"_q, u"CaelestiaGram settings copied to clipboard"_q));
			}
		},
		.keywords = { u"export"_q, u"json"_q, u"экспорт"_q },
	});

	builder.addButton({
		.id = u"caelestia/import-json"_q,
		.title = rpl::single(Loc(u"Импорт настроек (из буфера JSON)"_q, u"Import settings (from clipboard JSON)"_q)),
		.icon = { &st::menuIconRestore },
		.onClick = [controller] {
			const auto text = QGuiApplication::clipboard()->text().toUtf8();
			if (Caelestia::Config::Instance().importJson(text)) {
				Caelestia::Config::Instance().saveNow();
				if (controller) {
					controller->showToast(Loc(u"Настройки импортированы"_q, u"Settings imported"_q));
				}
			} else if (controller) {
				controller->showToast(Loc(u"В буфере нет корректного JSON настроек"_q, u"Clipboard does not contain valid settings JSON"_q));
			}
		},
		.keywords = { u"import"_q, u"json"_q, u"импорт"_q },
	});

	builder.addButton({
		.id = u"caelestia/reset-all"_q,
		.title = rpl::single(Loc(u"Сбросить все настройки CaelestiaGram"_q, u"Reset all CaelestiaGram settings"_q)),
		.st = &st::settingsAttentionButtonWithIcon,
		.icon = { &st::menuIconDelete },
		.onClick = [controller] {
			if (!controller) {
				return;
			}
			controller->show(Ui::MakeConfirmBox({
				.text = Loc(u"Сбросить все кастомные настройки CaelestiaGram по умолчанию?"_q, u"Reset all custom CaelestiaGram settings to defaults?"_q),
				.confirmed = [controller](Fn<void()> close) {
					Caelestia::Config::Instance().reset();
					Caelestia::Config::Instance().saveNow();
					close();
					controller->showToast(Loc(u"Настройки сброшены"_q, u"Settings reset"_q));
				},
				.confirmText = Loc(u"Сбросить"_q, u"Reset"_q),
				.cancelText = Loc(u"Отмена"_q, u"Cancel"_q),
			}));
		},
		.keywords = { u"reset"_q, u"сброс"_q },
	});

	builder.addSkip();
}

void BuildInnovationsContent(SectionBuilder &builder) {
	const auto controller = builder.controller();

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/innov-prod"_q,
		.title = rpl::single(Loc(u"Продуктивность и поиск"_q, u"Productivity & search"_q)),
		.keywords = { u"undo"_q, u"smart"_q, u"scratchpad"_q, u"split"_q },
	});

	AddConfigSelector(
		builder,
		u"caelestia/undo-send"_q,
		u"undo_send_seconds"_q,
		Loc(u"Задержка отмены отправки (Undo Send)"_q, u"Undo Send delay"_q),
		{
			{ 0, Loc(u"Выключено"_q, u"Off"_q) },
			{ 3, Loc(u"3 секунды"_q, u"3 seconds"_q) },
			{ 5, Loc(u"5 секунд"_q, u"5 seconds"_q) },
			{ 8, Loc(u"8 секунд"_q, u"8 seconds"_q) },
		},
		{ u"undo"_q, u"отмена"_q },
		0);
	builder.addButton({
		.id = u"caelestia/smart-search"_q,
		.title = rpl::single(Loc(u"Умный поиск (Раскладка + Regex)"_q, u"Smart search (Layout + Regex)"_q)),
		.icon = { &st::menuIconSearch },
		.label = rpl::single(u"Ctrl+Shift+L"_q),
		.onClick = [controller] {
			if (controller) {
				Caelestia::ShowSmartSearchBox(controller);
			}
		},
		.keywords = { u"search"_q, u"regex"_q, u"поиск"_q },
	});
	builder.addButton({
		.id = u"caelestia/split-view"_q,
		.title = rpl::single(Loc(u"Открыть второй чат рядом (Split View)"_q, u"Open second chat side-by-side (Split View)"_q)),
		.icon = { &st::menuIconDiscussion },
		.label = rpl::single(u"Ctrl+Shift+V"_q),
		.onClick = [controller] {
			if (controller) {
				Caelestia::ShowSplitViewBox(controller);
			}
		},
		.keywords = { u"split"_q, u"window"_q },
	});
	AddConfigToggle(builder, u"caelestia/split-in-window"_q, u"split_view_in_window"_q, Loc(u"Второй чат в правой панели одного окна"_q, u"Second chat in right pane of one window"_q), { u"split"_q, u"panel"_q }, true);

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/innov-linux"_q,
		.title = rpl::single(Loc(u"Linux / PipeWire / Медиа"_q, u"Linux / PipeWire / Media"_q)),
		.keywords = { u"ducking"_q, u"accent"_q, u"exif"_q, u"ffmpeg"_q },
	});

	AddConfigToggle(builder, u"caelestia/audio-ducking"_q, u"audio_ducking"_q, Loc(u"Приглушение музыки при ГС и звонках"_q, u"Duck music during voice & calls"_q), { u"ducking"_q, u"pipewire"_q });
	AddConfigSelector(
		builder,
		u"caelestia/ducking-level"_q,
		u"audio_ducking_level"_q,
		Loc(u"Громкость фона при приглушении"_q, u"Background volume when ducked"_q),
		{
			{ 10, u"10%"_q },
			{ 20, u"20%"_q },
			{ 35, u"35%"_q },
			{ 50, u"50%"_q },
		},
		{ u"ducking"_q, u"volume"_q },
		20,
		Caelestia::Config::Instance().boolChanges(u"audio_ducking"_q));
	AddConfigToggle(builder, u"caelestia/adaptive-accent"_q, u"adaptive_chat_accent"_q, Loc(u"Адаптивный цвет акцента под аватарку чата"_q, u"Adaptive accent color from chat avatar"_q), { u"adaptive"_q, u"accent"_q, u"md3"_q });
	AddConfigToggle(builder, u"caelestia/strip-exif"_q, u"strip_exif"_q, Loc(u"Вырезать EXIF / GPS метаданные при отправке фото"_q, u"Strip EXIF / GPS metadata when sending photos"_q), { u"exif"_q, u"gps"_q }, true);
	AddConfigToggle(builder, u"caelestia/auto-convert"_q, u"auto_convert_media"_q, Loc(u"Авто-конвертация MKV/WAV/BMP через ffmpeg"_q, u"Auto-convert MKV/WAV/BMP via ffmpeg"_q), { u"ffmpeg"_q, u"convert"_q });

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/innov-ai"_q,
		.title = rpl::single(Loc(u"Локальный AI (Ollama / OpenAI API)"_q, u"Local AI (Ollama / OpenAI API)"_q)),
		.keywords = { u"ai"_q, u"ollama"_q, u"digest"_q, u"rewrite"_q },
	});

	const auto addStringBox = [&](
			const QString &id,
			const QString &key,
			const QString &title,
			const QString &placeholder,
			bool secret = false) {
		builder.addButton({
			.id = id,
			.title = rpl::single(title),
			.st = &st::settingsButtonNoIcon,
			.label = Caelestia::Config::Instance().stringChanges(key) | rpl::map([secret](const QString &v) {
				if (v.isEmpty()) {
					return Loc(u"Не задано"_q, u"Not set"_q);
				}
				return secret ? u"••••••"_q : v;
			}),
			.onClick = [controller, title, key, placeholder] {
				if (!controller) {
					return;
				}
				controller->show(Box([=](not_null<Ui::GenericBox*> box) {
					box->setTitle(rpl::single(title));
					const auto field = box->addRow(
						object_ptr<Ui::InputField>(
							box,
							st::defaultInputField,
							rpl::single(placeholder),
							Caelestia::String(key)));
					box->setFocusCallback([=] { field->setFocusFast(); });
					box->addButton(rpl::single(Loc(u"Сохранить"_q, u"Save"_q)), [=] {
						Caelestia::Config::Instance().setString(
							key,
							field->getLastText().trimmed());
						box->closeBox();
					});
					box->addButton(rpl::single(Loc(u"Отмена"_q, u"Cancel"_q)), [=] { box->closeBox(); });
				}));
			},
			.keywords = { u"ai"_q, key },
		});
	};
	addStringBox(u"caelestia/ai-endpoint"_q, u"ai_endpoint"_q, Loc(u"Адрес сервера AI (URL)"_q, u"AI server URL"_q), u"http://127.0.0.1:11434/v1/chat/completions"_q);
	addStringBox(u"caelestia/ai-model"_q, u"ai_model"_q, Loc(u"Модель AI"_q, u"AI model"_q), u"llama3.2"_q);
	addStringBox(u"caelestia/ai-key"_q, u"ai_api_key"_q, Loc(u"API-ключ AI (если требуется)"_q, u"AI API key (if required)"_q), u"sk-..."_q, true);
	builder.addDividerText(rpl::single(
		Loc(u"Дайджест чата: Ctrl+Shift+D · Переписывание ввода: Ctrl+Shift+A"_q, u"Chat digest: Ctrl+Shift+D · Input rewrite: Ctrl+Shift+A"_q)));

	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"caelestia/innov-security"_q,
		.title = rpl::single(Loc(u"Приватность нового уровня"_q, u"Next-level privacy"_q)),
		.keywords = { u"e2ee"_q, u"decoy"_q, u"phishing"_q, u"rules"_q },
	});

	AddConfigToggle(builder, u"caelestia/e2ee-enabled"_q, u"e2ee_enabled"_q, Loc(u"Локальное E2EE (AES-256-GCM) в обычных чатах"_q, u"Local E2EE (AES-256-GCM) in regular chats"_q), { u"e2ee"_q, u"шифрование"_q });
	AddConfigToggle(builder, u"caelestia/phishing-detector"_q, u"phishing_detector"_q, Loc(u"Детектор фишинга, punycode и сокращателей ссылок"_q, u"Phishing, punycode & URL shortener detector"_q), { u"phishing"_q, u"punycode"_q }, true);
	builder.addButton({
		.id = u"caelestia/rules-box"_q,
		.title = rpl::single(Loc(u"Правила уведомлений и автоответ в Фокусе"_q, u"Notification rules & auto-reply in Focus"_q)),
		.icon = { &st::menuIconNotifications },
		.onClick = [controller] {
			if (controller) {
				Caelestia::ShowRulesBox(controller);
			}
		},
		.keywords = { u"rules"_q, u"vip"_q, u"автоответ"_q },
	});
	builder.addButton({
		.id = u"caelestia/decoy-box"_q,
		.title = rpl::single(Loc(u"Пароль-приманка (скрытый профиль)"_q, u"Decoy passcode (hidden profile)"_q)),
		.icon = { &st::menuIconLock },
		.onClick = [controller] {
			if (controller) {
				Caelestia::ShowDecoySettingsBox(controller);
			}
		},
		.keywords = { u"decoy"_q, u"passcode"_q, u"приманка"_q },
	});

	builder.addSkip();
}

struct CaelestiaSearchState {
	QString query;
};

struct CaelestiaIndexedEntry {
	SearchEntry entry;
	QString subtitle;
	const style::icon *fallbackIcon = nullptr;
	QStringList titleTerms;
	QStringList extraTerms;
	QString titleNorm;
	QString combinedNorm;
	int depth = 0;
	bool isSection = false;
};

struct CaelestiaSectionSpec {
	Type id = nullptr;
	Type parentId = nullptr;
	QString title;
	QString subtitle;
	QString itemSubtitle;
	not_null<const style::icon*> icon;
	int depth = 0;
	not_null<const BuildHelper*> meta;
	QStringList keywords;
};

[[nodiscard]] QString NormalizeSearchText(QString text) {
	return text.toLower().replace(QChar(0x0451), QChar(0x0435));
}

[[nodiscard]] QString SwitchKeyboardLayout(const QString &text) {
	static const auto map = [] {
		auto m = base::flat_map<QChar, QChar>();
		const auto en = QStringLiteral("qwertyuiop[]asdfghjkl;'zxcvbnm,.`");
		const auto ru = QStringLiteral(
			"\u0439\u0446\u0443\u043a\u0435\u043d\u0433\u0448\u0449\u0437\u0445\u044a"
			"\u0444\u044b\u0432\u0430\u043f\u0440\u043e\u043b\u0434\u0436\u044d"
			"\u044f\u0447\u0441\u043c\u0438\u0442\u044c\u0431\u044e\u0451");
		for (auto i = 0; i < en.size() && i < ru.size(); ++i) {
			m[en[i]] = ru[i];
			m[ru[i]] = en[i];
		}
		return m;
	}();
	auto result = QString();
	result.reserve(text.size());
	for (const auto &ch : text) {
		const auto lower = ch.toLower();
		const auto it = map.find(lower);
		result.push_back((it != map.end()) ? it->second : ch);
	}
	return result;
}

[[nodiscard]] int ScoreEntry(
		const CaelestiaIndexedEntry &item,
		const QStringList &words) {
	if (words.isEmpty()) {
		return 0;
	}
	auto total = 0;
	for (const auto &word : words) {
		if (word.isEmpty()) {
			continue;
		}
		auto best = 0;
		for (const auto &term : item.titleTerms) {
			if (term == word) {
				best = std::max(best, 100);
			} else if (term.startsWith(word)) {
				best = std::max(best, 60);
			}
		}
		if (best < 35 && item.titleNorm.contains(word)) {
			best = 35;
		}
		if (best < 25) {
			for (const auto &term : item.extraTerms) {
				if (term.startsWith(word)) {
					best = 25;
					break;
				}
			}
		}
		if (best < 12 && item.combinedNorm.contains(word)) {
			best = 12;
		}
		if (best == 0) {
			return 0;
		}
		total += best;
	}
	return total;
}

[[nodiscard]] object_ptr<Ui::SettingsButton> CreateCaelestiaSearchButton(
		not_null<QWidget*> parent,
		const SearchEntry &entry,
		const QString &subtitle,
		const style::icon *fallbackIcon) {
	const auto icon = entry.icon.icon ? entry.icon.icon : fallbackIcon;
	const auto &st = icon
		? st::settingsSearchResult
		: st::settingsSearchResultNoIcon;
	auto button = CreateButtonWithIcon(
		parent,
		rpl::single(entry.title),
		st,
		IconDescriptor{ icon });
	button->setPointerCursor(false);

	const auto details = Ui::CreateChild<Ui::FlatLabel>(
		button.data(),
		subtitle,
		st::settingsSearchResultDetails);
	details->show();
	button->sizeValue() | rpl::on_next([=](QSize size) {
		const auto available = std::max(
			0,
			size.width() - st.padding.left() - st.padding.right());
		details->resizeToWidth(std::min(details->textMaxWidth(), available));
		details->moveToLeft(
			st.padding.left(),
			size.height() - st.padding.bottom() - details->height());
	}, details->lifetime());
	details->setAttribute(Qt::WA_TransparentForMouseEvents);
	return button;
}

class CaelestiaSearchView final {
public:
	CaelestiaSearchView(
		not_null<Ui::RpWidget*> host,
		not_null<Ui::VerticalLayout*> list,
		std::vector<CaelestiaIndexedEntry> entries,
		bool showSectionsWhenEmpty,
		Fn<void(bool)> onQueryEmptyChanged,
		Fn<void(const CaelestiaIndexedEntry &)> onActivate);

	[[nodiscard]] base::weak_qptr<Ui::RpWidget> createPinnedToTop(
		not_null<QWidget*> parent);
	void setEntries(std::vector<CaelestiaIndexedEntry> entries);
	void setInnerFocus();
	void clearQuery();
	void saveState(std::any &state) const;
	void restoreState(const std::any &state);

private:
	void rebuildResults(const QString &query);
	void clearSelection();
	void selectByKeyboard(int newSelected);
	void handleKeyNavigation(int key);

	const not_null<Ui::RpWidget*> _host;
	const not_null<Ui::VerticalLayout*> _list;
	std::vector<CaelestiaIndexedEntry> _entries;
	bool _showSectionsWhenEmpty = false;
	Fn<void(bool)> _onQueryEmptyChanged;
	Fn<void(const CaelestiaIndexedEntry &)> _onActivate;

	std::unique_ptr<Ui::SearchFieldController> _searchController;
	QPointer<Ui::InputField> _searchField;
	QString _pendingQuery;
	QString _lastQuery;
	std::vector<Ui::SettingsButton*> _visibleButtons;
	int _selected = -1;

};

CaelestiaSearchView::CaelestiaSearchView(
	not_null<Ui::RpWidget*> host,
	not_null<Ui::VerticalLayout*> list,
	std::vector<CaelestiaIndexedEntry> entries,
	bool showSectionsWhenEmpty,
	Fn<void(bool)> onQueryEmptyChanged,
	Fn<void(const CaelestiaIndexedEntry &)> onActivate)
: _host(host)
, _list(list)
, _entries(std::move(entries))
, _showSectionsWhenEmpty(showSectionsWhenEmpty)
, _onQueryEmptyChanged(std::move(onQueryEmptyChanged))
, _onActivate(std::move(onActivate)) {
	rebuildResults(QString());
}

base::weak_qptr<Ui::RpWidget> CaelestiaSearchView::createPinnedToTop(
		not_null<QWidget*> parent) {
	auto search = CreateSectionSearchRow(parent);
	_searchController = std::move(search.controller);
	const auto row = search.row;
	_searchField = search.field;
	_searchField->setPlaceholder(LocValue(
		u"Поиск по настройкам Caelestia..."_q,
		u"Search Caelestia settings..."_q));
	_searchField->customUpDown(true);

	_searchController->queryChanges(
	) | rpl::on_next([=](QString &&query) {
		rebuildResults(query);
	}, row->lifetime());

	_searchField->submits(
	) | rpl::on_next([=](Qt::KeyboardModifiers) {
		const auto index = (_selected >= 0) ? _selected : 0;
		if (index >= 0 && index < int(_visibleButtons.size())) {
			_visibleButtons[index]->clicked(
				Qt::NoModifier,
				Qt::LeftButton);
		}
	}, row->lifetime());

	base::install_event_filter(_searchField, [=](not_null<QEvent*> e) {
		if (e->type() != QEvent::KeyPress) {
			return base::EventFilterResult::Continue;
		}
		const auto key = static_cast<QKeyEvent*>(e.get())->key();
		if (key == Qt::Key_Up
			|| key == Qt::Key_Down
			|| key == Qt::Key_PageUp
			|| key == Qt::Key_PageDown) {
			handleKeyNavigation(key);
			return base::EventFilterResult::Cancel;
		} else if (key == Qt::Key_Escape && !_searchField->getLastText().isEmpty()) {
			_searchField->setText(QString());
			return base::EventFilterResult::Cancel;
		}
		return base::EventFilterResult::Continue;
	}, _host->lifetime());

	if (!_pendingQuery.isEmpty()) {
		_searchField->setText(base::take(_pendingQuery));
	}

	return base::make_weak(row);
}

void CaelestiaSearchView::setEntries(std::vector<CaelestiaIndexedEntry> entries) {
	_entries = std::move(entries);
	rebuildResults(_lastQuery);
}

void CaelestiaSearchView::setInnerFocus() {
	if (_searchField) {
		_searchField->setFocus();
	}
}

void CaelestiaSearchView::clearQuery() {
	_pendingQuery.clear();
	if (_searchField) {
		_searchField->setText(QString());
	}
}

void CaelestiaSearchView::saveState(std::any &state) const {
	const auto query = _searchController
		? _searchController->query()
		: (!_pendingQuery.isEmpty() ? _pendingQuery : _lastQuery);
	if (!query.isEmpty()) {
		state = CaelestiaSearchState{ query };
	}
}

void CaelestiaSearchView::restoreState(const std::any &state) {
	if (const auto saved = std::any_cast<CaelestiaSearchState>(&state)) {
		if (!saved->query.isEmpty()) {
			if (_searchField) {
				_searchField->setText(saved->query);
			} else {
				_pendingQuery = saved->query;
			}
		}
	}
}

void CaelestiaSearchView::clearSelection() {
	if (_selected >= 0 && _selected < int(_visibleButtons.size())) {
		_visibleButtons[_selected]->setSynteticOver(false);
	}
	_selected = -1;
}

void CaelestiaSearchView::selectByKeyboard(int newSelected) {
	const auto count = int(_visibleButtons.size());
	if (!count) {
		return;
	}
	newSelected = std::clamp(newSelected, 0, count - 1);
	if (newSelected == _selected) {
		return;
	}
	const auto applySelection = [&] {
		for (auto i = 0; i < count; ++i) {
			if (i != newSelected && _visibleButtons[i]->isOver()) {
				_visibleButtons[i]->setSynteticOver(false);
			}
		}
		_selected = newSelected;
		_visibleButtons[_selected]->setSynteticOver(true);
	};
	applySelection();
	RevealWidget(_visibleButtons[_selected]);
	applySelection();
}

void CaelestiaSearchView::handleKeyNavigation(int key) {
	constexpr auto kPageSkip = 5;
	const auto startIndex = [&] {
		if (_selected >= 0) {
			return _selected;
		}
		for (auto i = 0; i < int(_visibleButtons.size()); ++i) {
			if (_visibleButtons[i]->isOver()) {
				return i;
			}
		}
		return -1;
	}();

	if (key == Qt::Key_Down) {
		selectByKeyboard((startIndex < 0) ? 0 : (startIndex + 1));
	} else if (key == Qt::Key_Up) {
		if (startIndex > 0) {
			selectByKeyboard(startIndex - 1);
		} else if (startIndex == 0) {
			clearSelection();
		}
	} else if (key == Qt::Key_PageDown) {
		selectByKeyboard((startIndex < 0) ? 0 : (startIndex + kPageSkip));
	} else if (key == Qt::Key_PageUp) {
		if (startIndex > 0) {
			selectByKeyboard(startIndex - kPageSkip);
		} else if (startIndex == 0) {
			clearSelection();
		}
	}
}

void CaelestiaSearchView::rebuildResults(const QString &query) {
	_lastQuery = query;
	const auto trimmed = query.trimmed();
	const auto empty = trimmed.isEmpty();

	_list->clear();
	_visibleButtons.clear();
	_selected = -1;

	if (_onQueryEmptyChanged) {
		_onQueryEmptyChanged(empty);
	}

	const auto appendEntry = [&](int entryIndex) {
		const auto &indexed = _entries[entryIndex];
		const auto button = _list->add(CreateCaelestiaSearchButton(
			_list,
			indexed.entry,
			indexed.subtitle,
			indexed.fallbackIcon));
		button->addClickHandler([=] {
			if (_onActivate) {
				_onActivate(_entries[entryIndex]);
			}
		});
		button->events(
		) | rpl::filter([](not_null<QEvent*> e) {
			return e->type() == QEvent::Enter;
		}) | rpl::on_next([=] {
			if (_selected >= 0) {
				clearSelection();
			}
		}, button->lifetime());
		_visibleButtons.push_back(button);
	};

	if (empty) {
		if (_showSectionsWhenEmpty) {
			Ui::AddSubsectionTitle(
				_list,
				rpl::single(Loc(u"Разделы CaelestiaGram"_q, u"CaelestiaGram Sections"_q)));
			for (auto i = 0; i < int(_entries.size()); ++i) {
				if (_entries[i].isSection) {
					appendEntry(i);
				}
			}
		}
		if (_list->width() > 0) {
			_list->resizeToWidth(_list->width());
		}
		return;
	}

	const auto directWords = TextUtilities::PrepareSearchWords(
		NormalizeSearchText(trimmed));
	const auto altWords = TextUtilities::PrepareSearchWords(
		NormalizeSearchText(SwitchKeyboardLayout(trimmed)));

	struct Match {
		int index = 0;
		int score = 0;
	};
	auto matches = std::vector<Match>();
	for (auto i = 0; i < int(_entries.size()); ++i) {
		const auto &indexed = _entries[i];
		const auto score = std::max(
			ScoreEntry(indexed, directWords),
			ScoreEntry(indexed, altWords));
		if (score > 0) {
			matches.push_back({ i, score });
		}
	}

	ranges::sort(matches, [&](const Match &a, const Match &b) {
		if (a.score != b.score) {
			return a.score > b.score;
		}
		const auto &ea = _entries[a.index];
		const auto &eb = _entries[b.index];
		if (ea.depth != eb.depth) {
			return ea.depth < eb.depth;
		}
		if (ea.isSection != eb.isSection) {
			return ea.isSection;
		}
		return ea.entry.title.compare(eb.entry.title, Qt::CaseInsensitive) < 0;
	});

	if (matches.empty()) {
		_list->add(
			object_ptr<Ui::FlatLabel>(
				_list,
				tr::lng_search_tab_no_results(),
				st::settingsSearchNoResults),
			st::settingsSearchNoResultsPadding);
	} else {
		for (const auto &match : matches) {
			appendEntry(match.index);
		}
	}

	if (_list->width() > 0) {
		_list->resizeToWidth(_list->width());
	}
}

class CaelestiaHub final : public Section<CaelestiaHub> {
public:
	CaelestiaHub(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;
	void setInnerFocus() override;
	void sectionSaveState(std::any &state) override;
	void sectionRestoreState(const std::any &state) override;
	[[nodiscard]] base::weak_qptr<Ui::RpWidget> createPinnedToTop(
		not_null<QWidget*> parent) override;

private:
	void setupContent();

	Ui::SlideWrap<Ui::VerticalLayout> *_hubWrap = nullptr;
	Ui::SlideWrap<Ui::VerticalLayout> *_resultsWrap = nullptr;
	std::unique_ptr<CaelestiaSearchView> _searchView;

};

class CaelestiaSearch final : public Section<CaelestiaSearch> {
public:
	CaelestiaSearch(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;
	void setInnerFocus() override;
	void sectionSaveState(std::any &state) override;
	void sectionRestoreState(const std::any &state) override;
	[[nodiscard]] base::weak_qptr<Ui::RpWidget> createPinnedToTop(
		not_null<QWidget*> parent) override;

private:
	void setupContent();

	std::unique_ptr<CaelestiaSearchView> _searchView;

};

template <int Index>
class CaelestiaSection final : public Section<CaelestiaSection<Index>> {
public:
	CaelestiaSection(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;

private:
	void setupContent();

};

using CaelestiaAppearance = CaelestiaSection<1>;
using CaelestiaNavigation = CaelestiaSection<2>;
using CaelestiaPrivacy = CaelestiaSection<3>;
using CaelestiaChats = CaelestiaSection<4>;
using CaelestiaMedia = CaelestiaSection<5>;
using CaelestiaTranslate = CaelestiaSection<6>;
using CaelestiaProfiles = CaelestiaSection<7>;
using CaelestiaSystem = CaelestiaSection<8>;
using CaelestiaInnovations = CaelestiaSection<9>;
using CaelestiaGhost = CaelestiaSection<10>;
using CaelestiaDeleted = CaelestiaSection<11>;
using CaelestiaStreamer = CaelestiaSection<12>;

const auto kHubMeta = BuildHelper({
	.id = CaelestiaHub::Id(),
	.parentId = MainId(),
	.title = &tr::lng_settings_themes,
	.icon = &st::menuIconPalette,
	.customTitle = u"CaelestiaGram"_q,
	.keywords = {
		u"caelestia"_q,
		u"caelestiagram"_q,
		u"md3"_q,
		u"material"_q,
	},
}, [](SectionBuilder &builder) {
	BuildHubContent(builder);
});

const auto kAppearanceMeta = BuildHelper({
	.id = CaelestiaAppearance::Id(),
	.parentId = CaelestiaHub::Id(),
	.title = &tr::lng_settings_themes,
	.icon = &st::menuIconPalette,
	.customTitle = u"Внешний вид и тема\nAppearance & theme"_q,
	.keywords = {
		u"theme"_q,
		u"appearance"_q,
		u"внешний вид"_q,
		u"тема"_q,
		u"аватарки"_q,
		u"иконка"_q,
		u"прозрачность"_q,
		u"шрифт"_q,
	},
}, [](SectionBuilder &builder) {
	BuildAppearanceContent(builder);
});

const auto kNavigationMeta = BuildHelper({
	.id = CaelestiaNavigation::Id(),
	.parentId = CaelestiaHub::Id(),
	.title = &tr::lng_filters_title,
	.icon = &st::menuIconShowInFolder,
	.customTitle = u"Панель и навигация\nPanel & navigation"_q,
	.keywords = {
		u"bar"_q,
		u"navigation"_q,
		u"папки"_q,
		u"вкладки"_q,
		u"меню"_q,
		u"бар"_q,
		u"навигация"_q,
	},
}, [](SectionBuilder &builder) {
	BuildNavigationContent(builder);
});

const auto kPrivacyMeta = BuildHelper({
	.id = CaelestiaPrivacy::Id(),
	.parentId = CaelestiaHub::Id(),
	.title = &tr::lng_settings_section_privacy,
	.icon = &st::menuIconStealth,
	.customTitle = u"Приватность и защита\nPrivacy & protection"_q,
	.keywords = {
		u"privacy"_q,
		u"ghost"_q,
		u"deleted"_q,
		u"streamer"_q,
		u"призрак"_q,
		u"приватность"_q,
		u"защита"_q,
		u"реклама"_q,
	},
}, [](SectionBuilder &builder) {
	BuildPrivacyContent(builder);
});

const auto kChatsMeta = BuildHelper({
	.id = CaelestiaChats::Id(),
	.parentId = CaelestiaHub::Id(),
	.title = &tr::lng_settings_section_chat_settings,
	.icon = &st::menuIconDiscussion,
	.customTitle = u"Чаты, ввод и меню\nChats, input & menu"_q,
	.keywords = {
		u"chats"_q,
		u"чаты"_q,
		u"ввод"_q,
		u"math"_q,
		u"snippets"_q,
		u"контекст"_q,
		u"меню"_q,
		u"клики"_q,
	},
}, [](SectionBuilder &builder) {
	BuildChatsContent(builder);
});

const auto kMediaMeta = BuildHelper({
	.id = CaelestiaMedia::Id(),
	.parentId = CaelestiaHub::Id(),
	.title = &tr::lng_settings_data_storage,
	.icon = &st::menuIconChannel,
	.customTitle = u"Медиа, стикеры и скорость\nMedia, stickers & speed"_q,
	.keywords = {
		u"media"_q,
		u"boost"_q,
		u"stickers"_q,
		u"hd"_q,
		u"whisper"_q,
		u"стикеры"_q,
		u"видео"_q,
		u"скорость"_q,
	},
}, [](SectionBuilder &builder) {
	BuildMediaContent(builder);
});

const auto kTranslateMeta = BuildHelper({
	.id = CaelestiaTranslate::Id(),
	.parentId = CaelestiaHub::Id(),
	.title = &tr::lng_settings_language,
	.icon = &st::menuIconTranslate,
	.customTitle = u"Перевод и текст\nTranslation & text"_q,
	.keywords = {
		u"translate"_q,
		u"перевод"_q,
		u"google"_q,
		u"lingva"_q,
		u"deepl"_q,
		u"yandex"_q,
		u"zalgo"_q,
	},
}, [](SectionBuilder &builder) {
	BuildTranslateContent(builder);
});

const auto kProfilesMeta = BuildHelper({
	.id = CaelestiaProfiles::Id(),
	.parentId = CaelestiaHub::Id(),
	.title = &tr::lng_settings_information,
	.icon = &st::menuIconInfo,
	.customTitle = u"Профили и информация\nProfiles & info"_q,
	.keywords = {
		u"profile"_q,
		u"профиль"_q,
		u"id"_q,
		u"dc"_q,
		u"phone"_q,
		u"номер"_q,
		u"members"_q,
	},
}, [](SectionBuilder &builder) {
	BuildProfilesContent(builder);
});

const auto kSystemMeta = BuildHelper({
	.id = CaelestiaSystem::Id(),
	.parentId = CaelestiaHub::Id(),
	.title = &tr::lng_settings_advanced,
	.icon = &st::menuIconSettings,
	.customTitle = u"Система, бэкап и интеграция\nSystem, backup & integration"_q,
	.keywords = {
		u"system"_q,
		u"backup"_q,
		u"бэкап"_q,
		u"ipc"_q,
		u"hyprland"_q,
		u"dnd"_q,
		u"sound"_q,
		u"звук"_q,
		u"reset"_q,
		u"сброс"_q,
	},
}, [](SectionBuilder &builder) {
	BuildSystemContent(builder);
});

const auto kInnovationsMeta = BuildHelper({
	.id = CaelestiaInnovations::Id(),
	.parentId = CaelestiaHub::Id(),
	.title = &tr::lng_settings_experimental,
	.icon = &st::menuIconSearch,
	.customTitle = u"AI и Инновации\nAI & Innovations"_q,
	.keywords = {
		u"ai"_q,
		u"ollama"_q,
		u"e2ee"_q,
		u"шифрование"_q,
		u"decoy"_q,
		u"undo"_q,
		u"ducking"_q,
		u"split"_q,
		u"инновации"_q,
	},
}, [](SectionBuilder &builder) {
	BuildInnovationsContent(builder);
});

const auto kGhostMeta = BuildHelper({
	.id = CaelestiaGhost::Id(),
	.parentId = CaelestiaPrivacy::Id(),
	.title = &tr::lng_settings_section_privacy,
	.icon = &st::menuIconStealth,
	.customTitle = u"Режим призрака\nGhost mode"_q,
	.keywords = {
		u"ghost"_q,
		u"призрак"_q,
		u"ayugram"_q,
		u"read"_q,
		u"online"_q,
		u"typing"_q,
		u"невидимость"_q,
	},
}, [](SectionBuilder &builder) {
	BuildGhostContent(builder);
});

const auto kDeletedMeta = BuildHelper({
	.id = CaelestiaDeleted::Id(),
	.parentId = CaelestiaPrivacy::Id(),
	.title = &tr::lng_settings_section_privacy,
	.icon = &st::menuIconDelete,
	.customTitle = u"Удалённые сообщения и правки\nDeleted messages & edits"_q,
	.keywords = {
		u"deleted"_q,
		u"удалённые"_q,
		u"edits"_q,
		u"правки"_q,
		u"журнал"_q,
		u"история"_q,
	},
}, [](SectionBuilder &builder) {
	BuildDeletedContent(builder);
});

const auto kStreamerMeta = BuildHelper({
	.id = CaelestiaStreamer::Id(),
	.parentId = CaelestiaPrivacy::Id(),
	.title = &tr::lng_settings_section_privacy,
	.icon = &st::menuIconLock,
	.customTitle = u"Режим стримера\nStreamer mode"_q,
	.keywords = {
		u"streamer"_q,
		u"стример"_q,
		u"obs"_q,
		u"hyprland"_q,
		u"маскировка"_q,
	},
}, [](SectionBuilder &builder) {
	BuildStreamerContent(builder);
});

[[nodiscard]] std::vector<CaelestiaSectionSpec> CaelestiaSectionSpecs() {
	return {
		{
			.id = CaelestiaHub::Id(),
			.parentId = nullptr,
			.title = u"CaelestiaGram"_q,
			.subtitle = u"CaelestiaGram"_q,
			.itemSubtitle = u"CaelestiaGram"_q,
			.icon = &st::menuIconPalette,
			.depth = 0,
			.meta = &kHubMeta,
			.keywords = {
				u"caelestia"_q,
				u"caelestiagram"_q,
				u"md3"_q,
				u"material"_q,
			},
		},
		{
			.id = CaelestiaAppearance::Id(),
			.parentId = CaelestiaHub::Id(),
			.title = Loc(u"Внешний вид и тема"_q, u"Appearance & theme"_q),
			.subtitle = u"CaelestiaGram"_q,
			.itemSubtitle = Loc(u"Внешний вид и тема"_q, u"Appearance & theme"_q),
			.icon = &st::menuIconPalette,
			.depth = 1,
			.meta = &kAppearanceMeta,
			.keywords = {
				u"theme"_q,
				u"appearance"_q,
				u"внешний вид"_q,
				u"тема"_q,
				u"аватарки"_q,
				u"иконка"_q,
				u"прозрачность"_q,
				u"шрифт"_q,
				u"wide"_q,
				u"bubbles"_q,
				u"баблы"_q,
			},
		},
		{
			.id = CaelestiaNavigation::Id(),
			.parentId = CaelestiaHub::Id(),
			.title = Loc(u"Панель и навигация"_q, u"Panel & navigation"_q),
			.subtitle = u"CaelestiaGram"_q,
			.itemSubtitle = Loc(u"Панель и навигация"_q, u"Panel & navigation"_q),
			.icon = &st::menuIconShowInFolder,
			.depth = 1,
			.meta = &kNavigationMeta,
			.keywords = {
				u"bar"_q,
				u"navigation"_q,
				u"папки"_q,
				u"вкладки"_q,
				u"меню"_q,
				u"бар"_q,
				u"навигация"_q,
			},
		},
		{
			.id = CaelestiaPrivacy::Id(),
			.parentId = CaelestiaHub::Id(),
			.title = Loc(u"Приватность и защита"_q, u"Privacy & protection"_q),
			.subtitle = u"CaelestiaGram"_q,
			.itemSubtitle = Loc(u"Приватность и защита"_q, u"Privacy & protection"_q),
			.icon = &st::menuIconStealth,
			.depth = 1,
			.meta = &kPrivacyMeta,
			.keywords = {
				u"privacy"_q,
				u"ghost"_q,
				u"deleted"_q,
				u"streamer"_q,
				u"призрак"_q,
				u"приватность"_q,
				u"защита"_q,
				u"реклама"_q,
			},
		},
		{
			.id = CaelestiaGhost::Id(),
			.parentId = CaelestiaPrivacy::Id(),
			.title = Loc(u"Режим призрака"_q, u"Ghost mode"_q),
			.subtitle = Loc(u"Приватность и защита"_q, u"Privacy & protection"_q),
			.itemSubtitle = Loc(u"Приватность и защита > Режим призрака"_q, u"Privacy & protection > Ghost mode"_q),
			.icon = &st::menuIconStealth,
			.depth = 2,
			.meta = &kGhostMeta,
			.keywords = {
				u"ghost"_q,
				u"призрак"_q,
				u"ayugram"_q,
				u"read"_q,
				u"online"_q,
				u"typing"_q,
				u"невидимость"_q,
			},
		},
		{
			.id = CaelestiaDeleted::Id(),
			.parentId = CaelestiaPrivacy::Id(),
			.title = Loc(u"Удалённые сообщения и правки"_q, u"Deleted messages & edits"_q),
			.subtitle = Loc(u"Приватность и защита"_q, u"Privacy & protection"_q),
			.itemSubtitle = Loc(u"Приватность и защита > Удалённые сообщения и правки"_q, u"Privacy & protection > Deleted messages & edits"_q),
			.icon = &st::menuIconDelete,
			.depth = 2,
			.meta = &kDeletedMeta,
			.keywords = {
				u"deleted"_q,
				u"удалённые"_q,
				u"edits"_q,
				u"правки"_q,
				u"журнал"_q,
				u"история"_q,
			},
		},
		{
			.id = CaelestiaStreamer::Id(),
			.parentId = CaelestiaPrivacy::Id(),
			.title = Loc(u"Режим стримера"_q, u"Streamer mode"_q),
			.subtitle = Loc(u"Приватность и защита"_q, u"Privacy & protection"_q),
			.itemSubtitle = Loc(u"Приватность и защита > Режим стримера"_q, u"Privacy & protection > Streamer mode"_q),
			.icon = &st::menuIconLock,
			.depth = 2,
			.meta = &kStreamerMeta,
			.keywords = {
				u"streamer"_q,
				u"стример"_q,
				u"obs"_q,
				u"hyprland"_q,
				u"маскировка"_q,
			},
		},
		{
			.id = CaelestiaChats::Id(),
			.parentId = CaelestiaHub::Id(),
			.title = Loc(u"Чаты, ввод и меню"_q, u"Chats, input & menu"_q),
			.subtitle = u"CaelestiaGram"_q,
			.itemSubtitle = Loc(u"Чаты, ввод и меню"_q, u"Chats, input & menu"_q),
			.icon = &st::menuIconDiscussion,
			.depth = 1,
			.meta = &kChatsMeta,
			.keywords = {
				u"chats"_q,
				u"чаты"_q,
				u"ввод"_q,
				u"math"_q,
				u"snippets"_q,
				u"контекст"_q,
				u"меню"_q,
				u"клики"_q,
			},
		},
		{
			.id = CaelestiaMedia::Id(),
			.parentId = CaelestiaHub::Id(),
			.title = Loc(u"Медиа, стикеры и скорость"_q, u"Media, stickers & speed"_q),
			.subtitle = u"CaelestiaGram"_q,
			.itemSubtitle = Loc(u"Медиа, стикеры и скорость"_q, u"Media, stickers & speed"_q),
			.icon = &st::menuIconChannel,
			.depth = 1,
			.meta = &kMediaMeta,
			.keywords = {
				u"media"_q,
				u"boost"_q,
				u"stickers"_q,
				u"hd"_q,
				u"whisper"_q,
				u"стикеры"_q,
				u"видео"_q,
				u"скорость"_q,
			},
		},
		{
			.id = CaelestiaTranslate::Id(),
			.parentId = CaelestiaHub::Id(),
			.title = Loc(u"Перевод и текст"_q, u"Translation & text"_q),
			.subtitle = u"CaelestiaGram"_q,
			.itemSubtitle = Loc(u"Перевод и текст"_q, u"Translation & text"_q),
			.icon = &st::menuIconTranslate,
			.depth = 1,
			.meta = &kTranslateMeta,
			.keywords = {
				u"translate"_q,
				u"перевод"_q,
				u"google"_q,
				u"lingva"_q,
				u"deepl"_q,
				u"yandex"_q,
				u"zalgo"_q,
			},
		},
		{
			.id = CaelestiaProfiles::Id(),
			.parentId = CaelestiaHub::Id(),
			.title = Loc(u"Профили и информация"_q, u"Profiles & info"_q),
			.subtitle = u"CaelestiaGram"_q,
			.itemSubtitle = Loc(u"Профили и информация"_q, u"Profiles & info"_q),
			.icon = &st::menuIconInfo,
			.depth = 1,
			.meta = &kProfilesMeta,
			.keywords = {
				u"profile"_q,
				u"профиль"_q,
				u"id"_q,
				u"dc"_q,
				u"phone"_q,
				u"номер"_q,
				u"members"_q,
			},
		},
		{
			.id = CaelestiaSystem::Id(),
			.parentId = CaelestiaHub::Id(),
			.title = Loc(u"Система, бэкап и интеграция"_q, u"System, backup & integration"_q),
			.subtitle = u"CaelestiaGram"_q,
			.itemSubtitle = Loc(u"Система, бэкап и интеграция"_q, u"System, backup & integration"_q),
			.icon = &st::menuIconSettings,
			.depth = 1,
			.meta = &kSystemMeta,
			.keywords = {
				u"system"_q,
				u"backup"_q,
				u"бэкап"_q,
				u"ipc"_q,
				u"hyprland"_q,
				u"dnd"_q,
				u"accounts"_q,
				u"proxy"_q,
				u"аккаунты"_q,
				u"прокси"_q,
				u"sound"_q,
				u"звук"_q,
				u"reset"_q,
				u"сброс"_q,
			},
		},
		{
			.id = CaelestiaInnovations::Id(),
			.parentId = CaelestiaHub::Id(),
			.title = Loc(u"AI и Инновации"_q, u"AI & Innovations"_q),
			.subtitle = u"CaelestiaGram"_q,
			.itemSubtitle = Loc(u"AI и Инновации"_q, u"AI & Innovations"_q),
			.icon = &st::menuIconSearch,
			.depth = 1,
			.meta = &kInnovationsMeta,
			.keywords = {
				u"ai"_q,
				u"ollama"_q,
				u"e2ee"_q,
				u"шифрование"_q,
				u"decoy"_q,
				u"undo"_q,
				u"ducking"_q,
				u"split"_q,
				u"инновации"_q,
			},
		},
	};
}

[[nodiscard]] std::vector<CaelestiaIndexedEntry> BuildCaelestiaSearchIndex(
		not_null<::Main::Session*> session) {
	auto result = std::vector<CaelestiaIndexedEntry>();
	const auto specs = CaelestiaSectionSpecs();

	const auto finalizeItem = [](CaelestiaIndexedEntry item) {
		item.titleNorm = NormalizeSearchText(item.entry.title);
		item.titleTerms = TextUtilities::PrepareSearchWords(item.titleNorm);
		auto extraText = item.entry.keywords.join(u" "_q)
			+ u" "_q
			+ item.subtitle;
		const auto extraNorm = NormalizeSearchText(std::move(extraText));
		item.extraTerms = TextUtilities::PrepareSearchWords(extraNorm);
		item.combinedNorm = item.titleNorm + u" "_q + extraNorm;
		return item;
	};

	for (const auto &spec : specs) {
		if (spec.id != CaelestiaHub::Id()) {
			result.push_back(finalizeItem(CaelestiaIndexedEntry{
				.entry = SearchEntry{
					.title = spec.title,
					.keywords = spec.keywords,
					.section = spec.id,
					.icon = { spec.icon },
				},
				.subtitle = spec.subtitle,
				.fallbackIcon = spec.icon,
				.depth = spec.depth,
				.isSection = true,
			}));
		}

		auto rawEntries = spec.meta->index(session);
		auto sectionItems = std::vector<CaelestiaIndexedEntry>();
		auto titleToPos = base::flat_map<QString, int>();
		for (auto &entry : rawEntries) {
			const auto normTitle = NormalizeSearchText(entry.title.trimmed());
			const auto it = titleToPos.find(normTitle);
			if (it != titleToPos.end()) {
				auto &existing = sectionItems[it->second].entry;
				auto merged = existing.keywords;
				for (const auto &kw : entry.keywords) {
					if (!merged.contains(kw)) {
						merged.push_back(kw);
					}
				}
				const auto existingIsTitle = existing.id.endsWith(u"-title"_q)
					|| existing.id == u"caelestia/bar-folders"_q;
				const auto newIsTitle = entry.id.endsWith(u"-title"_q)
					|| entry.id == u"caelestia/bar-folders"_q;
				if (existingIsTitle && !newIsTitle) {
					entry.keywords = std::move(merged);
					sectionItems[it->second].entry = std::move(entry);
				} else {
					existing.keywords = std::move(merged);
				}
				continue;
			}
			titleToPos[normTitle] = int(sectionItems.size());
			sectionItems.push_back(CaelestiaIndexedEntry{
				.entry = std::move(entry),
				.subtitle = spec.itemSubtitle,
				.fallbackIcon = spec.icon,
				.depth = spec.depth + 1,
				.isSection = false,
			});
		}

		for (auto &item : sectionItems) {
			result.push_back(finalizeItem(std::move(item)));
		}
	}

	return result;
}

CaelestiaHub::CaelestiaHub(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section<CaelestiaHub>(parent, controller) {
	Caelestia::ThemeManager::Instance().setCaelestiaSettingsOpen(true);
	this->lifetime().add([] {
		Caelestia::ThemeManager::Instance().setCaelestiaSettingsOpen(false);
	});
	setupContent();
}

rpl::producer<QString> CaelestiaHub::title() {
	return rpl::single(u"CaelestiaGram"_q);
}

void CaelestiaHub::setInnerFocus() {
	if (_searchView) {
		_searchView->setInnerFocus();
	}
}

void CaelestiaHub::sectionSaveState(std::any &state) {
	if (_searchView) {
		_searchView->saveState(state);
	}
}

void CaelestiaHub::sectionRestoreState(const std::any &state) {
	if (_searchView) {
		_searchView->restoreState(state);
	}
}

base::weak_qptr<Ui::RpWidget> CaelestiaHub::createPinnedToTop(
		not_null<QWidget*> parent) {
	return _searchView
		? _searchView->createPinnedToTop(parent)
		: base::weak_qptr<Ui::RpWidget>();
}

void CaelestiaHub::setupContent() {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);

	_hubWrap = content->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			content,
			object_ptr<Ui::VerticalLayout>(content)));
	_resultsWrap = content->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			content,
			object_ptr<Ui::VerticalLayout>(content)));

	this->build(_hubWrap->entity(), kHubMeta.build);
	_hubWrap->toggle(true, anim::type::instant);
	_resultsWrap->toggle(false, anim::type::instant);

	_searchView = std::make_unique<CaelestiaSearchView>(
		this,
		_resultsWrap->entity(),
		BuildCaelestiaSearchIndex(&controller()->session()),
		false,
		[=](bool empty) {
			_hubWrap->toggle(empty, anim::type::instant);
			_resultsWrap->toggle(!empty, anim::type::instant);
		},
		[=](const CaelestiaIndexedEntry &indexed) {
			const auto targetId = indexed.entry.id;
			const auto targetSection = indexed.entry.section;
			if (targetSection == CaelestiaHub::Id()) {
				if (_searchView) {
					_searchView->clearQuery();
				}
				crl::on_main(this, [=, id = targetId] {
					if (!id.isEmpty()) {
						controller()->setHighlightControlId(id);
						showFinished();
					}
				});
			} else {
				if (!targetId.isEmpty()) {
					controller()->setHighlightControlId(targetId);
				}
				showOther(targetSection);
			}
		});

	rpl::merge(
		Caelestia::Config::Instance().changes(
		) | rpl::filter([](const QString &key) {
			return key == u"caelestia_language"_q;
		}) | rpl::to_empty,
		Lang::GetInstance().updated(
		) | rpl::filter([] {
			return Caelestia::UiLanguageMode() == 0;
		})
	) | rpl::on_next([=] {
		crl::on_main(this, [=] {
			_hubWrap->entity()->clear();
			this->build(_hubWrap->entity(), kHubMeta.build);
			if (_searchView) {
				_searchView->setEntries(
					BuildCaelestiaSearchIndex(&controller()->session()));
			}
			if (const auto w = width(); w > 0) {
				content->resizeToWidth(w);
			}
		});
	}, this->lifetime());

	rpl::merge(
		Caelestia::Config::Instance().changes(
		) | rpl::filter([](const QString &key) {
			return key == u"caelestia_language"_q;
		}) | rpl::to_empty,
		Lang::GetInstance().updated(
		) | rpl::filter([] {
			return Caelestia::UiLanguageMode() == 0;
		})
	) | rpl::on_next([=] {
		crl::on_main(this, [=] {
			if (_searchView) {
				_searchView->setEntries(
					BuildCaelestiaSearchIndex(&controller()->session()));
			}
			if (const auto w = this->width(); w > 0) {
				content->resizeToWidth(w);
			}
		});
	}, this->lifetime());

	Ui::ResizeFitChild(this, content);
}

CaelestiaSearch::CaelestiaSearch(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section<CaelestiaSearch>(parent, controller) {
	Caelestia::ThemeManager::Instance().setCaelestiaSettingsOpen(true);
	this->lifetime().add([] {
		Caelestia::ThemeManager::Instance().setCaelestiaSettingsOpen(false);
	});
	setupContent();
}

rpl::producer<QString> CaelestiaSearch::title() {
	return LocValue(u"Поиск по CaelestiaGram"_q, u"Search CaelestiaGram"_q);
}

void CaelestiaSearch::setInnerFocus() {
	if (_searchView) {
		_searchView->setInnerFocus();
	}
}

void CaelestiaSearch::sectionSaveState(std::any &state) {
	if (_searchView) {
		_searchView->saveState(state);
	}
}

void CaelestiaSearch::sectionRestoreState(const std::any &state) {
	if (_searchView) {
		_searchView->restoreState(state);
	}
}

base::weak_qptr<Ui::RpWidget> CaelestiaSearch::createPinnedToTop(
		not_null<QWidget*> parent) {
	return _searchView
		? _searchView->createPinnedToTop(parent)
		: base::weak_qptr<Ui::RpWidget>();
}

void CaelestiaSearch::setupContent() {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);

	_searchView = std::make_unique<CaelestiaSearchView>(
		this,
		content,
		BuildCaelestiaSearchIndex(&controller()->session()),
		true,
		nullptr,
		[=](const CaelestiaIndexedEntry &indexed) {
			if (!indexed.entry.id.isEmpty()) {
				controller()->setHighlightControlId(indexed.entry.id);
			}
			showOther(indexed.entry.section);
		});

	rpl::merge(
		Caelestia::Config::Instance().changes(
		) | rpl::filter([](const QString &key) {
			return key == u"caelestia_language"_q;
		}) | rpl::to_empty,
		Lang::GetInstance().updated(
		) | rpl::filter([] {
			return Caelestia::UiLanguageMode() == 0;
		})
	) | rpl::on_next([=] {
		crl::on_main(this, [=] {
			if (_searchView) {
				_searchView->setEntries(
					BuildCaelestiaSearchIndex(&controller()->session()));
			}
			if (const auto w = this->width(); w > 0) {
				content->resizeToWidth(w);
			}
		});
	}, this->lifetime());

	Ui::ResizeFitChild(this, content);
}

template <int Index>
CaelestiaSection<Index>::CaelestiaSection(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section<CaelestiaSection<Index>>(parent, controller) {
	Caelestia::ThemeManager::Instance().setCaelestiaSettingsOpen(true);
	this->lifetime().add([] {
		Caelestia::ThemeManager::Instance().setCaelestiaSettingsOpen(false);
	});
	setupContent();
}

template <int Index>
rpl::producer<QString> CaelestiaSection<Index>::title() {
	switch (Index) {
	case 1: return LocValue(u"Внешний вид и тема"_q, u"Appearance & theme"_q);
	case 2: return LocValue(u"Панель и навигация"_q, u"Panel & navigation"_q);
	case 3: return LocValue(u"Приватность и защита"_q, u"Privacy & protection"_q);
	case 4: return LocValue(u"Чаты, ввод и меню"_q, u"Chats, input & menu"_q);
	case 5: return LocValue(u"Медиа, стикеры и скорость"_q, u"Media, stickers & speed"_q);
	case 6: return LocValue(u"Перевод и текст"_q, u"Translation & text"_q);
	case 7: return LocValue(u"Профили и информация"_q, u"Profiles & info"_q);
	case 8: return LocValue(u"Система, бэкап и интеграция"_q, u"System, backup & integration"_q);
	case 9: return LocValue(u"AI и Инновации"_q, u"AI & Innovations"_q);
	case 10: return LocValue(u"Режим призрака"_q, u"Ghost mode"_q);
	case 11: return LocValue(u"Удалённые сообщения и правки"_q, u"Deleted messages & edits"_q);
	case 12: return LocValue(u"Режим стримера"_q, u"Streamer mode"_q);
	default: return rpl::single(u"CaelestiaGram"_q);
	}
}

template <int Index>
void CaelestiaSection<Index>::setupContent() {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	const auto &buildMethod = [&]() -> const SectionBuildMethod & {
		switch (Index) {
		case 1: return kAppearanceMeta.build;
		case 2: return kNavigationMeta.build;
		case 3: return kPrivacyMeta.build;
		case 4: return kChatsMeta.build;
		case 5: return kMediaMeta.build;
		case 6: return kTranslateMeta.build;
		case 7: return kProfilesMeta.build;
		case 8: return kSystemMeta.build;
		case 9: return kInnovationsMeta.build;
		case 10: return kGhostMeta.build;
		case 11: return kDeletedMeta.build;
		case 12: return kStreamerMeta.build;
		default: return kHubMeta.build;
		}
	}();
	this->build(content, buildMethod);
	rpl::merge(
		Caelestia::Config::Instance().changes(
		) | rpl::filter([](const QString &key) {
			return key == u"caelestia_language"_q;
		}) | rpl::to_empty,
		Lang::GetInstance().updated(
		) | rpl::filter([] {
			return Caelestia::UiLanguageMode() == 0;
		})
	) | rpl::on_next([=, build = buildMethod] {
		crl::on_main(this, [=] {
			content->clear();
			this->build(content, build);
			if (const auto w = this->width(); w > 0) {
				content->resizeToWidth(w);
			}
		});
	}, this->lifetime());

	Ui::ResizeFitChild(this, content);
}

} // namespace

Type CaelestiaId() { return CaelestiaHub::Id(); }
Type CaelestiaAppearanceId() { return CaelestiaAppearance::Id(); }
Type CaelestiaNavigationId() { return CaelestiaNavigation::Id(); }
Type CaelestiaPrivacyId() { return CaelestiaPrivacy::Id(); }
Type CaelestiaGhostId() { return CaelestiaGhost::Id(); }
Type CaelestiaDeletedId() { return CaelestiaDeleted::Id(); }
Type CaelestiaStreamerId() { return CaelestiaStreamer::Id(); }
Type CaelestiaChatsId() { return CaelestiaChats::Id(); }
Type CaelestiaMediaId() { return CaelestiaMedia::Id(); }
Type CaelestiaTranslateId() { return CaelestiaTranslate::Id(); }
Type CaelestiaProfilesId() { return CaelestiaProfiles::Id(); }
Type CaelestiaSystemId() { return CaelestiaSystem::Id(); }
Type CaelestiaInnovationsId() { return CaelestiaInnovations::Id(); }
Type CaelestiaSearchId() { return CaelestiaSearch::Id(); }

bool IsCaelestiaSection(Type type) {
	return type == CaelestiaId()
		|| type == CaelestiaSearchId()
		|| type == CaelestiaAppearanceId()
		|| type == CaelestiaNavigationId()
		|| type == CaelestiaPrivacyId()
		|| type == CaelestiaGhostId()
		|| type == CaelestiaDeletedId()
		|| type == CaelestiaStreamerId()
		|| type == CaelestiaChatsId()
		|| type == CaelestiaMediaId()
		|| type == CaelestiaTranslateId()
		|| type == CaelestiaProfilesId()
		|| type == CaelestiaSystemId()
		|| type == CaelestiaInnovationsId();
}

void ScheduleIdleWarmUp(not_null<Main::Session*> session) {
	static base::flat_set<const Main::Session*> sScheduled;
	const auto rawSession = session.get();
	if (!sScheduled.emplace(rawSession).second) {
		return;
	}
	session->lifetime().add([rawSession] {
		sScheduled.erase(rawSession);
	});

	struct WarmUpState {
		base::Timer timer;
		int phase = 0;
		int iconIndex = 0;
		int sectionIndex = 0;
	};
	const auto state = session->lifetime().make_state<WarmUpState>();

	state->timer.setCallback([=] {
		constexpr auto kBudgetMs = qint64(3);
		QElapsedTimer budget;
		budget.start();

		while (budget.elapsed() < kBudgetMs) {
			if (state->phase == 0) {
				(void)LoadCaelestiaBarConfig();
				(void)QFontDatabase::systemFont(QFontDatabase::FixedFont);
				(void)QFontMetricsF(st::normalFont->f).height();
				(void)QFontMetricsF(st::semiboldFont->f).height();
				(void)QFontMetricsF(st::settingsButton.style.font->f).height();
				(void)QFontMetricsF(st::boxTitle.style.font->f).height();
				state->phase = 1;
			} else if (state->phase == 1) {
				static const std::array<const style::icon*, 49> kWarmIcons = {{
					&st::menuIconSettings,
					&st::menuIconProfile,
					&st::menuIconPalette,
					&st::menuIconNotifications,
					&st::menuIconLock,
					&st::menuIconChatBubble,
					&st::menuIconShowInFolder,
					&st::menuIconManage,
					&st::menuIconUnmute,
					&st::menuIconPowerUsage,
					&st::menuIconTranslate,
					&st::menuIconTon,
					&st::menuIconShop,
					&st::menuIconGiftPremium,
					&st::menuIconFaq,
					&st::menuIconEmojiObjects,
					&st::menuIconDiscussion,
					&st::menuIconGroups,
					&st::menuIconChannel,
					&st::menuIconUserShow,
					&st::menuIconPhone,
					&st::menuIconSavedMessages,
					&st::menuIconStealth,
					&st::menuIconUserHide,
					&st::menuIconNightMode,
					&st::menuIconAddAccount,
					&st::menuIconEdit,
					&st::menuIconCopy,
					&st::menuIconSearch,
					&st::menuIconInfo,
					&st::menuIconDelete,
					&st::menuIconPin,
					&st::menuIconArchive,
					&st::menuIconShare,
					&st::menuIconSchedule,
					&st::menuIconRestore,
					&st::menuIconReply,
					&st::menuIconForward,
					&st::menuIconStickers,
					&st::menuIconDevices,
					&st::menuIconNetwork,
					&st::menuIconStorage,
					&st::menuIconExperimental,
					&st::menuIconFont,
					&st::menuIconCustomize,
					&st::menuIconStar,
					&st::menuIconQrCode,
					&st::menuIconLeaveAttention,
					&st::settingsIconInterfaceScale,
				}};
				if (state->iconIndex < int(kWarmIcons.size())) {
					(void)kWarmIcons[state->iconIndex]->width();
					++state->iconIndex;
				} else {
					state->phase = 2;
				}
			} else if (state->phase == 2) {
				if (WarmUpFontCatalogStep(32)) {
					state->phase = 3;
				} else {
					break;
				}
			} else if (state->phase == 3) {
				const auto &registry = Builder::SearchRegistry::Instance();
				if (state->sectionIndex < registry.sectionCount()) {
					registry.warmUpSectionIcon(state->sectionIndex);
					++state->sectionIndex;
				} else {
					state->phase = 4;
				}
			} else {
				return;
			}
		}

		if (state->phase < 4) {
			state->timer.callOnce(25);
		}
	});

	state->timer.callOnce(1200);
}

} // namespace Settings
