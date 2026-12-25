/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "dialogs/ui/dialogs_layout.h"

#include <algorithm>
#include <cmath>
#include <memory>

#include <QtCore/QElapsedTimer>
#include <QtCore/QPointer>

#include "ui/effects/animations.h"

#include "base/flat_map.h"
#include "base/options.h"
#include "base/unixtime.h"
#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_streamer.h"
#include "caelestia/caelestia_theme.h"
#include "core/ui_integration.h"
#include "data/stickers/data_custom_emoji.h"
#include "data/data_channel.h"
#include "data/data_drafts.h"
#include "data/data_folder.h"
#include "data/data_forum_topic.h"
#include "data/data_peer_values.h"
#include "data/data_saved_sublist.h"
#include "data/data_session.h"
#include "data/data_thread.h"
#include "data/data_user.h"
#include "dialogs/ui/dialogs_video_userpic.h"
#include "dialogs/dialogs_list.h"
#include "dialogs/dialogs_quick_action.h"
#include "dialogs/dialogs_three_state_icon.h"
#include "history/view/history_view_item_preview.h"
#include "history/view/history_view_send_action.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "history/history_item_helpers.h"
#include "history/history_unread_things.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "storage/localstorage.h"
#include "support/support_helper.h"
#include "ui/text/text_options.h"
#include "ui/text/text_utilities.h"
#include "ui/empty_userpic.h"
#include "ui/painter.h"
#include "ui/power_saving.h"
#include "ui/rect.h"
#include "ui/unread_badge.h"
#include "ui/unread_badge_paint.h"
#include "ui/unread_counter_format.h"

#include "styles/style_dialogs.h"
#include "styles/style_dialogs_layout.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"

