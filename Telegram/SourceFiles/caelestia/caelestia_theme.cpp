/*
This file is part of CaelestiaGram.
*/
#include "caelestia/caelestia_theme.h"

#include "caelestia/caelestia_config.h"
#include "core/application.h"
#include "platform/platform_specific.h"
#include "tray.h"
#include "ui/effects/animation_value.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/style/style_core.h"
#include "ui/style/style_core_palette.h"
#include "window/themes/window_theme.h"

#include <QtCore/QChildEvent>
#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QEvent>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>
#include <QtGui/QPixmap>
#include <QtGui/QRegion>
#include <QtWidgets/QWidget>
#include <crl/crl_async.h>
#include <rpl/event_stream.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <initializer_list>
#include <memory>

namespace Caelestia {
namespace {

constexpr auto kDebounceMs = crl::time(60);
constexpr auto kSaveConfigDebounceMs = crl::time(120);
constexpr auto kLiveSyncDeferMs = crl::time(32);
constexpr auto kAdaptiveApplyDeferMs = crl::time(30);

#ifdef Q_OS_LINUX
[[nodiscard]] QPainterPath ParseIconSvgPath(const QString &d) {
	QPainterPath path;
	const auto len = d.size();
	auto i = 0;
	const auto skipWs = [&] {
		while (i < len && (d[i].isSpace() || d[i] == QChar(','))) {
			++i;
		}
	};
	const auto readNumber = [&]() -> qreal {
		skipWs();
		const auto start = i;
		if (i < len && (d[i] == QChar('+') || d[i] == QChar('-'))) {
			++i;
		}
		while (i < len && (d[i].isDigit() || d[i] == QChar('.'))) {
			++i;
		}
		return d.mid(start, i - start).toDouble();
	};
	QChar cmd;
	while (i < len) {
		skipWs();
		if (i >= len) {
			break;
		}
		if (d[i].isLetter()) {
			cmd = d[i++];
		}
		switch (cmd.toLatin1()) {
		case 'M': {
			const auto x = readNumber();
			const auto y = readNumber();
			path.moveTo(x, y);
			cmd = QChar('L');
			break;
		}
		case 'L': {
			const auto x = readNumber();
			const auto y = readNumber();
			path.lineTo(x, y);
			break;
		}
		case 'C': {
			const auto x1 = readNumber();
			const auto y1 = readNumber();
			const auto x2 = readNumber();
			const auto y2 = readNumber();
			const auto x = readNumber();
			const auto y = readNumber();
			path.cubicTo(x1, y1, x2, y2, x, y);
			break;
		}
		case 'Z':
		case 'z':
			path.closeSubpath();
			break;
		default:
			++i;
			break;
		}
	}
	return path;
}

void UpdateDynamicAppIcon(QColor bodyColor, QColor primaryColor) {
	if (!bodyColor.isValid() || !primaryColor.isValid()) {
		return;
	}
	static QColor lastBody;
	static QColor lastPrimary;
	if (lastBody == bodyColor && lastPrimary == primaryColor) {
		return;
	}
	lastBody = bodyColor;
	lastPrimary = primaryColor;

	const auto dataDir = QStandardPaths::writableLocation(
		QStandardPaths::GenericDataLocation);
	if (dataDir.isEmpty()) {
		return;
	}
	const auto appsDir = dataDir + u"/icons/hicolor/256x256/apps"_q;
	const auto appIconPath = appsDir + u'/' + Platform::ApplicationIconName() + u".png"_q;
	const auto shortPath = appsDir + u"/caelestiagram.png"_q;

	static std::atomic<uint64> sIconGen{0};
	const auto gen = ++sIconGen;

	crl::async([bodyColor, primaryColor, appsDir, appIconPath, shortPath, gen] {
		if (gen != sIconGen.load()) {
			return;
		}
		struct LogoPaths {
			QPainterPath whiteBody;
			QPainterPath upperC;
			QPainterPath star1;
			QPainterPath star2;
			QPainterPath star3;
			QRectF bounds;
		};
		static const LogoPaths paths = [] {
			LogoPaths r;
			r.whiteBody = ParseIconSvgPath(
				u"M759.77 386.377 C768.178 384.176 777.088 387.2 782.42 394.063 C787.753 400.926 788.481 410.307 784.271 417.91 L644.796 669.818 C641.518 675.74 635.759 679.883 629.102 681.109 C622.445 682.336 615.589 680.517 610.415 676.153 L564.929 637.784 C541.402 617.95 509.79 610.605 479.929 618.036 C461.974 622.505 445.039 626.561 427.035 630.828 C407.561 635.453 392.413 650.751 387.979 670.269 C383.544 689.788 390.597 710.129 406.161 722.714 C454.862 762.07 517.671 779.531 579.697 770.957 C641.722 762.382 697.439 728.536 733.636 677.443 C738.939 669.959 749.145 667.885 756.948 672.706 C764.751 677.527 767.463 687.583 763.142 695.674 C724.072 768.834 655.678 821.88 575.098 841.521 C494.518 861.161 409.386 845.535 341.034 798.558 C283.539 759.043 236.908 722.615 168.1 711.1 C91.337 698.254 114.267 671.614 171.72 649.56 C259.324 615.932 340.474 598.472 428.425 577.474 C438.06 575.174 445.579 567.646 447.866 558.008 C450.154 548.37 446.821 538.266 439.247 531.881 L408.581 506.014 C403.722 501.916 401.552 495.451 402.954 489.251 C404.356 483.051 409.096 478.149 415.245 476.54 Z M683.513 435.333 L462.152 493.264 C458.228 494.291 455.203 497.419 454.309 501.376 C453.415 505.333 454.8 509.458 457.902 512.073 L510.213 556.175 C514.241 559.57 520.034 559.875 524.395 556.921 L688.302 445.894 C690.674 444.287 691.543 441.205 690.36 438.595 C689.177 435.985 686.285 434.608 683.513 435.333 Z M726.345 441.522 L547.561 568.42 C544.593 570.527 542.767 573.889 542.616 577.525 C542.464 581.161 544.005 584.663 546.787 587.009 L612.9 642.747 C615.384 644.841 618.675 645.713 621.87 645.124 C625.064 644.535 627.828 642.546 629.401 639.704 L734.896 449.168 C736.226 446.766 735.717 443.764 733.671 441.934 C731.624 440.104 728.583 439.933 726.345 441.522 Z"_q);
			r.upperC = ParseIconSvgPath(
				u"M343.617 580.453 C290.224 593.463 240.131 606.995 188.392 625.522 C184.814 626.803 183.613 622.791 185.052 620.489 C210.286 580.105 211.037 546.965 220.531 500.302 C239.838 405.404 305.027 326.297 394.485 289.208 C483.943 252.119 585.982 261.894 666.771 315.292 C674.043 320.097 676.312 329.737 671.947 337.281 C667.582 344.826 658.095 347.663 650.304 343.755 C586.286 311.641 510.858 311.666 446.862 343.825 C382.867 375.983 337.831 436.491 325.394 507.023 C320.373 535.5 331.474 550.277 343.756 573.377 C345.456 576.573 347.31 579.553 343.617 580.453 Z"_q);
			r.star1 = ParseIconSvgPath(
				u"M747.3 157.693 C753.193 198.279 775.517 221.658 814.27 227.83 C775.517 234.002 753.193 257.381 747.3 297.967 C741.407 257.381 719.083 234.002 680.33 227.83 C719.083 221.658 741.407 198.279 747.3 157.693 Z"_q);
			r.star2 = ParseIconSvgPath(
				u"M868.57 264.03 C872.154 288.12 885.729 301.997 909.295 305.66 C885.729 309.323 872.154 323.2 868.57 347.29 C864.986 323.2 851.411 309.323 827.845 305.66 C851.411 301.997 864.986 288.12 868.57 264.03 Z"_q);
			r.star3 = ParseIconSvgPath(
				u"M866.76 653.633 C869.388 671.176 879.343 681.282 896.625 683.95 C879.343 686.618 869.388 696.724 866.76 714.268 C864.132 696.724 854.177 686.618 836.895 683.95 C854.177 681.282 864.132 671.176 866.76 653.633 Z"_q);
			r.bounds = r.whiteBody.boundingRect()
				.united(r.upperC.boundingRect())
				.united(r.star1.boundingRect())
				.united(r.star2.boundingRect())
				.united(r.star3.boundingRect());
			return r;
		}();

		constexpr auto kSize = 256;
		QImage img(kSize, kSize, QImage::Format_ARGB32_Premultiplied);
		img.fill(Qt::transparent);

		QPainter p(&img);
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setRenderHint(QPainter::SmoothPixmapTransform, true);

		const auto maxDim = std::max(paths.bounds.width(), paths.bounds.height());
		const auto pad = float64(kSize) * 0.04;
		const auto scale = (maxDim > 0.)
			? ((float64(kSize) - 2.0 * pad) / maxDim)
			: 1.0;

		p.translate(float64(kSize) / 2.0, float64(kSize) / 2.0);
		p.scale(scale, scale);
		p.translate(-paths.bounds.center().x(), -paths.bounds.center().y());
		p.setPen(Qt::NoPen);
		p.setBrush(bodyColor);
		p.drawPath(paths.whiteBody);
		p.setBrush(primaryColor);
		p.drawPath(paths.upperC);
		p.drawPath(paths.star1);
		p.drawPath(paths.star2);
		p.drawPath(paths.star3);
		p.end();

		if (gen != sIconGen.load()) {
			return;
		}
		QDir().mkpath(appsDir);

		const auto saveTo = [&](const QString &path) {
			if (gen != sIconGen.load()) {
				return;
			}
			auto file = QSaveFile(path);
			if (file.open(QIODevice::WriteOnly)) {
				img.save(&file, "PNG");
				file.commit();
			}
		};

		saveTo(appIconPath);
		if (shortPath != appIconPath) {
			saveTo(shortPath);
		}
	});
}
#endif // Q_OS_LINUX

enum class ParseResult {
	Parsed,
	MissingFile,
	TransientError,
};

struct Md3Tokens {
	QColor surfaceContainerLowest;
	QColor surfaceDim;
	QColor surface;
	QColor surfaceBright;
	QColor surfaceContainerLow;
	QColor surfaceContainer;
	QColor surfaceContainerHigh;
	QColor surfaceContainerHighest;
	QColor onSurface;
	QColor onSurfaceVariant;
	QColor outline;
	QColor outlineVariant;
	QColor primary;
	QColor onPrimary;
	QColor primaryContainer;
	QColor onPrimaryContainer;
	QColor secondary;
	QColor onSecondary;
	QColor secondaryContainer;
	QColor onSecondaryContainer;
	QColor tertiary;
	QColor onTertiary;
	QColor tertiaryContainer;
	QColor onTertiaryContainer;
	QColor success;
	QColor onSuccess;
	QColor successContainer;
	QColor onSuccessContainer;
	QColor error;
	QColor onError;
	QColor errorContainer;
	QColor onErrorContainer;
	QColor inverseSurface;
	QColor inverseOnSurface;
	QColor scrim;
};

[[nodiscard]] Md3Tokens DarkFallbackTokens() {
	return {
		.surfaceContainerLowest = QColor(u"#000000"_q),
		.surfaceDim = QColor(u"#0a0f10"_q),
		.surface = QColor(u"#0a0f10"_q),
		.surfaceBright = QColor(u"#242e30"_q),
		.surfaceContainerLow = QColor(u"#0e1416"_q),
		.surfaceContainer = QColor(u"#141b1d"_q),
		.surfaceContainerHigh = QColor(u"#192123"_q),
		.surfaceContainerHighest = QColor(u"#1e272a"_q),
		.onSurface = QColor(u"#dde7ea"_q),
		.onSurfaceVariant = QColor(u"#a3adb0"_q),
		.outline = QColor(u"#6d777a"_q),
		.outlineVariant = QColor(u"#40494c"_q),
		.primary = QColor(u"#9ecedb"_q),
		.onPrimary = QColor(u"#104651"_q),
		.primaryContainer = QColor(u"#285964"_q),
		.onPrimaryContainer = QColor(u"#baebf9"_q),
		.secondary = QColor(u"#b2cbd2"_q),
		.onSecondary = QColor(u"#2d444a"_q),
		.secondaryContainer = QColor(u"#283f45"_q),
		.onSecondaryContainer = QColor(u"#abc3cb"_q),
		.tertiary = QColor(u"#d2e4ff"_q),
		.onTertiary = QColor(u"#395374"_q),
		.tertiaryContainer = QColor(u"#304b6b"_q),
		.onTertiaryContainer = QColor(u"#bbd6fe"_q),
		.success = QColor(u"#b5ccba"_q),
		.onSuccess = QColor(u"#213528"_q),
		.successContainer = QColor(u"#374b3e"_q),
		.onSuccessContainer = QColor(u"#d1e9d6"_q),
		.error = QColor(u"#fa746f"_q),
		.onError = QColor(u"#490006"_q),
		.errorContainer = QColor(u"#871f21"_q),
		.onErrorContainer = QColor(u"#ff9993"_q),
		.inverseSurface = QColor(u"#dde7ea"_q),
		.inverseOnSurface = QColor(u"#0e1416"_q),
		.scrim = QColor(u"#000000"_q),
	};
}

[[nodiscard]] Md3Tokens LightFallbackTokens() {
	return {
		.surfaceContainerLowest = QColor(u"#ffffff"_q),
		.surfaceDim = QColor(u"#d5dcde"_q),
		.surface = QColor(u"#f5fafb"_q),
		.surfaceBright = QColor(u"#f5fafb"_q),
		.surfaceContainerLow = QColor(u"#eff4f6"_q),
		.surfaceContainer = QColor(u"#e9eff1"_q),
		.surfaceContainerHigh = QColor(u"#e3e9eb"_q),
		.surfaceContainerHighest = QColor(u"#dde4e6"_q),
		.onSurface = QColor(u"#171c1e"_q),
		.onSurfaceVariant = QColor(u"#3f484b"_q),
		.outline = QColor(u"#6f797b"_q),
		.outlineVariant = QColor(u"#bfc8cb"_q),
		.primary = QColor(u"#285964"_q),
		.onPrimary = QColor(u"#ffffff"_q),
		.primaryContainer = QColor(u"#baebf9"_q),
		.onPrimaryContainer = QColor(u"#001f26"_q),
		.secondary = QColor(u"#4a6268"_q),
		.onSecondary = QColor(u"#ffffff"_q),
		.secondaryContainer = QColor(u"#cfe6ee"_q),
		.onSecondaryContainer = QColor(u"#0a1e24"_q),
		.tertiary = QColor(u"#475f7f"_q),
		.onTertiary = QColor(u"#ffffff"_q),
		.tertiaryContainer = QColor(u"#d2e4ff"_q),
		.onTertiaryContainer = QColor(u"#001c3a"_q),
		.success = QColor(u"#2d6a4f"_q),
		.onSuccess = QColor(u"#ffffff"_q),
		.successContainer = QColor(u"#b7e4c7"_q),
		.onSuccessContainer = QColor(u"#081c15"_q),
		.error = QColor(u"#ba1a1a"_q),
		.onError = QColor(u"#ffffff"_q),
		.errorContainer = QColor(u"#ffdad6"_q),
		.onErrorContainer = QColor(u"#410002"_q),
		.inverseSurface = QColor(u"#2c3133"_q),
		.inverseOnSurface = QColor(u"#edf2f4"_q),
		.scrim = QColor(u"#000000"_q),
	};
}

[[nodiscard]] bool IsDarkColor(const QColor &color) {
	const auto luma = 0.299 * color.redF()
		+ 0.587 * color.greenF()
		+ 0.114 * color.blueF();
	return luma < 0.5;
}

[[nodiscard]] QColor ParseHexColor(
		const QJsonObject &colours,
		QLatin1String key,
		const QColor &fallback) {
	const auto it = colours.constFind(key);
	if (it == colours.constEnd() || !it->isString()) {
		return fallback;
	}
	auto hex = it->toString().trimmed();
	if (hex.isEmpty()) {
		return fallback;
	}
	if (!hex.startsWith(QChar('#'))) {
		hex.prepend(QChar('#'));
	}
	const auto parsed = QColor(hex);
	return parsed.isValid() ? parsed : fallback;
}

[[nodiscard]] QColor WithAlpha(const QColor &color, int alpha) {
	auto copy = color;
	copy.setAlpha(std::clamp(alpha, 0, 255));
	return copy;
}

[[nodiscard]] QColor BlendColors(
		const QColor &base,
		const QColor &overlay,
		qreal ratio) {
	const auto t = std::clamp(ratio, 0.0, 1.0);
	const auto inv = 1.0 - t;
	return QColor::fromRgbF(
		base.redF() * inv + overlay.redF() * t,
		base.greenF() * inv + overlay.greenF() * t,
		base.blueF() * inv + overlay.blueF() * t,
		base.alphaF() * inv + overlay.alphaF() * t);
}

[[nodiscard]] QColor RefineNeutralSurface(const QColor &color, bool dark) {
	if (!dark || !color.isValid()) {
		return color;
	}
	const auto luma = std::clamp(
		0.2126 * color.redF() + 0.7152 * color.greenF() + 0.0722 * color.blueF(),
		0.0,
		1.0);
	const auto gray = QColor::fromRgbF(luma, luma, luma, color.alphaF());
	return BlendColors(color, gray, 0.42);
}

[[nodiscard]] qreal RelativeLuminance(const QColor &c) {
	const auto linearize = [](qreal v) {
		const auto clamped = std::clamp<qreal>(v, 0.0, 1.0);
		return (clamped <= 0.03928)
			? (clamped / 12.92)
			: std::pow((clamped + 0.055) / 1.055, 2.4);
	};
	return 0.2126 * linearize(c.redF())
		+ 0.7152 * linearize(c.greenF())
		+ 0.0722 * linearize(c.blueF());
}

[[nodiscard]] QColor CompositeOver(const QColor &fg, const QColor &bg) {
	const auto a = std::clamp<qreal>(fg.alphaF(), 0.0, 1.0);
	const auto inv = 1.0 - a;
	return QColor::fromRgbF(
		fg.redF() * a + bg.redF() * inv,
		fg.greenF() * a + bg.greenF() * inv,
		fg.blueF() * a + bg.blueF() * inv,
		1.0);
}

[[nodiscard]] qreal ContrastRatio(const QColor &a, const QColor &b) {
	const auto la = RelativeLuminance(a);
	const auto lb = RelativeLuminance(b);
	const auto hi = std::max(la, lb);
	const auto lo = std::min(la, lb);
	return (hi + 0.05) / (lo + 0.05);
}

[[nodiscard]] QColor BestContrastFg(
		const QColor &bg,
		std::initializer_list<QColor> candidates,
		qreal minRatio = 4.5) {
	for (const auto &c : candidates) {
		if (c.isValid() && ContrastRatio(c, bg) >= minRatio) {
			return c;
		}
	}
	auto best = QColor(u"#f4f2f7"_q);
	auto bestRatio = ContrastRatio(best, bg);
	const auto check = [&](const QColor &c) {
		if (!c.isValid()) {
			return;
		}
		const auto r = ContrastRatio(c, bg);
		if (r > bestRatio) {
			bestRatio = r;
			best = c;
		}
	};
	for (const auto &c : candidates) {
		check(c);
	}
	check(QColor(u"#141218"_q));
	return best;
}

[[nodiscard]] QColor EnsureContrastBg(
		const QColor &bg,
		const QColor &fg,
		qreal minRatio = 4.5) {
	const auto origAlpha = bg.alpha();
	const auto opaqueBg = QColor(bg.red(), bg.green(), bg.blue(), 255);
	if (ContrastRatio(opaqueBg, fg) >= minRatio) {
		return bg;
	}
	const auto target = IsDarkColor(fg)
		? QColor(u"#f8f8fb"_q)
		: QColor(u"#0a0a0d"_q);
	for (int step = 1; step <= 20; ++step) {
		const auto cand = BlendColors(opaqueBg, target, step * 0.05);
		if (ContrastRatio(cand, fg) >= minRatio) {
			return WithAlpha(cand, origAlpha);
		}
	}
	return WithAlpha(target, origAlpha);
}

[[nodiscard]] QString ResolveSchemePath() {
	auto stateHome = qEnvironmentVariable("XDG_STATE_HOME").trimmed();
	if (stateHome.isEmpty()) {
		stateHome = QDir::homePath() + u"/.local/state"_q;
	}
	return stateHome + u"/caelestia/scheme.json"_q;
}

[[nodiscard]] QString ResolveConfigPath() {
	return QDir::homePath()
		+ u"/.local/share/CaelestiaGram/caelestia_config.json"_q;
}

} // namespace

struct ThemeManager::Impl {
	explicit Impl(ThemeManager *owner)
	: reloadTimer([owner] {
		if (owner->liveSchemeSync()) {
			owner->reloadSchemeNow();
		}
	})
	, saveConfigTimer([this] {
		flushConfig();
	})
	, liveSyncTimer([owner, this] {
		if (liveSchemeSync) {
			owner->reloadSchemeNow();
		}
		scheme.force_assign(scheme.current());
		scheduleLayoutChange();
	})
	, adaptiveApplyTimer([this] {
		if (liveSchemeSync) {
			applyPalette();
		}
	}) {
	}

