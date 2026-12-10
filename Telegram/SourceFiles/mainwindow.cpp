/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mainwindow.h"

#include "api/api_updates.h"
#include "apiwrap.h"
#include "base/event_filter.h"
#include "base/options.h"
#include "boxes/connection_box.h"
#include "caelestia/caelestia_theme.h"
#include "core/application.h"
#include "core/sandbox.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_session.h"
#include "dialogs/ui/dialogs_layout.h"
#include "export/export_manager.h"
#include "history/history.h"
#include "history/history_drag_area.h"
#include "inline_bots/bot_attach_web_view.h" // AttachWebView::cancel.
#include "intro/intro_widget.h"
#include "lang/lang_cloud_manager.h"
#include "lang/lang_instance.h"
#include "main/main_account.h" // Account::sessionValue.
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mainwidget.h"
#include "settings/sections/settings_caelestia.h"
#include "settings/settings_intro.h"
#include "storage/localstorage.h"
#include "storage/storage_account.h"
#include "ui/boxes/confirm_box.h"
#include "ui/effects/animation_value.h"
#include "ui/effects/animations.h"
#include "ui/effects/layer_backdrop.h"
#include "ui/painter.h"

#include <QtCore/QElapsedTimer>
#include <QtGui/QPainterPath>

#include <algorithm>
#include <array>
#include <cmath>
#include "ui/widgets/buttons.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/shadow.h"
#include "ui/widgets/tooltip.h"
#include "ui/emoji_config.h"
#include "ui/ui_utility.h"
#include "wallet/wallet_panel.h"
#include "window/themes/window_theme.h"
#include "window/themes/window_theme_warning.h"
#include "window/notifications_manager.h"
#include "window/window_controller.h" // App::wnd.
#include "window/window_main_menu.h"
#include "window/window_media_preview.h"
#include "window/window_session_controller.h"
#include "window/window_setup_email.h"

#include "styles/style_window.h"

#include <QtGui/QWindow>

namespace {

// Code for testing languages is F7-F6-F7-F8
void FeedLangTestingKey(int key) {
	static auto codeState = 0;
	if ((codeState == 0 && key == Qt::Key_F7)
		|| (codeState == 1 && key == Qt::Key_F6)
		|| (codeState == 2 && key == Qt::Key_F7)
		|| (codeState == 3 && key == Qt::Key_F8)) {
		++codeState;
	} else {
		codeState = 0;
	}
	if (codeState == 4) {
		codeState = 0;
		Lang::CurrentCloudManager().switchToTestLanguage();
	}
}

base::options::toggle AutoScrollInactiveChat({
	.id = kOptionAutoScrollInactiveChat,
	.name = "Mark as read of inactive chat",
	.description = "Mark new messages as read and scroll the chat "
		"even when the window is not in focus.",
});

} // namespace

const char kOptionAutoScrollInactiveChat[]
	= "auto-scroll-inactive-chat";

[[nodiscard]] float64 SplashShapeRadius(int shapeIdx, float64 theta) {
	switch (shapeIdx % 6) {
	case 0: // SoftBurst (10-lobe)
		return 0.84 + 0.16 * std::cos(10.0 * theta);
	case 1: // Cookie 4-sided
		return 0.86 + 0.14 * std::cos(4.0 * theta);
	case 2: // Sunny (8-lobe)
		return 0.87 + 0.13 * std::cos(8.0 * theta);
	case 3: // Soft Pentagon
		return 0.89 + 0.11 * std::cos(5.0 * theta);
	case 4: // Cookie 6-sided
		return 0.88 + 0.12 * std::cos(6.0 * theta);
	default: // Circle / Oval
		return 0.96 + 0.04 * std::cos(2.0 * theta);
	}
}

