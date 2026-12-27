/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "calls/calls_top_bar.h"

#include "base/timer.h"
#include "boxes/abstract_box.h"
#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_streamer.h"
#include "caelestia/caelestia_theme.h"
#include "calls/group/calls_group_call.h"
#include "calls/group/calls_group_menu.h" // Group::LeaveBox.
#include "calls/calls_call.h"
#include "calls/calls_instance.h"
#include "calls/calls_signal_bars.h"
#include "calls/calls_top_bar_waves.h"
#include "core/application.h"
#include "data/data_changes.h"
#include "data/data_group_call.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/view/history_view_group_call_bar.h" // ContentByCall.
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/chat/group_call_bar.h" // Ui::GroupCallBarContent.
#include "ui/chat/group_call_userpics.h" // Ui::GroupCallUser.
#include "ui/effects/cross_line.h"
#include "ui/effects/ripple_animation.h"
#include "ui/paint/blobs_linear.h"
#include "ui/painter.h"
#include "ui/text/format_values.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/power_saving.h"

#include "styles/style_basic.h"
#include "styles/style_calls.h"
#include "styles/style_chat_helpers.h" // style::GroupCallUserpics
#include "styles/style_layers.h"

#include <QtGui/QPainterPath>
#include <cmath>

namespace Calls {

enum class BarState {
	Connecting,
	Active,
	Muted,
	ForceMuted,
};

namespace {

constexpr auto kUpdateDebugTimeoutMs = crl::time(500);

constexpr auto kHideBlobsDuration = crl::time(500);
constexpr auto kBlobLevelDuration = crl::time(250);
constexpr auto kBlobUpdateInterval = crl::time(100);
constexpr auto kHoverDuration = crl::time(150);
constexpr auto kPressMorphDuration = crl::time(120);

[[nodiscard]] QColor StateLayer(QColor base, QColor on, float64 alpha) {
	return anim::color(base, on, std::clamp(alpha, 0., 1.));
}

[[nodiscard]] QColor ResolveErrorContainer() {
	const auto c = st::attentionButtonBgOver->c;
	return (c.isValid() && c.alpha() >= 220) ? c : st::callHangupBg->c;
}

[[nodiscard]] QColor ResolveOnErrorContainer(QColor container) {
	const auto fg = st::attentionButtonFg->c;
	if (st::attentionButtonBgOver->c.alpha() >= 220 && fg.isValid()) {
		return fg;
	}
	return QColor(255, 255, 255);
}

auto BarStateFromMuteState(
		MuteState state,
		GroupCall::InstanceState instanceState,
		TimeId scheduledDate) {
	return scheduledDate
		? BarState::ForceMuted
		: (instanceState == GroupCall::InstanceState::Disconnected)
		? BarState::Connecting
		: (state == MuteState::ForceMuted || state == MuteState::RaisedHand)
		? BarState::ForceMuted
		: (state == MuteState::Muted)
		? BarState::Muted
		: BarState::Active;
};

auto LinearBlobs() {
	return std::vector<Ui::Paint::LinearBlobs::BlobData>{
		{
			.segmentsCount = kWaveSegments[0],
			.minRadius = 0.,
			.maxRadius = (float)st::groupCallMajorBlobMaxRadius,
			.idleRadius = (float)st::groupCallMinorBlobIdleRadius,
			.speedScale = .3,
			.alpha = 1.,
		},
		{
			.segmentsCount = kWaveSegments[1],
			.minRadius = 0.,
			.maxRadius = (float)st::groupCallMinorBlobMaxRadius,
			.idleRadius = (float)st::groupCallMinorBlobIdleRadius,
			.speedScale = .7,
			.alpha = kMinorBlobAlpha,
		},
		{
			.segmentsCount = kWaveSegments[2],
			.minRadius = 0.,
			.maxRadius = (float)st::groupCallMinorBlobMaxRadius,
			.idleRadius = (float)st::groupCallMinorBlobIdleRadius,
			.speedScale = .7,
			.alpha = kMinorBlobAlpha,
		},
	};
}

auto Colors() {
	using Vector = std::vector<QColor>;
	using Colors = anim::gradient_colors;
	return base::flat_map<BarState, Colors>{
		{
			BarState::ForceMuted,
			Colors(QGradientStops{
				{ 0.0, st::groupCallForceMutedBar1->c },
				{ .35, st::groupCallForceMutedBar2->c },
				{ 1.0, st::groupCallForceMutedBar3->c } })
		},
		{
			BarState::Active,
			Colors(Vector{ st::groupCallLive1->c, st::groupCallLive2->c })
		},
		{
			BarState::Muted,
			Colors(Vector{ st::groupCallMuted1->c, st::groupCallMuted2->c })
		},
		{
			BarState::Connecting,
			Colors(st::callBarBgMuted->c)
		},
	};
}

class DebugInfoBox : public Ui::BoxContent {
public:
	DebugInfoBox(QWidget*, base::weak_ptr<Call> call);

protected:
	void prepare() override;

private:
	void updateText();

