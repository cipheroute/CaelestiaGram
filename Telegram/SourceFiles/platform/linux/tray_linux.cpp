/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "platform/linux/tray_linux.h"

#include "base/invoke_queued.h"
#include "base/qt_signal_producer.h"
#include "base/platform/linux/base_linux_dbus_utilities.h"
#include "caelestia/caelestia_app_icon.h"
#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_theme.h"
#include "core/application.h"
#include "core/sandbox.h"
#include "core/version.h"
#include "platform/platform_specific.h"
#include "tray.h"
#include "ui/painter.h"
#include "ui/style/style_core.h"
#include "ui/ui_utility.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_controller.h"

#include <QtCore/QCoreApplication>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QMenu>
#include <QtWidgets/QSystemTrayIcon>

#include <algorithm>
#include <gio/gio.hpp>

namespace Platform {
namespace {

using namespace gi::repository;

[[nodiscard]] QString PanelIconName(int counter, bool muted) {
	return ApplicationIconName() + ((counter > 0)
		? (muted
			? u"-mute"_q
			: u"-attention"_q)
		: QString()) + u"-symbolic"_q;
}

[[nodiscard]] QPainterPath ParseSvgPath(const QString &d) {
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

struct TrayLogoPaths {
	QPainterPath whiteBody;
	QPainterPath upperC;
	QPainterPath star1;
	QPainterPath star2;
	QPainterPath star3;
	QRectF bounds;
};

[[nodiscard]] const TrayLogoPaths &GetTrayLogoPaths() {
	static const TrayLogoPaths paths = [] {
		TrayLogoPaths r;
		r.whiteBody = ParseSvgPath(
			u"M759.77 386.377 C768.178 384.176 777.088 387.2 782.42 394.063 C787.753 400.926 788.481 410.307 784.271 417.91 L644.796 669.818 C641.518 675.74 635.759 679.883 629.102 681.109 C622.445 682.336 615.589 680.517 610.415 676.153 L564.929 637.784 C541.402 617.95 509.79 610.605 479.929 618.036 C461.974 622.505 445.039 626.561 427.035 630.828 C407.561 635.453 392.413 650.751 387.979 670.269 C383.544 689.788 390.597 710.129 406.161 722.714 C454.862 762.07 517.671 779.531 579.697 770.957 C641.722 762.382 697.439 728.536 733.636 677.443 C738.939 669.959 749.145 667.885 756.948 672.706 C764.751 677.527 767.463 687.583 763.142 695.674 C724.072 768.834 655.678 821.88 575.098 841.521 C494.518 861.161 409.386 845.535 341.034 798.558 C283.539 759.043 236.908 722.615 168.1 711.1 C91.337 698.254 114.267 671.614 171.72 649.56 C259.324 615.932 340.474 598.472 428.425 577.474 C438.06 575.174 445.579 567.646 447.866 558.008 C450.154 548.37 446.821 538.266 439.247 531.881 L408.581 506.014 C403.722 501.916 401.552 495.451 402.954 489.251 C404.356 483.051 409.096 478.149 415.245 476.54 Z M683.513 435.333 L462.152 493.264 C458.228 494.291 455.203 497.419 454.309 501.376 C453.415 505.333 454.8 509.458 457.902 512.073 L510.213 556.175 C514.241 559.57 520.034 559.875 524.395 556.921 L688.302 445.894 C690.674 444.287 691.543 441.205 690.36 438.595 C689.177 435.985 686.285 434.608 683.513 435.333 Z M726.345 441.522 L547.561 568.42 C544.593 570.527 542.767 573.889 542.616 577.525 C542.464 581.161 544.005 584.663 546.787 587.009 L612.9 642.747 C615.384 644.841 618.675 645.713 621.87 645.124 C625.064 644.535 627.828 642.546 629.401 639.704 L734.896 449.168 C736.226 446.766 735.717 443.764 733.671 441.934 C731.624 440.104 728.583 439.933 726.345 441.522 Z"_q);
		r.upperC = ParseSvgPath(
			u"M343.617 580.453 C290.224 593.463 240.131 606.995 188.392 625.522 C184.814 626.803 183.613 622.791 185.052 620.489 C210.286 580.105 211.037 546.965 220.531 500.302 C239.838 405.404 305.027 326.297 394.485 289.208 C483.943 252.119 585.982 261.894 666.771 315.292 C674.043 320.097 676.312 329.737 671.947 337.281 C667.582 344.826 658.095 347.663 650.304 343.755 C586.286 311.641 510.858 311.666 446.862 343.825 C382.867 375.983 337.831 436.491 325.394 507.023 C320.373 535.5 331.474 550.277 343.756 573.377 C345.456 576.573 347.31 579.553 343.617 580.453 Z"_q);
		r.star1 = ParseSvgPath(
			u"M747.3 157.693 C753.193 198.279 775.517 221.658 814.27 227.83 C775.517 234.002 753.193 257.381 747.3 297.967 C741.407 257.381 719.083 234.002 680.33 227.83 C719.083 221.658 741.407 198.279 747.3 157.693 Z"_q);
		r.star2 = ParseSvgPath(
			u"M868.57 264.03 C872.154 288.12 885.729 301.997 909.295 305.66 C885.729 309.323 872.154 323.2 868.57 347.29 C864.986 323.2 851.411 309.323 827.845 305.66 C851.411 301.997 864.986 288.12 868.57 264.03 Z"_q);
		r.star3 = ParseSvgPath(
			u"M866.76 653.633 C869.388 671.176 879.343 681.282 896.625 683.95 C879.343 686.618 869.388 696.724 866.76 714.268 C864.132 696.724 854.177 686.618 836.895 683.95 C854.177 681.282 864.132 671.176 866.76 653.633 Z"_q);
		r.bounds = r.whiteBody.boundingRect()
			.united(r.upperC.boundingRect())
			.united(r.star1.boundingRect())
			.united(r.star2.boundingRect())
			.united(r.star3.boundingRect());
		return r;
	}();
	return paths;
}

[[nodiscard]] QImage RenderTrayLogo(
		int size,
		QColor bodyColor,
		QColor primaryColor,
		bool monochrome) {
	QImage img(size, size, QImage::Format_ARGB32_Premultiplied);
	img.fill(Qt::transparent);

	QPainter p(&img);
	p.setRenderHint(QPainter::Antialiasing, true);
	p.setRenderHint(QPainter::SmoothPixmapTransform, true);

	const auto &logo = GetTrayLogoPaths();
	const auto maxDim = std::max(logo.bounds.width(), logo.bounds.height());
	const auto pad = float64(size) * 0.02;
	const auto scale = (maxDim > 0.)
		? ((float64(size) - 2.0 * pad) / maxDim)
		: 1.0;

	p.translate(float64(size) / 2.0, float64(size) / 2.0);
	p.scale(scale, scale);
	p.translate(-logo.bounds.center().x(), -logo.bounds.center().y());
	p.setPen(Qt::NoPen);
	p.setBrush(bodyColor);
	p.drawPath(logo.whiteBody);
	p.setBrush(monochrome ? bodyColor : primaryColor);
	p.drawPath(logo.upperC);
	p.drawPath(logo.star1);
	p.drawPath(logo.star2);
	p.drawPath(logo.star3);

	return img;
}

} // namespace

class IconGraphic final {
public:
	explicit IconGraphic();
	~IconGraphic();