[[nodiscard]] QPainterPath BuildMorphingIndicatorPath(
		int fromShape,
		int toShape,
		float64 progress,
		float64 radiusPx) {
	constexpr auto kSteps = 64;
	struct TrigSample {
		float64 theta;
		float64 cosTheta;
		float64 sinTheta;
	};
	static const auto kTrig = [] {
		std::array<TrigSample, kSteps> table{};
		for (auto i = 0; i < kSteps; ++i) {
			const auto theta = (2.0 * M_PI * i) / kSteps;
			table[i] = { theta, std::cos(theta), std::sin(theta) };
		}
		return table;
	}();
	QPainterPath path;
	for (auto i = 0; i < kSteps; ++i) {
		const auto &s = kTrig[i];
		const auto r0 = SplashShapeRadius(fromShape, s.theta);
		const auto r1 = SplashShapeRadius(toShape, s.theta);
		const auto r = radiusPx * (r0 + (r1 - r0) * progress);
		const auto x = r * s.cosTheta;
		const auto y = r * s.sinTheta;
		if (i == 0) {
			path.moveTo(x, y);
		} else {
			path.lineTo(x, y);
		}
	}
	path.closeSubpath();
	return path;
}

class StartupSplashOverlay final : public Ui::RpWidget {
public:
	explicit StartupSplashOverlay(not_null<Ui::RpWidget*> parent)
	: Ui::RpWidget(parent)
	, _animation([=](crl::time now) { return onTick(now); }) {
		setAttribute(Qt::WA_NoSystemBackground);
		setAttribute(Qt::WA_OpaquePaintEvent, false);
		setGeometry(parent->rect());
		show();
		raise();
		_wallClock.start();
		_lastResizeClock.start();

		parent->sizeValue(
		) | rpl::on_next([=](QSize size) {
			_paintedFullOnce = false;
			_lastPaintedSize = {};
			_lastResizeClock.restart();
			setGeometry(QRect(QPoint(), size));
			raise();
			update();
		}, lifetime());

		base::install_event_filter(this, parent, [=](not_null<QEvent*> e) {
			if (e->type() == QEvent::ChildAdded
					&& static_cast<QChildEvent*>(e.get())->child() != this) {
				raise();
			}
			return base::EventFilterResult::Continue;
		});

		_animation.start();
	}

protected:
	void showEvent(QShowEvent *e) override {
		Ui::RpWidget::showEvent(e);
		_showClock.restart();
		_lastResizeClock.restart();
		_paintedFullOnce = false;
		_lastPaintedSize = {};
		raise();
		update();
	}

	void resizeEvent(QResizeEvent *e) override {
		Ui::RpWidget::resizeEvent(e);
		_paintedFullOnce = false;
		_lastPaintedSize = {};
		_lastResizeClock.restart();
		update();
	}