	Md3Tokens tokens = DarkFallbackTokens();
	rpl::variable<SchemeInfo> scheme = SchemeInfo{
		.name = u"caelestia"_q,
		.flavour = u"default"_q,
		.dark = true,
		.primary = tokens.primary,
		.surface = tokens.surface,
		.surfaceContainer = tokens.surfaceContainer,
		.loadedFromFile = false,
	};
	rpl::event_stream<> layoutChanges;

	bool liveSchemeSync = true;
	bool floatingPanels = true;
	bool cleanChatSurface = true;
	bool pillComposer = true;
	bool expressiveBubbles = true;
	bool expressiveMotion = true;
	bool pillDialogs = true;
	bool started = false;
	bool configLoaded = false;
	int caelestiaSettingsOpenCount = 0;
	int telegramSettingsOpenCount = 0;
	rpl::variable<bool> caelestiaSettingsOpen = false;
	rpl::variable<bool> telegramSettingsOpen = false;

	QString schemePath;
	QString watchedParentDir;
	QFileSystemWatcher watcher;
	base::Timer reloadTimer;
	mutable base::Timer saveConfigTimer;
	base::Timer liveSyncTimer;
	base::Timer adaptiveApplyTimer;
	mutable bool saveConfigPending = false;
	bool layoutChangePending = false;
	int parseRetries = 0;
	QByteArray lastSchemeBytes;
	QDateTime lastSchemeMtime;
	qint64 lastSchemeSize = -1;
	std::optional<bool> lastSchemeMissing;
	bool schemeBytesChanged = true;
	std::optional<QColor> adaptiveAccentOverride;
	mutable bool applyingPalette = false;
	mutable bool reapplyPending = false;
	mutable bool hasAppliedPalette = false;
	mutable QByteArray cachedPaletteKey;
	mutable std::unique_ptr<style::palette> cachedPalette;
	mutable QColor appliedSurface;
	mutable QColor appliedPrimary;
	mutable bool appliedDark = true;
	rpl::lifetime lifetime;

	void loadConfig();
	void saveConfig() const;
	void scheduleSaveConfig() const;
	void flushConfig() const;
	void scheduleLayoutChange();
	void ensureWatcherPaths(bool reattachFile = false);
	ParseResult parseSchemeFile();
	[[nodiscard]] Md3Tokens effectiveTokens() const;
	void applyPalette() const;
};

void ThemeManager::Impl::loadConfig() {
	configLoaded = true;
	QFile file(ResolveConfigPath());
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	const auto doc = QJsonDocument::fromJson(file.readAll());
	if (!doc.isObject()) {
		return;
	}
	const auto obj = doc.object();
	const auto readBool = [&](QLatin1String key, bool &target) {
		const auto it = obj.constFind(key);
		if (it != obj.constEnd() && it->isBool()) {
			target = it->toBool();
		}
	};
	readBool(QLatin1String("liveSchemeSync"), liveSchemeSync);
	readBool(QLatin1String("floatingPanels"), floatingPanels);
	readBool(QLatin1String("cleanChatSurface"), cleanChatSurface);
	readBool(QLatin1String("pillComposer"), pillComposer);
	readBool(QLatin1String("expressiveBubbles"), expressiveBubbles);
	readBool(QLatin1String("expressiveMotion"), expressiveMotion);
	readBool(QLatin1String("pillDialogs"), pillDialogs);
}

void ThemeManager::Impl::saveConfig() const {
	const auto path = ResolveConfigPath();
	QDir().mkpath(QFileInfo(path).absolutePath());
	QJsonObject obj;
	{
		QFile existing(path);
		if (existing.open(QIODevice::ReadOnly)) {
			const auto doc = QJsonDocument::fromJson(existing.readAll());
			if (doc.isObject()) {
				obj = doc.object();
			}
		}
	}
	obj.insert(QLatin1String("liveSchemeSync"), liveSchemeSync);
	obj.insert(QLatin1String("floatingPanels"), floatingPanels);
	obj.insert(QLatin1String("cleanChatSurface"), cleanChatSurface);
	obj.insert(QLatin1String("pillComposer"), pillComposer);
	obj.insert(QLatin1String("expressiveBubbles"), expressiveBubbles);
	obj.insert(QLatin1String("expressiveMotion"), expressiveMotion);
	obj.insert(QLatin1String("pillDialogs"), pillDialogs);
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly)) {
		return;
	}
	file.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
	file.commit();
}

void ThemeManager::Impl::scheduleSaveConfig() const {
	saveConfigPending = true;
	saveConfigTimer.callOnce(kSaveConfigDebounceMs);
}

void ThemeManager::Impl::flushConfig() const {
	saveConfigTimer.cancel();
	if (!saveConfigPending) {
		return;
	}
	saveConfigPending = false;
	saveConfig();
}

void ThemeManager::Impl::scheduleLayoutChange() {
	if (layoutChangePending) {
		return;
	}
	layoutChangePending = true;
	InvokeQueued(&watcher, [this] {
		layoutChangePending = false;
		layoutChanges.fire({});
	});
}

void ThemeManager::Impl::ensureWatcherPaths(bool reattachFile) {
	if (schemePath.isEmpty()) {
		return;
	}
	const auto dirPath = QFileInfo(schemePath).absolutePath();
	if (QFileInfo::exists(dirPath)) {
		if (!watchedParentDir.isEmpty()) {
			if (watchedParentDir != dirPath
				&& watcher.directories().contains(watchedParentDir)) {
				watcher.removePath(watchedParentDir);
			}
			watchedParentDir.clear();
		}
		if (!watcher.directories().contains(dirPath)) {
			watcher.addPath(dirPath);
		}
		if (QFileInfo::exists(schemePath)) {
			if (reattachFile && watcher.files().contains(schemePath)) {
				watcher.removePath(schemePath);
			}
			if (!watcher.files().contains(schemePath)) {
				watcher.addPath(schemePath);
			}
		}
	} else {
		auto probe = QDir(dirPath);
		while (!probe.exists()) {
			const auto current = probe.absolutePath();
			if (!probe.cdUp() || probe.absolutePath() == current) {
				break;
			}
		}
		const auto ancestor = probe.exists()
			? probe.absolutePath()
			: QString();
		if (!ancestor.isEmpty() && watchedParentDir != ancestor) {
			if (!watchedParentDir.isEmpty()
				&& watcher.directories().contains(watchedParentDir)) {
				watcher.removePath(watchedParentDir);
			}
			watchedParentDir = ancestor;
			if (!watcher.directories().contains(ancestor)) {
				watcher.addPath(ancestor);
			}
		}
	}
}

ParseResult ThemeManager::Impl::parseSchemeFile() {
	const auto info = QFileInfo(schemePath);
	if (!info.exists()) {
		parseRetries = 0;
		schemeBytesChanged = (lastSchemeMissing != true);
		lastSchemeMissing = true;
		lastSchemeBytes.clear();
		lastSchemeMtime = {};
		lastSchemeSize = -1;
		if (!schemeBytesChanged) {
			return ParseResult::MissingFile;
		}
		tokens = DarkFallbackTokens();
		scheme = SchemeInfo{
			.name = u"caelestia"_q,
			.flavour = u"default"_q,
			.dark = true,
			.primary = tokens.primary,
			.surface = tokens.surface,
			.surfaceContainer = tokens.surfaceContainer,
			.loadedFromFile = false,
		};
		return ParseResult::MissingFile;
	}

	if (lastSchemeMissing == false
		&& info.lastModified() == lastSchemeMtime
		&& info.size() == lastSchemeSize) {
		parseRetries = 0;
		schemeBytesChanged = false;
		return ParseResult::Parsed;
	}

	QFile file(schemePath);
	if (!file.open(QIODevice::ReadOnly)) {
		return ParseResult::TransientError;
	}

	const auto rawBytes = file.readAll();
	if (lastSchemeMissing == false && rawBytes == lastSchemeBytes) {
		parseRetries = 0;
		lastSchemeMtime = info.lastModified();
		lastSchemeSize = info.size();
		schemeBytesChanged = false;
		return ParseResult::Parsed;
	}

	const auto doc = QJsonDocument::fromJson(rawBytes);
	if (!doc.isObject()) {
		return ParseResult::TransientError;
	}
	parseRetries = 0;
	lastSchemeMissing = false;
	lastSchemeBytes = rawBytes;
	lastSchemeMtime = info.lastModified();
	lastSchemeSize = info.size();
	schemeBytesChanged = true;

	const auto root = doc.object();
	const auto mode = root.value(QLatin1String("mode"))
		.toString(u"dark"_q)
		.trimmed();
	const auto dark = (mode.compare(u"light"_q, Qt::CaseInsensitive) != 0);
	const auto base = dark ? DarkFallbackTokens() : LightFallbackTokens();
	const auto colours = root.value(QLatin1String("colours")).toObject();

	Md3Tokens parsed = base;
	parsed.surfaceContainerLowest = ParseHexColor(
		colours, QLatin1String("surfaceContainerLowest"), base.surfaceContainerLowest);
	parsed.surfaceDim = ParseHexColor(
		colours, QLatin1String("surfaceDim"), base.surfaceDim);
	parsed.surface = ParseHexColor(
		colours, QLatin1String("surface"), base.surface);
	parsed.surfaceBright = ParseHexColor(
		colours, QLatin1String("surfaceBright"), base.surfaceBright);
	parsed.surfaceContainerLow = ParseHexColor(
		colours, QLatin1String("surfaceContainerLow"), base.surfaceContainerLow);
	parsed.surfaceContainer = ParseHexColor(
		colours, QLatin1String("surfaceContainer"), base.surfaceContainer);
	parsed.surfaceContainerHigh = ParseHexColor(
		colours, QLatin1String("surfaceContainerHigh"), base.surfaceContainerHigh);
	parsed.surfaceContainerHighest = ParseHexColor(
		colours, QLatin1String("surfaceContainerHighest"), base.surfaceContainerHighest);
	parsed.onSurface = ParseHexColor(
		colours, QLatin1String("onSurface"), base.onSurface);
	parsed.onSurfaceVariant = ParseHexColor(
		colours, QLatin1String("onSurfaceVariant"), base.onSurfaceVariant);
	parsed.outline = ParseHexColor(
		colours, QLatin1String("outline"), base.outline);
	parsed.outlineVariant = ParseHexColor(
		colours, QLatin1String("outlineVariant"), base.outlineVariant);
	parsed.primary = ParseHexColor(
		colours, QLatin1String("primary"), base.primary);
	parsed.onPrimary = ParseHexColor(
		colours, QLatin1String("onPrimary"), base.onPrimary);
	parsed.primaryContainer = ParseHexColor(
		colours, QLatin1String("primaryContainer"), base.primaryContainer);
	parsed.onPrimaryContainer = ParseHexColor(
		colours, QLatin1String("onPrimaryContainer"), base.onPrimaryContainer);
	parsed.secondary = ParseHexColor(
		colours, QLatin1String("secondary"), base.secondary);
	parsed.onSecondary = ParseHexColor(
		colours, QLatin1String("onSecondary"), base.onSecondary);
	parsed.secondaryContainer = ParseHexColor(
		colours, QLatin1String("secondaryContainer"), base.secondaryContainer);
	parsed.onSecondaryContainer = ParseHexColor(
		colours, QLatin1String("onSecondaryContainer"), base.onSecondaryContainer);
	parsed.tertiary = ParseHexColor(
		colours, QLatin1String("tertiary"), base.tertiary);
	parsed.onTertiary = ParseHexColor(
		colours, QLatin1String("onTertiary"), base.onTertiary);
	parsed.tertiaryContainer = ParseHexColor(
		colours, QLatin1String("tertiaryContainer"), base.tertiaryContainer);
	parsed.onTertiaryContainer = ParseHexColor(
		colours, QLatin1String("onTertiaryContainer"), base.onTertiaryContainer);
	parsed.success = ParseHexColor(
		colours, QLatin1String("success"), base.success);
	parsed.onSuccess = ParseHexColor(
		colours, QLatin1String("onSuccess"), base.onSuccess);
	parsed.successContainer = ParseHexColor(
		colours, QLatin1String("successContainer"), base.successContainer);
	parsed.onSuccessContainer = ParseHexColor(
		colours, QLatin1String("onSuccessContainer"), base.onSuccessContainer);
	parsed.error = ParseHexColor(
		colours, QLatin1String("error"), base.error);
	parsed.onError = ParseHexColor(
		colours, QLatin1String("onError"), base.onError);
	parsed.errorContainer = ParseHexColor(
		colours, QLatin1String("errorContainer"), base.errorContainer);
	parsed.onErrorContainer = ParseHexColor(
		colours, QLatin1String("onErrorContainer"), base.onErrorContainer);
	parsed.inverseSurface = ParseHexColor(
		colours, QLatin1String("inverseSurface"), base.inverseSurface);
	parsed.inverseOnSurface = ParseHexColor(
		colours, QLatin1String("inverseOnSurface"), base.inverseOnSurface);
	parsed.scrim = ParseHexColor(
		colours, QLatin1String("scrim"), base.scrim);

	auto name = root.value(QLatin1String("name"))
		.toString(u"caelestia"_q)
		.trimmed();
	if (name.isEmpty()) {
		name = u"caelestia"_q;
	}
	auto flavour = root.value(QLatin1String("flavour"))
		.toString(u"default"_q)
		.trimmed();
	if (flavour.isEmpty()) {
		flavour = u"default"_q;
	}

	tokens = parsed;
	scheme = SchemeInfo{
		.name = std::move(name),
		.flavour = std::move(flavour),
		.dark = dark,
		.primary = tokens.primary,
		.surface = tokens.surface,
		.surfaceContainer = tokens.surfaceContainer,
		.loadedFromFile = true,
	};
	return ParseResult::Parsed;
}

