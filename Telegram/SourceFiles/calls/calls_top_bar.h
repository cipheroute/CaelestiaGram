/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/object_ptr.h"
#include "base/timer.h"
#include "base/unique_qptr.h"
#include "base/weak_ptr.h"
#include "ui/effects/animations.h"
#include "ui/effects/gradient.h"
#include "ui/rp_widget.h"
#include "ui/userpic_view.h"

namespace Ui {
class IconButton;
class AbstractButton;
class LabelSimple;
class FlatLabel;
struct GroupCallUser;
class GroupCallUserpics;
class Show;
} // namespace Ui

namespace Main {
class Session;
} // namespace Main

namespace Calls {

class Call;
class GroupCall;
class SignalBars;
class Mute;
class Hangup;
enum class MuteState;
enum class BarState;

class TopBar : public Ui::RpWidget {
public:
	TopBar(
		QWidget *parent,
		Call *call,
		std::shared_ptr<Ui::Show> show);
	TopBar(
		QWidget *parent,
		GroupCall *call,
		std::shared_ptr<Ui::Show> show);
	~TopBar();

	void initBlobsUnder(
		QWidget *blobsParent,
		rpl::producer<QRect> barGeometry);

protected:
	void resizeEvent(QResizeEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	struct User;

	TopBar(
		QWidget *parent,
		std::shared_ptr<Ui::Show> show,
		Call *call,
		GroupCall *groupCall);

	void initControls();
	void setupInitialBrush();
	void updateHeight();
	void updateInfoLabels();
	void setInfoLabels();
	void updateDurationText();
	void updateControlsGeometry();
	void startDurationUpdateTimer(crl::time currentDuration);
	void setMuted(bool mute);
	[[nodiscard]] bool floatingMode() const;
	[[nodiscard]] QRect pillRect() const;

	void subscribeToMembersChanges(not_null<GroupCall*> call);
	void updateUserpics();

	const base::weak_ptr<Call> _call;
	const base::weak_ptr<GroupCall> _groupCall;
	const std::shared_ptr<Ui::Show> _show;

	bool _muted = false;
	float64 _muteProgress = 0.;
	Ui::PeerUserpicView _peerUserpic;
	QRect _statusChipRect;
	QRect _avatarRect;
	QRect _infoPillRect;
	std::vector<Ui::GroupCallUser> _users;
	int _usersCount = 0;
	std::unique_ptr<Ui::GroupCallUserpics> _userpics;
	int _userpicsWidth = 0;
	object_ptr<Ui::LabelSimple> _durationLabel;
	object_ptr<SignalBars> _signalBars;
	object_ptr<Ui::FlatLabel> _fullInfoLabel;
	object_ptr<Ui::FlatLabel> _shortInfoLabel;
	object_ptr<Mute> _mute;
	object_ptr<Ui::AbstractButton> _info;
	object_ptr<Hangup> _hangup;
	base::unique_qptr<Ui::RpWidget> _blobs;

	rpl::variable<bool> _isGroupConnecting = false;

	std::vector<not_null<PeerData*>> _conferenceFirstUsers;

	QBrush _groupBrush;
	anim::linear_gradients<BarState> _gradients;
	Ui::Animations::Simple _switchStateAnimation;
	Fn<void(float64)> _switchStateCallback;
	Ui::Animations::Simple _infoHoverAnimation;

	base::Timer _updateDurationTimer;

};

} // namespace Calls