	void paintEvent(QPaintEvent *e) override {
		const auto ms = _elapsedMs;
		const auto visibleMs = _indicatorRevealed
			? std::max(0.0, ms - _revealStartMs)
			: 0.0;
		const auto exitT = (!_indicatorRevealed || visibleMs <= kHoldMs)
			? 0.0
			: std::clamp((visibleMs - kHoldMs) / kFadeMs, 0.0, 1.0);
		const auto exitEase = 1.0 - std::pow(1.0 - exitT, 3.0);
		const auto opacity = 1.0 - exitEase;
		if (opacity <= 0.005) {
			return;
		}

		const auto &theme = Caelestia::ThemeManager::Instance();
		auto p = QPainter(this);
		if (exitT > 0.0) {
			p.setOpacity(opacity);
		} else if (e->rect().contains(rect())) {
			_paintedFullOnce = true;
			_lastPaintedSize = size();
		}
		p.fillRect(e->rect(), theme.surfaceColor());

		if (!_indicatorRevealed) {
			return;
		}

		const auto enterT = std::clamp(visibleMs / 140.0, 0.0, 1.0);
		const auto enterAlpha = 1.0 - std::pow(1.0 - enterT, 3.0);

		// Analytical spring matching Caelestia LoadingIndicator.qml (stiffness=180, dampingRatio=0.6).
		constexpr auto kStepMs = 500.0;
		const auto stepIdx = int(visibleMs / kStepMs);
		const auto localSec = std::fmod(visibleMs, kStepMs) / 1000.0;
		const auto wn = std::sqrt(180.0);
		const auto zeta = 0.6;
		const auto za = zeta * wn;
		const auto wd = wn * std::sqrt(1.0 - zeta * zeta);
		const auto env = std::exp(-za * localSec);
		const auto springPos = 1.0 - env * (std::cos(wd * localSec) + (za / wd) * std::sin(wd * localSec));
		const auto springVel = env * (wn * wn / wd) * std::sin(wd * localSec);
		const auto maxVel = wn * std::exp(-zeta * std::acos(zeta) / std::sqrt(1.0 - zeta * zeta));
		const auto morphProgress = std::clamp(springPos, 0.0, 1.0);

		const auto baseRot = (visibleMs / 4600.0) * 360.0
			+ float64(stepIdx) * 60.0
			+ springPos * 60.0;
		const auto bounceScale = (1.0 + 0.14 * (springVel / maxVel))
			* (1.0 + 0.18 * exitEase);

		const auto cx = width() / 2.0;
		const auto cy = height() / 2.0 - style::ConvertScale(17);
		const auto haloR = float64(style::ConvertScale(58)) * (1.0 + 0.05 * std::sin(visibleMs / 280.0));
		const auto shapeR = float64(style::ConvertScale(36));

		PainterHighQualityEnabler hq(p);
		p.setPen(Qt::NoPen);
		auto halo = theme.primaryContainerColor();
		halo.setAlphaF(0.42 * enterAlpha);
		p.setBrush(halo);
		p.drawEllipse(QPointF(cx, cy), haloR, haloR);

		p.save();
		p.translate(cx, cy);
		p.rotate(baseRot);
		p.scale(bounceScale, bounceScale);
		auto primary = theme.primaryColor();
		primary.setAlphaF(enterAlpha);
		p.setBrush(primary);
		p.drawPath(BuildMorphingIndicatorPath(stepIdx, stepIdx + 1, morphProgress, shapeR));
		p.restore();

		const auto textAlpha = std::clamp(visibleMs / 260.0, 0.0, 1.0) * enterAlpha;
		auto labelColor = st::windowFg->c;
		labelColor.setAlphaF(0.92 * textAlpha);
		auto titleFont = st::semiboldFont->f;
		titleFont.setPixelSize(style::ConvertScale(16));
		p.setFont(titleFont);
		p.setPen(labelColor);
		p.drawText(
			QRectF(0, cy + style::ConvertScale(68), width(), style::ConvertScale(28)),
			Qt::AlignHCenter | Qt::AlignTop,
			u"CaelestiaGram"_q);
	}

private:
	static constexpr auto kHoldMs = 680.0;
	static constexpr auto kFadeMs = 260.0;
	static constexpr auto kTotalMs = 940.0;

	[[nodiscard]] QRect indicatorDirtyRect() const {
		const auto cx = width() / 2;
		const auto cy = height() / 2 - style::ConvertScale(17);
		const auto halfW = style::ConvertScale(110);
		const auto topPad = style::ConvertScale(96);
		const auto bottomPad = style::ConvertScale(116);
		return QRect(
			cx - halfW,
			cy - topPad,
			halfW * 2,
			topPad + bottomPad).intersected(rect());
	}

	bool onTick(crl::time now) {
		if (!isVisible() || !_showClock.isValid() || size().isEmpty()) {
			if (_wallClock.elapsed() >= 2400) {
				hide();
				deleteLater();
				return false;
			}
			return true;
		}
		if (_lastTickMs == 0) {
			_lastTickMs = now;
			update();
			return true;
		}
		_elapsedMs += std::clamp<float64>(now - _lastTickMs, 0.0, 18.0);
		_lastTickMs = now;
		if (!_indicatorRevealed) {
			if ((_lastResizeClock.elapsed() >= 140) || (_showClock.elapsed() >= 300)) {
				_indicatorRevealed = true;
				_revealStartMs = _elapsedMs;
				_paintedFullOnce = false;
			} else {
				return true;
			}
		}
		const auto visibleMs = _elapsedMs - _revealStartMs;
		if (visibleMs >= kHoldMs && !_exiting) {
			_exiting = true;
			_paintedFullOnce = false;
			setAttribute(Qt::WA_TransparentForMouseEvents);
		}
		if (visibleMs >= kTotalMs || _wallClock.elapsed() >= 2400) {
			hide();
			deleteLater();
			return false;
		}
		if (_paintedFullOnce && !_exiting && _lastPaintedSize == size()) {
			update(indicatorDirtyRect());
		} else {
			update();
		}
		return true;
	}

	Ui::Animations::Basic _animation;
	QElapsedTimer _wallClock;
	QElapsedTimer _showClock;
	QElapsedTimer _lastResizeClock;
	crl::time _lastTickMs = 0;
	float64 _elapsedMs = 0.0;
	float64 _revealStartMs = 0.0;
	QSize _lastPaintedSize;
	bool _indicatorRevealed = false;
	bool _paintedFullOnce = false;
	bool _exiting = false;

};