Md3Tokens ThemeManager::Impl::effectiveTokens() const {
	Md3Tokens t = tokens;
	if (!adaptiveAccentOverride || !adaptiveAccentOverride->isValid()) {
		return t;
	}
	const auto dark = scheme.current().dark;
	const auto seed = *adaptiveAccentOverride;
	const auto accent = dark
		? (IsDarkColor(seed)
			? BlendColors(seed, QColor(255, 255, 255), 0.40)
			: seed)
		: (IsDarkColor(seed)
			? seed
			: BlendColors(seed, QColor(0, 0, 0), 0.35));
	t.primary = BlendColors(t.primary, accent, 0.75);
	t.primaryContainer = BlendColors(
		t.primaryContainer,
		dark
			? BlendColors(accent, t.surfaceContainer, 0.60)
			: BlendColors(accent, t.surface, 0.72),
		0.80);
	t.onPrimaryContainer = BestContrastFg(
		t.primaryContainer,
		{ t.onPrimaryContainer, t.onSurface, t.surface },
		4.5);
	t.secondaryContainer = BlendColors(
		t.secondaryContainer,
		dark
			? BlendColors(accent, t.surfaceContainerHigh, 0.72)
			: BlendColors(accent, t.surfaceContainerLow, 0.78),
		0.75);
	return t;
}