	void updateState();
	[[nodiscard]] bool isRefreshNeeded() const;
	[[nodiscard]] QIcon trayIcon();

private:
	struct State {
		bool monochrome = false;
		QColor bodyColor;
		QColor primaryColor;
		QColor accentColor;
		QString appIcon;
		bool appIconSquare = false;
	};

	const int _iconSizes[7];

	QIcon _trayIcon;
	State _current;
	State _new;

};

IconGraphic::IconGraphic()
: _iconSizes{ 16, 22, 32, 48, 64, 128, 256 } {
	updateState();
}

IconGraphic::~IconGraphic() = default;

void IconGraphic::updateState() {
	_new.monochrome = Core::App().settings().trayIconMonochrome();
	_new.bodyColor = st::windowFg->c;
	_new.primaryColor = Caelestia::ThemeManager::Instance().primaryColor();
	if (!_new.primaryColor.isValid()) {
		_new.primaryColor = _new.bodyColor;
	}
	_new.accentColor = st::windowBgActive->c;
	_new.appIcon = Caelestia::String(u"app_icon"_q);
	_new.appIconSquare = Caelestia::Bool(u"app_icon_square"_q);
}

bool IconGraphic::isRefreshNeeded() const {
	return _trayIcon.isNull()
		|| _new.monochrome != _current.monochrome
		|| _new.bodyColor != _current.bodyColor
		|| _new.primaryColor != _current.primaryColor
		|| _new.accentColor != _current.accentColor
		|| _new.appIcon != _current.appIcon
		|| _new.appIconSquare != _current.appIconSquare;
}

QIcon IconGraphic::trayIcon() {
	if (!isRefreshNeeded()) {
		return _trayIcon;
	}

	const auto guard = gsl::finally([&] {
		_current = _new;
	});

	QIcon result;
	if (!_new.appIcon.isEmpty() || _new.appIconSquare) {
		const auto base = Caelestia::AppIcon::Current(128);
		for (const auto iconSize : _iconSizes) {
			result.addPixmap(Ui::PixmapFromImage(base.scaled(
				iconSize,
				iconSize,
				Qt::IgnoreAspectRatio,
				Qt::SmoothTransformation)));
		}
	} else {
		for (const auto iconSize : _iconSizes) {
			result.addPixmap(Ui::PixmapFromImage(RenderTrayLogo(
				iconSize,
				_new.bodyColor,
				_new.primaryColor,
				_new.monochrome)));
		}
	}

	_trayIcon = result;
	return _trayIcon;
}

class TrayEventFilter final : public QObject {
public:
	TrayEventFilter(not_null<QObject*> parent);