MainWindow::MainWindow(not_null<Window::Controller*> controller)
: Platform::MainWindow(controller) {
	resize(st::windowDefaultWidth, st::windowDefaultHeight);

	setLocale(QLocale(QLocale::English, QLocale::UnitedStates));

	using Window::Theme::BackgroundUpdate;
	Window::Theme::Background()->updates(
	) | rpl::on_next([=](const BackgroundUpdate &data) {
		themeUpdated(data);
	}, lifetime());

	Core::App().passcodeLockChanges(
	) | rpl::on_next([=] {
		updateGlobalMenu();
	}, lifetime());

	Ui::Emoji::Updated(
	) | rpl::on_next([=] {
		Ui::ForceFullRepaint(this);
	}, lifetime());

	setAttribute(Qt::WA_OpaquePaintEvent);
	if (anim::ExpressiveEnabled()) {
		Ui::CreateChild<StartupSplashOverlay>(body());
	}
}

void MainWindow::initHook() {
	Platform::MainWindow::initHook();
	QCoreApplication::instance()->installEventFilter(this);
}

void MainWindow::applyInitialWorkMode() {
	const auto workMode = Core::App().settings().workMode();
	workmodeUpdated(workMode);

	if (controller().isPrimary()) {
		if (positionMaximized()) {
			DEBUG_LOG(("Window Pos: First show, setting maximized."));
			setWindowState(Qt::WindowMaximized);
		}
		if (cStartInTray()
			|| (cLaunchMode() == LaunchModeAutoStart
				&& cStartMinimized()
				&& !Core::App().passcodeLocked())) {
			DEBUG_LOG(("Window Pos: First show, setting minimized after."));
			if (workMode == Core::Settings::WorkMode::TrayOnly
				|| workMode == Core::Settings::WorkMode::WindowAndTray) {
				hide();
			} else {
				setWindowState(windowState() | Qt::WindowMinimized);
			}
		}
	}
	setPositionInited();
}

void MainWindow::finishFirstShow() {
	applyInitialWorkMode();
	createGlobalMenu();

	windowActiveValue(
	) | rpl::skip(1) | rpl::filter(
		!rpl::mappers::_1
	) | rpl::on_next([=] {
		Ui::Tooltip::Hide();
	}, lifetime());

	setAttribute(Qt::WA_NoSystemBackground);

	if (!_passcodeLock && !_setupEmailLock && _main) {
		_main->activate();
	} else if (!_passcodeLock && !_setupEmailLock && _intro) {
		_intro->setInnerFocus();
	}
}

void MainWindow::clearWidgetsHook() {
	_mediaPreview.destroy();
	_main.destroy();
	_intro.destroy();
	if (!Core::App().passcodeLocked()) {
		_passcodeLock.destroy();
	}
	_setupEmailLock.destroy();
}

QPixmap MainWindow::grabForSlideAnimation() {
	const auto body = bodyWidget();
	return body->size().isEmpty() ? QPixmap() : Ui::GrabWidget(body);
}

void MainWindow::preventOrInvoke(Fn<void()> callback) {
	if (_main && _main->preventsCloseSection(callback)) {
		return;
	}
	callback();
}

void MainWindow::setupPasscodeLock() {
	auto animated = (_main || _intro);
	auto oldContentCache = animated ? grabForSlideAnimation() : QPixmap();
	_passcodeLock.create(bodyWidget(), &controller());
	updateControlsGeometry();

	ui_hideSettingsAndLayer(anim::type::instant);
	if (_main) {
		_main->hide();
	}
	if (_intro) {
		_intro->hide();
	}
	if (animated) {
		_passcodeLock->showAnimated(std::move(oldContentCache));
	} else {
		_passcodeLock->showFinished();
		setInnerFocus();
	}
	if (const auto sessionController = controller().sessionController()) {
		sessionController->session().attachWebView().closeAll();
	}
}