void ThemeManager::Impl::applyPalette() const {
	applyingPalette = true;
	const auto guard = gsl::finally([&] { applyingPalette = false; });
	const auto dark = scheme.current().dark;
	Md3Tokens t = effectiveTokens();
	if (dark) {
		t.surface = RefineNeutralSurface(t.surface, true);
		t.surfaceDim = RefineNeutralSurface(t.surfaceDim, true);
		t.surfaceContainerLow = RefineNeutralSurface(t.surfaceContainerLow, true);
		t.surfaceContainer = RefineNeutralSurface(t.surfaceContainer, true);
		t.surfaceContainerHigh = RefineNeutralSurface(t.surfaceContainerHigh, true);
		t.surfaceContainerHighest = RefineNeutralSurface(t.surfaceContainerHighest, true);
		t.surfaceBright = RefineNeutralSurface(t.surfaceBright, true);
	}
	const auto adaptiveRgba = (adaptiveAccentOverride && adaptiveAccentOverride->isValid())
		? adaptiveAccentOverride->rgba()
		: QRgb(0);
	const auto key = QByteArray::number(int(dark))
		+ '|' + QByteArray::number(int(scheme.current().loadedFromFile))
		+ '|' + QByteArray::number(int(expressiveBubbles))
		+ '|' + QByteArray::number(quint32(adaptiveRgba), 16)
		+ '|' + QByteArray::number(quint32(t.surface.rgba()), 16)
		+ '|' + QByteArray::number(quint32(t.primary.rgba()), 16)
		+ '|' + lastSchemeBytes;
	if (cachedPalette && cachedPaletteKey == key) {
		if (hasAppliedPalette
			&& st::windowBg->c == t.surface
			&& st::windowBgActive->c == t.primary
			&& Window::Theme::IsNightMode() == dark) {
			return;
		}
		Window::Theme::SetNightModeValue(dark);
		style::main_palette::apply(*cachedPalette);
		if (const auto background = Window::Theme::Background()) {
			background->saveAdjustableColors();
		}
		style::NotifyPaletteChanged();
		hasAppliedPalette = true;
		appliedSurface = t.surface;
		appliedPrimary = t.primary;
		appliedDark = dark;
#ifdef Q_OS_LINUX
		UpdateDynamicAppIcon(t.onSurface, t.primary);
#endif // Q_OS_LINUX
		if (Core::IsAppLaunched()) {
			Core::App().tray().updateIconCounters();
		}
		return;
	}
	const auto set = [](style::palette &pal, QLatin1String name, const QColor &c) {
		pal.setColor(name, c);
	};

	const auto mutedBadgeBg = dark
		? BlendColors(t.onSurfaceVariant, t.outline, 0.35)
		: BlendColors(t.outline, t.onSurfaceVariant, 0.30);

	const auto modalBg = dark
		? t.surface
		: BlendColors(QColor(u"#101416"_q), t.primary, 0.08);
	const auto modalContainer = dark
		? t.surfaceContainer
		: BlendColors(QColor(u"#181e20"_q), t.primary, 0.10);
	const auto modalContainerHigh = dark
		? t.surfaceContainerHigh
		: BlendColors(QColor(u"#20282b"_q), t.primary, 0.12);
	const auto modalContainerHighest = dark
		? t.surfaceContainerHighest
		: BlendColors(QColor(u"#2a3337"_q), t.primary, 0.14);
	const auto modalFg = dark ? t.onSurface : QColor(u"#e8eff1"_q);
	const auto modalSubFg = dark ? t.onSurfaceVariant : QColor(u"#a8b4b8"_q);
	const auto modalAccent = dark
		? t.primary
		: BlendColors(t.primary, QColor(255, 255, 255), 0.55);
	const auto modalTertiary = dark
		? t.tertiary
		: BlendColors(t.tertiary, QColor(255, 255, 255), 0.45);
	const auto modalSuccess = dark
		? t.success
		: BlendColors(t.success, QColor(255, 255, 255), 0.45);
	const auto modalError = dark
		? t.error
		: BlendColors(t.error, QColor(255, 255, 255), 0.45);

	const auto harmonize = [&](const QColor &base, qreal ratio = 0.20) {
		return BlendColors(base, t.primary, ratio);
	};

	const auto peer1Name = t.error;
	const auto peer2Name = t.success;
	const auto peer3Name = harmonize(
		dark ? QColor(u"#e5b95c"_q) : QColor(u"#b07800"_q),
		0.18);
	const auto peer4Name = t.primary;
	const auto peer5Name = t.tertiary;
	const auto peer6Name = BlendColors(t.error, t.tertiary, 0.50);
	const auto peer7Name = t.secondary;
	const auto peer8Name = harmonize(
		dark ? QColor(u"#f09356"_q) : QColor(u"#bf5717"_q),
		0.18);

	const auto whiteFg = QColor(255, 255, 255);
	const auto peer1Bg = harmonize(QColor(u"#c8564e"_q), 0.15);
	const auto peer2Bg = harmonize(QColor(u"#4b9d50"_q), 0.15);
	const auto peer3Bg = harmonize(QColor(u"#b88a32"_q), 0.15);
	const auto peer4Bg = EnsureContrastBg(
		BlendColors(
			t.primary,
			t.primaryContainer,
			dark ? 0.55 : 0.25),
		whiteFg,
		4.5);
	const auto peer5Bg = harmonize(QColor(u"#7b62c4"_q), 0.18);
	const auto peer6Bg = harmonize(QColor(u"#bd547b"_q), 0.15);
	const auto peer7Bg = harmonize(QColor(u"#2f8fa1"_q), 0.22);
	const auto peer8Bg = harmonize(QColor(u"#c86e34"_q), 0.15);
	const auto archiveBg = dark
		? BlendColors(t.outline, t.surfaceContainerHighest, 0.25)
		: t.outline;
	const auto bg2Shift = [](const QColor &c) {
		return BlendColors(c, QColor(0, 0, 0), 0.14);
	};

	const auto file1Bg = EnsureContrastBg(t.primary, whiteFg, 4.5);
	const auto file2Bg = EnsureContrastBg(t.success, whiteFg, 4.5);
	const auto file3Bg = EnsureContrastBg(t.error, whiteFg, 4.5);
	const auto file4Bg = EnsureContrastBg(t.tertiary, whiteFg, 4.5);
	const auto fileDark = [&](const QColor &c) {
		return BlendColors(c, QColor(0, 0, 0), dark ? 0.12 : 0.14);
	};
	const auto fileOver = [&](const QColor &c) {
		return BlendColors(c, QColor(0, 0, 0), dark ? 0.20 : 0.22);
	};
	const auto fileSelected = [&](const QColor &c) {
		return BlendColors(c, t.primaryContainer, 0.25);
	};

	style::palette p;

	// Window & basic surfaces
	set(p, QLatin1String("windowBg"), t.surface);
	set(p, QLatin1String("windowFg"), t.onSurface);
	set(p, QLatin1String("windowBgOver"), t.surfaceContainerHigh);
	set(p, QLatin1String("windowBgRipple"), t.surfaceContainerHighest);
	set(p, QLatin1String("windowFgOver"), t.onSurface);
	set(p, QLatin1String("windowSubTextFg"), t.onSurfaceVariant);
	set(p, QLatin1String("windowSubTextFgOver"), t.onSurface);
	set(p, QLatin1String("windowBoldFg"), t.onSurface);
	set(p, QLatin1String("windowBoldFgOver"), t.onSurface);
	set(p, QLatin1String("windowBgActive"), t.primary);
	set(p, QLatin1String("windowFgActive"), t.onPrimary);
	set(p, QLatin1String("windowActiveTextFg"), t.primary);
	set(p, QLatin1String("windowShadowFg"), QColor(0, 0, 0));
	set(p, QLatin1String("windowShadowFgFallback"), t.surfaceContainerLow);
	set(p, QLatin1String("shadowFg"), WithAlpha(QColor(0, 0, 0), dark ? 48 : 24));
	set(p, QLatin1String("slideFadeOutBg"), WithAlpha(QColor(0, 0, 0), 60));
	set(p, QLatin1String("slideFadeOutShadowFg"), QColor(0, 0, 0));
	set(p, QLatin1String("imageBg"), QColor(0, 0, 0));
	set(p, QLatin1String("imageBgTransparent"), t.surfaceContainer);
	set(p, QLatin1String("layerBg"), WithAlpha(t.scrim, 128));
	set(p, QLatin1String("radialFg"), QColor(255, 255, 255));
	set(p, QLatin1String("radialBg"), WithAlpha(QColor(0, 0, 0), 96));

	// Boxes, tooltips, toasts, contacts
	set(p, QLatin1String("boxBg"), t.surfaceContainerLow);
	set(p, QLatin1String("boxTextFg"), t.onSurface);
	set(p, QLatin1String("boxTextFgGood"), t.success);
	set(p, QLatin1String("boxTextFgError"), t.error);
	set(p, QLatin1String("boxTitleFg"), t.onSurface);
	set(p, QLatin1String("boxSearchBg"), t.surfaceContainerHigh);
	set(p, QLatin1String("boxTitleAdditionalFg"), t.onSurfaceVariant);
	set(p, QLatin1String("boxTitleCloseFg"), t.onSurfaceVariant);
	set(p, QLatin1String("boxTitleCloseFgOver"), t.onSurface);
	set(p, QLatin1String("boxDividerBg"), t.surfaceContainerLow);
	set(p, QLatin1String("boxDividerFg"), QColor(Qt::transparent));
	set(p, QLatin1String("paymentsTipActive"), t.success);
	set(p, QLatin1String("membersAboutLimitFg"), t.onSurfaceVariant);
	set(p, QLatin1String("contactsBg"), t.surfaceContainerLow);
	set(p, QLatin1String("contactsBgOver"), t.surfaceContainerHigh);
	set(p, QLatin1String("contactsNameFg"), t.onSurface);
	set(p, QLatin1String("contactsStatusFg"), t.onSurfaceVariant);
	set(p, QLatin1String("contactsStatusFgOver"), t.onSurface);
	set(p, QLatin1String("contactsStatusFgOnline"), t.primary);
	set(p, QLatin1String("photoCropFadeBg"), WithAlpha(t.scrim, 128));
	set(p, QLatin1String("photoCropPointFg"), WithAlpha(QColor(255, 255, 255), 140));
	set(p, QLatin1String("callArrowFg"), t.success);
	set(p, QLatin1String("callArrowMissedFg"), t.error);
	set(p, QLatin1String("introBg"), t.surface);
	set(p, QLatin1String("introTitleFg"), t.onSurface);
	set(p, QLatin1String("introDescriptionFg"), t.onSurfaceVariant);
	set(p, QLatin1String("introCoverTopBg"), t.primaryContainer);
	set(p, QLatin1String("introCoverBottomBg"), t.primary);
	set(p, QLatin1String("introCoverIconsFg"), WithAlpha(t.onPrimaryContainer, 90));
	set(p, QLatin1String("introCoverPlaneTrace"), WithAlpha(t.onPrimaryContainer, 105));
	set(p, QLatin1String("introCoverPlaneInner"), t.surfaceContainerHigh);
	set(p, QLatin1String("introCoverPlaneOuter"), t.surfaceContainer);
	set(p, QLatin1String("introCoverPlaneTop"), t.onPrimary);
	set(p, QLatin1String("tooltipBg"), t.surfaceContainerHighest);
	set(p, QLatin1String("tooltipFg"), t.onSurface);
	set(p, QLatin1String("tooltipBorderFg"), t.outlineVariant);
	set(p, QLatin1String("toastBg"), WithAlpha(t.inverseSurface, 235));
	set(p, QLatin1String("toastFg"), t.inverseOnSurface);
	set(p, QLatin1String("notificationBg"), t.surfaceContainerHigh);
	set(p, QLatin1String("searchedBarBg"), t.surfaceContainer);
	set(p, QLatin1String("searchedBarFg"), t.primary);
	const auto searchMatchBg = WithAlpha(t.primaryContainer, 180);
	const auto searchMatchComposite = CompositeOver(searchMatchBg, t.surface);
	set(p, QLatin1String("searchedTextMatchBg"), searchMatchBg);
	set(p, QLatin1String("searchedTextMatchFg"), BestContrastFg(
		searchMatchComposite,
		{ t.onPrimaryContainer, t.onSurface, t.surface },
		4.5));
	set(p, QLatin1String("searchedTextCurrentMatchBg"), t.primary);
	set(p, QLatin1String("searchedTextCurrentMatchFg"), t.onPrimary);

	// Titlebar
	set(p, QLatin1String("titleBg"), t.surfaceContainerLow);
	set(p, QLatin1String("titleBgActive"), t.surfaceContainerLow);
	set(p, QLatin1String("titleShadow"), WithAlpha(t.outlineVariant, 60));
	set(p, QLatin1String("titleFg"), t.onSurfaceVariant);
	set(p, QLatin1String("titleFgActive"), t.onSurface);
	set(p, QLatin1String("titleButtonBg"), t.surfaceContainerLow);
	set(p, QLatin1String("titleButtonFg"), t.onSurfaceVariant);
	set(p, QLatin1String("titleButtonBgOver"), t.surfaceContainerHigh);
	set(p, QLatin1String("titleButtonFgOver"), t.onSurface);
	set(p, QLatin1String("titleButtonBgActive"), t.surfaceContainerLow);
	set(p, QLatin1String("titleButtonFgActive"), t.onSurfaceVariant);
	set(p, QLatin1String("titleButtonBgActiveOver"), t.surfaceContainerHigh);
	set(p, QLatin1String("titleButtonFgActiveOver"), t.onSurface);
	set(p, QLatin1String("titleButtonCloseBg"), t.surfaceContainerLow);
	set(p, QLatin1String("titleButtonCloseFg"), t.onSurfaceVariant);
	set(p, QLatin1String("titleButtonCloseBgOver"), t.error);
	set(p, QLatin1String("titleButtonCloseFgOver"), t.onError);
	set(p, QLatin1String("titleButtonCloseBgActive"), t.surfaceContainerLow);
	set(p, QLatin1String("titleButtonCloseFgActive"), t.onSurfaceVariant);
	set(p, QLatin1String("titleButtonCloseBgActiveOver"), t.error);
	set(p, QLatin1String("titleButtonCloseFgActiveOver"), t.onError);

	// SideBar & MainMenu
	set(p, QLatin1String("sideBarBg"), t.surfaceContainerLow);
	set(p, QLatin1String("sideBarBgActive"), t.primary);
	set(p, QLatin1String("sideBarBgRipple"), t.surfaceContainerHighest);
	set(p, QLatin1String("sideBarTextFg"), t.onSurfaceVariant);
	set(p, QLatin1String("sideBarTextFgActive"), t.onPrimary);
	set(p, QLatin1String("sideBarIconFg"), t.onSurfaceVariant);
	set(p, QLatin1String("sideBarIconFgActive"), t.onPrimary);
	const auto sbBadgeFg = BestContrastFg(
		t.primaryContainer,
		{ t.onPrimaryContainer, t.onSurface, t.surface },
		4.5);
	set(p, QLatin1String("sideBarBadgeBg"), EnsureContrastBg(
		BlendColors(t.primaryContainer, t.primary, 0.15), sbBadgeFg, 4.5));
	set(p, QLatin1String("sideBarBadgeBgActive"), EnsureContrastBg(
		t.onPrimary, sbBadgeFg, 4.5));
	set(p, QLatin1String("sideBarBadgeBgMuted"), EnsureContrastBg(
		t.secondaryContainer, sbBadgeFg, 4.5));
	set(p, QLatin1String("sideBarBadgeBgMutedActive"), EnsureContrastBg(
		dark ? BlendColors(t.onPrimary, t.primaryContainer, 0.35) : t.secondaryContainer,
		sbBadgeFg,
		4.5));
	set(p, QLatin1String("sideBarBadgeFg"), sbBadgeFg);
	set(p, QLatin1String("mainMenuBg"), t.surfaceContainerLow);
	set(p, QLatin1String("mainMenuCoverBg"), BestContrastFg(
		t.surface,
		{ t.primary, t.onSurface, t.primaryContainer },
		4.5));
	const auto menuCloudFg = BestContrastFg(
		t.surfaceContainerLow,
		{ t.onSurface, t.onPrimaryContainer },
		4.5);
	set(p, QLatin1String("mainMenuCloudFg"), menuCloudFg);
	set(p, QLatin1String("mainMenuCloudBg"), WithAlpha(menuCloudFg, 36));

	// Dialogs
	set(p, QLatin1String("dialogsBg"), t.surfaceContainerLow);
	set(p, QLatin1String("dialogsNameFg"), t.onSurface);
	set(p, QLatin1String("dialogsChatIconFg"), t.onSurfaceVariant);
	set(p, QLatin1String("dialogsDateFg"), t.onSurfaceVariant);
	set(p, QLatin1String("dialogsTextFg"), t.onSurfaceVariant);
	set(p, QLatin1String("dialogsTextFgService"), t.primary);
	set(p, QLatin1String("dialogsDraftFg"), t.error);
	set(p, QLatin1String("dialogsVerifiedIconBg"), t.primary);
	set(p, QLatin1String("dialogsVerifiedIconFg"), t.onPrimary);
	set(p, QLatin1String("dialogsSendingIconFg"), t.outline);
	set(p, QLatin1String("dialogsSentIconFg"), t.primary);
	set(p, QLatin1String("dialogsUnreadBg"), t.primary);
	set(p, QLatin1String("dialogsUnreadBgMuted"), mutedBadgeBg);
	set(p, QLatin1String("dialogsUnreadFg"), t.onPrimary);
	set(p, QLatin1String("dialogsArchiveFg"), t.onSurface);
	set(p, QLatin1String("dialogsOnlineBadgeFg"), t.primary);
	set(p, QLatin1String("dialogsScamFg"), t.error);
	set(p, QLatin1String("dialogsBgOver"), t.surfaceContainerHigh);
	set(p, QLatin1String("dialogsNameFgOver"), t.onSurface);
	set(p, QLatin1String("dialogsChatIconFgOver"), t.onSurfaceVariant);
	set(p, QLatin1String("dialogsDateFgOver"), t.onSurfaceVariant);
	set(p, QLatin1String("dialogsTextFgOver"), t.onSurfaceVariant);
	set(p, QLatin1String("dialogsTextFgServiceOver"), t.primary);
	set(p, QLatin1String("dialogsDraftFgOver"), t.error);
	set(p, QLatin1String("dialogsVerifiedIconBgOver"), t.primary);
	set(p, QLatin1String("dialogsVerifiedIconFgOver"), t.onPrimary);
	set(p, QLatin1String("dialogsSendingIconFgOver"), t.outline);
	set(p, QLatin1String("dialogsSentIconFgOver"), t.primary);
	set(p, QLatin1String("dialogsUnreadBgOver"), t.primary);
	set(p, QLatin1String("dialogsUnreadBgMutedOver"), mutedBadgeBg);
	set(p, QLatin1String("dialogsUnreadFgOver"), t.onPrimary);
	set(p, QLatin1String("dialogsArchiveFgOver"), t.onSurface);
	set(p, QLatin1String("dialogsScamFgOver"), t.error);
	const auto dialogsBgActive = dark
		? (IsDarkColor(t.primaryContainer)
			? BlendColors(t.surfaceContainerHigh, t.primaryContainer, 0.55)
			: BlendColors(t.surfaceContainerHigh, t.primary, 0.24))
		: BlendColors(t.surfaceContainerHigh, t.primaryContainer, 0.65);
	const auto activeFg = BestContrastFg(
		dialogsBgActive,
		{ t.onPrimaryContainer, t.onSurface, t.surface, t.onPrimary },
		5.0);
	const auto activeVerifiedFg = BestContrastFg(
		activeFg,
		{ dialogsBgActive, t.surface, t.onSurface },
		4.5);
	const auto activeAlertFg = BestContrastFg(
		dialogsBgActive,
		{ t.error, BlendColors(t.error, activeFg, 0.45), activeFg },
		4.5);
	const auto activeUnreadFg = BestContrastFg(
		t.primary,
		{ t.onPrimary, t.surface, t.onSurface },
		4.5);
	const auto activeMutedBadgeBg = EnsureContrastBg(
		mutedBadgeBg,
		activeUnreadFg,
		4.5);
	set(p, QLatin1String("dialogsBgActive"), dialogsBgActive);
	set(p, QLatin1String("dialogsNameFgActive"), activeFg);
	set(p, QLatin1String("dialogsChatIconFgActive"), activeFg);
	set(p, QLatin1String("dialogsDateFgActive"), activeFg);
	set(p, QLatin1String("dialogsTextFgActive"), activeFg);
	set(p, QLatin1String("dialogsTextFgServiceActive"), activeFg);
	set(p, QLatin1String("dialogsDraftFgActive"), activeAlertFg);
	set(p, QLatin1String("dialogsVerifiedIconBgActive"), activeFg);
	set(p, QLatin1String("dialogsVerifiedIconFgActive"), activeVerifiedFg);
	set(p, QLatin1String("dialogsSendingIconFgActive"), WithAlpha(activeFg, 170));
	set(p, QLatin1String("dialogsSentIconFgActive"), activeFg);
	set(p, QLatin1String("dialogsUnreadBgActive"), t.primary);
	set(p, QLatin1String("dialogsUnreadBgMutedActive"), activeMutedBadgeBg);
	set(p, QLatin1String("dialogsUnreadFgActive"), activeUnreadFg);
	set(p, QLatin1String("dialogsOnlineBadgeFgActive"), t.primary);
	set(p, QLatin1String("dialogsScamFgActive"), activeAlertFg);
	set(p, QLatin1String("dialogsRippleBg"), t.surfaceContainerHighest);
	set(p, QLatin1String("dialogsRippleBgActive"), BlendColors(dialogsBgActive, activeFg, 0.14));
	set(p, QLatin1String("dialogsMenuIconFg"), t.onSurfaceVariant);
	set(p, QLatin1String("dialogsMenuIconFgOver"), t.onSurfaceVariant);
	set(p, QLatin1String("dialogsMentionIconFg"), t.primary);
	set(p, QLatin1String("dialogsReactionIconFg"), t.error);
	set(p, QLatin1String("dialogsPollIconFg"), t.tertiary);

	// Messages (msgIn / msgOut) & Peer colors
	const auto msgOutBg = dark
		? (IsDarkColor(t.primaryContainer)
			? BlendColors(t.surfaceContainerHighest, t.primaryContainer, 0.62)
			: BlendColors(t.surfaceContainerHighest, t.primary, 0.26))
		: BlendColors(t.surfaceContainerHighest, t.primaryContainer, 0.72);
	const auto msgOutBgSel = dark
		? BlendColors(msgOutBg, t.primary, 0.18)
		: BlendColors(t.primaryContainer, t.primary, 0.22);
	const auto outFg = BestContrastFg(
		msgOutBg,
		{ t.onPrimaryContainer, t.onSurface, t.surface },
		5.0);
	const auto outSelFg = BestContrastFg(
		msgOutBgSel,
		{ t.onPrimaryContainer, t.onSurface, t.surface },
		5.0);
	const auto outLinkFg = BestContrastFg(
		msgOutBg,
		{ BlendColors(t.primary, outFg, 0.35), t.primary, outFg },
		4.5);
	const auto outLinkSelFg = BestContrastFg(
		msgOutBgSel,
		{ BlendColors(t.primary, outSelFg, 0.35), t.primary, outSelFg },
		4.5);
	set(p, QLatin1String("msgInBg"), t.surfaceContainerHigh);
	set(p, QLatin1String("msgInBgSelected"), BlendColors(t.surfaceContainerHigh, t.primaryContainer, 0.35));
	set(p, QLatin1String("msgOutBg"), msgOutBg);
	set(p, QLatin1String("msgOutBgSelected"), msgOutBgSel);
	set(p, QLatin1String("msgSelectOverlay"), WithAlpha(t.primary, 64));
	set(p, QLatin1String("msgStickerOverlay"), WithAlpha(t.primary, 96));
	set(p, QLatin1String("historyTextInFg"), t.onSurface);
	set(p, QLatin1String("historyTextInFgSelected"), t.onSurface);
	set(p, QLatin1String("historyTextOutFg"), outFg);
	set(p, QLatin1String("historyTextOutFgSelected"), outSelFg);
	set(p, QLatin1String("historyLinkInFg"), t.primary);
	set(p, QLatin1String("historyLinkInFgSelected"), t.primary);
	set(p, QLatin1String("historyLinkOutFg"), outLinkFg);
	set(p, QLatin1String("historyLinkOutFgSelected"), outLinkSelFg);
	set(p, QLatin1String("historyFileNameInFg"), t.onSurface);
	set(p, QLatin1String("historyFileNameInFgSelected"), t.onSurface);
	set(p, QLatin1String("historyFileNameOutFg"), outFg);
	set(p, QLatin1String("historyFileNameOutFgSelected"), outSelFg);
	set(p, QLatin1String("historyOutIconFg"), outFg);
	set(p, QLatin1String("historyOutIconFgSelected"), outSelFg);
	set(p, QLatin1String("historyIconFgInverted"), QColor(255, 255, 255));
	set(p, QLatin1String("historySendingOutIconFg"), WithAlpha(outFg, 175));
	set(p, QLatin1String("historySendingInIconFg"), t.onSurfaceVariant);
	set(p, QLatin1String("historySendingInvertedIconFg"), WithAlpha(QColor(255, 255, 255), 200));
	set(p, QLatin1String("historyCallArrowInFg"), t.success);
	set(p, QLatin1String("historyCallArrowInFgSelected"), t.success);
	set(p, QLatin1String("historyCallArrowMissedInFg"), t.error);
	set(p, QLatin1String("historyCallArrowMissedInFgSelected"), t.error);
	set(p, QLatin1String("historyCallArrowOutFg"), t.success);
	set(p, QLatin1String("historyCallArrowOutFgSelected"), t.success);
	set(p, QLatin1String("historyForwardChooseBg"), WithAlpha(QColor(0, 0, 0), 120));
	set(p, QLatin1String("historyForwardChooseFg"), QColor(255, 255, 255));
	set(p, QLatin1String("historyPeer1NameFg"), peer1Name);
	set(p, QLatin1String("historyPeer1NameFgSelected"), peer1Name);
	set(p, QLatin1String("historyPeer1UserpicBg"), peer1Bg);
	set(p, QLatin1String("historyPeer1UserpicBg2"), bg2Shift(peer1Bg));
	set(p, QLatin1String("historyPeer2NameFg"), peer2Name);
	set(p, QLatin1String("historyPeer2NameFgSelected"), peer2Name);
	set(p, QLatin1String("historyPeer2UserpicBg"), peer2Bg);
	set(p, QLatin1String("historyPeer2UserpicBg2"), bg2Shift(peer2Bg));
	set(p, QLatin1String("historyPeer3NameFg"), peer3Name);
	set(p, QLatin1String("historyPeer3NameFgSelected"), peer3Name);
	set(p, QLatin1String("historyPeer3UserpicBg"), peer3Bg);
	set(p, QLatin1String("historyPeer3UserpicBg2"), bg2Shift(peer3Bg));
	set(p, QLatin1String("historyPeer4NameFg"), peer4Name);
	set(p, QLatin1String("historyPeer4NameFgSelected"), peer4Name);
	set(p, QLatin1String("historyPeer4UserpicBg"), peer4Bg);
	set(p, QLatin1String("historyPeer4UserpicBg2"), bg2Shift(peer4Bg));
	set(p, QLatin1String("historyPeer5NameFg"), peer5Name);
	set(p, QLatin1String("historyPeer5NameFgSelected"), peer5Name);
	set(p, QLatin1String("historyPeer5UserpicBg"), peer5Bg);
	set(p, QLatin1String("historyPeer5UserpicBg2"), bg2Shift(peer5Bg));
	set(p, QLatin1String("historyPeer6NameFg"), peer6Name);
	set(p, QLatin1String("historyPeer6NameFgSelected"), peer6Name);
	set(p, QLatin1String("historyPeer6UserpicBg"), peer6Bg);
	set(p, QLatin1String("historyPeer6UserpicBg2"), bg2Shift(peer6Bg));
	set(p, QLatin1String("historyPeer7NameFg"), peer7Name);
	set(p, QLatin1String("historyPeer7NameFgSelected"), peer7Name);
	set(p, QLatin1String("historyPeer7UserpicBg"), peer7Bg);
	set(p, QLatin1String("historyPeer7UserpicBg2"), bg2Shift(peer7Bg));
	set(p, QLatin1String("historyPeer8NameFg"), peer8Name);
	set(p, QLatin1String("historyPeer8NameFgSelected"), peer8Name);
	set(p, QLatin1String("historyPeer8UserpicBg"), peer8Bg);
	set(p, QLatin1String("historyPeer8UserpicBg2"), bg2Shift(peer8Bg));
	set(p, QLatin1String("historyPeerUserpicFg"), QColor(255, 255, 255));
	set(p, QLatin1String("historyPeerSavedMessagesBg"), peer4Bg);
	set(p, QLatin1String("historyPeerSavedMessagesBg2"), bg2Shift(peer4Bg));
	set(p, QLatin1String("historyPeerArchiveUserpicBg"), archiveBg);
	set(p, QLatin1String("msgInServiceFg"), t.primary);
	set(p, QLatin1String("msgInServiceFgSelected"), t.primary);
	set(p, QLatin1String("msgOutServiceFg"), outFg);
	set(p, QLatin1String("msgOutServiceFgSelected"), outSelFg);
	set(p, QLatin1String("msgInShadow"), WithAlpha(QColor(0, 0, 0), dark ? 32 : 16));
	set(p, QLatin1String("msgInShadowSelected"), WithAlpha(t.primary, 32));
	set(p, QLatin1String("msgOutShadow"), WithAlpha(QColor(0, 0, 0), dark ? 32 : 16));
	set(p, QLatin1String("msgOutShadowSelected"), WithAlpha(t.primary, 32));
	set(p, QLatin1String("msgInDateFg"), t.onSurfaceVariant);
	set(p, QLatin1String("msgInDateFgSelected"), t.onSurface);
	set(p, QLatin1String("msgOutDateFg"), WithAlpha(outFg, 195));
	set(p, QLatin1String("msgOutDateFgSelected"), outSelFg);
	set(p, QLatin1String("msgServiceFg"), t.onSurface);
	set(p, QLatin1String("msgServiceBg"), WithAlpha(t.surfaceContainerHigh, 210));
	set(p, QLatin1String("msgServiceBgSelected"), WithAlpha(t.secondaryContainer, 220));
	set(p, QLatin1String("msgInReplyBarColor"), t.primary);
	set(p, QLatin1String("msgInReplyBarSelColor"), t.primary);
	set(p, QLatin1String("msgOutReplyBarColor"), outFg);
	set(p, QLatin1String("msgOutReplyBarSelColor"), outSelFg);
	set(p, QLatin1String("msgImgReplyBarColor"), t.onSurface);
	set(p, QLatin1String("msgInMonoFg"), t.primary);
	set(p, QLatin1String("msgOutMonoFg"), outFg);
	set(p, QLatin1String("msgInMonoFgSelected"), t.primary);
	set(p, QLatin1String("msgOutMonoFgSelected"), outSelFg);
	set(p, QLatin1String("msgDateImgFg"), QColor(255, 255, 255));
	set(p, QLatin1String("msgDateImgBg"), WithAlpha(QColor(0, 0, 0), 96));
	set(p, QLatin1String("msgDateImgBgOver"), WithAlpha(QColor(0, 0, 0), 136));
	set(p, QLatin1String("msgDateImgBgSelected"), WithAlpha(BlendColors(QColor(0, 0, 0), t.primaryContainer, 0.35), 160));
	set(p, QLatin1String("msgFileThumbLinkInFg"), t.primary);
	set(p, QLatin1String("msgFileThumbLinkInFgSelected"), t.primary);
	set(p, QLatin1String("msgFileThumbLinkOutFg"), outFg);
	set(p, QLatin1String("msgFileThumbLinkOutFgSelected"), outSelFg);
	set(p, QLatin1String("msgFileInBg"), t.primary);
	set(p, QLatin1String("msgFileInBgOver"), BlendColors(t.primary, t.onPrimary, 0.12));
	set(p, QLatin1String("msgFileInBgSelected"), t.primary);
	const auto msgFileOutBg = EnsureContrastBg(
		BlendColors(msgOutBg, outFg, 0.16),
		outFg,
		4.5);
	const auto msgFileOutBgSel = EnsureContrastBg(
		BlendColors(msgOutBgSel, outSelFg, 0.16),
		outSelFg,
		4.5);
	set(p, QLatin1String("msgFileOutBg"), msgFileOutBg);
	set(p, QLatin1String("msgFileOutBgSelected"), msgFileOutBgSel);
	set(p, QLatin1String("msgFile1Bg"), file1Bg);
	set(p, QLatin1String("msgFile1BgDark"), fileDark(file1Bg));
	set(p, QLatin1String("msgFile1BgOver"), fileOver(file1Bg));
	set(p, QLatin1String("msgFile1BgSelected"), fileSelected(file1Bg));
	set(p, QLatin1String("msgFile2Bg"), file2Bg);
	set(p, QLatin1String("msgFile2BgDark"), fileDark(file2Bg));
	set(p, QLatin1String("msgFile2BgOver"), fileOver(file2Bg));
	set(p, QLatin1String("msgFile2BgSelected"), fileSelected(file2Bg));
	set(p, QLatin1String("msgFile3Bg"), file3Bg);
	set(p, QLatin1String("msgFile3BgDark"), fileDark(file3Bg));
	set(p, QLatin1String("msgFile3BgOver"), fileOver(file3Bg));
	set(p, QLatin1String("msgFile3BgSelected"), fileSelected(file3Bg));
	set(p, QLatin1String("msgFile4Bg"), file4Bg);
	set(p, QLatin1String("msgFile4BgDark"), fileDark(file4Bg));
	set(p, QLatin1String("msgFile4BgOver"), fileOver(file4Bg));
	set(p, QLatin1String("msgFile4BgSelected"), fileSelected(file4Bg));
	set(p, QLatin1String("historyFileInIconFg"), t.onPrimary);
	set(p, QLatin1String("historyFileInIconFgSelected"), t.onPrimary);
	set(p, QLatin1String("historyFileInRadialFg"), t.onPrimary);
	set(p, QLatin1String("historyFileInRadialFgSelected"), t.onPrimary);
	set(p, QLatin1String("historyFileOutIconFg"), outFg);
	set(p, QLatin1String("historyFileOutIconFgSelected"), outSelFg);
	set(p, QLatin1String("historyFileOutRadialFg"), outFg);
	set(p, QLatin1String("historyFileOutRadialFgSelected"), outSelFg);
	set(p, QLatin1String("historyFileThumbIconFg"), QColor(255, 255, 255));
	set(p, QLatin1String("historyFileThumbIconFgSelected"), QColor(255, 255, 255));
	set(p, QLatin1String("historyFileThumbRadialFg"), QColor(255, 255, 255));
	set(p, QLatin1String("historyFileThumbRadialFgSelected"), QColor(255, 255, 255));
	set(p, QLatin1String("historyVideoMessageProgressFg"), QColor(255, 255, 255));
	set(p, QLatin1String("msgWaveformInActive"), t.primary);
	set(p, QLatin1String("msgWaveformInActiveSelected"), t.primary);
	set(p, QLatin1String("msgWaveformInInactive"), t.outlineVariant);
	set(p, QLatin1String("msgWaveformInInactiveSelected"), t.outline);
	set(p, QLatin1String("msgWaveformOutActive"), outFg);
	set(p, QLatin1String("msgWaveformOutActiveSelected"), outSelFg);
	set(p, QLatin1String("msgWaveformOutInactive"), WithAlpha(outFg, 115));
	set(p, QLatin1String("msgWaveformOutInactiveSelected"), WithAlpha(outSelFg, 145));
	set(p, QLatin1String("msgBotKbOverBgAdd"), WithAlpha(t.onSurface, dark ? 24 : 18));
	set(p, QLatin1String("msgBotKbIconFg"), t.onSurface);
	set(p, QLatin1String("msgBotKbRippleBg"), WithAlpha(t.onSurface, dark ? 36 : 28));
	set(p, QLatin1String("mediaInFg"), t.onSurfaceVariant);
	set(p, QLatin1String("mediaInFgSelected"), t.onSurface);
	set(p, QLatin1String("mediaOutFg"), WithAlpha(outFg, 195));
	set(p, QLatin1String("mediaOutFgSelected"), outSelFg);
	set(p, QLatin1String("youtubePlayIconBg"), WithAlpha(BlendColors(t.error, QColor(u"#e83131"_q), 0.35), 205));
	set(p, QLatin1String("youtubePlayIconFg"), QColor(255, 255, 255));
	set(p, QLatin1String("videoPlayIconBg"), WithAlpha(QColor(0, 0, 0), 128));
	set(p, QLatin1String("videoPlayIconFg"), QColor(255, 255, 255));
	set(p, QLatin1String("mapPointDrop"), t.error);
	set(p, QLatin1String("mapPointDot"), QColor(255, 255, 255));

	// History & Composer
	set(p, QLatin1String("topBarBg"), t.surfaceContainerLow);
	set(p, QLatin1String("historyUnreadBarBg"), t.surfaceContainerHigh);
	set(p, QLatin1String("historyUnreadBarBorder"), t.outlineVariant);
	set(p, QLatin1String("historyUnreadBarFg"), t.primary);
	set(p, QLatin1String("historyToDownBg"), t.surfaceContainerHigh);
	set(p, QLatin1String("historyToDownBgOver"), t.surfaceContainerHighest);
	set(p, QLatin1String("historyToDownBgRipple"), t.secondaryContainer);
	set(p, QLatin1String("historyToDownFg"), t.onSurfaceVariant);
	set(p, QLatin1String("historyToDownFgOver"), t.onSurface);
	set(p, QLatin1String("historyToDownShadow"), WithAlpha(QColor(0, 0, 0), 64));
	set(p, QLatin1String("historyComposeAreaBg"), t.surfaceContainerHigh);
	set(p, QLatin1String("historyComposeAreaFg"), t.onSurface);
	set(p, QLatin1String("historyComposeAreaFgService"), t.onSurfaceVariant);
	set(p, QLatin1String("historyComposeIconFg"), t.onSurfaceVariant);
	set(p, QLatin1String("historyComposeIconFgOver"), t.onSurface);
	set(p, QLatin1String("historySendIconFg"), t.primary);
	set(p, QLatin1String("historySendIconFgOver"), BlendColors(t.primary, t.onSurface, 0.15));
	set(p, QLatin1String("historyPinnedBg"), t.surfaceContainerLow);
	set(p, QLatin1String("historyReplyBg"), t.surfaceContainerHigh);
	set(p, QLatin1String("historyReplyIconFg"), t.primary);
	set(p, QLatin1String("historyReplyCancelFg"), t.onSurfaceVariant);
	set(p, QLatin1String("historyReplyCancelFgOver"), t.onSurface);
	set(p, QLatin1String("historyComposeButtonBg"), t.surfaceContainerHigh);
	set(p, QLatin1String("historyComposeButtonBgOver"), t.surfaceContainerHighest);
	set(p, QLatin1String("historyComposeButtonBgRipple"), t.surfaceBright);

	// Inputs
	set(p, QLatin1String("placeholderFg"), t.onSurfaceVariant);
	set(p, QLatin1String("placeholderFgActive"), t.outline);
	set(p, QLatin1String("inputBorderFg"), t.outlineVariant);
	set(p, QLatin1String("filterInputBorderFg"), t.primary);
	set(p, QLatin1String("filterInputActiveBg"), t.surfaceContainerHighest);
	set(p, QLatin1String("filterInputInactiveBg"), t.surfaceContainerHigh);
	set(p, QLatin1String("activeLineFg"), t.primary);
	set(p, QLatin1String("activeLineFgError"), t.error);

	// Buttons & Bot Keyboards
	set(p, QLatin1String("activeButtonBg"), t.primary);
	set(p, QLatin1String("activeButtonBgOver"), BlendColors(t.primary, t.onPrimary, 0.12));
	set(p, QLatin1String("activeButtonBgRipple"), BlendColors(t.primary, t.onPrimary, 0.24));
	set(p, QLatin1String("activeButtonFg"), t.onPrimary);
	set(p, QLatin1String("activeButtonFgOver"), t.onPrimary);
	set(p, QLatin1String("activeButtonSecondaryFg"), WithAlpha(t.onPrimary, 200));
	set(p, QLatin1String("activeButtonSecondaryFgOver"), t.onPrimary);
	set(p, QLatin1String("lightButtonBg"), t.surfaceContainer);
	set(p, QLatin1String("lightButtonBgOver"), t.surfaceContainerHigh);
	set(p, QLatin1String("lightButtonBgRipple"), t.secondaryContainer);
	set(p, QLatin1String("lightButtonFg"), t.primary);
	set(p, QLatin1String("lightButtonFgOver"), t.primary);
	set(p, QLatin1String("attentionButtonFg"), t.error);
	set(p, QLatin1String("attentionButtonFgOver"), t.error);
	set(p, QLatin1String("attentionButtonBgOver"), t.errorContainer);
	set(p, QLatin1String("attentionButtonBgRipple"), BlendColors(t.errorContainer, t.error, 0.2));
	set(p, QLatin1String("botKbBg"), t.surfaceContainerHigh);
	set(p, QLatin1String("botKbDownBg"), t.surfaceContainerHighest);
	set(p, QLatin1String("botKbColor"), t.onSurface);
	const auto kbPrimaryBg = EnsureContrastBg(t.primaryContainer, whiteFg, 4.5);
	const auto kbDangerBg = EnsureContrastBg(t.errorContainer, whiteFg, 4.5);
	const auto kbSuccessBg = EnsureContrastBg(t.successContainer, whiteFg, 4.5);
	set(p, QLatin1String("botKbPrimaryBg"), WithAlpha(kbPrimaryBg, 220));
	set(p, QLatin1String("botKbDangerBg"), WithAlpha(kbDangerBg, 220));
	set(p, QLatin1String("botKbSuccessBg"), WithAlpha(kbSuccessBg, 220));
	set(p, QLatin1String("botKbInlinePrimaryBg"), WithAlpha(kbPrimaryBg, 200));
	set(p, QLatin1String("botKbInlineDangerBg"), WithAlpha(kbDangerBg, 200));
	set(p, QLatin1String("botKbInlineSuccessBg"), WithAlpha(kbSuccessBg, 200));

	// Menus
	set(p, QLatin1String("menuBg"), t.surfaceContainer);
	set(p, QLatin1String("menuBgOver"), t.surfaceContainerHighest);
	set(p, QLatin1String("menuBgRipple"), t.surfaceBright);
	set(p, QLatin1String("menuIconFg"), t.onSurfaceVariant);
	set(p, QLatin1String("menuIconFgOver"), t.primary);
	set(p, QLatin1String("menuSubmenuArrowFg"), t.onSurfaceVariant);
	set(p, QLatin1String("menuFgDisabled"), t.outline);
	set(p, QLatin1String("menuSeparatorFg"), WithAlpha(t.onSurface, dark ? 22 : 24));
	set(p, QLatin1String("cancelIconFg"), t.onSurfaceVariant);
	set(p, QLatin1String("cancelIconFgOver"), t.onSurface);
	set(p, QLatin1String("smallCloseIconFg"), t.onSurfaceVariant);
	set(p, QLatin1String("smallCloseIconFgOver"), t.onSurface);

	// Scrollbars
	set(p, QLatin1String("scrollBarBg"), WithAlpha(t.onSurfaceVariant, 80));
	set(p, QLatin1String("scrollBarBgOver"), WithAlpha(t.onSurfaceVariant, 130));
	set(p, QLatin1String("scrollBg"), WithAlpha(t.surfaceContainerHighest, 40));
	set(p, QLatin1String("scrollBgOver"), WithAlpha(t.surfaceContainerHighest, 80));
	set(p, QLatin1String("historyScrollBarBg"), WithAlpha(t.onSurfaceVariant, 90));
	set(p, QLatin1String("historyScrollBarBgOver"), WithAlpha(t.onSurfaceVariant, 150));
	set(p, QLatin1String("historyScrollBg"), WithAlpha(t.surfaceContainerHighest, 45));
	set(p, QLatin1String("historyScrollBgOver"), WithAlpha(t.surfaceContainerHighest, 85));

	// Emoji & Sticker panel
	set(p, QLatin1String("emojiPanBg"), t.surfaceContainerLow);
	set(p, QLatin1String("emojiPanCategories"), t.surfaceContainerLow);
	set(p, QLatin1String("emojiPanHeaderFg"), t.onSurfaceVariant);
	set(p, QLatin1String("emojiPanHeaderBg"), WithAlpha(t.surfaceContainer, 240));
	set(p, QLatin1String("emojiIconFg"), t.onSurfaceVariant);
	set(p, QLatin1String("emojiSubIconFgActive"), t.primary);
	set(p, QLatin1String("stickerPanDeleteBg"), WithAlpha(QColor(0, 0, 0), 190));
	set(p, QLatin1String("stickerPanDeleteFg"), QColor(255, 255, 255));
	set(p, QLatin1String("stickerPreviewBg"), WithAlpha(t.surfaceContainerHigh, 220));
	set(p, QLatin1String("stickerPanPremium1"), t.primary);
	set(p, QLatin1String("stickerPanPremium2"), t.tertiary);

	// Tray
	set(p, QLatin1String("trayCounterBg"), t.primary);
	set(p, QLatin1String("trayCounterBgMute"), t.outline);
	set(p, QLatin1String("trayCounterFg"), t.onPrimary);
	set(p, QLatin1String("trayCounterBgMacInvert"), QColor(255, 255, 255));
	set(p, QLatin1String("trayCounterFgMacInvert"), WithAlpha(QColor(255, 255, 255), 1));

	// Slider, Checkbox, MediaPlayer, Overview, Profile, Settings
	set(p, QLatin1String("sliderBgInactive"), t.surfaceContainerHighest);
	set(p, QLatin1String("sliderBgActive"), t.primary);
	set(p, QLatin1String("checkboxFg"), t.outline);
	set(p, QLatin1String("mediaPlayerBg"), t.surfaceContainerLow);
	set(p, QLatin1String("mediaPlayerActiveFg"), t.primary);
	set(p, QLatin1String("mediaPlayerInactiveFg"), t.surfaceContainerHighest);
	set(p, QLatin1String("mediaPlayerDisabledFg"), t.primaryContainer);
	set(p, QLatin1String("overviewCheckBg"), WithAlpha(QColor(0, 0, 0), 64));
	set(p, QLatin1String("overviewCheckBgActive"), t.primary);
	set(p, QLatin1String("overviewCheckBorder"), t.surface);
	set(p, QLatin1String("overviewCheckFgActive"), t.onPrimary);
	set(p, QLatin1String("overviewPhotoSelectOverlay"), WithAlpha(t.primary, 52));
	set(p, QLatin1String("profileStatusFgOver"), t.primary);
	set(p, QLatin1String("profileVerifiedCheckBg"), t.primary);
	set(p, QLatin1String("profileVerifiedCheckFg"), t.onPrimary);
	set(p, QLatin1String("profileAdminStartFg"), t.primary);
	set(p, QLatin1String("notificationsBoxMonitorFg"), t.onSurface);
	set(p, QLatin1String("notificationsBoxScreenBg"), t.secondaryContainer);
	set(p, QLatin1String("notificationSampleUserpicFg"), t.primary);
	set(p, QLatin1String("notificationSampleCloseFg"), t.onSurfaceVariant);
	set(p, QLatin1String("notificationSampleTextFg"), t.onSurfaceVariant);
	set(p, QLatin1String("notificationSampleNameFg"), t.onSurfaceVariant);
	const auto iconContainer = [&](
			const QColor &container,
			const QColor &onContainer,
			const QColor &accent) {
		const auto raw = !dark
			? BlendColors(container, accent, 0.74)
			: (IsDarkColor(container)
				? container
				: (IsDarkColor(onContainer)
					? onContainer
					: BlendColors(container, accent, 0.74)));
		return EnsureContrastBg(raw, whiteFg, 4.5);
	};
	const auto iconRed = iconContainer(
		t.errorContainer, t.onErrorContainer, t.error);
	const auto iconGreen = iconContainer(
		t.successContainer, t.onSuccessContainer, t.success);
	const auto iconPrimary = iconContainer(
		t.primaryContainer, t.onPrimaryContainer, t.primary);
	const auto iconSecondary = iconContainer(
		t.secondaryContainer, t.onSecondaryContainer, t.secondary);
	const auto iconTertiary = iconContainer(
		t.tertiaryContainer, t.onTertiaryContainer, t.tertiary);
	set(p, QLatin1String("settingsIconBg1"), iconRed);
	set(p, QLatin1String("settingsIconBg2"), iconGreen);
	set(p, QLatin1String("settingsIconBg3"), EnsureContrastBg(
		BlendColors(iconRed, iconGreen, 0.42), whiteFg, 4.5));
	set(p, QLatin1String("settingsIconBg4"), iconPrimary);
	set(p, QLatin1String("settingsIconBg5"), iconTertiary);
	set(p, QLatin1String("settingsIconBg6"), EnsureContrastBg(
		BlendColors(iconTertiary, iconRed, 0.45), whiteFg, 4.5));
	set(p, QLatin1String("settingsIconBg8"), EnsureContrastBg(
		BlendColors(iconSecondary, iconRed, 0.45), whiteFg, 4.5));
	set(p, QLatin1String("settingsIconBgArchive"), iconSecondary);
	set(p, QLatin1String("settingsIconFg"), whiteFg);

	// Media Viewer
	set(p, QLatin1String("mediaviewFileBg"), t.surfaceContainer);
	set(p, QLatin1String("mediaviewFileNameFg"), t.onSurface);
	set(p, QLatin1String("mediaviewFileSizeFg"), t.onSurfaceVariant);
	set(p, QLatin1String("mediaviewFileRedCornerFg"), EnsureContrastBg(t.error, whiteFg, 4.5));
	set(p, QLatin1String("mediaviewFileYellowCornerFg"), EnsureContrastBg(
		BlendColors(t.tertiary, t.error, 0.45), whiteFg, 4.5));
	set(p, QLatin1String("mediaviewFileGreenCornerFg"), EnsureContrastBg(t.success, whiteFg, 4.5));
	set(p, QLatin1String("mediaviewFileBlueCornerFg"), EnsureContrastBg(t.primary, whiteFg, 4.5));
	set(p, QLatin1String("mediaviewFileExtFg"), whiteFg);
	set(p, QLatin1String("mediaviewMenuBg"), modalContainerHigh);
	set(p, QLatin1String("mediaviewMenuBgOver"), modalContainerHighest);
	set(p, QLatin1String("mediaviewMenuBgRipple"), BlendColors(modalContainerHighest, modalAccent, 0.25));
	set(p, QLatin1String("mediaviewMenuFg"), modalFg);
	set(p, QLatin1String("mediaviewBg"), WithAlpha(modalBg, 235));
	set(p, QLatin1String("mediaviewVideoBg"), QColor(0, 0, 0));
	set(p, QLatin1String("mediaviewControlBg"), WithAlpha(modalContainer, 150));
	set(p, QLatin1String("mediaviewControlFg"), modalFg);
	set(p, QLatin1String("mediaviewCaptionBg"), WithAlpha(modalBg, 180));
	set(p, QLatin1String("mediaviewCaptionFg"), modalFg);
	set(p, QLatin1String("mediaviewTextLinkFg"), modalAccent);
	set(p, QLatin1String("mediaviewSaveMsgBg"), WithAlpha(modalContainerHigh, 238));
	set(p, QLatin1String("mediaviewSaveMsgFg"), modalFg);
	set(p, QLatin1String("mediaviewPlaybackActive"), modalAccent);
	set(p, QLatin1String("mediaviewPlaybackInactive"), WithAlpha(modalFg, 52));
	set(p, QLatin1String("mediaviewPlaybackActiveOver"), BlendColors(modalAccent, modalFg, 0.25));
	set(p, QLatin1String("mediaviewPlaybackInactiveOver"), WithAlpha(modalFg, 96));
	set(p, QLatin1String("mediaviewPlaybackProgressFg"), WithAlpha(modalFg, 225));
	set(p, QLatin1String("mediaviewPlaybackIconFg"), modalFg);
	set(p, QLatin1String("mediaviewPlaybackIconFgOver"), modalAccent);
	set(p, QLatin1String("mediaviewPlaybackIconRipple"), WithAlpha(modalAccent, 42));
	set(p, QLatin1String("mediaviewPipControlsFg"), WithAlpha(modalFg, 220));
	set(p, QLatin1String("mediaviewPipControlsFgOver"), modalFg);
	set(p, QLatin1String("mediaviewPipPlaybackActive"), modalAccent);
	set(p, QLatin1String("mediaviewPipPlaybackInactive"), WithAlpha(modalFg, 48));
	set(p, QLatin1String("mediaviewTransparentBg"), t.surfaceContainer);
	set(p, QLatin1String("mediaviewTransparentFg"), t.surfaceContainerHighest);

	// Calls & Group Calls & Important Tooltip
	set(p, QLatin1String("callBg"), WithAlpha(modalBg, 242));
	set(p, QLatin1String("callBgOpaque"), modalContainer);
	set(p, QLatin1String("callBgButton"), WithAlpha(modalContainer, 160));
	set(p, QLatin1String("callNameFg"), modalFg);
	set(p, QLatin1String("callStatusFg"), modalSubFg);
	set(p, QLatin1String("callIconBg"), WithAlpha(modalFg, 32));
	set(p, QLatin1String("callIconFg"), modalFg);
	set(p, QLatin1String("callIconBgActive"), WithAlpha(modalFg, 230));
	set(p, QLatin1String("callIconFgActive"), modalBg);
	set(p, QLatin1String("callIconActiveRipple"), modalContainerHighest);
	set(p, QLatin1String("callAnswerBg"), modalSuccess);
	set(p, QLatin1String("callAnswerRipple"), BlendColors(modalSuccess, modalBg, 0.20));
	set(p, QLatin1String("callAnswerBgOuter"), WithAlpha(modalSuccess, 40));
	set(p, QLatin1String("callHangupBg"), modalError);
	set(p, QLatin1String("callHangupRipple"), BlendColors(modalError, modalBg, 0.20));
	set(p, QLatin1String("callMuteRipple"), WithAlpha(modalFg, 24));
	set(p, QLatin1String("groupCallBg"), modalBg);
	set(p, QLatin1String("groupCallActiveFg"), modalAccent);
	set(p, QLatin1String("groupCallMembersBg"), modalContainer);
	set(p, QLatin1String("groupCallMembersBgOver"), modalContainerHigh);
	set(p, QLatin1String("groupCallMembersBgRipple"), modalContainerHighest);
	set(p, QLatin1String("groupCallMembersFg"), modalFg);
	set(p, QLatin1String("groupCallMemberActiveIcon"), modalSuccess);
	set(p, QLatin1String("groupCallMemberActiveStatus"), modalSuccess);
	set(p, QLatin1String("groupCallMemberInactiveIcon"), modalSubFg);
	set(p, QLatin1String("groupCallMemberInactiveStatus"), modalAccent);
	set(p, QLatin1String("groupCallMemberMutedIcon"), modalError);
	set(p, QLatin1String("groupCallMemberNotJoinedStatus"), modalSubFg);
	set(p, QLatin1String("groupCallIconFg"), modalFg);
	set(p, QLatin1String("groupCallLive1"), modalSuccess);
	set(p, QLatin1String("groupCallLive2"), modalAccent);
	set(p, QLatin1String("groupCallMuted1"), modalAccent);
	set(p, QLatin1String("groupCallMuted2"), modalTertiary);
	set(p, QLatin1String("groupCallForceMutedBar1"), modalTertiary);
	set(p, QLatin1String("groupCallForceMutedBar2"), modalAccent);
	set(p, QLatin1String("groupCallForceMutedBar3"), modalError);
	set(p, QLatin1String("groupCallForceMuted1"), modalAccent);
	set(p, QLatin1String("groupCallForceMuted2"), modalTertiary);
	set(p, QLatin1String("groupCallForceMuted3"), modalError);
	set(p, QLatin1String("groupCallMenuBg"), modalContainerHigh);
	set(p, QLatin1String("groupCallMenuBgOver"), modalContainerHighest);
	set(p, QLatin1String("groupCallMenuBgRipple"), BlendColors(modalContainerHighest, modalAccent, 0.25));
	set(p, QLatin1String("groupCallLeaveBg"), WithAlpha(modalError, 128));
	set(p, QLatin1String("groupCallLeaveBgRipple"), WithAlpha(modalError, 160));
	set(p, QLatin1String("groupCallVideoTextFg"), WithAlpha(modalFg, 224));
	set(p, QLatin1String("groupCallVideoSubTextFg"), WithAlpha(modalFg, 192));
	set(p, QLatin1String("callBarBg"), t.secondaryContainer);
	set(p, QLatin1String("callBarMuteRipple"), t.surfaceContainerHighest);
	const auto callBarBgMuted = dark
		? BlendColors(t.surfaceContainerHighest, t.outline, 0.25)
		: BlendColors(t.surfaceContainer, t.outline, 0.30);
	set(p, QLatin1String("callBarBgMuted"), callBarBgMuted);
	set(p, QLatin1String("callBarFg"), BestContrastFg(
		callBarBgMuted,
		{ t.onSecondaryContainer, t.onSurface, t.surface },
		4.5));
	set(p, QLatin1String("importantTooltipBg"), WithAlpha(t.inverseSurface, 235));
	set(p, QLatin1String("importantTooltipFg"), t.inverseOnSurface);
	set(
		p,
		QLatin1String("importantTooltipFgLink"),
		BestContrastFg(
			t.inverseSurface,
			{ IsDarkColor(t.inverseSurface) ? modalAccent : t.primary, t.inverseOnSurface, t.onPrimary },
			4.5));

	// Wallet
	set(p, QLatin1String("walletTitleBg"), modalBg);
	set(p, QLatin1String("walletTitleBgActive"), modalBg);
	set(p, QLatin1String("walletTitleButtonBg"), modalBg);
	set(p, QLatin1String("walletTitleButtonFg"), modalSubFg);
	set(p, QLatin1String("walletTitleButtonBgOver"), modalContainerHigh);
	set(p, QLatin1String("walletTitleButtonFgOver"), modalFg);
	set(p, QLatin1String("walletTitleButtonBgActive"), modalBg);
	set(p, QLatin1String("walletTitleButtonFgActive"), modalSubFg);
	set(p, QLatin1String("walletTitleButtonBgActiveOver"), modalContainerHigh);
	set(p, QLatin1String("walletTitleButtonFgActiveOver"), modalFg);
	set(p, QLatin1String("walletTitleButtonCloseBg"), modalBg);
	set(p, QLatin1String("walletTitleButtonCloseFg"), modalSubFg);
	set(p, QLatin1String("walletTitleButtonCloseBgOver"), modalError);
	set(p, QLatin1String("walletTitleButtonCloseFgOver"), t.onError);
	set(p, QLatin1String("walletTitleButtonCloseBgActive"), modalBg);
	set(p, QLatin1String("walletTitleButtonCloseFgActive"), modalSubFg);
	set(p, QLatin1String("walletTitleButtonCloseBgActiveOver"), modalError);
	set(p, QLatin1String("walletTitleButtonCloseFgActiveOver"), t.onError);
	set(p, QLatin1String("walletTopBg"), modalContainer);
	set(p, QLatin1String("walletBalanceFg"), modalFg);
	set(p, QLatin1String("walletSubBalanceFg"), WithAlpha(modalFg, 235));
	set(p, QLatin1String("walletTopLabelFg"), modalSubFg);
	set(p, QLatin1String("walletTopIconFg"), modalSubFg);
	set(p, QLatin1String("walletTopIconRipple"), WithAlpha(modalFg, 24));

	// Misc, Premium, Statistics, Credits, Ranks
	set(p, QLatin1String("outdatedFg"), t.onError);
	set(p, QLatin1String("outdateSoonBg"), BlendColors(t.error, t.tertiary, 0.45));
	set(p, QLatin1String("outdatedBg"), t.error);
	set(p, QLatin1String("spellUnderline"), WithAlpha(t.error, 190));
	set(p, QLatin1String("songCoverOverlayFg"), WithAlpha(QColor(0, 0, 0), 102));
	set(p, QLatin1String("photoEditorItemBaseHandleFg"), t.primary);
	set(p, QLatin1String("premiumButtonBg1"), t.primary);
	set(p, QLatin1String("premiumButtonBg2"), BlendColors(t.primary, t.tertiary, 0.50));
	set(p, QLatin1String("premiumButtonBg3"), t.tertiary);
	set(p, QLatin1String("premiumButtonFg"), t.onPrimary);
	const auto isDark = (t.surface.lightnessF() < 0.5);
	set(p, QLatin1String("premiumIconBg1"), EnsureContrastBg(
		isDark ? BlendColors(t.tertiaryContainer, t.tertiary, 0.22) : t.tertiary,
		whiteFg,
		4.5));
	set(p, QLatin1String("premiumIconBg2"), EnsureContrastBg(
		isDark ? BlendColors(t.primaryContainer, t.primary, 0.22) : t.primary,
		whiteFg,
		4.5));
	set(p, QLatin1String("premiumIconBg3"), EnsureContrastBg(
		isDark ? BlendColors(t.secondaryContainer, t.success, 0.28) : t.success,
		whiteFg,
		4.5));
	set(p, QLatin1String("statisticsChartInactive"), WithAlpha(t.surfaceContainerHighest, 160));
	set(p, QLatin1String("statisticsChartActive"), WithAlpha(t.primaryContainer, 215));
	set(p, QLatin1String("statisticsChartLineBlue"), t.primary);
	set(p, QLatin1String("statisticsChartLineGreen"), t.success);
	set(p, QLatin1String("statisticsChartLineRed"), t.error);
	set(p, QLatin1String("statisticsChartLineGolden"), peer3Name);
	set(p, QLatin1String("statisticsChartLineLightblue"), BlendColors(t.primary, t.secondary, 0.50));
	set(p, QLatin1String("statisticsChartLineLightgreen"), BlendColors(t.success, t.primary, 0.30));
	set(p, QLatin1String("statisticsChartLineOrange"), peer8Name);
	set(p, QLatin1String("statisticsChartLineIndigo"), BlendColors(t.primary, t.tertiary, 0.45));
	set(p, QLatin1String("statisticsChartLinePurple"), t.tertiary);
	set(p, QLatin1String("statisticsChartLineCyan"), t.secondary);
	set(p, QLatin1String("creditsBg1"), harmonize(QColor(u"#f5b83d"_q), 0.14));
	set(p, QLatin1String("creditsBg2"), harmonize(QColor(u"#ffd951"_q), 0.14));
	set(p, QLatin1String("creditsBg3"), harmonize(QColor(u"#e0a418"_q), 0.14));
	set(p, QLatin1String("creditsFg"), harmonize(QColor(u"#ba7000"_q), 0.14));
	set(p, QLatin1String("creditsStroke"), harmonize(QColor(u"#da8735"_q), 0.14));
	set(p, QLatin1String("currencyFg"), t.primary);
	set(p, QLatin1String("rankAdminFg"), t.success);
	set(p, QLatin1String("rankOwnerFg"), t.tertiary);
	set(p, QLatin1String("rankUserFg"), t.onSurfaceVariant);

	p.finalize();
	if (!cachedPalette) {
		cachedPalette = std::make_unique<style::palette>();
	}
	*cachedPalette = p;
	cachedPaletteKey = key;
	Window::Theme::SetNightModeValue(dark);
	style::main_palette::apply(*cachedPalette);
	if (const auto background = Window::Theme::Background()) {
		background->saveAdjustableColors();
	}
	style::NotifyPaletteChanged();
	hasAppliedPalette = true;
	appliedSurface = t.surface;
	appliedPrimary = t.primary;
	appliedDark = dark;
#ifdef Q_OS_LINUX
	UpdateDynamicAppIcon(t.onSurface, t.primary);
#endif // Q_OS_LINUX
	if (Core::IsAppLaunched()) {
		Core::App().tray().updateIconCounters();
	}
}

