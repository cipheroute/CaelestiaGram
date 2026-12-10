/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "media/view/media_view_playback_controls.h"

#include "base/event_filter.h"
#include "caelestia/caelestia_theme.h"
#include "lang/lang_keys.h"
#include "media/audio/media_audio.h"
#include "media/player/media_player_button.h"
#include "media/player/media_player_dropdown.h"
#include "media/view/media_view_playback_progress.h"
#include "ui/effects/animations.h"
#include "ui/effects/fade_animation.h"
#include "ui/painter.h"
#include "ui/text/format_values.h"
#include "ui/widgets/menu/menu_item_base.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/continuous_sliders.h"
#include "ui/widgets/cross_fade_label.h"
#include "ui/widgets/labels.h"
#include "ui/cached_round_corners.h"

#include "styles/style_media_view.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QPointer>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainterPath>

#include <cmath>

namespace Media {
namespace View {
namespace  {

constexpr auto kEps = 0.005;

struct ControlAnimState {
	float64 hover = 0.;
	float64 press = 0.;
	float64 active = 0.;
	qint64 lastMs = 0;
	std::unique_ptr<Ui::Animations::Basic> ticker;
};

[[nodiscard]] std::pair<float64, float64> StepControlButtonAnim(
		QWidget *widget,
		bool over,
		bool down,
		bool activeGoal = false,
		float64 *activeOut = nullptr) {
	static QElapsedTimer sClock;
	if (!sClock.isValid()) {
		sClock.start();
	}
	static base::flat_map<const QWidget*, ControlAnimState> sAnims;
	const auto now = sClock.elapsed();
	auto it = sAnims.find(widget);
	if (it == sAnims.end()) {
		ControlAnimState init;
		init.hover = over ? 1. : 0.;
		init.press = down ? 1. : 0.;
		init.active = activeGoal ? 1. : 0.;
		init.lastMs = now;
		const auto weak = QPointer<QWidget>(widget);
		init.ticker = std::make_unique<Ui::Animations::Basic>([weak, widget](crl::time) {
			const auto found = sAnims.find(widget);
			if (!weak || found == sAnims.end()) {
				return false;
			}
			const auto tNow = sClock.elapsed();
			if ((tNow - found->second.lastMs) > 90) {
				return false;
			}
			weak->update();
			return true;
		});
		QObject::connect(widget, &QObject::destroyed, widget, [widget] {
			sAnims.erase(widget);
		});
		it = sAnims.emplace(widget, std::move(init)).first;
	}
	auto &st = it->second;
	const auto dt = std::clamp(float64(now - st.lastMs) / 1000.0, 0., 0.05);
	st.lastMs = now;
	const auto stepTowards = [&](float64 &val, float64 goal, float64 rate) {
		if (std::abs(goal - val) < 0.003) {
			val = goal;
			return false;
		}
		val += (goal - val) * (1.0 - std::exp(-dt * rate));
		return true;
	};
	const auto hMoving = stepTowards(st.hover, over ? 1. : 0., over ? 24. : 14.);
	const auto pMoving = stepTowards(st.press, down ? 1. : 0., down ? 32. : 18.);
	const auto aMoving = stepTowards(st.active, activeGoal ? 1. : 0., 16.);
	if ((hMoving || pMoving || aMoving) && st.ticker && !st.ticker->animating()) {
		st.ticker->start();
	}
	if (activeOut) {
		*activeOut = st.active;
	}
	return { st.hover, st.press };
}

void PaintExpressiveTonalCircle(
		QPainter &p,
		const QRectF &bounds,
		float64 hover,
		float64 press) {
	if (hover <= 0.005 && press <= 0.005) {
		return;
	}
	const auto &theme = Caelestia::ThemeManager::Instance();
	const auto r = std::min(bounds.width(), bounds.height()) / 2.0;
	auto bg = theme.primaryContainerColor();
	bg.setAlphaF(std::clamp(0.45 * hover + 0.35 * press, 0., 0.85));
	p.setPen(Qt::NoPen);
	p.setBrush(bg);
	p.drawEllipse(bounds.center(), r, r);
}

void PaintPlayPauseFab(
		QWidget *w,
		bool isOver,
		bool isDown,
		bool showPause) {
	auto p = QPainter(w);
	PainterHighQualityEnabler hq(p);
	auto active = showPause ? 1. : 0.;
	const auto [hover, press] = StepControlButtonAnim(
		w,
		isOver,
		isDown,
		showPause,
		&active);
	const auto &theme = Caelestia::ThemeManager::Instance();
	const auto rectF = QRectF(w->rect()).marginsRemoved(QMarginsF(1., 1., 1., 1.));
	const auto scale = 1.0 - 0.05 * press + 0.02 * hover * (1.0 - press);
	p.translate(rectF.center());
	p.scale(scale, scale);
	p.translate(-rectF.center());

	const auto pillR = rectF.height() / 2.0;
	const auto squircleR = std::min(pillR, float64(style::ConvertScale(12)));
	const auto pressR = std::min(pillR, float64(style::ConvertScale(10)));
	const auto morphR = pillR + (squircleR - pillR) * active;
	const auto r = morphR + (pressR - morphR) * press;

	auto fill = theme.primaryColor();
	if (hover > 0.01) {
		fill = anim::color(fill, theme.onPrimaryColor(), 0.10 * hover);
	}
	if (press > 0.01) {
		fill = anim::color(fill, theme.surfaceContainerColor(), 0.18 * press);
	}
	p.setPen(Qt::NoPen);
	p.setBrush(fill);
	p.drawRoundedRect(rectF, r, r);

	const auto fg = theme.onPrimaryColor();
	const auto cx = rectF.center().x();
	const auto cy = rectF.center().y();
	if (showPause) {
		const auto barW = float64(style::ConvertScale(4));
		const auto barH = float64(style::ConvertScale(14));
		const auto gap = float64(style::ConvertScale(4));
		const auto barR = barW / 2.0;
		p.setBrush(fg);
		p.drawRoundedRect(
			QRectF(cx - gap / 2.0 - barW, cy - barH / 2.0, barW, barH),
			barR,
			barR);
		p.drawRoundedRect(
			QRectF(cx + gap / 2.0, cy - barH / 2.0, barW, barH),
			barR,
			barR);
	} else {
		const auto s = float64(style::ConvertScale(6.2));
		const auto shift = float64(style::ConvertScale(1.2));
		QPainterPath tri;
		tri.moveTo(cx - s * 0.72 + shift, cy - s);
		tri.lineTo(cx + s * 1.05 + shift, cy);
		tri.lineTo(cx - s * 0.72 + shift, cy + s);
		tri.closeSubpath();
		p.setPen(QPen(fg, style::ConvertScale(2), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		p.setBrush(fg);
		p.drawPath(tri);
	}
}

void PaintVolumeVectorButton(
		QWidget *w,
		bool isOver,
		bool isDown,
		float64 volume) {
	auto p = QPainter(w);
	PainterHighQualityEnabler hq(p);
	const auto [hover, press] = StepControlButtonAnim(w, isOver, isDown);
	const auto bounds = QRectF(w->rect()).marginsRemoved(QMarginsF(1., 1., 1., 1.));
	PaintExpressiveTonalCircle(p, bounds, hover, press);

	const auto &theme = Caelestia::ThemeManager::Instance();
	const auto fg = anim::color(st::mediaviewPlaybackIconFg->c, theme.primaryColor(), hover);
	const auto cx = bounds.center().x();
	const auto cy = bounds.center().y();
	const auto u = float64(style::ConvertScale(1));

	QPainterPath speaker;
	speaker.moveTo(cx - 7.5 * u, cy - 2.6 * u);
	speaker.lineTo(cx - 4.0 * u, cy - 2.6 * u);
	speaker.lineTo(cx + 0.2 * u, cy - 6.0 * u);
	speaker.lineTo(cx + 0.2 * u, cy + 6.0 * u);
	speaker.lineTo(cx - 4.0 * u, cy + 2.6 * u);
	speaker.lineTo(cx - 7.5 * u, cy + 2.6 * u);
	speaker.closeSubpath();
	p.setPen(QPen(fg, 1.5 * u, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.setBrush(fg);
	p.drawPath(speaker);

	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(fg, 1.8 * u, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	if (volume <= 0.001) {
		p.drawLine(QPointF(cx + 3.0 * u, cy - 2.8 * u), QPointF(cx + 7.8 * u, cy + 2.8 * u));
		p.drawLine(QPointF(cx + 7.8 * u, cy - 2.8 * u), QPointF(cx + 3.0 * u, cy + 2.8 * u));
	} else {
		p.drawArc(QRectF(cx - 1.5 * u, cy - 3.6 * u, 6.2 * u, 7.2 * u), -48 * 16, 96 * 16);
		if (volume >= 0.45) {
			p.drawArc(QRectF(cx - 2.5 * u, cy - 6.2 * u, 10.6 * u, 12.4 * u), -48 * 16, 96 * 16);
		}
	}
}

void PaintFullscreenVectorButton(
		QWidget *w,
		bool isOver,
		bool isDown,
		bool inFullScreen) {
	auto p = QPainter(w);
	PainterHighQualityEnabler hq(p);
	const auto [hover, press] = StepControlButtonAnim(w, isOver, isDown);
	const auto bounds = QRectF(w->rect()).marginsRemoved(QMarginsF(1., 1., 1., 1.));
	PaintExpressiveTonalCircle(p, bounds, hover, press);

	const auto &theme = Caelestia::ThemeManager::Instance();
	const auto fg = anim::color(st::mediaviewPlaybackIconFg->c, theme.primaryColor(), hover);
	const auto cx = bounds.center().x();
	const auto cy = bounds.center().y();
	const auto u = float64(style::ConvertScale(1));
	p.setPen(QPen(fg, 1.9 * u, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.setBrush(Qt::NoBrush);

	const auto out = 6.2 * u;
	const auto leg = 3.6 * u;
	if (!inFullScreen) {
		// Top-left, top-right, bottom-left, bottom-right outward corners.
		p.drawPolyline(QPolygonF({ { cx - out, cy - out + leg }, { cx - out, cy - out }, { cx - out + leg, cy - out } }));
		p.drawPolyline(QPolygonF({ { cx + out - leg, cy - out }, { cx + out, cy - out }, { cx + out, cy - out + leg } }));
		p.drawPolyline(QPolygonF({ { cx - out, cy + out - leg }, { cx - out, cy + out }, { cx - out + leg, cy + out } }));
		p.drawPolyline(QPolygonF({ { cx + out - leg, cy + out }, { cx + out, cy + out }, { cx + out, cy + out - leg } }));
	} else {
		const auto in = 2.4 * u;
		p.drawPolyline(QPolygonF({ { cx - out, cy - in }, { cx - in, cy - in }, { cx - in, cy - out } }));
		p.drawPolyline(QPolygonF({ { cx + out, cy - in }, { cx + in, cy - in }, { cx + in, cy - out } }));
		p.drawPolyline(QPolygonF({ { cx - out, cy + in }, { cx - in, cy + in }, { cx - in, cy + out } }));
		p.drawPolyline(QPolygonF({ { cx + out, cy + in }, { cx + in, cy + in }, { cx + in, cy + out } }));
	}
}

void PaintPipVectorButton(
		QWidget *w,
		bool isOver,
		bool isDown) {
	auto p = QPainter(w);
	PainterHighQualityEnabler hq(p);
	const auto [hover, press] = StepControlButtonAnim(w, isOver, isDown);
	const auto bounds = QRectF(w->rect()).marginsRemoved(QMarginsF(1., 1., 1., 1.));
	PaintExpressiveTonalCircle(p, bounds, hover, press);

	const auto &theme = Caelestia::ThemeManager::Instance();
	const auto fg = anim::color(st::mediaviewPlaybackIconFg->c, theme.primaryColor(), hover);
	const auto cx = bounds.center().x();
	const auto cy = bounds.center().y();
	const auto u = float64(style::ConvertScale(1));

	p.setPen(QPen(fg, 1.8 * u, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.setBrush(Qt::NoBrush);
	p.drawRoundedRect(
		QRectF(cx - 7.5 * u, cy - 5.6 * u, 15.0 * u, 11.2 * u),
		2.4 * u,
		2.4 * u);
	p.setPen(Qt::NoPen);
	p.setBrush(fg);
	p.drawRoundedRect(
		QRectF(cx + 0.5 * u, cy + 0.2 * u, 5.2 * u, 3.6 * u),
		1.2 * u,
		1.2 * u);
}

} // namespace

PlaybackControls::PlaybackControls(
	QWidget *parent,
	not_null<Delegate*> delegate)
: RpWidget(parent)
, _delegate(delegate)
, _speedControllable(Media::Audio::SupportsSpeedControl())
, _qualitiesList(_delegate->playbackControlsQualities())
, _playPauseResume(this, st::mediaviewPlayButton)
, _playbackSlider(this, st::mediaviewPlayback)
, _playbackProgress(std::make_unique<PlaybackProgress>())
, _volumeToggle(this, st::mediaviewVolumeToggle)
, _volumeController(this, st::mediaviewPlayback)
, _speedToggle((_speedControllable || !_qualitiesList.empty())
	? object_ptr<Player::SettingsButton>(this, st::mediaviewSpeedButton)
	: nullptr)
, _fullScreenToggle(this, st::mediaviewFullScreenButton)
, _pictureInPicture(this, st::mediaviewPipButton)
, _playedAlready(this, st::mediaviewPlayProgressLabel)
, _toPlayLeft(this, st::mediaviewPlayProgressLabel)
, _speedController(_speedToggle
	? std::make_unique<Player::SpeedController>(
		_speedToggle.data(),
		_speedToggle->st(),
		parent,
		[=](bool) {},
		(_speedControllable
			? [=](bool lastNonDefault) {
				return speedLookup(lastNonDefault);
			}
			: Fn<float64(bool)>()),
		(_speedControllable
			? [=](float64 speed) { saveSpeed(speed); }
			: Fn<void(float64)>()),
		_qualitiesList,
		[=] { return _delegate->playbackControlsCurrentQuality(); },
		[=](Media::VideoQuality quality) { saveQuality(quality); })
	: nullptr)
, _fadeAnimation(std::make_unique<Ui::FadeAnimation>(this)) {
	_fadeAnimation->show();
	_fadeAnimation->setFinishedCallback([=] {
		fadeFinished();
	});
	_fadeAnimation->setUpdatedCallback([=](float64 opacity) {
		fadeUpdated(opacity);
	});

	_speedToggle->setSpeed(_speedControllable
		? _delegate->playbackControlsCurrentSpeed(false)
		: 1.);
	updateSpeedToggleQuality();

	if (const auto controller = _speedController.get()) {
		controller->menuToggledValue(
		) | rpl::on_next([=](bool toggled) {
			_speedToggle->setActive(toggled);
		}, _speedToggle->lifetime());
	}

	_pictureInPicture->addClickHandler([=] {
		_delegate->playbackControlsToPictureInPicture();
	});

	_volumeController->setValue(_delegate->playbackControlsCurrentVolume());
	_volumeController->setChangeProgressCallback([=](float64 value) {
		_delegate->playbackControlsVolumeChanged(value);
		updateVolumeToggleIcon();
	});
	_volumeController->setChangeFinishedCallback([=](float64) {
		_delegate->playbackControlsVolumeChangeFinished();
	});
	updateVolumeToggleIcon();
	_volumeToggle->setClickedCallback([=] {
		_delegate->playbackControlsVolumeToggled();
		_volumeController->setValue(_delegate->playbackControlsCurrentVolume());
		updateVolumeToggleIcon();
	});

	_playPauseResume->addClickHandler([=] {
		if (_showPause) {
			_delegate->playbackControlsPause();
		} else {
			_delegate->playbackControlsPlay();
		}
	});
	_fullScreenToggle->addClickHandler([=] {
		if (_inFullScreen) {
			_delegate->playbackControlsFromFullScreen();
		} else {
			_delegate->playbackControlsToFullScreen();
		}
	});

	_playbackProgress->setValueChangedCallback([=](
			float64 value,
			float64 receivedTill) {
		_playbackSlider->setValue(value, receivedTill);
	});
	_playbackSlider->setChangeProgressCallback([=](float64 value) {
		_playbackProgress->setValue(value, false);

		// This may destroy PlaybackControls.
		handleSeekProgress(value);
	});
	_playbackSlider->setChangeFinishedCallback([=](float64 value) {
		_playbackProgress->setValue(value, false);
		handleSeekFinished(value);
	});

	_playbackSlider->setProperty("caelestia_wavy_timeline", true);
	_playbackSlider->setProperty("caelestia_wavy_playing", _showPause);
	if (anim::ExpressiveEnabled()) {
		_playbackSlider->setAlwaysDisplayMarker(true);
		_volumeController->setAlwaysDisplayMarker(true);
	}
	base::install_event_filter(_playPauseResume.data(), [=](not_null<QEvent*> e) {
		if (e->type() == QEvent::Paint && anim::ExpressiveEnabled()) {
			PaintPlayPauseFab(
				_playPauseResume.data(),
				_playPauseResume->isOver(),
				_playPauseResume->isDown(),
				_showPause);
			return base::EventFilterResult::Cancel;
		}
		return base::EventFilterResult::Continue;
	});
	base::install_event_filter(_volumeToggle.data(), [=](not_null<QEvent*> e) {
		if (e->type() == QEvent::Paint && anim::ExpressiveEnabled()) {
			PaintVolumeVectorButton(
				_volumeToggle.data(),
				_volumeToggle->isOver(),
				_volumeToggle->isDown(),
				_delegate->playbackControlsCurrentVolume());
			return base::EventFilterResult::Cancel;
		}
		return base::EventFilterResult::Continue;
	});
	base::install_event_filter(_fullScreenToggle.data(), [=](not_null<QEvent*> e) {
		if (e->type() == QEvent::Paint && anim::ExpressiveEnabled()) {
			PaintFullscreenVectorButton(
				_fullScreenToggle.data(),
				_fullScreenToggle->isOver(),
				_fullScreenToggle->isDown(),
				_inFullScreen);
			return base::EventFilterResult::Cancel;
		}
		return base::EventFilterResult::Continue;
	});
	base::install_event_filter(_pictureInPicture.data(), [=](not_null<QEvent*> e) {
		if (e->type() == QEvent::Paint && anim::ExpressiveEnabled()) {
			PaintPipVectorButton(
				_pictureInPicture.data(),
				_pictureInPicture->isOver(),
				_pictureInPicture->isDown());
			return base::EventFilterResult::Cancel;
		}
		return base::EventFilterResult::Continue;
	});
	if (_speedToggle) {
		base::install_event_filter(_speedToggle.data(), [=](not_null<QEvent*> e) {
			if (e->type() == QEvent::Paint && anim::ExpressiveEnabled()) {
				auto p = QPainter(_speedToggle.data());
				PainterHighQualityEnabler hq(p);
				const auto [hover, press] = StepControlButtonAnim(
					_speedToggle.data(),
					_speedToggle->isOver(),
					_speedToggle->isDown());
				const auto bounds = QRectF(_speedToggle->rect()).marginsRemoved(
					QMarginsF(1., 1., 1., 1.));
				PaintExpressiveTonalCircle(p, bounds, hover, press);
			}
			return base::EventFilterResult::Continue;
		});
	}
}

void PlaybackControls::handleSeekProgress(float64 progress) {
	if (!_lastDurationMs) return;

	const auto positionMs = std::clamp(
		static_cast<crl::time>(progress * _lastDurationMs),
		crl::time(0),
		_lastDurationMs);
	if (_seekPositionMs != positionMs) {
		_seekPositionMs = positionMs;
		refreshTimeTexts();
		updateTimestampLabel();

		// This may destroy PlaybackControls.
		_delegate->playbackControlsSeekProgress(positionMs);
	}
}

void PlaybackControls::handleSeekFinished(float64 progress) {
	if (!_lastDurationMs) return;

	const auto positionMs = std::clamp(
		static_cast<crl::time>(progress * _lastDurationMs),
		crl::time(0),
		_lastDurationMs);
	_seekPositionMs = -1;
	refreshTimeTexts();

	// This may destroy PlaybackControls.
	_delegate->playbackControlsSeekFinished(positionMs);
}

template <typename Callback>
void PlaybackControls::startFading(Callback start) {
	if (!_fadeAnimation->animating()) {
		showChildren();
		_playbackSlider->disablePaint(true);
		_volumeController->disablePaint(true);
		_childrenHidden = false;
	}
	start();
	if (_fadeAnimation->animating()) {
		for (const auto child : children()) {
			if (child->isWidgetType()
				&& child != _playbackSlider
				&& child != _volumeController) {
				static_cast<QWidget*>(child)->hide();
			}
		}
		_childrenHidden = true;
	} else {
		fadeFinished();
	}
	_playbackSlider->disablePaint(false);
	_volumeController->disablePaint(false);
}

void PlaybackControls::showAnimated() {
	startFading([this]() {
		_fadeAnimation->fadeIn(st::mediaviewShowDuration);
	});
}

void PlaybackControls::hideAnimated() {
	startFading([this]() {
		_fadeAnimation->fadeOut(st::mediaviewHideDuration);
	});
}

void PlaybackControls::fadeFinished() {
	fadeUpdated(_fadeAnimation->visible() ? 1. : 0.);
}

void PlaybackControls::fadeUpdated(float64 opacity) {
	_playbackSlider->setFadeOpacity(opacity);
	_volumeController->setFadeOpacity(opacity);
}

float64 PlaybackControls::speedLookup(bool lastNonDefault) const {
	return _delegate->playbackControlsCurrentSpeed(lastNonDefault);
}

void PlaybackControls::saveSpeed(float64 speed) {
	_speedToggle->setSpeed(speed);
	_delegate->playbackControlsSpeedChanged(speed);
}

void PlaybackControls::saveQuality(Media::VideoQuality quality) {
	_speedToggle->setQuality(quality);
	_delegate->playbackControlsQualityChanged(quality);
}

void PlaybackControls::updateSpeedToggleQuality() {
	const auto qualities = _delegate->playbackControlsQualities();
	if (_qualitiesList != qualities) {
		_qualitiesList = qualities;
		if (_speedController) {
			_speedController->setQualities(qualities);
		}
	}
	_speedToggle->setQuality(_delegate->playbackControlsCurrentQuality());
}

void PlaybackControls::updatePlaybackSpeed(float64 speed) {
	DEBUG_LOG(("Media playback speed: update to %1.").arg(speed));
	saveSpeed(speed);
	if (_speedController) {
		_speedController->reloadFromLookup();
	}
	resizeEvent(nullptr);
}

void PlaybackControls::updatePlaybackVolume(float64 volume) {
	_delegate->playbackControlsVolumeChanged(volume);
	_volumeController->setValue(volume);
	updateVolumeToggleIcon();
}

void PlaybackControls::updatePlayback(const Player::TrackState &state) {
	updatePlayPauseResumeState(state);
	_playbackProgress->updateState(state, countDownloadedTillPercent(state));
	updateTimeTexts(state);
	updateTimestampLabel();
}

void PlaybackControls::updateVolumeToggleIcon() {
	const auto volume = _delegate->playbackControlsCurrentVolume();
	_volumeToggle->setIconOverride([&] {
		return (volume <= 0.)
			? nullptr
			: (volume < 1 / 2.)
			? &st::mediaviewVolumeIcon1
			: &st::mediaviewVolumeIcon2;
	}(), [&] {
		return (volume <= 0.)
			? nullptr
			: (volume < 1 / 2.)
			? &st::mediaviewVolumeIcon1Over
			: &st::mediaviewVolumeIcon2Over;
	}());
}

float64 PlaybackControls::countDownloadedTillPercent(
		const Player::TrackState &state) const {
	if (_loadingReady > 0 && _loadingReady == _loadingTotal) {
		return 1.;
	}
	const auto header = state.fileHeaderSize;
	if (!header || _loadingReady <= header || _loadingTotal <= header) {
		return 0.;
	}
	return (_loadingReady - header) / float64(_loadingTotal - header);
}

void PlaybackControls::setTimestamps(std::vector<TimestampData> timestamps) {
	_playbackSlider->clearDividers();
	_playbackSlider->setDividerStyle(
		Ui::MediaSlider::DividerStyle::Gaps);
	_timestamps = std::move(timestamps);
	for (const auto &ts : _timestamps) {
		if (ts.position > 0.) {
			_playbackSlider->addDivider(
				ts.position,
				st::mediaviewPlaybackTimestamp);
		}
	}
	const auto hasLabels = ranges::any_of(
		_timestamps,
		[](const auto &ts) { return !ts.label.isEmpty(); });
	if (hasLabels && !_timestampLabel) {
		_timestampLabel.create(
			this,
			st::mediaviewTimestampLabel);
		_timestampLabel->show();
	} else if (!hasLabels) {
		_timestampLabel.destroy();
	}
	_playbackSlider->update();
	_currentTimestampIndex = -1;
	updateTimestampLabel();
}

bool PlaybackControls::hasTimestamps() const {
	return _timestampLabel != nullptr;
}

auto PlaybackControls::nextTimestamp(float64 progress) const
-> std::optional<TimestampData> {
	for (const auto &ts : _timestamps) {
		if (ts.position > progress + kEps) {
			return ts;
		}
	}
	return std::nullopt;
}

auto PlaybackControls::prevTimestamp(float64 progress) const
-> std::optional<TimestampData> {
	for (auto i = int(_timestamps.size()) - 1; i >= 0; --i) {
		if (_timestamps[i].position < progress - kEps) {
			return _timestamps[i];
		}
	}
	return std::nullopt;
}

void PlaybackControls::updateTimestampLabel() {
	if (!_timestampLabel) {
		return;
	}
	const auto progress = _playbackSlider->value();
	auto index = -1;
	for (auto i = int(_timestamps.size()) - 1; i >= 0; --i) {
		if (_timestamps[i].position <= progress) {
			index = i;
			break;
		}
	}
	if (index == _currentTimestampIndex) {
		return;
	}
	const auto previous = _currentTimestampIndex;
	_currentTimestampIndex = index;
	_timestampLabel->setDirection((index > previous) ? 1 : -1);
	auto text = (index >= 0) ? _timestamps[index].label : QString();
	const auto maxWidth = _playbackSlider->width();
	if (maxWidth > 0
		&& st::mediaviewTimestampLabel.font->width(text) > maxWidth) {
		text = st::mediaviewTimestampLabel.font->elided(text, maxWidth);
	}
	_timestampLabel->setText(text);
	resizeEvent(nullptr);
	refreshFadeCache();
}

void PlaybackControls::setLoadingProgress(int64 ready, int64 total) {
	if (_loadingReady == ready && _loadingTotal == total) {
		return;
	}
	_loadingReady = ready;
	_loadingTotal = total;
	if (_loadingReady != 0 && _loadingReady != _loadingTotal) {
		if (!_downloadProgress) {
			_downloadProgress.create(this, st::mediaviewPlayProgressLabel);
			_downloadProgress->setVisible(!_fadeAnimation->animating());
			_loadingPercent = -1;
		}
		const auto progress = total ? (ready / float64(total)) : 0.;
		const auto percent = int(base::SafeRound(progress * 100));
		if (_loadingPercent != percent) {
			_loadingPercent = percent;
			_downloadProgress->setText(QString::number(percent) + '%');
			updateDownloadProgressPosition();
			refreshFadeCache();
		}
	} else {
		_downloadProgress.destroy();
	}
}

void PlaybackControls::refreshFadeCache() {
	if (!_fadeAnimation->animating()) {
		return;
	}
	startFading([&] {
		_fadeAnimation->refreshCache();
	});
}

void PlaybackControls::updatePlayPauseResumeState(const Player::TrackState &state) {
	auto showPause = ShowPauseIcon(state.state) || (_seekPositionMs >= 0);
	if (showPause != _showPause) {
		_showPause = showPause;
		_playPauseResume->setIconOverride(_showPause ? &st::mediaviewPauseIcon : nullptr, _showPause ? &st::mediaviewPauseIconOver : nullptr);
		_playbackSlider->setProperty("caelestia_wavy_playing", _showPause);
		_playbackSlider->update();
	}
}

void PlaybackControls::updateTimeTexts(const Player::TrackState &state) {
	qint64 position = 0;

	if (Player::IsStoppedAtEnd(state.state)) {
		position = state.length;
	} else if (!Player::IsStoppedOrStopping(state.state)) {
		position = state.position;
	} else {
		position = 0;
	}
	auto playFrequency = state.frequency;
	auto playAlready = position / playFrequency;
	auto playLeft = (state.length / playFrequency) - playAlready;

	_lastDurationMs = (state.length * crl::time(1000)) / playFrequency;

	_timeAlready = Ui::FormatDurationText(playAlready);
	auto minus = QChar(8722);
	_timeLeft = minus + Ui::FormatDurationText(playLeft);

	if (_seekPositionMs < 0) {
		refreshTimeTexts();
	}
}

void PlaybackControls::refreshTimeTexts() {
	auto alreadyChanged = false, leftChanged = false;
	auto timeAlready = _timeAlready;
	auto timeLeft = _timeLeft;
	if (_seekPositionMs >= 0) {
		auto playAlready = _seekPositionMs / crl::time(1000);
		auto playLeft = (_lastDurationMs / crl::time(1000)) - playAlready;

		timeAlready = Ui::FormatDurationText(playAlready);
		auto minus = QChar(8722);
		timeLeft = minus + Ui::FormatDurationText(playLeft);
	}

	_playedAlready->setText(timeAlready, &alreadyChanged);
	_toPlayLeft->setText(timeLeft, &leftChanged);
	if (alreadyChanged || leftChanged) {
		resizeEvent(nullptr);
		refreshFadeCache();
	}
}

void PlaybackControls::setInFullScreen(bool inFullScreen) {
	if (_inFullScreen != inFullScreen) {
		_inFullScreen = inFullScreen;
		_fullScreenToggle->setIconOverride(
			_inFullScreen ? &st::mediaviewFullScreenOutIcon : nullptr,
			_inFullScreen ? &st::mediaviewFullScreenOutIconOver : nullptr);
	}
}

void PlaybackControls::resizeEvent(QResizeEvent *e) {
	if (anim::ExpressiveEnabled()) {
		const auto sidePad = style::ConvertScale(20);
		const auto gap = style::ConvertScale(12);
		const auto scrubberH = style::ConvertScale(20);
		const auto scrubberTop = style::ConvertScale(14);
		const auto textY = scrubberTop + (scrubberH - _playedAlready->height()) / 2;
		_playedAlready->moveToLeft(sidePad, textY);
		_toPlayLeft->moveToRight(sidePad, textY);
		const auto sliderLeft = sidePad + _playedAlready->width() + gap;
		const auto sliderWidth = std::max(
			style::ConvertScale(40),
			width() - 2 * sidePad - _playedAlready->width() - _toPlayLeft->width() - 2 * gap);
		_playbackSlider->resize(sliderWidth, scrubberH);
		_playbackSlider->moveToLeft(sliderLeft, scrubberTop);

		if (_timestampLabel) {
			_timestampLabel->resize(
				_playbackSlider->width(),
				_timestampLabel->height());
			_timestampLabel->moveToLeft(
				_playbackSlider->x(),
				scrubberTop + scrubberH + style::ConvertScale(2));
		}

		const auto rowCenterY = height() - style::ConvertScale(31);
		_playPauseResume->resize(style::ConvertScale(56), style::ConvertScale(38));
		_playPauseResume->moveToLeft(
			(width() - _playPauseResume->width()) / 2,
			rowCenterY - _playPauseResume->height() / 2);

		auto left = style::ConvertScale(18);
		_volumeToggle->resize(style::ConvertScale(34), style::ConvertScale(34));
		_volumeToggle->moveToLeft(left, rowCenterY - _volumeToggle->height() / 2);
		left += _volumeToggle->width() + style::ConvertScale(4);
		_volumeController->resize(
			style::ConvertScale(86),
			style::ConvertScale(18));
		_volumeController->moveToLeft(
			left,
			rowCenterY - _volumeController->height() / 2);

		auto right = style::ConvertScale(18);
		if (_speedToggle) {
			_speedToggle->moveToRight(
				right,
				rowCenterY - _speedToggle->height() / 2);
			right += _speedToggle->width() + style::ConvertScale(4);
		}
		_pictureInPicture->resize(style::ConvertScale(34), style::ConvertScale(34));
		_pictureInPicture->moveToRight(
			right,
			rowCenterY - _pictureInPicture->height() / 2);
		right += _pictureInPicture->width() + style::ConvertScale(2);
		_fullScreenToggle->resize(style::ConvertScale(34), style::ConvertScale(34));
		_fullScreenToggle->moveToRight(
			right,
			rowCenterY - _fullScreenToggle->height() / 2);

		updateDownloadProgressPosition();
		return;
	}

	const auto textSkip = st::mediaviewPlayProgressSkip;
	const auto textLeft = st::mediaviewPlayProgressLeft;
	const auto textTop = st::mediaviewPlayProgressTop;
	_playedAlready->moveToLeft(textLeft + textSkip, textTop);
	_toPlayLeft->moveToRight(textLeft + textSkip, textTop);
	const auto remove = 2 * textLeft + 4 * textSkip + _playedAlready->width() + _toPlayLeft->width();
	auto playbackWidth = width() - remove;
	_playbackSlider->resize(playbackWidth, st::mediaviewPlayback.seekSize.height());
	_playbackSlider->moveToLeft(textLeft + 2 * textSkip + _playedAlready->width(), st::mediaviewPlaybackTop);

	if (_timestampLabel) {
		_timestampLabel->resize(
			_playbackSlider->width(),
			_timestampLabel->height());
		_timestampLabel->moveToLeft(
			_playbackSlider->x(),
			st::mediaviewTimestampLabelTop);
	}

	_playPauseResume->moveToLeft(
		(width() - _playPauseResume->width()) / 2,
		st::mediaviewPlayButtonTop);

	auto right = st::mediaviewButtonsRight;
	if (_speedToggle) {
		_speedToggle->moveToRight(right, st::mediaviewButtonsTop);
		right += _speedToggle->width() + st::mediaviewPipButtonSkip;
	}
	_pictureInPicture->moveToRight(right, st::mediaviewButtonsTop);
	right += _pictureInPicture->width() + st::mediaviewFullScreenButtonSkip;
	_fullScreenToggle->moveToRight(right, st::mediaviewButtonsTop);

	updateDownloadProgressPosition();

	auto left = st::mediaviewVolumeToggleLeft;
	_volumeToggle->moveToLeft(left, st::mediaviewVolumeTop);
	left += _volumeToggle->width() + st::mediaviewVolumeSkip;
	_volumeController->resize(
		st::mediaviewVolumeWidth,
		st::mediaviewPlayback.seekSize.height());
	_volumeController->moveToLeft(left, st::mediaviewVolumeTop + (_volumeToggle->height() - _volumeController->height()) / 2);
}

void PlaybackControls::updateDownloadProgressPosition() {
	if (!_downloadProgress) {
		return;
	}
	const auto left = _playPauseResume->x() + _playPauseResume->width();
	const auto right = _fullScreenToggle->x();
	const auto available = right - left;
	const auto x = left + (available - _downloadProgress->width()) / 2;
	const auto y = _playPauseResume->y() + (_playPauseResume->height() - _downloadProgress->height()) / 2;
	_downloadProgress->move(x, y);
}

void PlaybackControls::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);

	if (_fadeAnimation->paint(p)) {
		return;
	}
	if (_childrenHidden) {
		showChildren();
		_playbackSlider->setFadeOpacity(1.);
		_volumeController->setFadeOpacity(1.);
		_childrenHidden = false;
	}
	if (!anim::ExpressiveEnabled()) {
		Ui::FillRoundRect(p, rect(), st::mediaviewSaveMsgBg, Ui::MediaviewSaveCorners);
		return;
	}

	PainterHighQualityEnabler hq(p);
	const auto &theme = Caelestia::ThemeManager::Instance();
	const auto dockRect = QRectF(rect()).marginsRemoved(QMarginsF(
		style::ConvertScale(4),
		style::ConvertScale(4),
		style::ConvertScale(4),
		style::ConvertScale(4)));
	if (dockRect.width() <= 2. || dockRect.height() <= 2.) {
		return;
	}
	const auto dockR = std::min(
		float64(style::ConvertScale(24)),
		dockRect.height() / 2.0);

	// Two-layer soft ambient drop shadow.
	p.setPen(Qt::NoPen);
	auto shadow1 = QColor(0, 0, 0, 56);
	p.setBrush(shadow1);
	p.drawRoundedRect(
		dockRect.translated(0., style::ConvertScale(2.5)),
		dockR,
		dockR);
	auto shadow2 = QColor(0, 0, 0, 28);
	p.setBrush(shadow2);
	p.drawRoundedRect(
		dockRect.translated(0., style::ConvertScale(4.0)),
		dockR,
		dockR);

	// M3E dark glass dock fill.
	QLinearGradient grad(dockRect.topLeft(), dockRect.bottomLeft());
	auto topCol = theme.surfaceContainerHighColor();
	topCol.setAlpha(236);
	auto botCol = theme.surfaceContainerColor();
	botCol.setAlpha(244);
	grad.setColorAt(0.0, topCol);
	grad.setColorAt(1.0, botCol);
	p.setBrush(grad);
	p.drawRoundedRect(dockRect, dockR, dockR);

	// Subtle top sheen + 1px tonal rim.
	auto rimColor = theme.outlineVariantColor();
	rimColor.setAlphaF(0.38);
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(rimColor, 1.));
	p.drawRoundedRect(
		dockRect.adjusted(0.5, 0.5, -0.5, -0.5),
		std::max(0., dockR - 0.5),
		std::max(0., dockR - 0.5));

	auto sheenColor = st::mediaviewPlaybackIconFg->c;
	sheenColor.setAlphaF(0.06);
	p.setPen(QPen(sheenColor, 1.));
	p.drawLine(
		QPointF(dockRect.left() + dockR, dockRect.top() + 1.0),
		QPointF(dockRect.right() - dockR, dockRect.top() + 1.0));

	// Two soft tonal M3E pill capsules for Left Volume and Right Utility groups.
	auto capsuleFill = theme.surfaceContainerHighestColor();
	capsuleFill.setAlpha(148);
	auto capsuleRim = theme.outlineVariantColor();
	capsuleRim.setAlpha(56);
	const auto drawCapsule = [&](const QRect &groupRect) {
		if (groupRect.width() <= 2 || groupRect.height() <= 2) {
			return;
		}
		const auto capH = float64(style::ConvertScale(38));
		const auto capRect = QRectF(
			groupRect.left(),
			groupRect.center().y() - capH / 2.0,
			groupRect.width(),
			capH);
		const auto capR = capH / 2.0;
		p.setPen(QPen(capsuleRim, 1.));
		p.setBrush(capsuleFill);
		p.drawRoundedRect(capRect, capR, capR);
	};

	const auto volGroup = _volumeToggle->geometry().united(
		_volumeController->geometry()).adjusted(
			-style::ConvertScale(6),
			0,
			style::ConvertScale(8),
			0);
	drawCapsule(volGroup);

	auto utilGroup = _fullScreenToggle->geometry().united(
		_pictureInPicture->geometry());
	if (_speedToggle) {
		utilGroup = utilGroup.united(_speedToggle->geometry());
	}
	utilGroup = utilGroup.adjusted(
		-style::ConvertScale(6),
		0,
		style::ConvertScale(6),
		0);
	drawCapsule(utilGroup);
}

void PlaybackControls::mousePressEvent(QMouseEvent *e) {
	e->accept(); // Don't pass event to the Media::View::OverlayWidget.
}

bool PlaybackControls::hasMenu() const {
	return _speedController && _speedController->menu();
}

bool PlaybackControls::dragging() const {
	return _volumeController->isChanging()
		|| _playbackSlider->isChanging()
		|| _playPauseResume->isOver()
		|| _volumeToggle->isOver()
		|| (_speedToggle && _speedToggle->isOver())
		|| _fullScreenToggle->isOver()
		|| _pictureInPicture->isOver()
		|| hasMenu();
}

PlaybackControls::~PlaybackControls() = default;

} // namespace View
} // namespace Media