void MainWindow::setupSetupEmailLock() {
	auto animated = (_main || _intro || _passcodeLock);
	auto oldContentCache = animated ? grabForSlideAnimation() : QPixmap();
	_setupEmailLock.create(bodyWidget(), &controller());
	updateControlsGeometry();

	ui_hideSettingsAndLayer(anim::type::instant);
	if (_main) {
		_main->hide();
	}
	if (_intro) {
		_intro->hide();
	}
	if (_passcodeLock) {
		_passcodeLock->hide();
	}
	if (animated) {
		_setupEmailLock->showAnimated(std::move(oldContentCache));
	} else {
		_setupEmailLock->showFinished();
		setInnerFocus();
	}
	if (const auto sessionController = controller().sessionController()) {
		sessionController->session().attachWebView().closeAll();
		Wallet::CloseWallet(&sessionController->session());
	}
}

void MainWindow::clearSetupEmailLock() {
	if (!_setupEmailLock) {
		return;
	}

	auto oldContentCache = grabForSlideAnimation();
	_setupEmailLock.destroy();
	if (_passcodeLock) {
		_passcodeLock->show();
		updateControlsGeometry();
		_passcodeLock->showAnimated(std::move(oldContentCache));
	} else if (_intro) {
		_intro->show();
		updateControlsGeometry();
		_intro->showAnimated(std::move(oldContentCache), true);
	} else if (_main) {
		_main->show();
		updateControlsGeometry();
		_main->showAnimated(std::move(oldContentCache), true);
	}
}

void MainWindow::clearPasscodeLock() {
	Expects(_intro || _main);

	if (!_passcodeLock) {
		return;
	}

	auto oldContentCache = grabForSlideAnimation();
	_passcodeLock.destroy();
	if (_setupEmailLock) {
		_setupEmailLock->show();
		updateControlsGeometry();
		_setupEmailLock->showAnimated(std::move(oldContentCache));
	} else if (_intro) {
		_intro->show();
		updateControlsGeometry();
		_intro->showAnimated(std::move(oldContentCache), true);
	} else if (_main) {
		_main->show();
		updateControlsGeometry();
		_main->showAnimated(std::move(oldContentCache), true);
		Core::App().checkStartUrls();
	}
}

void MainWindow::setupIntro(
		Intro::EnterPoint point,
		Main::Account *accountBeforeIntro,
		QPixmap oldContentCache) {
	auto animated = (_main || _passcodeLock || _setupEmailLock);

	destroyLayer();
	auto created = object_ptr<Intro::Widget>(
		bodyWidget(),
		&controller(),
		&account(),
		point,
		accountBeforeIntro);
	created->showSettingsRequested(
	) | rpl::on_next([=] {
		showSettings();
	}, created->lifetime());

	clearWidgets();
	_intro = std::move(created);
	DragArea::SetupProxyDropArea(_intro.data(), [](const QString &localUrl) {
		Core::App().openLocalUrl(localUrl, {});
	});
	if (_passcodeLock || _setupEmailLock) {
		_intro->hide();
	} else {
		_intro->show();
		updateControlsGeometry();
		if (animated) {
			_intro->showAnimated(std::move(oldContentCache));
		} else {
			setInnerFocus();
		}
	}
	fixOrder();
}

void MainWindow::setupMain(
		MsgId singlePeerShowAtMsgId,
		QPixmap oldContentCache) {
	Expects(account().sessionExists());

	const auto animated = _intro
		|| (_passcodeLock && !Core::App().passcodeLocked())
		|| _setupEmailLock;
	const auto weakAnimatedLayer = (_main
			&& _layer
			&& !_passcodeLock
			&& !_setupEmailLock)
		? base::make_weak(_layer.get())
		: nullptr;
	if (weakAnimatedLayer) {
		Assert(!animated);
		_layer->hideAllAnimatedPrepare();
	} else {
		destroyLayer();
	}
	auto created = object_ptr<MainWidget>(bodyWidget(), sessionController());
	clearWidgets();
	_main = std::move(created);
	updateControlsGeometry();
	Ui::SendPendingMoveResizeEvents(_main);
	_main->controller()->showByInitialId(
		Window::SectionShow::Way::ClearStack,
		singlePeerShowAtMsgId);
	if (_passcodeLock || _setupEmailLock) {
		_main->hide();
	} else {
		_main->show();
		updateControlsGeometry();
		if (animated) {
			_main->showAnimated(std::move(oldContentCache));
		} else {
			_main->activate();
		}
		Core::App().checkStartUrls();
	}
	fixOrder();
	if (const auto strong = weakAnimatedLayer.get()) {
		strong->hideAllAnimatedRun();
	}
	if (const auto controller = sessionController()) {
		Settings::ScheduleIdleWarmUp(&controller->session());
	}
}