ThemeManager &ThemeManager::Instance() {
	static ThemeManager instance;
	return instance;
}

ThemeManager::ThemeManager() : _impl(std::make_unique<Impl>(this)) {
	_impl->loadConfig();
	anim::SetExpressiveMotionEnabled(_impl->expressiveMotion);
}

ThemeManager::~ThemeManager() {
	_impl->flushConfig();
}

void ThemeManager::start() {
	if (_impl->started) {
		return;
	}
	_impl->started = true;
	if (!_impl->configLoaded) {
		_impl->loadConfig();
	}
	anim::SetExpressiveMotionEnabled(_impl->expressiveMotion);

	if (const auto app = QCoreApplication::instance()) {
		QObject::connect(
			app,
			&QCoreApplication::aboutToQuit,
			&_impl->watcher,
			[this] { _impl->flushConfig(); });
	}

	_impl->schemePath = ResolveSchemePath();
	_impl->ensureWatcherPaths();

	const auto scheduleReload = [this](bool reattach) {
		_impl->ensureWatcherPaths(reattach);
		if (_impl->liveSchemeSync) {
			_impl->reloadTimer.callOnce(kDebounceMs);
		}
	};

	QObject::connect(
		&_impl->watcher,
		&QFileSystemWatcher::directoryChanged,
		&_impl->watcher,
		[scheduleReload](const QString &) {
			scheduleReload(false);
		});
	QObject::connect(
		&_impl->watcher,
		&QFileSystemWatcher::fileChanged,
		&_impl->watcher,
		[scheduleReload](const QString &) {
			scheduleReload(true);
		});

	_impl->parseSchemeFile();
	if (_impl->liveSchemeSync) {
		_impl->applyPalette();
	}

	style::PaletteChanged(
	) | rpl::on_next([this] {
		if (!_impl->applyingPalette
			&& _impl->liveSchemeSync
			&& !_impl->reapplyPending) {
			_impl->reapplyPending = true;
			InvokeQueued(&_impl->watcher, [this] {
				_impl->reapplyPending = false;
				if (_impl->hasAppliedPalette
					&& st::windowBg->c == _impl->appliedSurface
					&& st::windowBgActive->c == _impl->appliedPrimary
					&& Window::Theme::IsNightMode() == _impl->appliedDark) {
					return;
				}
				if (_impl->liveSchemeSync && !_impl->applyingPalette) {
					_impl->applyPalette();
				}
			});
		}
	}, _impl->lifetime);
}