	[[nodiscard]] rpl::producer<> contextMenuFilters() const;

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	const QString _iconObjectName;
	rpl::event_stream<> _contextMenuFilters;

};

TrayEventFilter::TrayEventFilter(not_null<QObject*> parent)
: QObject(parent)
, _iconObjectName("QSystemTrayIconSys") {
	parent->installEventFilter(this);
}

bool TrayEventFilter::eventFilter(QObject *obj, QEvent *event) {
	if (event->type() == QEvent::MouseButtonPress
		&& obj->objectName() == _iconObjectName) {
		const auto m = static_cast<QMouseEvent*>(event);
		if (m->button() == Qt::RightButton) {
			Core::Sandbox::Instance().customEnterFromEventLoop([&] {
				_contextMenuFilters.fire({});
			});
			return true;
		}
	}
	return false;
}

rpl::producer<> TrayEventFilter::contextMenuFilters() const {
	return _contextMenuFilters.events();
}

Tray::Tray() {
	auto connection = Gio::bus_get_sync(Gio::BusType::SESSION_, nullptr);
	if (connection) {
		_sniWatcher = std::make_unique<base::Platform::DBus::ServiceWatcher>(
			connection.gobj_(),
			"org.kde.StatusNotifierWatcher",
			[=](
					const std::string &service,
					const std::string &oldOwner,
					const std::string &newOwner) {
				Core::Sandbox::Instance().customEnterFromEventLoop([&] {
					if (hasIcon()) {
						destroyIcon();
						createIcon();
					}
				});
			});
	}

	rpl::merge(
		style::PaletteChanged(),
		Caelestia::ThemeManager::Instance().schemeChanges() | rpl::to_empty,
		Caelestia::Config::Instance().changes(
		) | rpl::filter([](const QString &key) {
			return (key == u"app_icon"_q) || (key == u"app_icon_square"_q);
		}) | rpl::to_empty
	) | rpl::on_next([=] {
		updateIcon();
	}, _lifetime);
}

void Tray::createIcon() {
	if (!_icon) {
		LOG(("System tray available: %1").arg(Logs::b(TrayIconSupported())));

		if (!_iconGraphic) {
			_iconGraphic = std::make_unique<IconGraphic>();
		}

		const auto showCustom = [=] {
			_aboutToShowRequests.fire({});
			InvokeQueued(_menuCustom.get(), [=] {
				_menuCustom->popup(QCursor::pos());
			});
		};

		_icon = base::make_unique_q<QSystemTrayIcon>(nullptr);
		_icon->setIcon(_iconGraphic->trayIcon());
		_icon->setToolTip(Core::TrayIconToolTip());

		using Reason = QSystemTrayIcon::ActivationReason;
		base::qt_signal_producer(
			_icon.get(),
			&QSystemTrayIcon::activated
		) | rpl::on_next([=](Reason reason) {
			if (reason == QSystemTrayIcon::Context) {
				showCustom();
			} else {
				_iconClicks.fire({});
			}
		}, _lifetime);

		_icon->setContextMenu(_menu.get());

		if (!_eventFilter) {
			_eventFilter = base::make_unique_q<TrayEventFilter>(
				QCoreApplication::instance());
			_eventFilter->contextMenuFilters(
			) | rpl::on_next([=] {
				showCustom();
			}, _lifetime);
		}
	}
	updateIcon();

	_icon->show();
}

void Tray::destroyIcon() {
	_icon = nullptr;
}

void Tray::updateIcon() {
	if (!_icon || !_iconGraphic) {
		return;
	}

	_iconGraphic->updateState();
	if (_iconGraphic->isRefreshNeeded()) {
		_icon->setIcon(_iconGraphic->trayIcon());
	}
	_icon->setToolTip(Core::TrayIconToolTip());
}

void Tray::createMenu() {
	if (!_menu) {
		_menu = base::make_unique_q<QMenu>(nullptr);
	}
	if (!_menuCustom) {
		_menuCustom = base::make_unique_q<Ui::PopupMenu>(nullptr);
		_menuCustom->deleteOnHide(false);
	}
}

void Tray::destroyMenu() {
	_menuCustom = nullptr;
	if (_menu) {
		_menu->clear();
	}
	_actionsLifetime.destroy();
}

void Tray::addAction(rpl::producer<QString> text, Fn<void()> &&callback) {
	if (_menuCustom) {
		const auto action = _menuCustom->addAction(QString(), callback);
		rpl::duplicate(
			text
		) | rpl::on_next([=](const QString &text) {
			action->setText(text);
		}, _actionsLifetime);
	}

	if (_menu) {
		const auto action = _menu->addAction(QString(), std::move(callback));
		std::move(
			text
		) | rpl::on_next([=](const QString &text) {
			action->setText(text);
		}, _actionsLifetime);
	}
}

void Tray::showTrayMessage() const {
}

bool Tray::hasTrayMessageSupport() const {
	return false;
}

rpl::producer<> Tray::aboutToShowRequests() const {
	return rpl::merge(
		_aboutToShowRequests.events(),
		_menu
			? base::qt_signal_producer(_menu.get(), &QMenu::aboutToShow)
			: rpl::never<>() | rpl::type_erased);
}

rpl::producer<> Tray::showFromTrayRequests() const {
	return rpl::never<>();
}

rpl::producer<> Tray::hideToTrayRequests() const {
	return rpl::never<>();
}

rpl::producer<> Tray::iconClicks() const {
	return _iconClicks.events();
}

bool Tray::hasIcon() const {
	return _icon;
}

rpl::lifetime &Tray::lifetime() {
	return _lifetime;
}

Tray::~Tray() = default;

bool HasMonochromeSetting() {
	return QIcon::hasThemeIcon(
		PanelIconName(
			Core::App().unreadBadge(),
			Core::App().unreadBadgeMuted()));
}

} // namespace Platform