void MainWindow::showSettings() {
	if (_passcodeLock || _setupEmailLock) {
		return;
	}

	if (const auto session = sessionController()) {
		session->showSettings();
	} else {
		controller().hideLayer(anim::type::instant);
		showSpecialLayer(
			Box<Settings::LayerWidget>(&controller()),
			anim::type::normal);
	}
}

void MainWindow::showSpecialLayer(
		object_ptr<Ui::LayerWidget> layer,
		anim::type animated) {
	if (_passcodeLock || _setupEmailLock) {
		return;
	}

	if (layer) {
		ensureLayerCreated();
		_layer->showSpecialLayer(std::move(layer), animated);
	} else if (_layer) {
		_layer->hideSpecialLayer(animated);
	}
}

bool MainWindow::showSectionInExistingLayer(
		not_null<Window::SectionMemento*> memento,
		const Window::SectionShow &params) {
	if (_layer) {
		return _layer->showSectionInternal(memento, params);
	}
	return false;
}

void MainWindow::showMainMenu() {
	if (_passcodeLock || _setupEmailLock) return;

	if (isHidden()) showFromTray();

	ensureLayerCreated();
	_layer->showMainMenu(
		object_ptr<Window::MainMenu>(body(), sessionController()),
		anim::type::normal);
}

void MainWindow::ensureLayerCreated() {
	if (_layer) {
		return;
	}
	_layer = base::make_unique_q<Ui::LayerStackWidget>(
		bodyWidget(),
		crl::guard(this, [=] { return controller().uiShow(); }));
	_layerShown = true;

	_layer->hideFinishEvents(
	) | rpl::filter([=] {
		return _layer != nullptr; // Last hide finish is sent from destructor.
	}) | rpl::on_next([=] {
		destroyLayer();
	}, _layer->lifetime());

	_layer->boxShownValue(
	) | rpl::on_next([=](bool shown) {
		_boxShown = shown;
	}, _layer->lifetime());

	if (const auto controller = sessionController()) {
		controller->enableGifPauseReason(Window::GifPauseReason::Layer);
	}
}

void MainWindow::destroyLayer() {
	if (!_layer) {
		return;
	}

	auto layer = base::take(_layer);
	_boxShown = false;
	_layerShown = false;
	const auto resetFocus = Ui::InFocusChain(layer);
	if (resetFocus) {
		setFocus();
	}
	layer = nullptr;

	if (const auto controller = sessionController()) {
		controller->disableGifPauseReason(Window::GifPauseReason::Layer);
	}
	if (resetFocus) {
		setInnerFocus();
	}
	InvokeQueued(this, [=] {
		checkActivation();
	});
}

void MainWindow::ui_hideSettingsAndLayer(anim::type animated) {
	if (animated == anim::type::instant) {
		destroyLayer();
	} else if (_layer) {
		_layer->hideAll(animated);
	}
}

void MainWindow::ui_removeLayerBlackout() {
	if (_layer) {
		_layer->removeBodyCache();
	}
}

MainWidget *MainWindow::sessionContent() const {
	return _main.data();
}

void MainWindow::showOrHideBoxOrLayer(
		std::variant<
			v::null_t,
			object_ptr<Ui::BoxContent>,
			std::unique_ptr<Ui::LayerWidget>> &&layer,
		Ui::LayerOptions options,
		anim::type animated) {
	using UniqueLayer = std::unique_ptr<Ui::LayerWidget>;
	using ObjectBox = object_ptr<Ui::BoxContent>;
	if (auto layerWidget = std::get_if<UniqueLayer>(&layer)) {
		ensureLayerCreated();
		_layer->showLayer(std::move(*layerWidget), options, animated);
	} else if (auto box = std::get_if<ObjectBox>(&layer)) {
		ensureLayerCreated();
		_layer->showBox(std::move(*box), options, animated);
	} else {
		if (_layer) {
			_layer->hideTopLayer(animated);
			if ((animated == anim::type::instant)
				&& _layer
				&& !_layer->layerShown()) {
				destroyLayer();
			}
		}
		Core::App().hideMediaView();
	}
}

bool MainWindow::ui_isLayerShown() const {
	return _layer != nullptr;
}