	base::weak_ptr<Call> _call;
	QPointer<Ui::FlatLabel> _text;
	base::Timer _updateTextTimer;

};

DebugInfoBox::DebugInfoBox(QWidget*, base::weak_ptr<Call> call)
: _call(call) {
}

void DebugInfoBox::prepare() {
	setTitle(u"Call Debug"_q);

	addButton(tr::lng_close(), [this] { closeBox(); });
	_text = setInnerWidget(
		object_ptr<Ui::PaddingWrap<Ui::FlatLabel>>(
			this,
			object_ptr<Ui::FlatLabel>(this, st::callDebugLabel),
			st::callDebugPadding))->entity();
	_text->setSelectable(true);
	updateText();
	_updateTextTimer.setCallback([this] { updateText(); });
	_updateTextTimer.callEach(kUpdateDebugTimeoutMs);
	setDimensions(st::boxWideWidth, st::boxMaxListHeight);
}

void DebugInfoBox::updateText() {
	if (auto call = _call.get()) {
		_text->setText(call->getDebugLog());
	}
}

} // namespace

struct TopBar::User {
	Ui::GroupCallUser data;
};

class Mute final : public Ui::RippleButton {
public:
	Mute(QWidget *parent, bool isGroup)
	: Ui::RippleButton(parent, st::callBarMuteToggle.ripple)
	, _isGroup(isGroup)
	, _crossLineMuteAnimation(st::callTopBarMuteCrossLine) {
		const auto side = style::ConvertScale(34);
		resize(side, side);

		style::PaletteChanged(
		) | rpl::on_next([=] {
			_crossLineMuteAnimation.invalidate();
			update();
		}, lifetime());
	}

	void setProgress(float64 progress) {
		if (_progress == progress) {
			return;
		}
		_progress = progress;
		update();
	}

	void setRippleColorOverride(const style::color *colorOverride) {
		_rippleColorOverride = colorOverride;
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		auto hq = PainterHighQualityEnabler(p);

		const auto &theme = Caelestia::ThemeManager::Instance();
		const auto over = _overAnimation.value(isOver() ? 1. : 0.);
		const auto down = _downAnimation.value(isDown() ? 1. : 0.);
		const auto r = QRectF(rect());

		const auto circleR = r.height() / 2.;
		const auto toggledR = float64(style::ConvertScale(10));
		const auto pressR = float64(style::ConvertScale(8));
		const auto baseR = std::lerp(circleR, toggledR, _progress);
		const auto radius = std::lerp(baseR, pressR, down);

		const auto activeBg = _isGroup
			? QColor(255, 255, 255, 42)
			: theme.primaryContainerColor();
		const auto activeFg = _isGroup
			? QColor(255, 255, 255)
			: theme.onPrimaryContainerColor();
		const auto mutedBg = ResolveErrorContainer();
		const auto mutedFg = ResolveOnErrorContainer(mutedBg);

		const auto baseBg = anim::color(activeBg, mutedBg, _progress);
		const auto fg = anim::color(activeFg, mutedFg, _progress);
		const auto fill = StateLayer(baseBg, fg, 0.08 * over + 0.06 * down);

		p.setPen(Qt::NoPen);
		p.setBrush(fill);
		p.drawRoundedRect(r, radius, radius);

		paintRipple(
			p,
			0,
			0,
			_rippleColorOverride ? &(*_rippleColorOverride)->c : nullptr);

		const auto iconSize = st::callTopBarMuteCrossLine.icon.size();
		const auto pos = QPoint(
			(width() - iconSize.width()) / 2,
			(height() - iconSize.height()) / 2);
		_crossLineMuteAnimation.paint(p, pos, _progress, fg);
	}

	void onStateChanged(State was, StateChangeSource source) override {
		RippleButton::onStateChanged(was, source);
		const auto nowOver = isOver();
		const auto wasOver = bool(was & StateFlag::Over);
		if (nowOver != wasOver) {
			_overAnimation.start(
				[=] { update(); },
				nowOver ? 0. : 1.,
				nowOver ? 1. : 0.,
				kHoverDuration);
		}
		const auto nowDown = isDown();
		const auto wasDown = bool(was & StateFlag::Down);
		if (nowDown != wasDown) {
			_downAnimation.start(
				[=] { update(); },
				nowDown ? 0. : 1.,
				nowDown ? 1. : 0.,
				kPressMorphDuration);
		}
	}

	QImage prepareRippleMask() const override {
		const auto r = int(base::SafeRound(
			std::lerp(height() / 2., float64(style::ConvertScale(10)), _progress)));
		return Ui::RippleAnimation::RoundRectMask(size(), r);
	}

private:
	const bool _isGroup = false;
	float64 _progress = 0.;
	Ui::Animations::Simple _overAnimation;
	Ui::Animations::Simple _downAnimation;
	Ui::CrossLineAnimation _crossLineMuteAnimation;
	const style::color *_rippleColorOverride = nullptr;

};

class Hangup final : public Ui::RippleButton {
public:
	Hangup(QWidget *parent, QString text)
	: Ui::RippleButton(parent, st::callBarHangup.ripple)
	, _text(std::move(text)) {
		style::PaletteChanged(
		) | rpl::on_next([=] {
			update();
		}, lifetime());
	}

	void setCompact(bool compact) {
		if (_compact != compact) {
			_compact = compact;
			update();
		}
	}