void ThemeManager::reloadSchemeNow() {
	_impl->ensureWatcherPaths(true);
	const auto result = _impl->parseSchemeFile();
	if (result == ParseResult::TransientError) {
		if (_impl->liveSchemeSync && _impl->parseRetries < 4) {
			++_impl->parseRetries;
			_impl->reloadTimer.callOnce(kDebounceMs);
		}
		return;
	}
	if (result == ParseResult::Parsed
		&& !_impl->schemeBytesChanged
		&& _impl->hasAppliedPalette) {
		return;
	}
	_impl->applyPalette();
}

void ThemeManager::applyNow() {
	_impl->applyPalette();
}

void ThemeManager::setAdaptiveAccentOverride(std::optional<QColor> seed) {
	if (seed && !seed->isValid()) {
		seed.reset();
	}
	if (_impl->adaptiveAccentOverride == seed) {
		return;
	}
	_impl->adaptiveAccentOverride = seed;
	if (_impl->liveSchemeSync) {
		_impl->adaptiveApplyTimer.callOnce(kAdaptiveApplyDeferMs);
	}
}

SchemeInfo ThemeManager::currentScheme() const {
	return _impl->scheme.current();
}

rpl::producer<SchemeInfo> ThemeManager::schemeChanges() const {
	return _impl->scheme.value();
}