rpl::producer<bool> MainWindow::ui_layerShownValue() const {
	return _layerShown.value();
}

rpl::producer<bool> MainWindow::ui_boxShownValue() const {
	return _boxShown.value();
}

bool MainWindow::closeLayerByBackButton() {
	return _layer && _layer->closeCurrentByBackButton();
}

bool MainWindow::showMediaPreview(
		Data::FileOrigin origin,
		not_null<DocumentData*> document) {
	const auto media = document->activeMediaView();
	const auto preview = Data::VideoPreviewState(media.get());
	if (!document->sticker()
		&& (!document->isAnimation() || !preview.loaded())) {
		return false;
	}
	if (!_mediaPreview) {
		_mediaPreview.create(bodyWidget(), sessionController());
		updateControlsGeometry();
	}
	if (_mediaPreview->isHidden()) {
		raiseMediaPreview();
	}
	_mediaPreview->showPreview(origin, document);
	return true;
}

bool MainWindow::showMediaPreview(
		Data::FileOrigin origin,
		not_null<PhotoData*> photo) {
	if (!_mediaPreview) {
		_mediaPreview.create(bodyWidget(), sessionController());
		updateControlsGeometry();
	}
	if (_mediaPreview->isHidden()) {
		raiseMediaPreview();
	}
	_mediaPreview->showPreview(origin, photo);
	return true;
}

void MainWindow::hideMediaPreview() {
	if (!_mediaPreview) {
		return;
	}
	_mediaPreview->hidePreview();
}

void MainWindow::themeUpdated(const Window::Theme::BackgroundUpdate &data) {
	using Type = Window::Theme::BackgroundUpdate::Type;

	// We delay animating theme warning because we want all other
	// subscribers to receive palette changed notification before any
	// animations (that include pixmap caches with old palette values).
	if (data.type == Type::TestingTheme) {
		if (!_testingThemeWarning) {
			_testingThemeWarning.create(bodyWidget());
			_testingThemeWarning->hide();
			_testingThemeWarning->setGeometry(rect());
			_testingThemeWarning->setHiddenCallback([this] { _testingThemeWarning.destroyDelayed(); });
		}
		crl::on_main(this, [=] {
			if (_testingThemeWarning) {
				_testingThemeWarning->showAnimated();
			}
		});
	} else if (data.type == Type::RevertingTheme || data.type == Type::ApplyingTheme) {
		if (_testingThemeWarning) {
			if (_testingThemeWarning->isHidden()) {
				_testingThemeWarning.destroy();
			} else {
				crl::on_main(this, [=] {
					if (_testingThemeWarning) {
						_testingThemeWarning->hideAnimated();
						_testingThemeWarning = nullptr;
					}
					setInnerFocus();
				});
			}
		}
	}
}

bool MainWindow::markingAsRead() const {
	return _main
		&& !_main->isHidden()
		&& !_main->animatingShow()
		&& !_layer
		&& !isHidden()
		&& !isMinimized()
		&& windowHandle()->isExposed()
		&& (AutoScrollInactiveChat.value()
			|| (isActive() && !_main->session().updates().isIdle()));
}

void MainWindow::checkActivation() {
	updateIsActive();
	if (_main) {
		_main->checkActivation();
	}
}

bool MainWindow::contentOverlapped(const QRect &globalRect) {
	return (_main && _main->contentOverlapped(globalRect))
		|| (_layer
			&& !Ui::CapturingUnderLayer()
			&& _layer->contentOverlapped(globalRect));
}

void MainWindow::setInnerFocus() {
	if (_testingThemeWarning) {
		_testingThemeWarning->setFocus();
	} else if (_layer && _layer->canSetFocus()) {
		_layer->setInnerFocus();
	} else if (_passcodeLock) {
		_passcodeLock->setInnerFocus();
	} else if (_setupEmailLock) {
		_setupEmailLock->setInnerFocus();
	} else if (_main) {
		_main->setInnerFocus();
	} else if (_intro) {
		_intro->setInnerFocus();
	}
}