	[[nodiscard]] int desiredWidth(bool compact) const {
		const auto h = style::ConvertScale(34);
		if (compact || _text.isEmpty()) {
			return h;
		}
		const auto iconW = st::callBarHangup.icon.width();
		const auto textW = st::callBarLabel.font->width(_text);
		return style::ConvertScale(12)
			+ iconW
			+ style::ConvertScale(6)
			+ textW
			+ style::ConvertScale(15);
	}

	void setRippleColorOverride(const style::color *colorOverride) {
		_rippleColorOverride = colorOverride;
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		auto hq = PainterHighQualityEnabler(p);

		const auto over = _overAnimation.value(isOver() ? 1. : 0.);
		const auto down = _downAnimation.value(isDown() ? 1. : 0.);
		const auto r = QRectF(rect());
		const auto radius = std::lerp(
			r.height() / 2.,
			float64(style::ConvertScale(10)),
			down);

		const auto baseBg = ResolveErrorContainer();
		const auto fg = ResolveOnErrorContainer(baseBg);
		const auto fill = StateLayer(baseBg, fg, 0.08 * over + 0.06 * down);

		p.setPen(Qt::NoPen);
		p.setBrush(fill);
		p.drawRoundedRect(r, radius, radius);

		paintRipple(
			p,
			0,
			0,
			_rippleColorOverride ? &(*_rippleColorOverride)->c : nullptr);

		const auto &icon = st::callBarHangup.icon;
		if (_compact || _text.isEmpty()) {
			icon.paintInCenter(p, rect(), fg);
			return;
		}
		const auto iconX = style::ConvertScale(11);
		const auto iconY = (height() - icon.height()) / 2;
		icon.paint(p, iconX, iconY, width(), fg);

		const auto &font = st::callBarLabel.font;
		const auto textX = iconX + icon.width() + style::ConvertScale(5);
		const auto textY = (height() - font->height) / 2 + font->ascent;
		p.setFont(font);
		p.setPen(fg);
		p.drawText(textX, textY, _text);
	}

	void onStateChanged(State was, StateChangeSource source) override {
		RippleButton::onStateChanged(was, source);
		const auto nowOver = isOver();
		const auto wasOver = bool(was & StateFlag::Over);
		if (nowOver != wasOver) {
			_overAnimation.start(
				[=] { update(); },
				nowOver ? 0. : 1.,
				nowOver ? 1. : 0.,
				kHoverDuration);
		}
		const auto nowDown = isDown();
		const auto wasDown = bool(was & StateFlag::Down);
		if (nowDown != wasDown) {
			_downAnimation.start(
				[=] { update(); },
				nowDown ? 0. : 1.,
				nowDown ? 1. : 0.,
				kPressMorphDuration);
		}
	}