namespace Dialogs::Ui {

const char kOptionDialogsMuteIcon[] = "dialogs-mute-icon";

namespace {

base::options::toggle DialogsMuteIcon({
	.id = kOptionDialogsMuteIcon,
	.name = "Mute icon in dialogs",
	.description = "Show a small mute icon next to the chat name "
		"for muted chats.",
});

const auto kPsaBadgePrefix = "cloud_lng_badge_psa_";

[[nodiscard]] bool ShowUserBotIcon(not_null<UserData*> user) {
	return user->isBot()
		&& !user->isSupport()
		&& !user->isRepliesChat()
		&& !user->isVerifyCodes();
}

[[nodiscard]] BadgesState ApplyUnreadHiding(
		not_null<Entry*> entry,
		BadgesState state) {
	if (state.empty()) {
		return state;
	}
	if (entry->asFolder()) {
		return Caelestia::HideUnreadArchive() ? BadgesState() : state;
	}
	const auto peer = [&]() -> PeerData* {
		if (const auto history = entry->asHistory()) {
			return history->peer.get();
		} else if (const auto thread = entry->asThread()) {
			return thread->owningHistory()->peer.get();
		} else if (const auto sublist = entry->asSublist()) {
			return sublist->owningHistory()->peer.get();
		}
		return nullptr;
	}();
	if (!peer) {
		return state;
	}
	if (const auto user = peer->asUser()) {
		if (user->isBot() && Caelestia::HideUnreadBots()) {
			return BadgesState();
		}
		return state;
	} else if (peer->isChat() || peer->isMegagroup()) {
		return Caelestia::HideUnreadGroups() ? BadgesState() : state;
	} else if (peer->isChannel()) {
		return Caelestia::HideUnreadChannels() ? BadgesState() : state;
	}
	return state;
}

[[nodiscard]] bool ShowSendActionInDialogs(Data::Thread *thread) {
	const auto history = thread ? thread->owningHistory().get() : nullptr;
	if (!history || thread->asSublist()) {
		return false;
	} else if (const auto user = history->peer->asUser()) {
		return !user->lastseen().isHidden();
	}
	return !history->peer->displayAsForum()
		&& !history->amMonoforumAdmin();
}

[[nodiscard]] int RowRightPadding(const PaintContext &context) {
	const auto base = context.st->padding.right();
	const auto pillRows = context.search
		|| Caelestia::ThemeManager::Instance().pillDialogs();
	if (!pillRows) {
		return base;
	}
	return std::max(base, style::ConvertScale(16));
}

void PaintRowTopRight(
		QPainter &p,
		const QString &text,
		QRect &rectForName,
		const PaintContext &context,
		int precomputedWidth = -1) {
	const auto width = (precomputedWidth >= 0)
		? precomputedWidth
		: st::dialogsDateFont->width(text);
	rectForName.setWidth(rectForName.width() - width - st::dialogsDateSkip);
	p.setFont(st::dialogsDateFont);
	p.setPen(context.active
		? st::dialogsDateFgActive
		: context.selected
		? st::dialogsDateFgOver
		: st::dialogsDateFg);
	p.drawText(
		rectForName.left() + rectForName.width() + st::dialogsDateSkip,
		rectForName.top() + st::semiboldFont->height - st::normalFont->descent,
		text);
}

int PaintRightButtonImpl(QPainter &p, const PaintContext &context) {
	if (context.width < st::columnMinimalWidthLeft) {
		return 0;
	}
	if (const auto rightButton = context.rightButton) {
		Assert(rightButton->st != nullptr);

		const auto size = rightButton->bg.size() / style::DevicePixelRatio();
		const auto left = context.width
			- size.width()
			- rightButton->st->margin.right();
		const auto top = rightButton->st->margin.top();
		p.drawImage(
			left,
			top,
			context.active
				? rightButton->activeBg
				: context.selected
				? rightButton->selectedBg
				: rightButton->bg);
		if (rightButton->ripple) {
			rightButton->ripple->paint(
				p,
				left,
				top,
				size.width() - size.height() / 2,
				(context.active
					? &st::universalRippleAnimation.color->c
					: &rightButton->st->button.ripple.color->c));
			if (rightButton->ripple->empty()) {
				rightButton->ripple.reset();
			}
		}
		p.setPen(context.active
			? rightButton->st->button.textBg
			: context.selected
			? rightButton->st->button.textFgOver
			: rightButton->st->button.textFg);
		rightButton->text.draw(p, {
			.position = QPoint(
				left + size.height() / 2,
				top + rightButton->st->button.textTop),
			.outerWidth = size.width() - size.height() / 2,
			.availableWidth = size.width() - size.height() / 2,
			.elisionLines = 1,
		});
		return size.width() + st::dialogsUnreadPadding;
	}
	return 0;
}

int PaintBadges(
		QPainter &p,
		const PaintContext &context,
		BadgesState badgesState,
		int right,
		int top,
		bool displayPinnedIcon,
		int pinnedIconTop,
		bool narrow) {
	const auto paintIconBadge = [&](
			const style::ThreeStateIcon &icons,
			bool muted,
			UnreadBadgeSize sizeId) {
		if (narrow) {
			auto st = UnreadBadgeStyle();
			st.sizeId = sizeId;
			st.active = context.active;
			st.selected = context.selected;
			st.muted = muted;
			st.padding = 0;
			st.textTop = 0;
			const auto badge = PaintUnreadBadge(p, QString(), right, top, st);
			ThreeStateIcon(icons, st.active, st.selected).paintInCenter(
				p,
				badge);
			right -= badge.width() + st.padding + st::dialogsUnreadPadding;
			return;
		}
		const auto &icon = ThreeStateIcon(
			icons,
			context.active,
			context.selected);
		icon.paint(p, right - icon.width(), top, context.width);
		right -= icon.width() + st::dialogsUnreadPadding;
	};
	auto initial = right;
	auto painted = 0;
	if (badgesState.unread
		&& !badgesState.unreadCounter
		&& context.st->unreadMarkDiameter > 0) {
		const auto d = context.st->unreadMarkDiameter;
		auto st = UnreadBadgeStyle();
		auto hq = PainterHighQualityEnabler(p);
		const auto rect = QRect(
			right - st.size + (st.size - d) / 2,
			top + (st.size - d) / 2,
			d,
			d);
		p.setPen(Qt::NoPen);
		p.setBrush(badgesState.unreadMuted
			? (context.active
				? st::dialogsUnreadBgMutedActive
				: context.selected
				? st::dialogsUnreadBgMutedOver
				: st::dialogsUnreadBgMuted)
			: (context.active
				? st::dialogsUnreadBgActive
				: context.selected
				? st::dialogsUnreadBgOver
				: st::dialogsUnreadBg));
		p.drawEllipse(rect);
		right -= st.size + st.padding;
		++painted;
	} else if (badgesState.unread) {
		UnreadBadgeStyle st;
		st.active = context.active;
		st.selected = context.selected;
		st.muted = badgesState.unreadMuted;
		const auto counter = FormatUnreadCounter(
			badgesState.unreadCounter,
			badgesState.mention || badgesState.reaction || badgesState.poll,
			narrow);
		const auto badge = PaintUnreadBadge(p, counter, right, top, st);
		right -= badge.width() + st.padding;
		++painted;
	} else if (const auto used = PaintRightButton(p, context)) {
		return used - st::dialogsUnreadPadding;
	} else if (displayPinnedIcon) {
		const auto &icon = ThreeStateIcon(
			st::dialogsPinnedIcon,
			context.active,
			context.selected);
		icon.paint(p, right - icon.width(), pinnedIconTop, context.width);
		right -= icon.width() + st::dialogsUnreadPadding;
	}
	if ((!narrow || (painted < 2))
		&& (badgesState.mention || badgesState.reaction)) {
		const auto muted = badgesState.mention
			? badgesState.mentionMuted
			: badgesState.reactionMuted;
		paintIconBadge(
			badgesState.mention
				? (narrow
					? (muted
						? st::dialogsUnreadMentionBadgeMuted
						: st::dialogsUnreadMentionBadge)
					: (muted
						? st::dialogsUnreadMentionMuted
						: st::dialogsUnreadMention))
				: (narrow
					? (muted
						? st::dialogsUnreadReactionBadgeMuted
						: st::dialogsUnreadReactionBadge)
					: (muted
						? st::dialogsUnreadReactionMuted
						: st::dialogsUnreadReaction)),
			muted,
			badgesState.mention
				? UnreadBadgeSize::Dialogs
				: UnreadBadgeSize::ReactionInDialogs);
		++painted;
	}
	if ((!narrow || (painted < 2)) && badgesState.poll) {
		paintIconBadge(
			narrow
				? (badgesState.pollMuted
					? st::dialogsUnreadPollBadgeMuted
					: st::dialogsUnreadPollBadge)
				: (badgesState.pollMuted
					? st::dialogsUnreadPollMuted
					: st::dialogsUnreadPoll),
			badgesState.pollMuted,
			UnreadBadgeSize::PollInDialogs);
		++painted;
	}
	return (initial - right);
}

void PaintExpandedTopicsBar(QPainter &p, float64 progress) {
	auto hq = PainterHighQualityEnabler(p);
	const auto radius = st::roundRadiusLarge;
	const auto width = st::forumDialogRow.padding.left() / 2;
	p.setPen(Qt::NoPen);
	p.setBrush(st::dialogsBgActive);
	p.drawRoundedRect(
		QRectF(
			-3. * radius - width * (1. - progress),
			st::forumDialogRow.padding.top(),
			3. * radius + width,
			st::forumDialogRow.photoSize),
		radius,
		radius);
}

void PaintNarrowCounter(
		QPainter &p,
		const PaintContext &context,
		BadgesState badgesState) {
	const auto smallTopicIcon =
		(context.st->photoSize < st::defaultDialogRow.photoSize);
	const auto top = smallTopicIcon
		? (context.st->padding.top()
			+ context.st->photoSize
			+ style::ConvertScale(6)
			- st::dialogsUnreadHeight)
		: (context.st->padding.top()
			+ context.st->photoSize
			- st::dialogsUnreadHeight);
	const auto right = smallTopicIcon
		? std::max(
			context.st->padding.left() + context.st->photoSize,
			context.width - style::ConvertScale(6))
		: (context.st->padding.left() + context.st->photoSize);
	PaintBadges(
		p,
		context,
		badgesState,
		right,
		top,
		false,
		0,
		true);
}

int PaintWideCounter(
		QPainter &p,
		const PaintContext &context,
		BadgesState badgesState,
		int texttop,
		int availableWidth,
		bool displayPinnedIcon) {
	const auto top = texttop
		+ st::dialogsTextFont->ascent
		- st::dialogsUnreadFont->ascent
		- (st::dialogsUnreadHeight - st::dialogsUnreadFont->height) / 2;
	const auto used = PaintBadges(
		p,
		context,
		badgesState,
		context.width - RowRightPadding(context),
		top,
		displayPinnedIcon,
		texttop,
		false);
	return availableWidth - used;
}

void PaintFolderEntryText(
		QPainter &p,
		not_null<Data::Folder*> folder,
		const PaintContext &context,
		QRect rect) {
	if (rect.isEmpty()) {
		return;
	}
	folder->validateListEntryCache();
	p.setFont(st::dialogsTextFont);
	p.setPen(context.active
		? st::dialogsTextFgActive
		: context.selected
		? st::dialogsTextFgOver
		: st::dialogsTextFg);
	folder->listEntryCache().draw(p, {
		.position = rect.topLeft(),
		.availableWidth = rect.width(),
		.palette = &(context.active
			? st::dialogsTextPaletteArchiveActive
			: context.selected
			? st::dialogsTextPaletteArchiveOver
			: st::dialogsTextPaletteArchive),
		.spoiler = Text::DefaultSpoilerCache(),
		.now = context.now,
		.pausedEmoji = context.paused || On(PowerSaving::kEmojiChat),
		.pausedSpoiler = context.paused || On(PowerSaving::kChatSpoiler),
		.elisionHeight = rect.height(),
	});
}

[[nodiscard]] Data::CommunityInfo *CommunityListInfo(History *history) {
	const auto channel = history ? history->peer->asChannel() : nullptr;
	const auto info = (channel && channel->isCommunity())
		? channel->communityInfo()
		: nullptr;
	return (info && !info->lastHistories().empty()) ? info : nullptr;
}

void PaintCommunityEntryText(
		QPainter &p,
		not_null<Data::CommunityInfo*> info,
		const PaintContext &context,
		QRect rect) {
	if (rect.isEmpty()) {
		return;
	}
	info->validateListEntryCache();
	p.setFont(st::dialogsTextFont);
	p.setPen(context.active
		? st::dialogsTextFgActive
		: context.selected
		? st::dialogsTextFgOver
		: st::dialogsTextFg);
	info->listEntryCache().draw(p, {
		.position = rect.topLeft(),
		.availableWidth = rect.width(),
		.palette = &(context.active
			? st::dialogsTextPaletteArchiveActive
			: context.selected
			? st::dialogsTextPaletteArchiveOver
			: st::dialogsTextPaletteArchive),
		.spoiler = Text::DefaultSpoilerCache(),
		.now = context.now,
		.pausedEmoji = context.paused || On(PowerSaving::kEmojiChat),
		.pausedSpoiler = context.paused || On(PowerSaving::kChatSpoiler),
		.elisionHeight = rect.height(),
	});
}

[[nodiscard]] bool PreviewInCanonicalTopic(
		not_null<const HistoryItem*> preview,
		const HistoryItem *canonical,
		bool forum) {
	if (preview.get() == canonical) {
		return true;
	} else if (!canonical || preview->isFakeHistoryItem()) {
		return false;
	}
	return forum
		? (preview->topicRootId() == canonical->topicRootId())
		: (preview->sublistPeerId() == canonical->sublistPeerId());
}

enum class Flag {
	SavedMessages    = 0x008,
	RepliesMessages  = 0x010,
	VerifyCodes      = 0x020,
	AllowUserOnline  = 0x040,
	TopicJumpRipple  = 0x080,
	HiddenAuthor     = 0x100,
	MyNotes          = 0x200,
	StreamerName     = 0x400,
	StreamerAvatar   = 0x800,
	StreamerText     = 0x1000,
};
inline constexpr bool is_flag_type(Flag) { return true; }

void PaintDialogDate(
		QPainter &p,
		not_null<const Entry*> entry,
		const FakeRow *fakeRow,
		TimeId date,
		QRect &rectForName,
		const PaintContext &context) {
	const auto resolved = fakeRow
		? fakeRow->dateText(date, context.now)
		: entry->chatListTimestampText(date, context.now);
	PaintRowTopRight(p, resolved.text, rectForName, context, resolved.width);
}

[[nodiscard]] uint64 StreamerSeed(PeerData *peer, const void *rowKey) {
	auto h = peer
		? uint64(peer->id.value)
		: uint64(reinterpret_cast<uintptr_t>(rowKey));
	h += 0x9e3779b97f4a7c15ULL;
	h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9ULL;
	h = (h ^ (h >> 27)) * 0x94d049bb133111ebULL;
	return h ^ (h >> 31);
}

void PaintStreamerNameBar(
		QPainter &p,
		const PaintContext &context,
		const QRect &rectForName,
		const QRect &geometry,
		PeerData *peer,
		const void *rowKey) {
	if (context.narrow) {
		return;
	}
	const auto left = rectForName.left();
	const auto maxW = std::max(
		0,
		std::min(rectForName.width(), context.width - left - RowRightPadding(context)));
	if (maxW <= 0) {
		return;
	}
	const auto h = StreamerSeed(peer, rowKey);
	const auto nameRatio = 0.36 + 0.26 * (double(h & 0xFF) / 255.0);
	const auto bar = style::ConvertScale(10);
	const auto y = rectForName.y() + (rectForName.height() - bar) / 2.0;
	const auto nameColor = context.active
		? st::dialogsNameFgActive->c
		: st::dialogsNameFg->c;
	p.save();
	p.setClipRect(
		QRectF(left, geometry.y(), maxW, geometry.height()),
		p.hasClipping() ? Qt::IntersectClip : Qt::ReplaceClip);
	Caelestia::Streamer::PaintRedactedBar(
		p,
		QRectF(left, y, maxW * nameRatio, bar),
		nameColor,
		0.26,
		0.14);
	p.restore();
}

void PaintStreamerTextMask(
		QPainter &p,
		const QRect &rect,
		const PaintContext &context,
		PeerData *peer,
		const void *rowKey) {
	if (rect.width() <= 0 || rect.height() <= 0) {
		return;
	}
	if (Caelestia::Streamer::DemoMode() && peer) {
		p.setFont(st::dialogsTextFont);
		p.setPen(context.active
			? st::dialogsTextFgActive
			: context.selected
			? st::dialogsTextFgOver
			: st::dialogsTextFg);
		Ui::DrawTextLeft(
			p,
			rect.x(),
			rect.y(),
			context.width,
			st::dialogsTextFont->elided(
				Caelestia::Streamer::DemoPreview(peer),
				rect.width()));
	} else {
		const auto h = StreamerSeed(peer, rowKey);
		const auto ratio = 0.48 + 0.32 * (double((h >> 8) & 0xFF) / 255.0);
		const auto barHeight = style::ConvertScale(9);
		const auto textColor = context.active
			? st::dialogsTextFgActive->c
			: st::dialogsTextFg->c;
		Caelestia::Streamer::PaintRedactedBar(
			p,
			QRectF(
				rect.x(),
				rect.y() + (rect.height() - barHeight) / 2.0,
				rect.width() * ratio,
				barHeight),
			textColor,
			0.22,
			0.11);
	}
}

namespace {

[[nodiscard]] float64 ResolveNarrowMorph(
		const QPainter &p,
		const PaintContext &context) {
	if (const auto *widget = dynamic_cast<const QWidget*>(p.device())) {
		const auto v = widget->property("caelestia_narrow_morph");
		if (v.isValid()) {
			return std::clamp<float64>(v.toDouble(), 0.0, 1.0);
		}
	}
	return context.narrow ? 1.0 : 0.0;
}

[[nodiscard]] bool IsChildListSlide(const QPainter &p) {
	if (const auto *widget = dynamic_cast<const QWidget*>(p.device())) {
		return widget->property("caelestia_child_list_slide").toBool();
	}
	return false;
}

} // namespace

void PaintRowBackground(
		QPainter &p,
		const QRect &rect,
		const PaintContext &context,
		const QBrush &baseBg,
		bool active,
		bool selected,
		QPainterPath *outCardPath = nullptr) {
	if (!context.search && !Caelestia::ThemeManager::Instance().pillDialogs()) {
		p.fillRect(
			rect,
			active
				? QBrush(st::dialogsBgActive)
				: selected
				? QBrush(st::dialogsBgOver)
				: baseBg);
		return;
	}
	const auto *widget = dynamic_cast<const QWidget*>(p.device());
	const auto rowDragged = widget
		&& widget->property("caelestia_row_dragged").toBool();
	if (!rowDragged) {
		p.fillRect(rect, baseBg);
	}
	const auto narrowMorph = ResolveNarrowMorph(p, context);
	const auto insetX = style::ConvertScaleExact(4.0 - narrowMorph);
	const auto insetY = style::ConvertScaleExact(2.0);
	const auto pillRect = QRectF(rect).marginsRemoved(
		QMarginsF(insetX, insetY, insetX, insetY));
	if (pillRect.width() <= 0. || pillRect.height() <= 0.) {
		return;
	}
	const auto &theme = Caelestia::ThemeManager::Instance();
	PainterHighQualityEnabler hq(p);
	const auto radiusDp = active
		? 20.0
		: (selected || context.search)
		? 16.0
		: (14.0 - 4.0 * narrowMorph);
	const auto radius = std::min<float64>(
		style::ConvertScaleExact(radiusDp),
		std::min<float64>(pillRect.width(), pillRect.height()) / 2.);
	if (outCardPath) {
		*outCardPath = QPainterPath();
		outCardPath->addRoundedRect(pillRect, radius, radius);
	}
	p.setPen(Qt::NoPen);
	p.setBrush(active
		? QBrush(st::dialogsBgActive)
		: QBrush(selected
			? theme.surfaceContainerHighestColor()
			: theme.surfaceContainerHighColor()));
	p.drawRoundedRect(pillRect, radius, radius);
}

namespace {

float64 PaintRowBackgroundAnimated(
		QPainter &p,
		const QRect &rect,
		const PaintContext &context,
		const QBrush &baseBg,
		bool active,
		bool selected,
		const void *rowKey,
		QPainterPath *outCardPath = nullptr) {
	if (!anim::ExpressiveEnabled()
		|| !rowKey
		|| (!context.search
			&& !Caelestia::ThemeManager::Instance().pillDialogs())) {
		PaintRowBackground(
			p,
			rect,
			context,
			baseBg,
			active,
			selected,
			outCardPath);
		return 0.;
	}
	struct RowAnimState {
		float64 activeVal = 0.;
		float64 activeVel = 0.;
		float64 hoverVal = 0.;
		qint64 lastMs = 0;
		bool initialized = false;
	};
	struct WidgetHoverGlide {
		float64 currentY = 0.;
		float64 velY = 0.;
		float64 targetY = 0.;
		float64 currentH = 0.;
		float64 targetH = 0.;
		float64 opacity = 0.;
		qint64 lastStepMs = 0;
		qint64 lastHoverSeenMs = -10000;
		bool hasTarget = false;
		const void *hoveredRow = nullptr;
	};
	struct WidgetAnimEntry {
		std::unique_ptr<Ui::Animations::Basic> ticker;
		qint64 lastNeededMs = 0;
		float64 dirtyTop = 0.;
		float64 dirtyBottom = 0.;
		bool hasDirty = false;
	};
	static QElapsedTimer sClock;
	if (!sClock.isValid()) {
		sClock.start();
	}
	static base::flat_map<const void*, RowAnimState> sStates;
	static base::flat_map<const QWidget*, WidgetHoverGlide> sGlides;
	static base::flat_map<const QWidget*, WidgetAnimEntry> sWidgetAnims;
	const auto now = sClock.elapsed();
	auto &st = sStates[rowKey];
	const auto goalActive = active ? 1. : 0.;
	const auto goalHover = selected ? 1. : 0.;
	if (!st.initialized) {
		st.activeVal = goalActive;
		st.hoverVal = goalHover;
		st.activeVel = 0.;
		st.lastMs = now;
		st.initialized = true;
	} else {
		const auto dtSec = std::clamp(float64(now - st.lastMs) / 1000.0, 0., 0.05);
		st.lastMs = now;
		const auto stepSpring = [&](
				float64 &val,
				float64 &vel,
				float64 goal,
				float64 stiffness,
				float64 damping) {
			if (val == goal && vel == 0.) {
				return;
			}
			const auto steps = std::max(1, int(std::ceil(dtSec / 0.008)));
			const auto h = dtSec / steps;
			for (auto i = 0; i < steps; ++i) {
				const auto accel = stiffness * (goal - val) - damping * vel;
				vel += accel * h;
				val += vel * h;
			}
			if (std::abs(goal - val) < 0.002 && std::abs(vel) < 0.02) {
				val = goal;
				vel = 0.;
			}
		};
		stepSpring(st.activeVal, st.activeVel, goalActive, 340.0, 28.0);
		if (st.hoverVal != goalHover) {
			const auto rate = selected ? 18.0 : 6.5;
			st.hoverVal += (goalHover - st.hoverVal) * (1.0 - std::exp(-dtSec * rate));
			if (std::abs(goalHover - st.hoverVal) < 0.003) {
				st.hoverVal = goalHover;
			}
		}
	}
	auto *widget = dynamic_cast<QWidget*>(p.device());
	const auto rowReordering = widget
		&& widget->property("caelestia_row_reordering").toBool();
	const auto rowDragged = widget
		&& widget->property("caelestia_row_dragged").toBool();
	const auto rowTop = p.transform().dy() + rect.top();
	const auto rowH = float64(rect.height());
	auto glideAnimating = false;
	auto glideJustCleared = false;
	auto glidePrevTop = 0.;
	auto glidePrevBottom = 0.;
	auto glideHasPrev = false;
	if (widget) {
		auto &glide = sGlides[widget];
		if (glide.lastStepMs == 0) {
			glide.lastStepMs = now;
		}
		const auto glidePrevVisible = glide.hasTarget && (glide.opacity > 0.004);
		if (glide.hasTarget) {
			glidePrevTop = glide.currentY;
			glidePrevBottom = glide.currentY + glide.currentH;
			glideHasPrev = true;
		}
		if (rowReordering) {
			glideJustCleared = glidePrevVisible;
			glide.opacity = 0.;
			glide.velY = 0.;
			glide.hasTarget = false;
			glide.hoveredRow = nullptr;
		} else {
			const auto widgetHasHover = widget->property("caelestia_has_row_hover");
			if (widgetHasHover.isValid() && !widgetHasHover.toBool()) {
				glide.hoveredRow = nullptr;
			}
			if (selected && !context.narrow) {
				if (!glide.hasTarget || glide.opacity < 0.02) {
					glide.currentY = rowTop;
					glide.currentH = rowH;
					glide.velY = 0.;
				}
				glide.targetY = rowTop;
				glide.targetH = rowH;
				glide.lastHoverSeenMs = now;
				glide.hasTarget = true;
				glide.hoveredRow = rowKey;
			} else if (glide.hoveredRow == rowKey) {
				glide.hoveredRow = nullptr;
			}
			if (now > glide.lastStepMs) {
				const auto gDt = std::clamp(float64(now - glide.lastStepMs) / 1000.0, 0., 0.05);
				glide.lastStepMs = now;
				if (glide.hasTarget) {
					const auto steps = std::max(1, int(std::ceil(gDt / 0.004)));
					const auto h = gDt / steps;
					for (auto i = 0; i < steps; ++i) {
						const auto accel = 320.0 * (glide.targetY - glide.currentY) - 30.0 * glide.velY;
						glide.velY += accel * h;
						glide.currentY += glide.velY * h;
					}
					if (std::abs(glide.targetY - glide.currentY) < 0.15 && std::abs(glide.velY) < 0.5) {
						glide.currentY = glide.targetY;
						glide.velY = 0.;
					}
					glide.currentH += (glide.targetH - glide.currentH) * (1.0 - std::exp(-gDt * 22.0));
				}
				const auto goalOp = ((glide.hoveredRow != nullptr)
					|| ((now - glide.lastHoverSeenMs) <= 45)) ? 1.0 : 0.0;
				const auto opRate = (goalOp > glide.opacity) ? 24.0 : 9.0;
				glide.opacity += (goalOp - glide.opacity) * (1.0 - std::exp(-gDt * opRate));
				if (goalOp == 0.0 && glide.opacity < 0.004) {
					glideJustCleared = glidePrevVisible;
					glide.opacity = 0.0;
					glide.hasTarget = false;
				}
			}
			const auto wantVisible = (glide.hoveredRow != nullptr);
			glideAnimating = glide.hasTarget
				&& ((wantVisible && glide.opacity < 0.99)
					|| (!wantVisible && glide.opacity > 0.004)
					|| (std::abs(glide.targetY - glide.currentY) > 0.2)
					|| (std::abs(glide.velY) > 0.5));
		}
	}
	const auto rowAnimating = (st.activeVal != goalActive || st.activeVel != 0.)
		|| (st.hoverVal != goalHover);
	const auto animating = rowAnimating || glideAnimating || glideJustCleared;
	if (animating && widget) {
		auto it = sWidgetAnims.find(widget);
		if (it == sWidgetAnims.end()) {
			const auto weak = QPointer<QWidget>(widget);
			auto ticker = std::make_unique<Ui::Animations::Basic>([weak, widget](crl::time) {
				const auto entryIt = sWidgetAnims.find(widget);
				if (!weak || entryIt == sWidgetAnims.end()) {
					return false;
				}
				auto &entry = entryIt->second;
				if ((sClock.elapsed() - entry.lastNeededMs) > 80) {
					entry.hasDirty = false;
					return false;
				}
				if (entry.hasDirty && entry.dirtyBottom > entry.dirtyTop) {
					const auto top = std::max(0, int(std::floor(entry.dirtyTop)) - 16);
					const auto bottom = std::min(
						weak->height(),
						int(std::ceil(entry.dirtyBottom)) + 16);
					entry.hasDirty = false;
					if (bottom > top) {
						weak->update(QRect(0, top, weak->width(), bottom - top));
						return true;
					}
				}
				entry.hasDirty = false;
				weak->update();
				return true;
			});
			QObject::connect(widget, &QObject::destroyed, widget, [widget] {
				sWidgetAnims.erase(widget);
				sGlides.erase(widget);
			});
			it = sWidgetAnims.emplace(
				widget,
				WidgetAnimEntry{ std::move(ticker), now }).first;
		}
		auto &entry = it->second;
		entry.lastNeededMs = now;
		const auto mergeDirty = [&](float64 top, float64 bottom) {
			if (!entry.hasDirty) {
				entry.dirtyTop = top;
				entry.dirtyBottom = bottom;
				entry.hasDirty = true;
			} else {
				entry.dirtyTop = std::min(entry.dirtyTop, top);
				entry.dirtyBottom = std::max(entry.dirtyBottom, bottom);
			}
		};
		if (rowAnimating) {
			mergeDirty(rowTop, rowTop + rowH);
		}
		if (glideAnimating || glideJustCleared) {
			if (glideHasPrev) {
				mergeDirty(glidePrevTop, glidePrevBottom);
			}
			if (const auto git = sGlides.find(widget);
				git != sGlides.end() && git->second.hasTarget) {
				const auto &g = git->second;
				mergeDirty(g.currentY, g.currentY + g.currentH);
				const auto stepLookahead = std::clamp(
					g.velY * 0.025,
					-std::max(g.currentH, rowH),
					std::max(g.currentH, rowH));
				if (std::abs(stepLookahead) > 0.5) {
					const auto nextY = g.currentY + stepLookahead;
					mergeDirty(nextY, nextY + g.currentH);
				}
			}
		}
		if (!entry.ticker->animating()) {
			entry.ticker->start();
		}
	}
	if (sStates.size() > 256) {
		for (auto it = sStates.begin(); it != sStates.end();) {
			if (now - it->second.lastMs > 5000) {
				it = sStates.erase(it);
			} else {
				++it;
			}
		}
	}

	if (!rowDragged) {
		p.fillRect(rect, baseBg);
	}
	const auto narrowMorph = ResolveNarrowMorph(p, context);
	const auto insetX = float64(style::ConvertScaleExact(5.0 - 2.0 * narrowMorph));
	const auto insetY = float64(style::ConvertScale(4.0));
	const auto baseCard = QRectF(rect).marginsRemoved(
		QMarginsF(insetX, insetY, insetX, insetY));
	if (baseCard.width() <= 1. || baseCard.height() <= 1.) {
		return 0.;
	}
	const auto hoverColorT = std::clamp<float64>(st.hoverVal, 0., 1.);
	const auto activeColorT = std::clamp<float64>(st.activeVal, 0., 1.);
	const auto &theme = Caelestia::ThemeManager::Instance();
	PainterHighQualityEnabler hq(p);
	const auto wideBaseRadius = context.search ? 16.0 : 14.0;
	const auto baseRadiusDp = wideBaseRadius + (10.0 - wideBaseRadius) * narrowMorph;
	const auto hoverRadiusDp = 18.0 - 2.0 * narrowMorph;
	const auto activeRadiusDp = 20.0;
	const auto radiusDp = baseRadiusDp
		+ (hoverRadiusDp - baseRadiusDp) * hoverColorT
		+ (activeRadiusDp - (baseRadiusDp + (hoverRadiusDp - baseRadiusDp) * hoverColorT)) * activeColorT;
	const auto radius = std::min<float64>(
		style::ConvertScaleExact(radiusDp),
		std::min<float64>(baseCard.width(), baseCard.height()) / 2.);
	const auto wideRestColor = theme.surfaceContainerHighColor();
	const auto narrowRestColor = anim::with_alpha(wideRestColor, 0.0);
	const auto restColor = (narrowMorph <= 0.001)
		? wideRestColor
		: (narrowMorph >= 0.999)
		? narrowRestColor
		: anim::color(wideRestColor, narrowRestColor, narrowMorph);
	const auto hoverTrailColor = anim::color(
		restColor,
		theme.surfaceContainerHighestColor(),
		0.55);
	const auto activeColor = st::dialogsBgActive->c;
	const auto hoveredColor = anim::color(restColor, hoverTrailColor, hoverColorT);
	const auto fillColor = anim::color(hoveredColor, activeColor, activeColorT);
	p.setPen(Qt::NoPen);
	p.setBrush(fillColor);
	p.drawRoundedRect(baseCard, radius, radius);

	QPainterPath cardPath;
	const auto ensureCardPath = [&]() -> const QPainterPath & {
		if (cardPath.isEmpty()) {
			cardPath.addRoundedRect(baseCard, radius, radius);
		}
		return cardPath;
	};
	if (outCardPath) {
		*outCardPath = ensureCardPath();
	}

	const auto glideMorphScale = std::clamp<float64>(1.0 - narrowMorph, 0.0, 1.0);
	if (glideMorphScale > 0.01 && widget) {
		if (const auto git = sGlides.find(widget);
			git != sGlides.end()
				&& git->second.hasTarget
				&& git->second.opacity > 0.005) {
			const auto &glide = git->second;
			const auto localTop = (glide.currentY - rowTop) + insetY;
			const auto localH = std::max<float64>(1., glide.currentH - 2. * insetY);
			const auto localGlideRect = QRectF(
				baseCard.left(),
				localTop,
				baseCard.width(),
				localH);
			if (localGlideRect.intersects(baseCard)) {
				p.save();
				p.setClipPath(
					ensureCardPath(),
					p.hasClipping() ? Qt::IntersectClip : Qt::ReplaceClip);
				const auto glideAlpha = glide.opacity
					* glideMorphScale
					* (1.0 - 0.72 * activeColorT);
				auto glideFill = anim::color(
					theme.surfaceContainerHighestColor(),
					theme.primaryColor(),
					0.08);
				glideFill.setAlphaF(std::clamp<qreal>(glideAlpha, 0., 1.));
				const auto glideR = std::min<float64>(
					float64(style::ConvertScale(18)),
					std::min<float64>(localGlideRect.width(), localGlideRect.height()) / 2.);
				p.setPen(Qt::NoPen);
				p.setBrush(glideFill);
				p.drawRoundedRect(localGlideRect, glideR, glideR);

				auto rim = theme.primaryColor();
				rim.setAlphaF(std::clamp<qreal>(
					0.15 * glide.opacity * glideMorphScale * (1.0 - activeColorT),
					0.,
					1.));
				p.setBrush(Qt::NoBrush);
				p.setPen(QPen(rim, 1.));
				p.drawRoundedRect(
					localGlideRect.adjusted(0.5, 0.5, -0.5, -0.5),
					std::max<float64>(0., glideR - 0.5),
					std::max<float64>(0., glideR - 0.5));
				p.restore();
			}
		}
	}
	return 0.;
}

} // namespace

void PaintStreamerRow(
		QPainter &p,
		not_null<const BasicRow*> row,
		PeerData *peer,
		int height,
		const PaintContext &context) {
	const auto geometry = QRect(0, 0, context.width, height);
	const auto pillRows = context.search
		|| Caelestia::ThemeManager::Instance().pillDialogs();
	const auto bgActive = context.active
		|| (pillRows && context.narrow && context.topicsExpanded > 0.01);
	const auto paintRippleHere = row->hasRipple();
	auto cardPath = QPainterPath();
	PaintRowBackgroundAnimated(
		p,
		geometry,
		context,
		*context.currentBg,
		bgActive,
		context.selected,
		row.get(),
		paintRippleHere ? &cardPath : nullptr);
	if (paintRippleHere) {
		if (!cardPath.isEmpty()) {
			const auto rippleColor = context.active
				? anim::with_alpha(st::dialogsNameFgActive->c, 0.14)
				: anim::with_alpha(st::dialogsNameFg->c, 0.10);
			p.save();
			PainterHighQualityEnabler hq(p);
			p.setClipPath(
				cardPath,
				p.hasClipping() ? Qt::IntersectClip : Qt::ReplaceClip);
			row->paintRipple(p, 0, 0, context.width, &rippleColor);
			p.restore();
		} else {
			auto ripple = context.active
				? st::dialogsRippleBgActive
				: st::dialogsRippleBg;
			row->paintRipple(p, 0, 0, context.width, &ripple->c);
		}
	}

	const auto st = context.st;
	const auto narrowMorph = ResolveNarrowMorph(p, context);
	const auto narrowColW = float64(st->padding.left() * 2 + st->photoSize);
	const auto narrowShiftX = (narrowColW > st->photoSize)
		? std::clamp<float64>(
			((std::min<float64>(context.width, narrowColW) - st->photoSize) / 2.0)
				- float64(st->padding.left()),
			-style::ConvertScaleExact(4.0),
			style::ConvertScaleExact(4.0))
		: 0.0;
	const auto compactChats = Caelestia::Bool(u"compact_chats"_q);
	const auto avatarShiftX = narrowShiftX * narrowMorph;
	const auto avatarShiftY = compactChats
		? std::max<float64>(
			0.0,
			(float64(height - st->photoSize) / 2.0)
				- float64(st->padding.top()))
		: 0.0;
	const auto seed = StreamerSeed(peer, row.get());

	p.save();
	if (std::abs(avatarShiftX) > 0.01 || avatarShiftY > 0.01) {
		p.translate(avatarShiftX, avatarShiftY);
	}
	Caelestia::Streamer::PaintAvatar(
		p,
		QRectF(
			st->padding.left(),
			st->padding.top(),
			st->photoSize,
			st->photoSize),
		seed,
		peer && peer->isForum());
	p.restore();

	const auto childListSlide = IsChildListSlide(p);
	const auto wideAlpha = childListSlide
		? std::clamp<float64>((1.0 - narrowMorph) / 0.08, 0.0, 1.0)
		: (narrowMorph <= 0.001)
		? 1.0
		: (narrowMorph >= 0.999)
		? 0.0
		: std::clamp<float64>(1.0 - (narrowMorph / 0.80), 0.0, 1.0);
	if (wideAlpha <= 0.001) {
		return;
	}

	const auto left = st->nameLeft;
	const auto available = context.width - left - RowRightPadding(context);
	if (available <= 0) {
		return;
	}

	p.save();
	if (wideAlpha < 0.999) {
		p.setOpacity(p.opacity() * wideAlpha);
	}

	const auto bar = style::ConvertScale(10);
	const auto nameRatio = 0.36 + 0.26 * (double(seed & 0xFF) / 255.0);
	const auto previewRatio = 0.48 + 0.34 * (double((seed >> 8) & 0xFF) / 255.0);
	const auto nameBase = context.active
		? st::dialogsNameFgActive->c
		: st::dialogsNameFg->c;
	const auto textBase = context.active
		? st::dialogsTextFgActive->c
		: st::dialogsTextFg->c;
	const auto dateBase = context.active
		? st::dialogsDateFgActive->c
		: st::dialogsDateFg->c;

	if (compactChats) {
		const auto y = std::max(0.0, (height - bar) / 2.0);
		Caelestia::Streamer::PaintRedactedBar(
			p,
			QRectF(left, y, available * nameRatio, bar),
			nameBase,
			0.26,
			0.14);
	} else {
		const auto nameAreaW = std::max(0, available - style::ConvertScale(44));
		Caelestia::Streamer::PaintRedactedBar(
			p,
			QRectF(
				left,
				st->nameTop + (st::semiboldFont->height - bar) / 2.0,
				nameAreaW * nameRatio,
				bar),
			nameBase,
			0.26,
			0.14);

		const auto dateW = float64(style::ConvertScale(30));
		const auto dateH = float64(style::ConvertScale(8));
		if (available > dateW + style::ConvertScale(16)) {
			Caelestia::Streamer::PaintRedactedBar(
				p,
				QRectF(
					context.width - RowRightPadding(context) - dateW,
					st->nameTop + (st::semiboldFont->height - dateH) / 2.0,
					dateW,
					dateH),
				dateBase,
				0.18,
				0.10);
		}

		const auto previewBar = style::ConvertScale(9);
		Caelestia::Streamer::PaintRedactedBar(
			p,
			QRectF(
				left,
				st->textTop + (st::dialogsTextFont->height - previewBar) / 2.0,
				available * previewRatio,
				previewBar),
			textBase,
			0.19,
			0.10);
	}
	p.restore();
}

template <typename PaintItemCallback>
void PaintRow(
		QPainter &p,
		not_null<const BasicRow*> row,
		QRect geometry,
		not_null<Entry*> entry,
		VideoUserpic *videoUserpic,
		PeerData *from,
		PeerBadge &rowBadge,
		Fn<void()> customEmojiRepaint,
		const Text::String &rowName,
		const HiddenSenderInfo *hiddenSenderInfo,
		HistoryItem *item,
		const Data::Draft *draft,
		TimeId date,
		const PaintContext &paintContext,
		const FakeRow *fakeRow,
		BadgesState badgesState,
		base::flags<Flag> flags,
		PaintItemCallback &&paintItemCallback) {
	const auto supportMode = entry->session().supportMode();
	if (supportMode) {
		draft = nullptr;
	}

	const auto history = entry->asHistory();
	const auto thread = entry->asThread();
	const auto sublist = entry->asSublist();

	auto swipeTranslation = 0.;
	auto swipeMirrored = false;
	if (history
		&& paintContext.quickActionContext
		&& !paintContext.quickActionContext->ripple
		&& (history->peer->id.value
			== paintContext.quickActionContext->data.msgBareId)) {
		swipeTranslation = paintContext.quickActionContext->data.exactTranslation
			* -2;
		swipeMirrored = !paintContext.quickActionContext->data.inverted;
	}
	if (swipeTranslation) {
		p.translate(swipeMirrored ? swipeTranslation : -swipeTranslation, 0);
	}
	const auto pillRows = paintContext.search
		|| Caelestia::ThemeManager::Instance().pillDialogs();
	const auto bgActive = paintContext.active
		|| (pillRows && paintContext.narrow && paintContext.topicsExpanded > 0.01);
	const auto paintRippleHere = !(flags & Flag::TopicJumpRipple)
		&& row->hasRipple();
	auto cardPath = QPainterPath();
	PaintRowBackgroundAnimated(
		p,
		geometry,
		paintContext,
		*paintContext.currentBg,
		bgActive,
		paintContext.selected,
		row.get(),
		paintRippleHere ? &cardPath : nullptr);
	auto context = paintContext;
	if (pillRows && !paintContext.active) {
		context.selected = false;
	}
	if (paintRippleHere) {
		if (!cardPath.isEmpty()) {
			const auto rippleColor = context.active
				? anim::with_alpha(st::dialogsNameFgActive->c, 0.14)
				: anim::with_alpha(st::dialogsNameFg->c, 0.10);
			p.save();
			PainterHighQualityEnabler hq(p);
			p.setClipPath(
				cardPath,
				p.hasClipping() ? Qt::IntersectClip : Qt::ReplaceClip);
			row->paintRipple(p, 0, 0, context.width, &rippleColor);
			p.restore();
		} else {
			auto ripple = context.active
				? st::dialogsRippleBgActive
				: st::dialogsRippleBg;
			row->paintRipple(p, 0, 0, context.width, &ripple->c);
		}
	}

	const auto narrowMorph = ResolveNarrowMorph(p, paintContext);
	const auto narrowColW = float64(
		context.st->padding.left() * 2 + context.st->photoSize);
	const auto narrowShiftX = (narrowColW > context.st->photoSize)
		? std::clamp<float64>(
			((std::min<float64>(context.width, narrowColW) - context.st->photoSize) / 2.0)
				- float64(context.st->padding.left()),
			-style::ConvertScaleExact(4.0),
			style::ConvertScaleExact(4.0))
		: 0.0;
	const auto isTopic = (entry->asTopic() != nullptr);
	const auto compactChats = Caelestia::Bool(u"compact_chats"_q);
	const auto avatarShiftX = isTopic ? 0.0 : (narrowShiftX * narrowMorph);
	const auto avatarShiftY = compactChats
		? std::max<float64>(
			0.0,
			(float64(geometry.height() - context.st->photoSize) / 2.0)
				- float64(context.st->padding.top()))
		: 0.0;
	const auto savedOpacity = p.opacity();

	if (std::abs(avatarShiftX) > 0.01 || avatarShiftY > 0.01) {
		p.save();
		p.translate(avatarShiftX, avatarShiftY);
	}
	if (flags & Flag::StreamerAvatar) {
		Caelestia::Streamer::PaintAvatar(
			p,
			QRectF(
				context.st->padding.left(),
				context.st->padding.top(),
				context.st->photoSize,
				context.st->photoSize),
			from ? uint64(from->id.value) : 0ULL,
			from && from->isForum());
	} else if (flags & Flag::SavedMessages) {
		EmptyUserpic::PaintSavedMessages(
			p,
			context.st->padding.left(),
			context.st->padding.top(),
			context.width,
			context.st->photoSize);
	} else if (flags & Flag::RepliesMessages) {
		EmptyUserpic::PaintRepliesMessages(
			p,
			context.st->padding.left(),
			context.st->padding.top(),
			context.width,
			context.st->photoSize);
	} else if (flags & Flag::HiddenAuthor) {
		EmptyUserpic::PaintHiddenAuthor(
			p,
			context.st->padding.left(),
			context.st->padding.top(),
			context.width,
			context.st->photoSize);
	} else if (flags & Flag::MyNotes) {
		EmptyUserpic::PaintMyNotes(
			p,
			context.st->padding.left(),
			context.st->padding.top(),
			context.width,
			context.st->photoSize);
	} else if (!from && hiddenSenderInfo) {
		hiddenSenderInfo->emptyUserpic.paintCircle(
			p,
			context.st->padding.left(),
			context.st->padding.top(),
			context.width,
			context.st->photoSize);
	} else if (!(flags & Flag::AllowUserOnline)) {
		PaintUserpic(
			p,
			entry,
			from,
			videoUserpic,
			row->userpicView(),
			context);
	} else {
		row->paintUserpic(
			p,
			entry,
			from,
			videoUserpic,
			context,
			((narrowMorph >= 0.45)
				&& !badgesState.empty()
				&& !draft
				&& item
				&& !item->isEmpty()));
	}
	if (std::abs(avatarShiftX) > 0.01 || avatarShiftY > 0.01) {
		p.restore();
	}

	const auto nameleft = context.st->nameLeft;
	if (context.topicsExpanded > 0. && !pillRows) {
		PaintExpandedTopicsBar(p, context.topicsExpanded);
	}
	const auto childListSlide = IsChildListSlide(p);
	const auto narrowAlpha = (narrowMorph <= 0.001)
		? 0.0
		: (narrowMorph >= 0.999)
		? 1.0
		: std::clamp<float64>((narrowMorph - 0.15) / 0.75, 0.0, 1.0);
	const auto wideAlpha = childListSlide
		? std::clamp<float64>((1.0 - narrowMorph) / 0.08, 0.0, 1.0)
		: (narrowMorph <= 0.001)
		? 1.0
		: (narrowMorph >= 0.999)
		? 0.0
		: std::clamp<float64>(1.0 - (narrowMorph / 0.80), 0.0, 1.0);
	if (narrowAlpha > 0.001 && !draft && item && !item->isEmpty()) {
		p.save();
		if (std::abs(avatarShiftX) > 0.01 || avatarShiftY > 0.01) {
			p.translate(avatarShiftX, avatarShiftY);
		}
		if (narrowAlpha < 0.999) {
			p.setOpacity(savedOpacity * narrowAlpha);
		}
		PaintNarrowCounter(p, context, badgesState);
		p.restore();
	}
	if (wideAlpha <= 0.001) {
		return;
	}
	const auto heightClipped = (geometry.height() < context.st->height);
	const auto wideMorphing = (wideAlpha < 0.999)
		|| (!childListSlide && (narrowMorph > 0.001));
	const auto needWideClip = wideMorphing || heightClipped;
	if (needWideClip) {
		p.save();
		const auto clipLeft = float64(nameleft - style::ConvertScale(2));
		const auto clipW = std::max<float64>(
			0.0,
			float64(childListSlide
				? context.width
				: (context.width - RowRightPadding(context))) - clipLeft);
		const auto clipH = std::max<float64>(
			0.0,
			float64(geometry.height())
				- (pillRows ? float64(style::ConvertScale(4)) : 0.0));
		p.setClipRect(
			QRectF(clipLeft, geometry.y(), clipW, clipH),
			p.hasClipping() ? Qt::IntersectClip : Qt::ReplaceClip);
		if (!childListSlide && (narrowMorph > 0.001)) {
			p.translate(-style::ConvertScaleExact(11.0) * narrowMorph, 0.0);
		}
		if (wideAlpha < 0.999) {
			p.setOpacity(savedOpacity * wideAlpha);
		}
	}

	auto namewidth = context.width - nameleft - RowRightPadding(context);
	auto rectForName = QRect(
		nameleft,
		compactChats
			? (geometry.y()
				+ (geometry.height() - st::semiboldFont->height) / 2)
			: context.st->nameTop,
		namewidth,
		st::semiboldFont->height);

	const auto promoted = (history && history->useTopPromotion())
		&& !context.search;
	const auto hintDateShown = !fakeRow
		&& !promoted
		&& history
		&& history->topMessageHintDate();
	const auto verifyInfo = (from
		&& (!from->isSelf()
			|| (!(flags & Flag::SavedMessages) && !(flags & Flag::MyNotes))))
		? from->botVerifyDetails()
		: nullptr;
	if (promoted) {
		const auto type = history->topPromotionType();
		const auto custom = type.isEmpty()
			? QString()
			: Lang::GetNonDefaultValue(kPsaBadgePrefix + type.toUtf8());
		const auto text = type.isEmpty()
			? tr::lng_proxy_sponsor(tr::now)
			: custom.isEmpty()
			? tr::lng_badge_psa_default(tr::now)
			: custom;
		PaintRowTopRight(p, text, rectForName, context);
	} else if (flags & Flag::StreamerName) {
	} else if (verifyInfo) {
		if (!rowBadge.ready(verifyInfo)) {
			rowBadge.set(
				verifyInfo,
				from->owner().customEmojiManager().factory(
					Data::CustomEmojiSizeTag::Isolated),
				customEmojiRepaint);
		}
		const auto &st = Ui::VerifiedStyle(context);
		const auto position = rectForName.topLeft();
		const auto skip = rowBadge.drawVerified(p, position, st);
		rectForName.setLeft(position.x() + skip + st::dialogsChatTypeSkip);
	} else if (from) {
		if (const auto chatTypeIcon = ChatTypeIcon(from, context)) {
			chatTypeIcon->paint(p, rectForName.topLeft(), context.width);
			rectForName.setLeft(rectForName.left()
				+ chatTypeIcon->width()
				+ st::dialogsChatTypeSkip);
		}
	}
	auto texttop = context.st->textTop;
	if (compactChats) {
		const auto folder = entry->asFolder();
		const auto communityInfo = folder
			? nullptr
			: CommunityListInfo(history);
		if (!folder && !communityInfo && !promoted) {
			const auto showDraftDate = draft
				|| (supportMode
					&& entry->session().supportHelper().isOccupiedBySomeone(
						history));
			const auto showItemDate = item
				&& !item->isEmpty()
				&& (thread || sublist);
			if (showDraftDate || showItemDate || hintDateShown) {
				PaintDialogDate(p, entry, fakeRow, date, rectForName, context);
			}
		}
		const auto displayPinned = !folder
			&& badgesState.empty()
			&& entry->isPinnedDialog(context.filter)
			&& (context.filter || !entry->fixedOnTopIndex());
		const auto badgeTop = geometry.y()
			+ (geometry.height() - st::dialogsUnreadHeight) / 2;
		const auto pinnedTop = geometry.y()
			+ (geometry.height() - st::dialogsPinnedIcon.icon.height()) / 2;
		const auto used = PaintBadges(
			p,
			context,
			badgesState,
			rectForName.x() + rectForName.width(),
			badgeTop,
			displayPinned,
			pinnedTop,
			false);
		rectForName.setWidth(std::max(0, rectForName.width() - used));
	} else if (const auto folder = entry->asFolder()) {
		const auto availableWidth = PaintWideCounter(
			p,
			context,
			badgesState,
			texttop,
			namewidth,
			false);
		const auto rect = QRect(
			nameleft,
			texttop,
			availableWidth,
			st::dialogsTextFont->height);
		PaintFolderEntryText(p, folder, context, rect);
	} else if (const auto info = CommunityListInfo(history)) {
		// Unlike the Archive folder (fixed on top), a collapsed community is
		// a movable pinned entry, so it shows the pinned icon when pinned and
		// without an unread counter, exactly like an ordinary chat.
		const auto displayPinnedIcon = entry->isPinnedDialog(context.filter)
			&& (context.filter || !entry->fixedOnTopIndex());
		const auto availableWidth = PaintWideCounter(
			p,
			context,
			badgesState,
			texttop,
			namewidth,
			displayPinnedIcon);
		const auto rect = QRect(
			nameleft,
			texttop,
			availableWidth,
			st::dialogsTextFont->height);
		PaintCommunityEntryText(p, info, context, rect);
	} else if (promoted && !history->topPromotionMessage().isEmpty()) {
		auto availableWidth = namewidth;
		p.setFont(st::dialogsTextFont);
		if (history->cloudDraftTextCache().isEmpty()) {
			history->cloudDraftTextCache().setText(
				st::dialogsTextStyle,
				history->topPromotionMessage(),
				DialogTextOptions());
		}
		p.setPen(context.active
			? st::dialogsTextFgActive
			: context.selected
			? st::dialogsTextFgOver
			: st::dialogsTextFg);
		history->cloudDraftTextCache().draw(p, {
			.position = { nameleft, texttop },
			.availableWidth = availableWidth,
			.spoiler = Text::DefaultSpoilerCache(),
			.now = context.now,
			.pausedEmoji = context.paused || On(PowerSaving::kEmojiChat),
			.pausedSpoiler = context.paused || On(PowerSaving::kChatSpoiler),
			.elisionLines = 1,
		});
	} else if (draft
		|| (supportMode
			&& entry->session().supportHelper().isOccupiedBySomeone(history))) {
		if (!promoted) {
			PaintDialogDate(p, entry, fakeRow, date, rectForName, context);
		}

		auto availableWidth = namewidth;
		if (const auto used = PaintRightButton(p, context)) {
			availableWidth -= used;
		} else if (entry->isPinnedDialog(context.filter)
			&& (context.filter || !entry->fixedOnTopIndex())) {
			auto &icon = ThreeStateIcon(
				st::dialogsPinnedIcon,
				context.active,
				context.selected);
			icon.paint(
				p,
				context.width - RowRightPadding(context) - icon.width(),
				texttop,
				context.width);
			availableWidth -= icon.width() + st::dialogsUnreadPadding;
		}

		p.setFont(st::dialogsTextFont);
		auto &color = context.active
			? st::dialogsTextFgServiceActive
			: context.selected
			? st::dialogsTextFgServiceOver
			: st::dialogsTextFgService;
		if (flags & Flag::StreamerText) {
			const auto maskPeer = history
				? history->peer.get()
				: thread
				? thread->owningHistory()->peer.get()
				: from;
			PaintStreamerTextMask(
				p,
				QRect(nameleft, texttop, availableWidth, st::dialogsTextFont->height),
				context,
				maskPeer,
				row.get());
		} else if (!ShowSendActionInDialogs(thread)
			|| !thread->sendActionPainter()->paint(
				p,
				nameleft,
				texttop,
				availableWidth,
				context.width,
				color,
				context.now)) {
			auto &cache = thread->cloudDraftTextCache();
			if (cache.isEmpty()) {
				using namespace TextUtilities;
				auto draftWrapped = Text::Colorized(
					tr::lng_dialogs_text_from_wrapped(
						tr::now,
						lt_from,
						tr::lng_from_draft(tr::now)));
				auto draftText = supportMode
					? Text::Colorized(
						Support::ChatOccupiedString(history))
					: tr::lng_dialogs_text_with_from(
						tr::now,
						lt_from_part,
						std::move(draftWrapped),
						lt_message,
						(draft->hasRichMessage()
							? DialogsPreviewText(draft->richMessageSummary)
							: DialogsPreviewText({
								.text = draft->textWithTags.text,
								.entities = ConvertTextTagsToEntities(
									draft->textWithTags.tags),
							})),
						tr::marked);
				if (draft && draft->reply) {
					draftText = Ui::Text::Colorized(
						Ui::Text::IconEmoji(&st::dialogsMiniReplyIcon)
					).append(std::move(draftText));
				}
				const auto context = Core::TextContext({
					.session = &thread->session(),
					.repaint = customEmojiRepaint,
				});
				cache.setMarkedText(
					st::dialogsTextStyle,
					std::move(draftText),
					DialogTextOptions(),
					context);
				if (Caelestia::Bool(u"auto_reveal_spoilers"_q)
					&& cache.hasSpoilers()) {
					cache.setSpoilerRevealed(true, anim::type::instant);
				}
			}
			p.setPen(context.active
				? st::dialogsTextFgActive
				: context.selected
				? st::dialogsTextFgOver
				: st::dialogsTextFg);
			cache.draw(p, {
				.position = { nameleft, texttop },
				.availableWidth = availableWidth,
				.palette = &(supportMode
					? (context.active
						? st::dialogsTextPaletteTakenActive
						: context.selected
						? st::dialogsTextPaletteTakenOver
						: st::dialogsTextPaletteTaken)
					: (context.active
						? st::dialogsTextPaletteDraftActive
						: context.selected
						? st::dialogsTextPaletteDraftOver
						: st::dialogsTextPaletteDraft)),
				.spoiler = Text::DefaultSpoilerCache(),
				.now = context.now,
				.pausedEmoji = context.paused || On(PowerSaving::kEmojiChat),
				.pausedSpoiler = context.paused || On(PowerSaving::kChatSpoiler),
				.elisionLines = 1,
			});
		}
	} else if (!item) {
		if (hintDateShown) {
			PaintDialogDate(p, entry, fakeRow, date, rectForName, context);
		}

		auto availableWidth = namewidth;
		if (const auto used = PaintRightButton(p, context)) {
			availableWidth -= used;
		} else if (entry->isPinnedDialog(context.filter)
			&& (context.filter || !entry->fixedOnTopIndex())) {
			auto &icon = ThreeStateIcon(
				st::dialogsPinnedIcon,
				context.active,
				context.selected);
			icon.paint(p, context.width - RowRightPadding(context) - icon.width(), texttop, context.width);
			availableWidth -= icon.width() + st::dialogsUnreadPadding;
		}

		auto &color = context.active
			? st::dialogsTextFgServiceActive
			: context.selected
			? st::dialogsTextFgServiceOver
			: st::dialogsTextFgService;
		p.setFont(st::dialogsTextFont);
		if (flags & Flag::StreamerText) {
			const auto hasSendAction = ShowSendActionInDialogs(thread)
				&& !thread->sendActionPainter()->actionText().isEmpty();
			if (hasSendAction || Caelestia::Streamer::DemoMode()) {
				const auto maskPeer = history
					? history->peer.get()
					: thread
					? thread->owningHistory()->peer.get()
					: from;
				PaintStreamerTextMask(
					p,
					QRect(nameleft, texttop, availableWidth, st::dialogsTextFont->height),
					context,
					maskPeer,
					row.get());
			} else if (context.insideCommunity
				&& !entry->chatListMessageKnown()) {
				p.setPen(color);
				Ui::DrawTextLeft(
					p,
					nameleft,
					texttop,
					context.width,
					tr::lng_community_chat_loading(tr::now));
			}
		} else if (!ShowSendActionInDialogs(thread)
			|| !thread->sendActionPainter()->paint(
				p,
				nameleft,
				texttop,
				availableWidth,
				context.width,
				color,
				context.now)) {
			if (context.insideCommunity && !entry->chatListMessageKnown()) {
				p.setPen(color);
				Ui::DrawTextLeft(
					p,
					nameleft,
					texttop,
					context.width,
					tr::lng_community_chat_loading(tr::now));
			}
		}
	} else if (!item->isEmpty()) {
		if ((thread || sublist) && !promoted) {
			PaintDialogDate(p, entry, fakeRow, date, rectForName, context);
		}

		paintItemCallback(nameleft, namewidth);
		if (wideAlpha < 0.999) {
			p.setOpacity(savedOpacity * wideAlpha);
		}
	} else {
		if (hintDateShown) {
			PaintDialogDate(p, entry, fakeRow, date, rectForName, context);
		}
		if (entry->isPinnedDialog(context.filter)
			&& (context.filter || !entry->fixedOnTopIndex())) {
			auto &icon = ThreeStateIcon(
				st::dialogsPinnedIcon,
				context.active,
				context.selected);
			icon.paint(
				p,
				context.width - RowRightPadding(context) - icon.width(),
				texttop,
				context.width);
		}
	}
	const auto sendStateIcon = [&]() -> const style::icon* {
		if (!thread) {
			return nullptr;
		} else if (const auto topic = thread->asTopic()
			; !context.search && topic && topic->closed()) {
			return &ThreeStateIcon(
				st::dialogsLockIcon,
				context.active,
				context.selected);
		} else if (draft) {
			if (draft->saveRequestId) {
				return &ThreeStateIcon(
					st::dialogsSendingIcon,
					context.active,
					context.selected);
			}
		} else if (item && !item->isEmpty() && item->needCheck()) {
			if (!item->isSending() && !item->hasFailed()) {
				const auto unread = (history && !fakeRow)
					? history->chatListPreviewMessageUnread(item)
					: item->unread(thread);
				if (unread) {
					return &ThreeStateIcon(
						st::dialogsSentIcon,
						context.active,
						context.selected);
				}
				return &ThreeStateIcon(
					st::dialogsReceivedIcon,
					context.active,
					context.selected);
			}
			return &ThreeStateIcon(
				st::dialogsSendingIcon,
				context.active,
				context.selected);
		}
		return nullptr;
	}();
	if (sendStateIcon) {
		rectForName.setWidth(rectForName.width() - st::dialogsSendStateSkip);
		sendStateIcon->paint(p, rectForName.topLeft() + QPoint(rectForName.width(), 0), context.width);
	}

	p.setFont(st::semiboldFont);
	const auto paintPeerBadge = [&](int rowNameWidth) {
		const auto badgeWidth = rowBadge.drawGetWidth(p, {
			.peer = from,
			.rectForName = rectForName,
			.nameWidth = rowNameWidth,
			.outerWidth = context.width,
			.verified = (context.active
				? &st::dialogsVerifiedIconActive
				: context.selected
				? &st::dialogsVerifiedIconOver
				: &st::dialogsVerifiedIcon),
			.premium = &ThreeStateIcon(
				st::dialogsPremiumIcon,
				context.active,
				context.selected),
			.scam = (context.active
				? &st::dialogsScamFgActive
				: context.selected
				? &st::dialogsScamFgOver
				: &st::dialogsScamFg),
			.direct = (context.active
				? &st::dialogsDraftFgActive
				: context.selected
				? &st::windowSubTextFgOver
				: &st::windowSubTextFg),
			.premiumFg = (context.active
				? &st::dialogsVerifiedIconBgActive
				: context.selected
				? &st::dialogsVerifiedIconBgOver
				: &st::dialogsVerifiedIconBg),
			.customEmojiRepaint = customEmojiRepaint,
			.now = context.now,
			.paused = context.paused,
			.spam = (history && history->peer->isSpamMarked()),
		});
		rectForName.setWidth(rectForName.width() - badgeWidth);
	};
	if (flags & Flag::StreamerName) {
		const auto maskPeer = from
			? from
			: history
			? history->peer.get()
			: thread
			? thread->owningHistory()->peer.get()
			: nullptr;
		PaintStreamerNameBar(
			p,
			context,
			rectForName,
			geometry,
			maskPeer,
			row.get());
	} else if (flags
		& (Flag::SavedMessages
			| Flag::RepliesMessages
			| Flag::VerifyCodes
			| Flag::HiddenAuthor
			| Flag::MyNotes)) {
		auto text = (flags & Flag::SavedMessages)
			? tr::lng_saved_messages(tr::now)
			: (flags & Flag::RepliesMessages)
			? tr::lng_replies_messages(tr::now)
			: (flags & Flag::VerifyCodes)
			? tr::lng_verification_codes(tr::now)
			: (flags & Flag::MyNotes)
			? tr::lng_my_notes(tr::now)
			: tr::lng_hidden_author_messages(tr::now);
		const auto textWidth = st::semiboldFont->width(text);
		if (!context.search && (flags & Flag::VerifyCodes)) {
			paintPeerBadge(textWidth);
		}
		if (textWidth > rectForName.width()) {
			text = st::semiboldFont->elided(text, rectForName.width());
		}
		p.setPen(context.active
			? st::dialogsNameFgActive
			: context.selected
			? st::dialogsNameFgOver
			: st::dialogsNameFg);
		Ui::DrawTextLeft(
			p,
			rectForName.left(),
			rectForName.top(),
			context.width,
			text);
	} else if (from) {
		const auto drawMuteIcon = DialogsMuteIcon.value()
			&& thread
			&& thread->muted();
		if (drawMuteIcon) {
			const auto &muteIcon = ThreeStateIcon(
				st::dialogsMuteIcon,
				context.active,
				context.selected);
			rectForName.setWidth(
				rectForName.width()
					- muteIcon.width()
					- st::dialogsMuteIconSkip);
		}
		auto badgeWidth = 0;
		if ((history || sublist) && !context.search) {
			const auto widthBefore = rectForName.width();
			paintPeerBadge(rowName.maxWidth());
			badgeWidth = widthBefore - rectForName.width();
		}
		p.setPen(context.active
			? st::dialogsNameFgActive
			: context.selected
			? st::dialogsNameFgOver
			: st::dialogsNameFg);
		rowName.draw(p, {
			.position = rectForName.topLeft(),
			.availableWidth = rectForName.width(),
			.elisionLines = 1,
		});
		if (drawMuteIcon) {
			const auto &muteIcon = ThreeStateIcon(
				st::dialogsMuteIcon,
				context.active,
				context.selected);
			const auto nameW = std::min(
				rowName.maxWidth(),
				rectForName.width());
			const auto muteLeft = rectForName.left()
				+ nameW
				+ badgeWidth
				+ st::dialogsMuteIconSkip;
			const auto muteTop = rectForName.top()
				+ (st::semiboldFont->height - muteIcon.height()) / 2;
			muteIcon.paint(p, muteLeft, muteTop, context.width);
		}
	} else if (hiddenSenderInfo) {
		p.setPen(context.active
			? st::dialogsNameFgActive
			: context.selected
			? st::dialogsNameFgOver
			: st::dialogsNameFg);
		hiddenSenderInfo->nameText().draw(p, {
			.position = rectForName.topLeft(),
			.availableWidth = rectForName.width(),
			.elisionLines = 1,
		});
	} else {
		p.setPen(context.active
			? st::dialogsNameFgActive
			: entry->folder()
			? (context.selected
				? st::dialogsArchiveFgOver
				: st::dialogsArchiveFg)
			: (context.selected
				? st::dialogsNameFgOver
				: st::dialogsNameFg));
		rowName.draw(p, {
			.position = rectForName.topLeft(),
			.availableWidth = rectForName.width(),
			.elisionLines = 1,
		});
	}

	if (const auto tags = context.chatsFilterTags) {
		auto left = nameleft;
		for (const auto &tag : *tags) {
			p.drawImage(left, context.st->tagTop, *tag);
			left += st::dialogRowFilterTagSkip
				+ (tag->width() / style::DevicePixelRatio());
		}
	}
	if (needWideClip) {
		p.restore();
	}
	if (swipeTranslation) {
		p.translate(swipeMirrored ? -swipeTranslation : swipeTranslation, 0);
		const auto swipeActionRect = QRectF(
			swipeMirrored
				? geometry.x()
				: (rect::right(geometry) - swipeTranslation),
			geometry.y(),
			swipeTranslation,
			geometry.height());
		p.setClipRect(swipeActionRect);
		const auto labelType = context.quickActionContext->label;
		p.fillRect(swipeActionRect, ResolveQuickActionBg(labelType));
		if (context.quickActionContext->data.reachRatio) {
			p.setPen(Qt::NoPen);
			p.setBrush(ResolveQuickActionBgActive(labelType));
			const auto r = swipeTranslation
				* context.quickActionContext->data.reachRatio;
			const auto offset = st::dialogsQuickActionSize
				+ st::dialogsQuickActionSize / 2.;
			p.drawEllipse(
				QPointF(
					swipeMirrored
						? (geometry.x() + offset)
						: (geometry.width() - offset),
					offset),
				r,
				r);
		}
		const auto quickWidth = st::dialogsQuickActionSize * 3;
		if (context.quickActionContext->icon) {
			DrawQuickAction(
				p,
				QRect(
					swipeMirrored
						? geometry.x()
						: (rect::right(geometry) - quickWidth),
					geometry.y(),
					quickWidth,
					geometry.height()),
				context.quickActionContext->icon.get(),
				labelType);
		}
		p.setClipping(false);
	}
	const auto quick = context.quickActionContext;
	if (quick && quick->staticFeedback && quick->icon) {
		const auto size = st::dialogsQuickActionRippleSize;
		const auto x = style::RightToLeft()
			? 0
			: geometry.width() - size;
		const auto rect = QRect(x, 0, size, geometry.height());
		p.fillRect(rect, ResolveQuickActionBg(quick->label));
		DrawQuickAction(p, rect, quick->icon.get(), quick->label);
	} else if (quick && quick->ripple && quick->rippleFg) {
		const auto ripple = ResolveQuickActionBg(quick->label);
		const auto size = st::dialogsQuickActionRippleSize;
		const auto x = geometry.width() - size;
		quick->ripple->paint(p, x, 0, geometry.width(), &ripple->c);
		quick->rippleFg->paint(
			p,
			x,
			0,
			geometry.width(),
			&st::premiumButtonFg->c);
		if (quick->ripple->empty()) {
			quick->ripple.reset();
		}
		if (quick->rippleFg->empty()) {
			quick->rippleFg.reset();
		}
	}
}

} // namespace

const style::icon *ChatTypeIcon(not_null<PeerData*> peer) {
	return ChatTypeIcon(peer, {
		.st = &st::defaultDialogRow,
		.currentBg = st::windowBg,
	});
}

const style::icon *ChatTypeIcon(
		not_null<PeerData*> peer,
		const PaintContext &context) {
	if (const auto user = peer->asUser()) {
		if (ShowUserBotIcon(user)) {
			return &ThreeStateIcon(
				st::dialogsBotIcon,
				context.active,
				context.selected);
		}
	} else if (peer->isBroadcast()) {
		return &ThreeStateIcon(
			st::dialogsChannelIcon,
			context.active,
			context.selected);
	} else if (peer->displayAsForum()
		|| (peer->isChannel() && peer->asChannel()->isCommunity())) {
		return &ThreeStateIcon(
			st::dialogsForumIcon,
			context.active,
			context.selected);
	} else if (!peer->isMonoforum()) {
		return &ThreeStateIcon(
			st::dialogsChatIcon,
			context.active,
			context.selected);
	}
	return nullptr;
}

const style::VerifiedBadge &VerifiedStyle(const PaintContext &context) {
	return context.active
		? st::dialogsVerifiedColorsActive
		: context.selected
		? st::dialogsVerifiedColorsOver
		: st::dialogsVerifiedColors;
}

void RowPainter::Paint(
		QPainter &p,
		not_null<const Row*> row,
		VideoUserpic *videoUserpic,
		const PaintContext &context) {
	const auto entry = row->entry();
	const auto history = row->history();
	const auto thread = row->thread();
	const auto sublist = row->sublist();
	const auto peer = history ? history->peer.get() : nullptr;
	const auto streamerPeer = peer
		? peer
		: thread
		? thread->owningHistory()->peer.get()
		: sublist
		? sublist->sublistPeer().get()
		: nullptr;
	const auto streamer = streamerPeer
		? Caelestia::Streamer::ForPeer(streamerPeer)
		: Caelestia::Streamer::ChatHide();
	if (streamer.all()) {
		PaintStreamerRow(p, row, streamerPeer, row->height(), context);
		return;
	}
	const auto badgesState = ApplyUnreadHiding(
		entry,
		entry->chatListBadgesState());
	entry->chatListPreloadData(); // Allow chat list message resolve.
	const auto canonicalItem = entry->chatListMessage();
	const auto item = history
		? history->chatListPreviewMessage()
		: canonicalItem;
	const auto cloudDraft = [&]() -> const Data::Draft*{
		if (!thread) {
			return nullptr;
		}
		if ((!peer
				|| (!peer->displayAsForum() && !peer->amMonoforumAdmin()))
			&& (!item || !badgesState.unread)) {
			// Draw item, if there are unread messages.
			const auto draft = thread->owningHistory()->cloudDraft(
				thread->topicRootId(),
				thread->monoforumPeerId());
			if (!Data::DraftIsNull(draft)) {
				return draft;
			}
		}
		return nullptr;
	}();
	const auto displayDate = [&]() -> TimeId {
		const auto itemDate = item ? item->date() : TimeId(0);
		const auto draftDate = cloudDraft ? cloudDraft->date : TimeId(0);
		const auto hintDate = history
			? history->topMessageHintDate()
			: TimeId(0);
		return std::max({ itemDate, draftDate, hintDate });
	}();
	const auto displayPinnedIcon = badgesState.empty()
		&& entry->isPinnedDialog(context.filter)
		&& (context.filter || !entry->fixedOnTopIndex());

	const auto from = history
		? (history->peer->migrateTo()
			? history->peer->migrateTo()
			: history->peer.get())
		: sublist
		? sublist->sublistPeer().get()
		: nullptr;
	const auto allowUserOnline = true;// !context.narrow || badgesState.empty();
	const auto flags = (allowUserOnline ? Flag::AllowUserOnline : Flag(0))
		| ((sublist && !sublist->parentChat() && from->isSelf())
			? Flag::MyNotes
			: (peer && peer->isSelf())
			? Flag::SavedMessages
			: Flag(0))
		| ((from && from->isRepliesChat())
			? Flag::RepliesMessages
			: Flag(0))
		| ((from && from->isVerifyCodes())
			? Flag::VerifyCodes
			: Flag(0))
		| ((sublist && from->isSavedHiddenAuthor())
			? Flag::HiddenAuthor
			: Flag(0))
		| (row->topicJumpRipple() ? Flag::TopicJumpRipple : Flag(0));
	const auto paintItemCallback = [&](int nameleft, int namewidth) {
		const auto pillRows = anim::ExpressiveEnabled()
			|| Caelestia::ThemeManager::Instance().pillDialogs();
		auto contentContext = context;
		if (pillRows && !context.active) {
			contentContext.selected = false;
		}
		const auto texttop = contentContext.st->textTop;
		const auto availableWidth = PaintWideCounter(
			p,
			contentContext,
			badgesState,
			texttop,
			namewidth,
			displayPinnedIcon);
		const auto &color = contentContext.active
			? st::dialogsTextFgServiceActive
			: contentContext.selected
			? st::dialogsTextFgServiceOver
			: st::dialogsTextFgService;
		auto rect = QRect(
			nameleft,
			texttop,
			availableWidth,
			st::dialogsTextFont->height);
		if (streamer.text) {
			PaintStreamerTextMask(
				p,
				rect,
				contentContext,
				streamerPeer,
				row.get());
			return;
		}
		const auto actionWasPainted = ShowSendActionInDialogs(thread)
			? thread->sendActionPainter()->paint(
				p,
				rect.x(),
				rect.y(),
				rect.width(),
				contentContext.width,
				color,
				contentContext.now)
			: false;
		const auto view = actionWasPainted
			? nullptr
			: thread
			? &thread->lastItemDialogsView()
			: nullptr;
		if (view) {
			const auto forum = (peer && contentContext.st->topicsHeight)
				? peer->forum()
				: nullptr;
			const auto monoforum = (peer && contentContext.st->topicsHeight)
				? peer->monoforum()
				: nullptr;
			const auto plain = (forum || monoforum)
				&& !PreviewInCanonicalTopic(
					item,
					canonicalItem,
					forum != nullptr);
			if (plain || !view->prepared(item, forum, monoforum)) {
				view->prepare(
					item,
					plain ? nullptr : forum,
					plain ? nullptr : monoforum,
					[=] { entry->updateChatListEntry(); },
					{});
			}
			if ((forum || monoforum) && !plain) {
				rect.setHeight(contentContext.st->topicsHeight + rect.height());
			}
			view->paint(p, rect, contentContext);
		}
	};
	PaintRow(
		p,
		row,
		QRect(0, 0, context.width, row->height()),
		entry,
		Caelestia::Streamer::DemoMode() ? nullptr : videoUserpic,
		from,
		entry->chatListPeerBadge(),
		[=] { entry->updateChatListEntry(); },
		entry->chatListNameText(),
		nullptr,
		item,
		cloudDraft,
		displayDate,
		context,
		nullptr,
		badgesState,
		(flags
			| (streamer.avatar ? Flag::StreamerAvatar : Flag(0))
			| (streamer.name ? Flag::StreamerName : Flag(0))
			| (streamer.text ? Flag::StreamerText : Flag(0))),
		paintItemCallback);
}

void RowPainter::Paint(
		QPainter &p,
		not_null<const FakeRow*> row,
		const PaintContext &context) {
	const auto item = row->item();
	const auto topic = context.forum ? row->topic() : nullptr;
	const auto history = topic ? nullptr : item->history().get();
	const auto entry = topic ? (Entry*)topic : (Entry*)history;
	auto cloudDraft = nullptr;
	const auto from = [&] {
		const auto in = row->searchInChat();
		return (topic && (in.topic() != topic))
			? nullptr
			: in
			? item->displayFrom()
			: history->peer->migrateTo()
			? history->peer->migrateTo()
			: history->peer.get();
	}();
	const auto chatPeer = item->history()->peer.get();
	const auto chatStreamer = Caelestia::Streamer::ForPeer(chatPeer);
	const auto fromStreamer = (from && from != chatPeer)
		? Caelestia::Streamer::ForPeer(from)
		: Caelestia::Streamer::ChatHide();
	const auto hideAvatar = chatStreamer.avatar || fromStreamer.avatar;
	const auto hideName = chatStreamer.name || fromStreamer.name;
	const auto hideText = chatStreamer.text;
	if (hideAvatar && hideName && hideText) {
		PaintStreamerRow(p, row, chatPeer, context.st->height, context);
		return;
	}
	const auto hiddenSenderInfo = [&]() -> const HiddenSenderInfo* {
		if (const auto searchChat = row->searchInChat()) {
			if (const auto peer = searchChat.peer()) {
				if (const auto forwarded = item->Get<HistoryMessageForwarded>()) {
					if (peer->isSelf() || forwarded->imported) {
						return forwarded->savedFromHiddenSenderInfo.get()
							? forwarded->savedFromHiddenSenderInfo.get()
							: forwarded->originalHiddenSenderInfo.get();
					}
				}
			}
		}
		return nullptr;
	}();
	auto previewOptions = [&]() -> HistoryView::ToPreviewOptions {
		if (topic) {
			return {};
		} else if (const auto searchChat = row->searchInChat()) {
			if (const auto peer = searchChat.peer()) {
				if (!peer->isChannel() || peer->isMegagroup()) {
					return { .hideSender = true };
				}
			}
		}
		return {};
	}();
	previewOptions.ignoreGroup = true;
	previewOptions.searchLowerText = context.searchLowerText;

	const auto badgesState = context.displayUnreadInfo
		? ApplyUnreadHiding(entry, entry->chatListBadgesState())
		: BadgesState();
	const auto displayPinnedIcon = false;

	const auto paintItemCallback = [&](int nameleft, int namewidth) {
		const auto texttop = context.st->textTop;
		const auto availableWidth = PaintWideCounter(
			p,
			context,
			badgesState,
			texttop,
			namewidth,
			displayPinnedIcon);

		const auto itemRect = QRect(
			nameleft,
			texttop,
			availableWidth,
			st::dialogsTextFont->height);
		if (hideText) {
			PaintStreamerTextMask(p, itemRect, context, chatPeer, row.get());
			return;
		}
		auto &view = row->itemView();
		if (!view.prepared(item, nullptr, nullptr)) {
			view.prepare(
				item,
				nullptr,
				nullptr,
				row->repaint(),
				previewOptions);
		}
		view.paint(p, itemRect, context);
	};
	const auto showSavedMessages = history
		&& history->peer->isSelf()
		&& !row->searchInChat();
	const auto showRepliesMessages = history
		&& history->peer->isRepliesChat()
		&& !row->searchInChat();
	const auto showVerifyCodes = history
		&& history->peer->isVerifyCodes()
		&& !row->searchInChat();
	const auto flags = (showSavedMessages ? Flag::SavedMessages : Flag(0))
		| (showRepliesMessages ? Flag::RepliesMessages : Flag(0))
		| (showVerifyCodes ? Flag::VerifyCodes : Flag(0))
		| (hideAvatar ? Flag::StreamerAvatar : Flag(0))
		| (hideName ? Flag::StreamerName : Flag(0))
		| (hideText ? Flag::StreamerText : Flag(0));
	PaintRow(
		p,
		row,
		QRect(0, 0, context.width, context.st->height),
		entry,
		nullptr,
		from,
		row->badge(),
		row->repaint(),
		row->name(),
		hiddenSenderInfo,
		item,
		cloudDraft,
		item->date(),
		context,
		row,
		badgesState,
		flags,
		paintItemCallback);
}

QRect RowPainter::SendActionAnimationRect(
		not_null<const Data::Thread*> thread,
		FilterId filterId,
		QRect rect,
		int fullWidth,
		bool textUpdated) {
	const auto &st = Row::ComputeSt(thread, filterId);
	const auto nameleft = st.nameLeft;
	const auto namewidth = fullWidth - nameleft - st.padding.right();
	const auto texttop = st.textTop;

	const auto add = st::lineWidth - Ui::Emoji::GetCustomSkipNormal();
	const auto height = std::max({
		add + rect.height() + add,
		add + st::normalFont->height + add,
		add + st::dialogsMiniPreviewTop + st::dialogsMiniPreview + add,
		st::lineWidth + Ui::Emoji::GetCustomSizeNormal() + st::lineWidth,
	});

	return QRect(
		nameleft + (textUpdated ? (-add) : rect.x()),
		texttop + rect.y() - add,
		textUpdated ? (add + namewidth + add) : rect.width(),
		height);
}

int CollapsedRowTextBaseline() {
	return (st::dialogsImportantBarHeight - st::dialogsUnreadHeight) / 2
		+ (st::dialogsUnreadHeight - st::dialogsUnreadFont->height) / 2
		+ st::dialogsUnreadFont->ascent;
}

void PaintCollapsedRow(
		QPainter &p,
		const BasicRow &row,
		Data::Folder *folder,
		const QString &text,
		int unread,
		const PaintContext &context) {
	const auto hasRipple = row.hasRipple();
	auto cardPath = QPainterPath();
	PaintRowBackground(
		p,
		QRect{ 0, 0, context.width, st::dialogsImportantBarHeight },
		context,
		*context.currentBg,
		false,
		context.selected,
		hasRipple ? &cardPath : nullptr);

	if (hasRipple) {
		if (!cardPath.isEmpty()) {
			const auto rippleColor = anim::with_alpha(st::dialogsNameFg->c, 0.10);
			p.save();
			PainterHighQualityEnabler hq(p);
			p.setClipPath(
				cardPath,
				p.hasClipping() ? Qt::IntersectClip : Qt::ReplaceClip);
			row.paintRipple(p, 0, 0, context.width, &rippleColor);
			p.restore();
		} else {
			row.paintRipple(p, 0, 0, context.width);
		}
	}

	const auto narrowMorph = ResolveNarrowMorph(p, context);
	const auto narrowAlpha = (narrowMorph <= 0.001)
		? 0.0
		: (narrowMorph >= 0.999)
		? 1.0
		: std::clamp<float64>((narrowMorph - 0.15) / 0.75, 0.0, 1.0);
	const auto wideAlpha = (narrowMorph <= 0.001)
		? 1.0
		: (narrowMorph >= 0.999)
		? 0.0
		: std::clamp<float64>(1.0 - (narrowMorph / 0.80), 0.0, 1.0);
	const auto unreadTop = (st::dialogsImportantBarHeight - st::dialogsUnreadHeight) / 2;
	const auto savedOpacity = p.opacity();

	if (!folder || wideAlpha > 0.001) {
		p.save();
		if (folder && wideAlpha < 0.999) {
			p.translate(-style::ConvertScaleExact(10.0) * narrowMorph, 0.0);
			p.setOpacity(savedOpacity * wideAlpha);
		}
		p.setFont(st::semiboldFont);
		p.setPen(st::dialogsNameFg);

		const auto textBaseline = CollapsedRowTextBaseline();
		const auto centeredLeft = (context.width - st::semiboldFont->width(text)) / 2;
		const auto left = folder
			? st::dialogsTopBarLeftPadding
			: int(base::SafeRound(
				st::dialogsTopBarLeftPadding
				+ (centeredLeft - st::dialogsTopBarLeftPadding) * narrowMorph));
		p.drawText(left, textBaseline, text);
		p.restore();
	}
	if (folder && narrowAlpha > 0.001) {
		p.save();
		if (narrowAlpha < 0.999) {
			p.setOpacity(savedOpacity * narrowAlpha);
		}
		folder->paintUserpic(
			p,
			(context.width - st::dialogsUnreadHeight) / 2,
			unreadTop,
			st::dialogsUnreadHeight);
		p.restore();
	}
	if (unread && wideAlpha > 0.001) {
		p.save();
		if (wideAlpha < 0.999) {
			p.translate(-style::ConvertScaleExact(10.0) * narrowMorph, 0.0);
			p.setOpacity(savedOpacity * wideAlpha);
		}
		const auto unreadRight = context.width - context.st->padding.right();
		UnreadBadgeStyle st;
		st.muted = true;
		PaintUnreadBadge(
			p,
			QString::number(unread),
			unreadRight,
			unreadTop,
			st);
		p.restore();
	}
}

int PaintRightButton(QPainter &p, const PaintContext &context) {
	return PaintRightButtonImpl(p, context);
}

} // namespace Dialogs::Ui