bool MainWindow::eventFilter(QObject *object, QEvent *e) {
	switch (e->type()) {
	case QEvent::KeyPress: {
		if (Logs::DebugEnabled()
			&& object == windowHandle()) {
			const auto key = static_cast<QKeyEvent*>(e)->key();
			FeedLangTestingKey(key);
		}
#ifdef _DEBUG
		if (static_cast<QKeyEvent*>(e)->modifiers().testFlag(
				Qt::ControlModifier)) {
			switch (static_cast<QKeyEvent*>(e)->key()) {
			case Qt::Key_F11:
				anim::SetSlowMultiplier((anim::SlowMultiplier() == 10)
					? 1
					: 10);
				return true;
			case Qt::Key_F12:
				anim::SetSlowMultiplier((anim::SlowMultiplier() == 50)
					? 1
					: 50);
				return true;
			}
		}
#endif
	} break;

	case QEvent::MouseMove: {
		const auto position = static_cast<QMouseEvent*>(e)->globalPos();
		if (_lastMousePosition != position) {
			if (const auto controller = sessionController()) {
				if (controller->session().updates().isIdle()) {
					Core::App().updateNonIdle();
				}
			}
		}
		_lastMousePosition = position;
	} break;

	case QEvent::MouseButtonRelease: {
		hideMediaPreview();
	} break;

	case QEvent::ApplicationActivate: {
		if (object == QCoreApplication::instance()) {
			InvokeQueued(this, [=] {
				handleActiveChanged(isActiveWindow());
			});
		}
	} break;

	case QEvent::WindowStateChange: {
		if (object == this) {
			auto state = (windowState() & Qt::WindowMinimized) ? Qt::WindowMinimized :
				((windowState() & Qt::WindowMaximized) ? Qt::WindowMaximized :
				((windowState() & Qt::WindowFullScreen) ? Qt::WindowFullScreen : Qt::WindowNoState));
			handleStateChanged(state);
		}
	} break;

	case QEvent::Move:
	case QEvent::Resize: {
		if (object == this) {
			positionUpdated(e->spontaneous());
		}
	} break;
	}

	return Platform::MainWindow::eventFilter(object, e);
}

bool MainWindow::takeThirdSectionFromLayer() {
	return _layer ? _layer->takeToThirdSection() : false;
}

void MainWindow::fixOrder() {
	if (_setupEmailLock) _setupEmailLock->raise();
	if (_passcodeLock) _passcodeLock->raise();
	if (_layer) _layer->raise();
	raiseMediaPreview();
}

void MainWindow::raiseMediaPreview() {
	if (_mediaPreview) _mediaPreview->raise();
	if (_testingThemeWarning) _testingThemeWarning->raise();
}

void MainWindow::closeEvent(QCloseEvent *e) {
	if (Core::Sandbox::Instance().isSavingSession() || Core::Quitting()) {
		e->accept();
		Core::Quit();
		return;
	} else if (Core::App().closeNonLastAsync(&controller())) {
		e->accept();
		return;
	}
	e->ignore();
	const auto hasAuth = [&] {
		if (!Core::App().domain().started()) {
			return false;
		}
		for (const auto &[_, account] : Core::App().domain().accounts()) {
			if (account->sessionExists()) {
				return true;
			}
		}
		return false;
	}();
	if (!hasAuth || !hideNoQuit()) {
		Core::Quit();
	}
}

void MainWindow::updateControlsGeometry() {
	Platform::MainWindow::updateControlsGeometry();

	auto body = bodyWidget()->rect();
	if (_passcodeLock) _passcodeLock->setGeometry(body);
	if (_setupEmailLock) _setupEmailLock->setGeometry(body);
	auto mainLeft = 0;
	auto mainWidth = body.width();
	if (const auto session = sessionController()) {
		if (const auto skip = session->filtersWidth()) {
			mainLeft += skip;
			mainWidth -= skip;
		}
	}
	if (_main) {
		_main->setGeometry({
			body.x() + mainLeft,
			body.y(),
			mainWidth,
			body.height() });
	}
	if (_intro) _intro->setGeometry(body);
	if (_layer) _layer->setGeometry(body);
	if (_mediaPreview) _mediaPreview->setGeometry(body);
	if (_testingThemeWarning) _testingThemeWarning->setGeometry(body);

	if (_main) _main->checkMainSectionToLayer();
}

void MainWindow::handleStartFiles(QStringList paths) {
	if (controller().locked()) {
		return;
	}
	Core::App().hideMediaView();
	ui_hideSettingsAndLayer(anim::type::instant);
	if (_main) {
		_main->handleStartFiles(std::move(paths));
	}
}

MainWindow::~MainWindow() = default;