	QImage prepareRippleMask() const override {
		return Ui::RippleAnimation::RoundRectMask(size(), height() / 2);
	}

private:
	QString _text;
	bool _compact = false;
	Ui::Animations::Simple _overAnimation;
	Ui::Animations::Simple _downAnimation;
	const style::color *_rippleColorOverride = nullptr;

};

TopBar::TopBar(
	QWidget *parent,
	Call *call,
	std::shared_ptr<Ui::Show> show)
: TopBar(parent, show, call, nullptr) {
}

TopBar::TopBar(
	QWidget *parent,
	GroupCall *call,
	std::shared_ptr<Ui::Show> show)
: TopBar(parent, show, nullptr, call) {
}

TopBar::TopBar(
	QWidget *parent,
	std::shared_ptr<Ui::Show> show,
	Call *call,
	GroupCall *groupCall)
: RpWidget(parent)
, _call(call)
, _groupCall(groupCall)
, _show(show)
, _userpics(call
	? nullptr
	: std::make_unique<Ui::GroupCallUserpics>(
		st::groupCallTopBarUserpics,
		rpl::single(true),
		[=] { updateUserpics(); }))
, _durationLabel(_call
	? object_ptr<Ui::LabelSimple>(this, st::callBarLabel)
	: object_ptr<Ui::LabelSimple>(nullptr))
, _signalBars(_call
	? object_ptr<SignalBars>(this, _call.get(), st::callBarSignalBars)
	: object_ptr<SignalBars>(nullptr))
, _fullInfoLabel(this, st::callBarInfoLabel)
, _shortInfoLabel(this, st::callBarInfoLabel)
, _mute(this, groupCall != nullptr)
, _info(this)
, _hangup(
	this,
	_call ? tr::lng_call_bar_hangup(tr::now) : QString())
, _gradients(Colors(), QPointF(), QPointF())
, _updateDurationTimer([=] { updateDurationText(); }) {
	initControls();
	updateHeight();
	setupInitialBrush();
}

bool TopBar::floatingMode() const {
	return Caelestia::ThemeManager::Instance().floatingPanels();
}

QRect TopBar::pillRect() const {
	const auto bottomGap = floatingMode() ? style::ConvertScale(8) : 0;
	return QRect(0, 0, width(), std::max(0, height() - bottomGap));
}

void TopBar::updateHeight() {
	const auto target = floatingMode()
		? style::ConvertScale(54)
		: style::ConvertScale(42);
	if (height() != target) {
		resize(width(), target);
	}
	updateControlsGeometry();
	update();
}

void TopBar::setupInitialBrush() {
	Expects(_switchStateCallback != nullptr);

	_switchStateAnimation.stop();
	_switchStateCallback(1.);
}

void TopBar::initControls() {
	_mute->setClickedCallback([=] {
		if (const auto call = _call.get()) {
			call->setMuted(!call->muted());
		} else if (const auto group = _groupCall.get()) {
			if (group->mutedByAdmin()) {
				_show->showToast(
					tr::lng_group_call_force_muted_sub(tr::now));
			} else {
				group->setMutedAndUpdate((group->muted() == MuteState::Muted)
					? MuteState::Active
					: MuteState::Muted);
			}
		}
	});

	const auto mapToState = [](bool muted) {
		return muted ? MuteState::Muted : MuteState::Active;
	};
	const auto fromState = _mute->lifetime().make_state<BarState>(
		BarStateFromMuteState(
			_call
				? mapToState(_call->muted())
				: _groupCall->muted(),
			GroupCall::InstanceState::Connected,
			_call ? TimeId(0) : _groupCall->scheduleDate()));
	using namespace rpl::mappers;
	const auto transition = GroupCall::InstanceState::TransitionToRtc;
	auto muted = _call
		? rpl::combine(
			_call->mutedValue() | rpl::map(mapToState),
			rpl::single(GroupCall::InstanceState::Connected),
			rpl::single(TimeId(0))
		) | rpl::type_erased
		: rpl::combine(
			(_groupCall->mutedValue()
				| MapPushToTalkToActive()
				| rpl::distinct_until_changed()
				| rpl::type_erased),
			rpl::single(
				_groupCall->instanceState()
			) | rpl::then(_groupCall->instanceStateValue(
			) | rpl::filter(_1 != transition)),
			rpl::single(
				_groupCall->scheduleDate()
			) | rpl::then(_groupCall->real(
			) | rpl::map([](not_null<Data::GroupCall*> call) {
				return call->scheduleDateValue();
			}) | rpl::flatten_latest()));
	std::move(
		muted
	) | rpl::map(
		BarStateFromMuteState
	) | rpl::on_next([=](BarState state) {
		_isGroupConnecting = (state == BarState::Connecting);
		setMuted(state != BarState::Active);
		update();

		const auto isForceMuted = (state == BarState::ForceMuted);
		if (isForceMuted) {
			_mute->clearState();
		}
		_mute->setPointerCursor(!isForceMuted);

		const auto to = 1.;
		const auto from = _switchStateAnimation.animating()
			? (to - _switchStateAnimation.value(0.))
			: 0.;
		const auto fromMuted = *fromState;
		const auto toMuted = state;
		*fromState = state;

		const auto crossFrom = (fromMuted != BarState::Active) ? 1. : 0.;
		const auto crossTo = (toMuted != BarState::Active) ? 1. : 0.;

		_switchStateCallback = [=](float64 value) {
			if (_groupCall) {
				_groupBrush = QBrush(
					_gradients.gradient(fromMuted, toMuted, value));
			}

			const auto crossProgress = (crossFrom == crossTo)
				? crossTo
				: anim::interpolateToF(crossFrom, crossTo, value);
			_muteProgress = crossProgress;
			_mute->setProgress(crossProgress);
			update();
		};

		_switchStateAnimation.stop();
		const auto duration = (to - from) * st::universalDuration;
		_switchStateAnimation.start(
			_switchStateCallback,
			from,
			to,
			duration);
	}, _mute->lifetime());

	if (const auto group = _groupCall.get()) {
		subscribeToMembersChanges(group);

		_isGroupConnecting.value(
		) | rpl::on_next([=](bool isConnecting) {
			_mute->setAttribute(
				Qt::WA_TransparentForMouseEvents,
				isConnecting);
			updateInfoLabels();
		}, lifetime());
	}

	if (const auto call = _call.get()) {
		const auto user = call->user();
		user->loadUserpic();
		user->session().changes().peerUpdates(
			Data::PeerUpdate::Flag::Name | Data::PeerUpdate::Flag::Photo
		) | rpl::filter([=](const Data::PeerUpdate &update) {
			// _user may change for the same Panel.
			return (_call != nullptr) && (update.peer == _call->user());
		}) | rpl::on_next([=](const Data::PeerUpdate &u) {
			if (u.flags & Data::PeerUpdate::Flag::Name) {
				updateInfoLabels();
			}
			if (u.flags & Data::PeerUpdate::Flag::Photo) {
				update();
			}
		}, lifetime());
		user->session().downloaderTaskFinished(
		) | rpl::on_next([=] {
			if (_avatarRect.isValid()) {
				update(_avatarRect);
			}
		}, lifetime());
	}

	Caelestia::ThemeManager::Instance().layoutChanges(
	) | rpl::on_next([=] {
		updateHeight();
	}, lifetime());
	Caelestia::ThemeManager::Instance().schemeChanges(
	) | rpl::on_next([=] {
		update();
	}, lifetime());
	Caelestia::Streamer::ActiveValue(
	) | rpl::skip(1) | rpl::on_next([=] {
		updateInfoLabels();
		update();
	}, lifetime());

	_info->events(
	) | rpl::on_next([=](not_null<QEvent*> e) {
		if (e->type() == QEvent::Enter) {
			_infoHoverAnimation.start(
				[=] { update(); },
				0.,
				1.,
				kHoverDuration);
		} else if (e->type() == QEvent::Leave) {
			_infoHoverAnimation.start(
				[=] { update(); },
				1.,
				0.,
				kHoverDuration);
		}
	}, lifetime());

	setInfoLabels();
	_info->setClickedCallback([=] {
		if (const auto call = _call.get()) {
			if (Logs::DebugEnabled()
				&& (_info->clickModifiers() & Qt::ControlModifier)) {
				_show->showBox(
					Box<DebugInfoBox>(_call),
					Ui::LayerOption::CloseOther);
			} else {
				Core::App().calls().showInfoPanel(call);
			}
		} else if (const auto group = _groupCall.get()) {
			Core::App().calls().showInfoPanel(group);
		}
	});
	_hangup->setClickedCallback([this] {
		if (const auto call = _call.get()) {
			call->hangup();
		} else if (const auto group = _groupCall.get()) {
			if (!group->canManage()) {
				group->hangup();
			} else {
				_show->showBox(
					Box(
						Group::LeaveBox,
						group,
						false,
						Group::BoxContext::MainWindow),
					Ui::LayerOption::CloseOther);
			}
		}
	});
	updateDurationText();
}

void TopBar::initBlobsUnder(
		QWidget *blobsParent,
		rpl::producer<QRect> barGeometry) {
	const auto group = _groupCall.get();
	if (!group) {
		return;
	}

	struct State {
		Ui::Paint::LinearBlobs paint = {
			LinearBlobs(),
			kBlobLevelDuration,
			1.,
			Ui::Paint::LinearBlob::Direction::TopDown
		};
		TopBarWaves waves;
		Ui::Animations::Simple hideAnimation;
		Ui::Animations::Basic animation;
		base::Timer levelTimer;
		crl::time hideLastTime = 0;
		crl::time lastTime = 0;
		float lastLevel = 0.;
		float levelBeforeLast = 0.;
	};

	_blobs = base::make_unique_q<Ui::RpWidget>(blobsParent);

	const auto state = _blobs->lifetime().make_state<State>();
	state->levelTimer.setCallback([=] {
		state->levelBeforeLast = state->lastLevel;
		state->lastLevel = 0.;
		if (state->levelBeforeLast == 0.) {
			state->paint.setLevel(0.);
			state->levelTimer.cancel();
		}
	});

	state->animation.init([=](crl::time now) {
		if (const auto last = state->hideLastTime; (last > 0)
			&& (now - last >= kHideBlobsDuration)) {
			state->animation.stop();
			return false;
		}
		state->paint.updateLevel(now - state->lastTime);
		state->lastTime = now;

		state->waves.refresh(
			_blobs,
			state->paint,
			_groupBrush,
			!state->hideLastTime && !state->hideAnimation.animating());
		return true;
	});

	group->stateValue(
	) | rpl::on_next([=](Calls::GroupCall::State state) {
		if (state == Calls::GroupCall::State::HangingUp) {
			_blobs->hide();
		}
	}, lifetime());

	using namespace rpl::mappers;
	auto hideBlobs = rpl::combine(
		PowerSaving::OnValue(PowerSaving::kCalls),
		Core::App().appDeactivatedValue(),
		group->instanceStateValue()
	) | rpl::map(_1 || _2 || _3 == GroupCall::InstanceState::Disconnected);

	std::move(
		hideBlobs
	) | rpl::distinct_until_changed(
	) | rpl::on_next([=](bool hide) {
		if (hide) {
			state->paint.setLevel(0.);
		}
		state->hideLastTime = hide ? crl::now() : 0;
		if (!hide && !state->animation.animating()) {
			state->animation.start();
		}
		if (hide) {
			state->waves.refresh(_blobs, state->paint, _groupBrush, false);
			state->levelTimer.cancel();
		} else {
			state->lastLevel = 0.;
		}

		const auto from = hide ? 0. : 1.;
		const auto to = hide ? 1. : 0.;
		state->hideAnimation.start([=](float64) {
			_blobs->update();
		}, from, to, kHideBlobsDuration);
	}, lifetime());

	std::move(
		barGeometry
	) | rpl::on_next([=](QRect rect) {
		_blobs->resize(
			rect.width(),
			(int)state->paint.maxRadius());
		_blobs->moveToLeft(rect.x(), rect.y() + rect.height());
	}, lifetime());

	shownValue(
	) | rpl::on_next([=](bool shown) {
		_blobs->setVisible(shown);
	}, lifetime());

	_blobs->paintRequest(
	) | rpl::on_next([=](QRect clip) {
		const auto hidden = state->hideAnimation.value(
			state->hideLastTime ? 1. : 0.);
		if (state->waves.shown() || hidden == 1.) {
			return;
		}

		auto p = QPainter(_blobs);
		if (hidden > 0.) {
			p.setOpacity(1. - hidden);
		}
		const auto top = -_blobs->height() * hidden;
		const auto width = _blobs->width();
		p.translate(0, top);
		state->paint.paint(p, _groupBrush, width);
	}, _blobs->lifetime());

	group->levelUpdates(
	) | rpl::filter([=](const LevelUpdate &update) {
		return !state->hideLastTime && (update.value > state->lastLevel);
	}) | rpl::on_next([=](const LevelUpdate &update) {
		if (state->lastLevel == 0.) {
			state->levelTimer.callEach(kBlobUpdateInterval);
		}
		state->lastLevel = update.value;
		state->paint.setLevel(update.value);
	}, _blobs->lifetime());

	_blobs->setAttribute(Qt::WA_TransparentForMouseEvents);
	_blobs->show();

	if (!state->hideLastTime) {
		state->animation.start();
	}
}

void TopBar::subscribeToMembersChanges(not_null<GroupCall*> call) {
	const auto peer = call->peer();
	const auto group = _groupCall.get();
	const auto conference = group && group->conference();
	auto realValue = conference
		? (rpl::single(group->sharedCall().get()) | rpl::type_erased)
		: peer->session().changes().peerFlagsValue(
			peer,
			Data::PeerUpdate::Flag::GroupCall
		) | rpl::map([=] {
			return peer->groupCall();
		}) | rpl::filter([=](Data::GroupCall *real) {
			const auto call = _groupCall.get();
			return call && real && (real->id() == call->id());
		}) | rpl::take(1);
	std::move(
		realValue
	) | rpl::before_next([=](not_null<Data::GroupCall*> real) {
		real->titleValue() | rpl::on_next([=] {
			updateInfoLabels();
		}, lifetime());
	}) | rpl::map([=](not_null<Data::GroupCall*> real) {
		return HistoryView::GroupCallBarContentByCall(
			real,
			st::groupCallTopBarUserpics.size);
	}) | rpl::flatten_latest(
	) | rpl::filter([=](const Ui::GroupCallBarContent &content) {
		if (_users.size() != content.users.size()
			|| (conference && _usersCount != content.count)) {
			return true;
		}
		for (auto i = 0, count = int(_users.size()); i != count; ++i) {
			if (_users[i].userpicKey != content.users[i].userpicKey
				|| _users[i].id != content.users[i].id) {
				return true;
			}
		}
		return false;
	}) | rpl::on_next([=](const Ui::GroupCallBarContent &content) {
		_users = content.users;
		_usersCount = content.count;
		for (auto &user : _users) {
			user.speaking = false;
		}
		_userpics->update(_users, !isHidden());
		if (conference) {
			updateInfoLabels();
		}
	}, lifetime());

	_userpics->widthValue(
	) | rpl::on_next([=](int width) {
		_userpicsWidth = width;
		updateControlsGeometry();
	}, lifetime());

	call->peer()->session().changes().peerUpdates(
		Data::PeerUpdate::Flag::Name
	) | rpl::filter([=](const Data::PeerUpdate &update) {
		// _peer may change for the same Panel.
		const auto call = _groupCall.get();
		return (call != nullptr) && (update.peer == call->peer());
	}) | rpl::on_next([=] {
		updateInfoLabels();
	}, lifetime());
}

void TopBar::updateUserpics() {
	update(
		_mute->x() + _mute->width() + style::ConvertScale(6),
		0,
		_userpics->maxWidth(),
		height());
}

void TopBar::updateInfoLabels() {
	setInfoLabels();
	updateControlsGeometry();
}

void TopBar::setInfoLabels() {
	if (const auto call = _call.get()) {
		const auto user = call->user();
		const auto hideName = Caelestia::Streamer::HideNameOf(user);
		const auto fullName = hideName
			? (Caelestia::Streamer::DemoMode()
				? Caelestia::Streamer::DemoName(user)
				: Caelestia::Streamer::PlaceholderName())
			: user->name();
		const auto shortName = hideName ? fullName : user->firstName;
		_fullInfoLabel->setText(fullName);
		_shortInfoLabel->setText(shortName);
	} else if (const auto group = _groupCall.get()) {
		const auto peer = group->peer();
		const auto real = peer->groupCall();
		const auto connecting = _isGroupConnecting.current();
		if (!group->conference()) {
			_shortInfoLabel.destroy();
		}
		if (!group->conference() || connecting) {
			const auto name = peer->name();
			const auto title = (real && real->id() == group->id())
				? real->title()
				: QString();
			const auto text = _isGroupConnecting.current()
				? tr::lng_group_call_connecting(tr::now)
				: !title.isEmpty()
				? title
				: name;
			_fullInfoLabel->setText(text);
			if (_shortInfoLabel) {
				_shortInfoLabel->setText(text);
			}
		} else if (!_usersCount
			|| _users.empty()
			|| (_users.size() == 1
				&& _users.front().id == peer->session().userPeerId().value
				&& _usersCount == 1)) {
			_fullInfoLabel->setText(tr::lng_confcall_join_title(tr::now));
			_shortInfoLabel->setText(tr::lng_confcall_join_title(tr::now));
		} else {
			const auto textWithUserpics = [&](int userpics) {
				const auto other = std::max(_usersCount - userpics, 0);
				auto names = QStringList();
				for (const auto &entry : _users) {
					const auto user = peer->owner().peer(PeerId(entry.id));
					names.push_back(user->shortName());
					if (names.size() >= userpics) {
						break;
					}
				}
				if (other > 0) {
					return tr::lng_forwarding_from(
						tr::now,
						lt_count,
						other,
						lt_user,
						names.join(u", "_q));
				} else if (userpics > 1) {
					return tr::lng_forwarding_from_two(
						tr::now,
						lt_user,
						names.mid(0, userpics - 1).join(u", "_q),
						lt_second_user,
						names.back());
				}
				return names.back();
			};
			_fullInfoLabel->setText(textWithUserpics(int(_users.size())));
			_shortInfoLabel->setText(textWithUserpics(1));
		}
	}
}

void TopBar::setMuted(bool mute) {
	_mute->setRippleColorOverride(&st::shadowFg);
	_hangup->setRippleColorOverride(&st::shadowFg);
	_muted = mute;
}

void TopBar::updateDurationText() {
	if (!_call || !_durationLabel) {
		return;
	}
	auto wasWidth = _durationLabel->width();
	auto durationMs = _call->getDurationMs();
	auto durationSeconds = durationMs / 1000;
	startDurationUpdateTimer(durationMs);
	_durationLabel->setText(Ui::FormatDurationText(durationSeconds));
	if (_durationLabel->width() != wasWidth) {
		updateControlsGeometry();
	}
}

void TopBar::startDurationUpdateTimer(crl::time currentDuration) {
	auto msTillNextSecond = 1000 - (currentDuration % 1000);
	_updateDurationTimer.callOnce(msTillNextSecond + 5);
}

void TopBar::resizeEvent(QResizeEvent *e) {
	updateControlsGeometry();
}

void TopBar::updateControlsGeometry() {
	const auto pill = pillRect();
	const auto pillH = pill.height();
	const auto padX = style::ConvertScale(6);

	auto left = padX;
	_mute->moveToLeft(left, (pillH - _mute->height()) / 2);
	left += _mute->width();

	_statusChipRect = QRect();
	if (_call) {
		const auto chipGap = style::ConvertScale(8);
		const auto chipPadX = style::ConvertScale(11);
		const auto chipH = std::min(style::ConvertScale(32), std::max(pillH - 4, 1));
		const auto chipLeft = left + chipGap;
		left = chipLeft + chipPadX;
		if (_durationLabel) {
			_durationLabel->moveToLeft(
				left,
				(pillH - _durationLabel->height()) / 2);
			left += _durationLabel->width() + style::ConvertScale(8);
		}
		if (_signalBars) {
			_signalBars->moveToLeft(left, (pillH - _signalBars->height()) / 2);
			left += _signalBars->width();
		}
		const auto chipRight = left + chipPadX;
		_statusChipRect = QRect(
			chipLeft,
			(pillH - chipH) / 2,
			std::max(0, chipRight - chipLeft),
			chipH);
		left = chipRight + style::ConvertScale(10);
	} else {
		if (_userpicsWidth) {
			const auto single = st::groupCallTopBarUserpics.size;
			const auto skip = anim::interpolate(
				0,
				st::callBarSkip,
				std::min(_userpicsWidth, single) / float64(single));
			left += style::ConvertScale(8) + _userpicsWidth + skip;
		}
	}

	const auto hangupH = std::min(style::ConvertScale(34), std::max(pillH - 4, 1));
	const auto hangupFullW = _hangup->desiredWidth(false);
	const auto hangupCompactW = _hangup->desiredWidth(true);
	const auto avatarSize = _call ? style::ConvertScale(28) : 0;
	const auto avatarGap = _call ? style::ConvertScale(10) : 0;
	const auto fullNameW = _fullInfoLabel->textMaxWidth();
	const auto shortNameW = _shortInfoLabel
		? _shortInfoLabel->textMaxWidth()
		: fullNameW;
	const auto hangupCompact = (left + shortNameW + avatarSize + avatarGap
		+ hangupFullW + padX + style::ConvertScale(24) > width());
	const auto hangupW = hangupCompact ? hangupCompactW : hangupFullW;
	_hangup->setCompact(hangupCompact);
	_hangup->setGeometryToRight(
		padX,
		(pillH - hangupH) / 2,
		hangupW,
		hangupH);
	const auto right = padX + hangupW + style::ConvertScale(10);

	_info->setGeometryToLeft(
		_mute->x() + _mute->width(),
		0,
		std::max(0, width() - (_mute->x() + _mute->width()) - right + style::ConvertScale(4)),
		pillH);

	const auto availW = std::max(0, width() - left - right);
	const auto showAvatar = _call && (availW >= avatarSize + avatarGap + style::ConvertScale(48));
	const auto avatarTotal = showAvatar ? (avatarSize + avatarGap) : 0;
	const auto showFull = !_shortInfoLabel
		|| (avatarTotal + fullNameW <= availW);

	const auto labelH = st::callBarInfoLabel.style.font->height;
	const auto labelTop = (pillH - labelH) / 2;
	_avatarRect = QRect();
	_infoPillRect = QRect();

	const auto placeCenter = [&](not_null<Ui::FlatLabel*> label) {
		const auto textW = std::min(label->textMaxWidth(), std::max(0, availW - avatarTotal));
		const auto totalW = avatarTotal + textW;
		const auto minSide = std::max(left, right);
		auto groupLeft = (width() - totalW) / 2;
		if (groupLeft < minSide || groupLeft + totalW > width() - minSide) {
			groupLeft = left + std::max(0, (availW - totalW) / 2);
		}
		if (showAvatar) {
			_avatarRect = QRect(
				groupLeft,
				(pillH - avatarSize) / 2,
				avatarSize,
				avatarSize);
		}
		label->setGeometryToLeft(
			groupLeft + avatarTotal,
			labelTop,
			textW,
			labelH);
		if (totalW > 0) {
			const auto hoverH = std::min(style::ConvertScale(34), pillH - 4);
			const auto hPad = style::ConvertScale(12);
			_infoPillRect = QRect(
				std::max(left - style::ConvertScale(4), groupLeft - hPad),
				(pillH - hoverH) / 2,
				std::min(availW + style::ConvertScale(8), totalW + 2 * hPad),
				hoverH);
		}
	};

	_fullInfoLabel->setVisible(showFull);
	if (showFull) {
		placeCenter(_fullInfoLabel);
	}
	if (_shortInfoLabel) {
		_shortInfoLabel->setVisible(!showFull);
		if (!showFull) {
			placeCenter(_shortInfoLabel);
		}
	}

	_gradients.set_points(
		QPointF(0, pillH / 2.),
		QPointF(width(), pillH / 2.));
	if (!_switchStateAnimation.animating()) {
		_switchStateCallback(1.);
	}
}

void TopBar::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);

	const auto pill = QRectF(pillRect());
	if (pill.isEmpty()) {
		return;
	}
	const auto floating = floatingMode();
	const auto radius = floating ? (pill.height() / 2.) : 0.;
	const auto &theme = Caelestia::ThemeManager::Instance();

	if (radius > 0.) {
		auto clip = QPainterPath();
		clip.addRoundedRect(pill, radius, radius);
		p.setClipPath(clip);
	}

	if (_groupCall) {
		p.fillRect(pill, _groupBrush);
	} else {
		const auto bg = theme.surfaceContainerColor().isValid()
			? theme.surfaceContainerColor()
			: st::callBarBgMuted->c;
		p.setPen(Qt::NoPen);
		p.setBrush(bg);
		p.drawRect(pill);
	}

	if (_statusChipRect.isValid() && _call) {
		const auto activeChip = theme.secondaryContainerColor().isValid()
			? theme.secondaryContainerColor()
			: st::callBarBg->c;
		const auto mutedChip = theme.surfaceContainerHighestColor().isValid()
			? theme.surfaceContainerHighestColor()
			: st::callBarBgMuted->c;
		const auto chipBg = anim::color(activeChip, mutedChip, _muteProgress);
		const auto chipR = _statusChipRect.height() / 2.;
		p.setPen(Qt::NoPen);
		p.setBrush(chipBg);
		p.drawRoundedRect(QRectF(_statusChipRect), chipR, chipR);
	}

	const auto infoHover = _infoHoverAnimation.value(_info->isOver() ? 1. : 0.);
	if (infoHover > 0.01 && _infoPillRect.isValid()) {
		const auto hoverFill = _groupCall
			? QColor(255, 255, 255, int(base::SafeRound(28 * infoHover)))
			: [&] {
				auto c = theme.surfaceContainerHighestColor();
				c.setAlphaF(infoHover);
				return c;
			}();
		p.setPen(Qt::NoPen);
		p.setBrush(hoverFill);
		const auto r = _infoPillRect.height() / 2.;
		p.drawRoundedRect(QRectF(_infoPillRect), r, r);
	}

	if (_avatarRect.isValid()) {
		if (const auto call = _call.get()) {
			const auto user = call->user();
			if (Caelestia::Streamer::HideAvatarOf(user)) {
				p.setPen(Qt::NoPen);
				p.setBrush(theme.secondaryContainerColor());
				p.drawEllipse(QRectF(_avatarRect));
			} else {
				user->paintUserpic(
					p,
					_peerUserpic,
					_avatarRect.x(),
					_avatarRect.y(),
					_avatarRect.width());
			}
		}
	}

	if (_userpicsWidth) {
		const auto size = st::groupCallTopBarUserpics.size;
		const auto top = (pill.height() - size) / 2;
		_userpics->paint(
			p,
			_mute->x() + _mute->width() + style::ConvertScale(8),
			top,
			size);
	}

	if (floating && radius > 0.) {
		const auto edgeStyle = Caelestia::PanelEdgeStyle();
		if (edgeStyle == 1) {
			auto border = theme.outlineVariantColor();
			if (border.isValid()) {
				const auto dark = theme.liveSchemeSync()
					? theme.currentScheme().dark
					: (st::windowBg->c.lightnessF() < 0.5);
				border.setAlphaF(dark ? 0.16 : 0.12);
				p.setClipping(false);
				p.setBrush(Qt::NoBrush);
				p.setPen(QPen(border, std::max(1.0, float64(st::lineWidth))));
				p.drawRoundedRect(pill.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
			}
		}
	}
}

TopBar::~TopBar() = default;

} // namespace Calls