bool ThemeManager::liveSchemeSync() const {
	return _impl->liveSchemeSync;
}

void ThemeManager::setLiveSchemeSync(bool enabled) {
	if (_impl->liveSchemeSync == enabled) {
		return;
	}
	_impl->liveSchemeSync = enabled;
	_impl->scheduleSaveConfig();
	_impl->liveSyncTimer.callOnce(kLiveSyncDeferMs);
}

bool ThemeManager::floatingPanels() const {
	return _impl->floatingPanels;
}

void ThemeManager::setFloatingPanels(bool enabled) {
	if (_impl->floatingPanels == enabled) {
		return;
	}
	_impl->floatingPanels = enabled;
	_impl->scheduleSaveConfig();
	_impl->scheduleLayoutChange();
}

bool ThemeManager::cleanChatSurface() const {
	return _impl->cleanChatSurface;
}

void ThemeManager::setCleanChatSurface(bool enabled) {
	if (_impl->cleanChatSurface == enabled) {
		return;
	}
	_impl->cleanChatSurface = enabled;
	_impl->scheduleSaveConfig();
	_impl->scheduleLayoutChange();
}

bool ThemeManager::pillComposer() const {
	return _impl->pillComposer;
}

void ThemeManager::setPillComposer(bool enabled) {
	if (_impl->pillComposer == enabled) {
		return;
	}
	_impl->pillComposer = enabled;
	_impl->scheduleSaveConfig();
	_impl->scheduleLayoutChange();
}

bool ThemeManager::expressiveBubbles() const {
	return _impl->expressiveBubbles;
}

void ThemeManager::setExpressiveBubbles(bool enabled) {
	if (_impl->expressiveBubbles == enabled) {
		return;
	}
	_impl->expressiveBubbles = enabled;
	_impl->scheduleSaveConfig();
	_impl->scheduleLayoutChange();
}

bool ThemeManager::expressiveMotion() const {
	return _impl->expressiveMotion;
}

void ThemeManager::setExpressiveMotion(bool enabled) {
	if (_impl->expressiveMotion == enabled) {
		return;
	}
	_impl->expressiveMotion = enabled;
	anim::SetExpressiveMotionEnabled(enabled);
	_impl->scheduleSaveConfig();
}

bool ThemeManager::pillDialogs() const {
	return _impl->pillDialogs;
}

void ThemeManager::setPillDialogs(bool enabled) {
	if (_impl->pillDialogs == enabled) {
		return;
	}
	_impl->pillDialogs = enabled;
	_impl->scheduleSaveConfig();
	_impl->scheduleLayoutChange();
}

void ThemeManager::setCaelestiaSettingsOpen(bool open) {
	if (open) {
		++_impl->caelestiaSettingsOpenCount;
	} else if (_impl->caelestiaSettingsOpenCount > 0) {
		--_impl->caelestiaSettingsOpenCount;
	}
	_impl->caelestiaSettingsOpen = (_impl->caelestiaSettingsOpenCount > 0);
}

bool ThemeManager::caelestiaSettingsOpen() const {
	return _impl->caelestiaSettingsOpen.current();
}

rpl::producer<bool> ThemeManager::caelestiaSettingsOpenChanges() const {
	return _impl->caelestiaSettingsOpen.changes();
}

void ThemeManager::setTelegramSettingsOpen(bool open) {
	if (open) {
		++_impl->telegramSettingsOpenCount;
	} else if (_impl->telegramSettingsOpenCount > 0) {
		--_impl->telegramSettingsOpenCount;
	}
	_impl->telegramSettingsOpen = (_impl->telegramSettingsOpenCount > 0);
}

bool ThemeManager::telegramSettingsOpen() const {
	return _impl->telegramSettingsOpen.current();
}

rpl::producer<bool> ThemeManager::telegramSettingsOpenChanges() const {
	return _impl->telegramSettingsOpen.changes();
}

rpl::producer<> ThemeManager::layoutChanges() const {
	return _impl->layoutChanges.events();
}

QColor ThemeManager::surfaceColor() const {
	if (!_impl->liveSchemeSync) {
		const auto pal = style::main_palette::get();
		return pal->windowBg()->c;
	}
	return RefineNeutralSurface(_impl->tokens.surface, _impl->scheme.current().dark);
}

QColor ThemeManager::surfaceBrightColor() const {
	if (!_impl->liveSchemeSync) {
		const auto pal = style::main_palette::get();
		const auto bg = pal->windowBg()->c;
		const auto over = CompositeOver(pal->windowBgOver()->c, bg);
		const auto ripple = CompositeOver(pal->windowBgRipple()->c, bg);
		return IsDarkColor(bg) ? BlendColors(over, ripple, 0.5) : bg;
	}
	return RefineNeutralSurface(_impl->tokens.surfaceBright, _impl->scheme.current().dark);
}

QColor ThemeManager::surfaceContainerLowColor() const {
	if (!_impl->liveSchemeSync) {
		const auto pal = style::main_palette::get();
		return CompositeOver(pal->boxBg()->c, pal->windowBg()->c);
	}
	return RefineNeutralSurface(_impl->tokens.surfaceContainerLow, _impl->scheme.current().dark);
}

QColor ThemeManager::surfaceContainerColor() const {
	if (!_impl->liveSchemeSync) {
		const auto pal = style::main_palette::get();
		const auto bg = pal->windowBg()->c;
		return BlendColors(
			CompositeOver(pal->boxBg()->c, bg),
			CompositeOver(pal->windowBgOver()->c, bg),
			0.5);
	}
	return RefineNeutralSurface(_impl->tokens.surfaceContainer, _impl->scheme.current().dark);
}

QColor ThemeManager::surfaceContainerHighColor() const {
	if (!_impl->liveSchemeSync) {
		const auto pal = style::main_palette::get();
		return CompositeOver(pal->windowBgOver()->c, pal->windowBg()->c);
	}
	return RefineNeutralSurface(_impl->tokens.surfaceContainerHigh, _impl->scheme.current().dark);
}

QColor ThemeManager::surfaceContainerHighestColor() const {
	if (!_impl->liveSchemeSync) {
		const auto pal = style::main_palette::get();
		return CompositeOver(pal->windowBgRipple()->c, pal->windowBg()->c);
	}
	return RefineNeutralSurface(_impl->tokens.surfaceContainerHighest, _impl->scheme.current().dark);
}

QColor ThemeManager::primaryColor() const {
	if (!_impl->liveSchemeSync) {
		return style::main_palette::get()->windowBgActive()->c;
	}
	return _impl->effectiveTokens().primary;
}

QColor ThemeManager::onPrimaryColor() const {
	if (!_impl->liveSchemeSync) {
		return style::main_palette::get()->windowFgActive()->c;
	}
	return _impl->tokens.onPrimary;
}

QColor ThemeManager::primaryContainerColor() const {
	if (!_impl->liveSchemeSync) {
		const auto pal = style::main_palette::get();
		const auto bg = pal->windowBg()->c;
		return BlendColors(
			CompositeOver(pal->windowBgOver()->c, bg),
			pal->windowBgActive()->c,
			0.22);
	}
	return _impl->effectiveTokens().primaryContainer;
}

QColor ThemeManager::onPrimaryContainerColor() const {
	if (!_impl->liveSchemeSync) {
		const auto pal = style::main_palette::get();
		return BestContrastFg(
			primaryContainerColor(),
			{ pal->windowFg()->c, pal->windowFgActive()->c },
			4.5);
	}
	return _impl->effectiveTokens().onPrimaryContainer;
}

QColor ThemeManager::secondaryContainerColor() const {
	if (!_impl->liveSchemeSync) {
		const auto pal = style::main_palette::get();
		const auto bg = pal->windowBg()->c;
		return BlendColors(
			CompositeOver(pal->windowBgOver()->c, bg),
			pal->windowBgActive()->c,
			0.14);
	}
	return _impl->effectiveTokens().secondaryContainer;
}

QColor ThemeManager::onSecondaryContainerColor() const {
	if (!_impl->liveSchemeSync) {
		const auto pal = style::main_palette::get();
		return BestContrastFg(
			secondaryContainerColor(),
			{ pal->windowFg()->c, pal->windowFgActive()->c },
			4.5);
	}
	return _impl->tokens.onSecondaryContainer;
}

QColor ThemeManager::tertiaryColor() const {
	if (!_impl->liveSchemeSync) {
		return style::main_palette::get()->windowActiveTextFg()->c;
	}
	return _impl->tokens.tertiary;
}

QColor ThemeManager::outlineVariantColor() const {
	if (!_impl->liveSchemeSync) {
		const auto pal = style::main_palette::get();
		const auto bg = pal->windowBg()->c;
		return BlendColors(
			bg,
			CompositeOver(pal->windowSubTextFg()->c, bg),
			0.45);
	}
	return _impl->tokens.outlineVariant;
}

namespace {

void DrawSmoothCardShadow(
		QPainter &p,
		const QRectF &cardRect,
		float64 radius,
		bool dark) {
	const auto shadowRect = cardRect.translated(
		0.,
		float64(style::ConvertScale(1)));
	struct ShadowRing {
		float64 spreadDp;
		int alphaDark;
	};
	constexpr auto kRings = std::array<ShadowRing, 10>{{
		{ 8.0, 3 },
		{ 7.2, 2 },
		{ 6.4, 4 },
		{ 5.6, 6 },
		{ 4.8, 8 },
		{ 4.0, 10 },
		{ 3.2, 11 },
		{ 2.4, 12 },
		{ 1.6, 11 },
		{ 0.8, 8 },
	}};
	for (const auto &ring : kRings) {
		const auto s = float64(style::ConvertScale(ring.spreadDp));
		const auto alpha = dark
			? ring.alphaDark
			: std::max(1, int(std::lround(ring.alphaDark * 0.55)));
		p.setPen(QPen(
			QColor(0, 0, 0, alpha),
			s * 2.,
			Qt::SolidLine,
			Qt::RoundCap,
			Qt::RoundJoin));
		p.drawRoundedRect(shadowRect, radius, radius);
	}
}

struct ActiveCardRect {
	QRectF rect;
	float64 radius = 0.;

	[[nodiscard]] bool operator==(const ActiveCardRect &other) const {
		return (rect == other.rect)
			&& (std::abs(radius - other.radius) < 0.01);
	}
};

struct HostShadowState {
	struct CardEntry {
		QPointer<QWidget> card;
		int radiusDp = 28;
	};
	std::vector<CardEntry> cards;
	Ui::RpWidget *overlay = nullptr;
	QPixmap cache;
	QSize cacheSize;
	qreal cacheDpr = 0.;
	bool cacheDark = false;
	std::vector<ActiveCardRect> cacheCards;
	QRegion lastMask;
	Fn<bool()> syncMask;
};

[[nodiscard]] base::flat_map<QWidget*, HostShadowState*> &HostShadowStates() {
	static base::flat_map<QWidget*, HostShadowState*> map;
	return map;
}

[[nodiscard]] std::vector<ActiveCardRect> CollectActiveCards(
		QWidget *host,
		HostShadowState *state) {
	auto activeCards = std::vector<ActiveCardRect>();
	auto &entries = state->cards;
	entries.erase(
		std::remove_if(entries.begin(), entries.end(), [](const auto &e) {
			return e.card.isNull();
		}),
		entries.end());
	for (const auto &entry : entries) {
		const auto w = entry.card.data();
		if (!w
			|| !w->isVisible()
			|| w->parentWidget() != host
			|| w->y() <= 0
			|| w->width() < 2
			|| w->height() < 2) {
			continue;
		}
		const auto rect = QRectF(w->geometry());
		const auto r = std::min(
			float64(style::ConvertScale(entry.radiusDp)),
			std::min(rect.width(), rect.height()) / 2.);
		activeCards.push_back({ rect, r });
	}
	return activeCards;
}

[[nodiscard]] Ui::RpWidget *RegisterCardForHostShadow(
		not_null<QWidget*> card,
		int radiusDp) {
	constexpr auto kHostShadowName = "caelestia_cards_shadow_overlay";
	const auto host = card->parentWidget();
	if (!host) {
		return nullptr;
	}
	auto &states = HostShadowStates();
	auto state = states.contains(host) ? states[host] : nullptr;
	if (!state) {
		const auto overlay = Ui::CreateChild<Ui::RpWidget>(host);
		overlay->setObjectName(QLatin1String(kHostShadowName));
		overlay->setAttribute(Qt::WA_TransparentForMouseEvents);
		overlay->setAttribute(Qt::WA_NoSystemBackground);
		overlay->setAttribute(Qt::WA_OpaquePaintEvent, false);

		state = overlay->lifetime().make_state<HostShadowState>();
		state->overlay = overlay;
		states.emplace(host, state);
		QObject::connect(overlay, &QObject::destroyed, [host] {
			HostShadowStates().erase(host);
		});

		const auto updateHostMask = [host, overlay, state]() -> bool {
			if (!overlay->isVisible() || overlay->size().isEmpty()) {
				return false;
			}
			const auto activeCards = CollectActiveCards(host, state);
			QRegion mask(overlay->rect());
			for (const auto &c : activeCards) {
				const auto rInt = int(std::ceil(c.radius)) + 2;
				const auto aligned = c.rect.toAlignedRect();
				const auto innerH = aligned.adjusted(rInt, 2, -rInt, -2);
				const auto innerV = aligned.adjusted(2, rInt, -2, -rInt);
				if (innerH.isValid()) {
					mask -= innerH;
				}
				if (innerV.isValid()) {
					mask -= innerV;
				}
			}
			if (mask != state->lastMask) {
				state->lastMask = mask;
				overlay->setMask(mask);
				return true;
			}
			return false;
		};
		state->syncMask = updateHostMask;

		const auto syncOverlay = [=] {
			const auto active = ThemeManager::Instance().floatingPanels()
				&& (Caelestia::PanelEdgeStyle() == 0);
			const auto targetRect = host->rect();
			const auto geometryChanged = (overlay->geometry() != targetRect);
			if (geometryChanged) {
				overlay->setGeometry(targetRect);
			}
			const auto visibilityChanged = (overlay->isVisible() != active);
			if (visibilityChanged) {
				overlay->setVisible(active);
			}
			if (active) {
				const auto maskChanged = updateHostMask();
				const auto &theme = ThemeManager::Instance();
				const auto dark = theme.liveSchemeSync()
					? theme.currentScheme().dark
					: IsDarkColor(theme.surfaceColor());
				if (visibilityChanged
					|| geometryChanged
					|| maskChanged
					|| state->cache.isNull()
					|| state->cacheDark != dark) {
					overlay->update();
				}
			}
		};

		class HostResizeFilter final : public QObject {
		public:
			HostResizeFilter(QObject *parent, Fn<void()> onSync)
			: QObject(parent)
			, _onSync(std::move(onSync)) {
			}

		protected:
			bool eventFilter(QObject *watched, QEvent *event) override {
				const auto type = event->type();
				if (type == QEvent::Resize || type == QEvent::Show) {
					_onSync();
				}
				return QObject::eventFilter(watched, event);
			}

		private:
			Fn<void()> _onSync;

		};
		host->installEventFilter(new HostResizeFilter(overlay, syncOverlay));

		ThemeManager::Instance().layoutChanges(
		) | rpl::on_next(syncOverlay, overlay->lifetime());

		style::PaletteChanged(
		) | rpl::on_next(syncOverlay, overlay->lifetime());

		Caelestia::Config::Instance().changes(
		) | rpl::on_next([=](const QString &key) {
			if (key == u"panel_edge_style"_q) {
				syncOverlay();
			}
		}, overlay->lifetime());

		overlay->paintRequest(
		) | rpl::on_next([=](QRect clip) {
			if (!ThemeManager::Instance().floatingPanels()
				|| Caelestia::PanelEdgeStyle() != 0
				|| overlay->size().isEmpty()) {
				return;
			}
			const auto activeCards = CollectActiveCards(host, state);
			if (activeCards.empty()) {
				return;
			}
			const auto clipF = QRectF(clip);
			for (const auto &c : activeCards) {
				const auto innerH = c.rect.adjusted(c.radius, 0., -c.radius, 0.);
				const auto innerV = c.rect.adjusted(0., c.radius, 0., -c.radius);
				if (innerH.contains(clipF) || innerV.contains(clipF)) {
					return;
				}
			}
			const auto dpr = overlay->devicePixelRatioF();
			const auto &theme = ThemeManager::Instance();
			const auto dark = theme.liveSchemeSync()
				? theme.currentScheme().dark
				: IsDarkColor(theme.surfaceColor());
			if (state->cache.isNull()
				|| state->cacheSize != overlay->size()
				|| state->cacheDpr != dpr
				|| state->cacheDark != dark
				|| state->cacheCards != activeCards) {
				const auto pxW = std::max(1, qRound(overlay->width() * dpr));
				const auto pxH = std::max(1, qRound(overlay->height() * dpr));
				QPixmap pm(pxW, pxH);
				pm.setDevicePixelRatio(dpr);
				pm.fill(Qt::transparent);

				QPainterPath outsideClip;
				outsideClip.addRect(QRectF(overlay->rect()));
				for (const auto &c : activeCards) {
					QPainterPath cardPath;
					cardPath.addRoundedRect(c.rect, c.radius, c.radius);
					outsideClip = outsideClip.subtracted(cardPath);
				}
				QPainter pmPainter(&pm);
				PainterHighQualityEnabler hq(pmPainter);
				pmPainter.setClipPath(outsideClip, Qt::IntersectClip);
				pmPainter.setBrush(Qt::NoBrush);
				for (const auto &c : activeCards) {
					DrawSmoothCardShadow(pmPainter, c.rect, c.radius, dark);
				}
				pmPainter.end();

				state->cache = std::move(pm);
				state->cacheSize = overlay->size();
				state->cacheDpr = dpr;
				state->cacheDark = dark;
				state->cacheCards = activeCards;
			}
			QPainter p(overlay);
			p.drawPixmap(
				clip,
				state->cache,
				QRectF(
					clip.x() * dpr,
					clip.y() * dpr,
					clip.width() * dpr,
					clip.height() * dpr));
		}, overlay->lifetime());

		syncOverlay();
	}

	const auto already = std::any_of(
		state->cards.begin(),
		state->cards.end(),
		[&](const auto &e) { return e.card.data() == card.get(); });
	if (!already) {
		state->cards.push_back({ card.get(), radiusDp });
	}
	if (state->syncMask) {
		state->syncMask();
	}
	state->overlay->update();
	return state->overlay;
}

} // namespace

void AttachCardOverlay(
		not_null<QWidget*> parent,
		int radiusDp,
		QMargins insetDp) {
	constexpr auto kOverlayName = "caelestia_card_overlay";
	if (parent->findChild<Ui::RpWidget*>(
			QLatin1String(kOverlayName),
			Qt::FindDirectChildrenOnly)) {
		return;
	}
	const auto hostShadow = insetDp.isNull()
		? QPointer<Ui::RpWidget>(RegisterCardForHostShadow(parent, radiusDp))
		: QPointer<Ui::RpWidget>();
	const auto overlay = Ui::CreateChild<Ui::RpWidget>(parent.get());
	overlay->setObjectName(QLatin1String(kOverlayName));
	overlay->setAttribute(Qt::WA_TransparentForMouseEvents);
	overlay->setAttribute(Qt::WA_NoSystemBackground);
	overlay->setAttribute(Qt::WA_OpaquePaintEvent, false);

	struct CardOverlayCache {
		QPixmap cache;
		QSize size;
		qreal dpr = 0.;
		QColor surface;
		QColor outline;
		int edgeStyle = -1;
		bool dark = false;
		QRegion lastMask;
	};
	const auto cache = overlay->lifetime().make_state<CardOverlayCache>();

	class OverlayEventFilter final : public QObject {
	public:
		OverlayEventFilter(
			not_null<QWidget*> parentWidget,
			not_null<Ui::RpWidget*> overlayWidget,
			QPointer<Ui::RpWidget> hostShadowWidget,
			QMargins insetDp,
			int radiusDp,
			CardOverlayCache *cache)
		: QObject(overlayWidget.get())
		, _parent(parentWidget)
		, _overlay(overlayWidget)
		, _hostShadow(std::move(hostShadowWidget))
		, _insetDp(insetDp)
		, _radiusDp(radiusDp)
		, _cache(cache) {
		}

		void sync(bool forceRaise = false, bool parentMoved = false) {
			if (_syncing) {
				return;
			}
			_syncing = true;
			const auto guard = gsl::finally([&] { _syncing = false; });

			const auto active = ThemeManager::Instance().floatingPanels()
				&& (!_insetDp.isNull() || _parent->y() > 0);
			const auto visibilityChanged = (_overlay->isVisible() != active);
			const auto targetRect = _parent->rect();
			const auto geometryChanged = (_overlay->geometry() != targetRect);
			if (geometryChanged) {
				_overlay->setGeometry(targetRect);
			}
			if (visibilityChanged) {
				_overlay->setVisible(active);
				_parent->update();
				if (!active) {
					for (auto *child : _parent->findChildren<QWidget*>(
							QString(),
							Qt::FindDirectChildrenOnly)) {
						if (child != _overlay.get() && child->isVisible()) {
							child->update();
						}
					}
				}
			}
			auto maskChanged = false;
			if (active) {
				const auto inset = QMargins(
					style::ConvertScale(_insetDp.left()),
					style::ConvertScale(_insetDp.top()),
					style::ConvertScale(_insetDp.right()),
					style::ConvertScale(_insetDp.bottom()));
				const auto cardRectInt = targetRect.marginsRemoved(inset);
				QRegion mask(targetRect);
				if (cardRectInt.isValid()
					&& cardRectInt.width() >= 2
					&& cardRectInt.height() >= 2) {
					const auto r = std::min(
						float64(style::ConvertScale(_radiusDp)),
						std::min(cardRectInt.width(), cardRectInt.height()) / 2.);
					const auto rInt = int(std::ceil(r)) + 2;
					const auto innerH = cardRectInt.adjusted(rInt, 2, -rInt, -2);
					const auto innerV = cardRectInt.adjusted(2, rInt, -2, -rInt);
					if (innerH.isValid()) {
						mask -= innerH;
					}
					if (innerV.isValid()) {
						mask -= innerV;
					}
				}
				if (mask != _cache->lastMask) {
					_cache->lastMask = mask;
					_overlay->setMask(mask);
					maskChanged = true;
				}
				if (forceRaise || visibilityChanged || geometryChanged) {
					_overlay->raise();
				}
				const auto &theme = ThemeManager::Instance();
				const auto surface = theme.surfaceColor();
				const auto outline = theme.outlineVariantColor();
				const auto edgeStyle = Caelestia::PanelEdgeStyle();
				const auto dark = theme.liveSchemeSync()
					? theme.currentScheme().dark
					: IsDarkColor(surface);
				const auto visualChanged = _cache->cache.isNull()
					|| _cache->size != _overlay->size()
					|| _cache->surface != surface
					|| _cache->outline != outline
					|| _cache->edgeStyle != edgeStyle
					|| _cache->dark != dark;
				if (visibilityChanged || geometryChanged || maskChanged || visualChanged) {
					_overlay->update();
				}
			}
			if (_hostShadow) {
				auto hostMaskChanged = false;
				if (const auto host = _parent->parentWidget()) {
					auto &states = HostShadowStates();
					if (const auto it = states.find(host); it != states.end()) {
						if (it->second->syncMask) {
							hostMaskChanged = it->second->syncMask();
						}
					}
				}
				if (visibilityChanged || geometryChanged || parentMoved || hostMaskChanged) {
					_hostShadow->update();
				}
			}
		}

	protected:
		bool eventFilter(QObject *watched, QEvent *event) override {
			if (watched == _parent) {
				switch (event->type()) {
				case QEvent::Show:
					sync(true);
					break;
				case QEvent::Move:
					sync(false, true);
					break;
				case QEvent::Hide:
				case QEvent::Resize:
					sync();
					break;
				case QEvent::ChildAdded:
					if (!_syncing
						&& static_cast<QChildEvent*>(event)->child()
							!= _overlay.get()) {
						sync(true);
					}
					break;
				default:
					break;
				}
			}
			return QObject::eventFilter(watched, event);
		}

	private:
		not_null<QWidget*> _parent;
		not_null<Ui::RpWidget*> _overlay;
		QPointer<Ui::RpWidget> _hostShadow;
		QMargins _insetDp;
		int _radiusDp = 28;
		CardOverlayCache *_cache = nullptr;
		bool _syncing = false;

	};

	const auto filter = new OverlayEventFilter(
		parent,
		overlay,
		hostShadow,
		insetDp,
		radiusDp,
		cache);
	parent->installEventFilter(filter);

	ThemeManager::Instance().layoutChanges(
	) | rpl::on_next([filter] {
		filter->sync();
	}, overlay->lifetime());

	style::PaletteChanged(
	) | rpl::on_next([filter] {
		filter->sync();
	}, overlay->lifetime());

	Caelestia::Config::Instance().changes(
	) | rpl::on_next([overlay](const QString &key) {
		if (key == u"panel_edge_style"_q) {
			overlay->update();
		}
	}, overlay->lifetime());

	overlay->paintRequest(
	) | rpl::on_next([=](QRect clip) {
		if (!ThemeManager::Instance().floatingPanels()
			|| (insetDp.isNull() && parent->y() <= 0)
			|| overlay->size().isEmpty()) {
			return;
		}
		const auto inset = QMargins(
			style::ConvertScale(insetDp.left()),
			style::ConvertScale(insetDp.top()),
			style::ConvertScale(insetDp.right()),
			style::ConvertScale(insetDp.bottom()));
		const auto cardRect = QRectF(overlay->rect().marginsRemoved(inset));
		if (!cardRect.isValid()
			|| cardRect.width() < 2.
			|| cardRect.height() < 2.) {
			return;
		}
		const auto &theme = ThemeManager::Instance();
		const auto surface = theme.surfaceColor();
		const auto outline = theme.outlineVariantColor();
		const auto edgeStyle = Caelestia::PanelEdgeStyle();
		const auto dark = theme.liveSchemeSync()
			? theme.currentScheme().dark
			: IsDarkColor(surface);
		const auto dpr = overlay->devicePixelRatioF();
		if (cache->cache.isNull()
			|| cache->size != overlay->size()
			|| cache->dpr != dpr
			|| cache->surface != surface
			|| cache->outline != outline
			|| cache->edgeStyle != edgeStyle
			|| cache->dark != dark) {
			const auto r = std::min(
				float64(style::ConvertScale(radiusDp)),
				std::min(cardRect.width(), cardRect.height()) / 2.);
			const auto pxW = std::max(1, qRound(overlay->width() * dpr));
			const auto pxH = std::max(1, qRound(overlay->height() * dpr));
			QPixmap pm(pxW, pxH);
			pm.setDevicePixelRatio(dpr);
			pm.fill(Qt::transparent);

			QPainter pmPainter(&pm);
			PainterHighQualityEnabler hq(pmPainter);
			QPainterPath maskPath;
			maskPath.setFillRule(Qt::OddEvenFill);
			maskPath.addRect(QRectF(overlay->rect()));
			maskPath.addRoundedRect(cardRect, r, r);
			pmPainter.setPen(Qt::NoPen);
			pmPainter.setBrush(surface);
			pmPainter.drawPath(maskPath);
			if (edgeStyle == 0) {
				if (!insetDp.isNull()) {
					pmPainter.save();
					pmPainter.setClipPath(maskPath, Qt::IntersectClip);
					pmPainter.setBrush(Qt::NoBrush);
					DrawSmoothCardShadow(pmPainter, cardRect, r, dark);
					pmPainter.restore();
				}
				auto innerDepth = QColor(0, 0, 0, dark ? 18 : 12);
				pmPainter.setBrush(Qt::NoBrush);
				pmPainter.setPen(QPen(innerDepth, std::max(1., float64(st::lineWidth))));
				pmPainter.drawRoundedRect(cardRect.adjusted(0.5, 0.5, -0.5, -0.5), r, r);
			} else if (edgeStyle == 1) {
				auto border = outline;
				if (border.isValid()) {
					border.setAlphaF(dark ? 0.18 : 0.12);
					pmPainter.setBrush(Qt::NoBrush);
					pmPainter.setPen(QPen(border, std::max(1., float64(st::lineWidth))));
					pmPainter.drawRoundedRect(cardRect.adjusted(0.5, 0.5, -0.5, -0.5), r, r);
				}
			}
			pmPainter.end();

			cache->cache = std::move(pm);
			cache->size = overlay->size();
			cache->dpr = dpr;
			cache->surface = surface;
			cache->outline = outline;
			cache->edgeStyle = edgeStyle;
			cache->dark = dark;
		}
		QPainter p(overlay);
		p.drawPixmap(
			clip,
			cache->cache,
			QRectF(
				clip.x() * dpr,
				clip.y() * dpr,
				clip.width() * dpr,
				clip.height() * dpr));
	}, overlay->lifetime());

	filter->sync(true);
}

} // namespace Caelestia
