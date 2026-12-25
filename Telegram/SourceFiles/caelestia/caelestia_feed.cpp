#include "caelestia/caelestia_feed.h"

#include "base/unixtime.h"
#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_streamer.h"
#include "data/data_channel.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "main/main_session.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/scroll_area.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_widgets.h"

#include <QtCore/QDateTime>

#include <algorithm>
#include <array>

namespace Caelestia {
namespace {

constexpr auto kMaxPostsPerChannel = 8;
constexpr auto kMaxTotalPosts = 80;
constexpr auto kMaxPreviewLength = 280;
constexpr auto kCardRadius = 8;

struct FeedPost {
	ChannelData *channel = nullptr;
	MsgId msgId = 0;
	TimeId date = 0;
	QString preview;
	bool hidden = false;
};

[[nodiscard]] QString MakePostPreview(not_null<HistoryItem*> item) {
	if (Streamer::DemoMode()) {
		return Streamer::DemoMessageText(
			uint64(item->history()->peer->id.value) ^ uint64(item->id.bare),
			kMaxPreviewLength);
	}
	if (Streamer::HideTextOf(item->history()->peer)) {
		return QString(12, QChar(0x2022));
	}
	auto text = item->originalText().text.simplified();
	if (text.isEmpty()) {
		return item->media()
			? Loc(u"[Медиа]"_q, u"[Media]"_q)
			: Loc(u"[Сообщение]"_q, u"[Message]"_q);
	}
	if (text.size() > kMaxPreviewLength) {
		return text.left(kMaxPreviewLength - 3) + u"..."_q;
	}
	return text;
}

} // namespace

object_ptr<Window::SectionWidget> FeedMemento::createWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		Window::Column column,
		const QRect &geometry) {
	auto result = object_ptr<FeedSection>(parent, controller);
	result->setGeometry(geometry);
	return result;
}

FeedSection::FeedSection(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Window::SectionWidget(parent, controller)
, _topBar(this)
, _scroll(this, st::defaultScrollArea) {
	setupTopBar();
	rebuildFeed();
	updateControlsGeometry();
	Streamer::ActiveValue(
	) | rpl::skip(1) | rpl::on_next([=] {
		rebuildFeed();
	}, lifetime());
}

void FeedSection::setupTopBar() {
	_topBar->paintRequest(
	) | rpl::on_next([=](QRect clip) {
		QPainter p(_topBar.data());
		p.fillRect(clip, st::windowBg);
	}, _topBar->lifetime());

	_title = Ui::CreateChild<Ui::FlatLabel>(
		_topBar.data(),
		rpl::single(Loc(u"Лента каналов"_q, u"Channel feed"_q)),
		st::boxTitle);

	_refreshButton = Ui::CreateChild<Ui::RoundButton>(
		_topBar.data(),
		rpl::single(Loc(u"Обновить"_q, u"Refresh"_q)),
		st::defaultLightButton);
	_refreshButton->setTextTransform(Ui::RoundButtonTextTransform::NoTransform);
	_refreshButton->setClickedCallback([=] {
		rebuildFeed();
	});

	rebuildFilterButtons();
}

void FeedSection::rebuildFilterButtons() {
	for (const auto button : _filterButtons) {
		delete button;
	}
	_filterButtons.clear();

	struct FilterOption {
		Filter value;
		QString label;
	};
	const std::array<FilterOption, 4> options = {{
		{ Filter::All, Loc(u"Все"_q, u"All"_q) },
		{ Filter::Unread, Loc(u"Непрочитанные"_q, u"Unread"_q) },
		{ Filter::Media, Loc(u"С медиа"_q, u"With media"_q) },
		{ Filter::Hidden, Loc(u"Скрытые"_q, u"Hidden"_q) },
	}};

	for (const auto &option : options) {
		const auto active = (_filter == option.value);
		const auto button = Ui::CreateChild<Ui::RoundButton>(
			_topBar.data(),
			rpl::single(option.label),
			active ? st::defaultActiveButton : st::defaultLightButton);
		button->setTextTransform(Ui::RoundButtonTextTransform::NoTransform);
		button->setClickedCallback([=, value = option.value] {
			if (_filter != value) {
				_filter = value;
				rebuildFilterButtons();
				updateControlsGeometry();
				rebuildFeed();
			}
		});
		button->show();
		_filterButtons.push_back(button);
	}
}

void FeedSection::rebuildFeed() {
	auto container = object_ptr<Ui::VerticalLayout>(_scroll.data());
	_content = container.data();

	std::vector<FeedPost> posts;
	session().data().enumerateBroadcasts([&](not_null<ChannelData*> channel) {
		if (DecoyModeActive() && IsDecoyHiddenPeer(channel->id.value)) {
			return;
		}
		const auto hidden = PeerInCsv(
			u"feed_hidden_channels"_q,
			channel->id.value);
		if (_filter == Filter::Hidden) {
			if (!hidden) {
				return;
			}
		} else if (hidden) {
			return;
		}

		const auto history = session().data().historyLoaded(channel);
		if (!history) {
			return;
		}

		auto collected = 0;
		const auto tryAppendItem = [&](HistoryItem *item) {
			if (!item || !item->isRegular()) {
				return false;
			}
			if (_filter == Filter::Unread && !item->unread(history)) {
				return false;
			}
			if (_filter == Filter::Media && !item->media()) {
				return false;
			}
			posts.push_back({
				.channel = channel.get(),
				.msgId = item->id,
				.date = item->date(),
				.preview = MakePostPreview(item),
				.hidden = hidden,
			});
			return true;
		};

		for (auto bi = history->blocks.rbegin();
			bi != history->blocks.rend() && collected < kMaxPostsPerChannel;
			++bi) {
			const auto &msgs = (*bi)->messages;
			for (auto mi = msgs.rbegin();
				mi != msgs.rend() && collected < kMaxPostsPerChannel;
				++mi) {
				if (tryAppendItem((*mi)->data())) {
					++collected;
				}
			}
		}

		if (collected == 0) {
			tryAppendItem(history->lastMessage());
		}
	});

	std::sort(
		posts.begin(),
		posts.end(),
		[](const FeedPost &a, const FeedPost &b) {
			if (a.date != b.date) {
				return a.date > b.date;
			}
			return a.msgId > b.msgId;
		});

	if (posts.size() > kMaxTotalPosts) {
		posts.resize(kMaxTotalPosts);
	}

	if (posts.empty()) {
		const auto emptyText = (_filter == Filter::Hidden)
			? Loc(u"Нет скрытых каналов."_q, u"No hidden channels."_q)
			: Loc(u"Нет постов для отображения."_q, u"No posts to display."_q);
		_content->add(
			object_ptr<Ui::FlatLabel>(
				_content.data(),
				rpl::single(emptyText),
				st::defaultFlatLabel),
			QMargins(16, 20, 16, 20));
	} else {
		for (const auto &post : posts) {
			const auto card = _content->add(
				object_ptr<Ui::RpWidget>(_content.data()),
				QMargins(12, 6, 12, 6));

			card->paintRequest(
			) | rpl::on_next([=](QRect) {
				QPainter p(card);
				PainterHighQualityEnabler hq(p);
				p.setPen(Qt::NoPen);
				p.setBrush(st::windowBgOver);
				p.drawRoundedRect(card->rect(), kCardRadius, kCardRadius);
			}, card->lifetime());

			const auto timeStr = FormatTime(
				base::unixtime::parse(post.date).time());
			const auto headerText = post.channel->name()
				+ u" · "_q
				+ timeStr;

			const auto headerLabel = Ui::CreateChild<Ui::FlatLabel>(
				card,
				rpl::single(headerText),
				st::defaultFlatLabel);
			const auto bodyLabel = Ui::CreateChild<Ui::FlatLabel>(
				card,
				rpl::single(post.preview),
				st::defaultFlatLabel);

			const auto openBtn = Ui::CreateChild<Ui::RoundButton>(
				card,
				rpl::single(Loc(u"Открыть"_q, u"Open"_q)),
				st::defaultActiveButton);
			openBtn->setTextTransform(
				Ui::RoundButtonTextTransform::NoTransform);
			openBtn->setClickedCallback([
				=,
				channel = post.channel,
				msgId = post.msgId] {
				if (DecoyModeActive()
					&& IsDecoyHiddenPeer(channel->id.value)) {
					rebuildFeed();
					return;
				}
				controller()->showPeerHistory(
					channel,
					Window::SectionShow::Way::ClearStack,
					msgId);
			});

			const auto toggleBtn = Ui::CreateChild<Ui::RoundButton>(
				card,
				rpl::single(post.hidden
					? Loc(u"Показать"_q, u"Show"_q)
					: Loc(u"Скрыть"_q, u"Hide"_q)),
				st::defaultLightButton);
			toggleBtn->setTextTransform(
				Ui::RoundButtonTextTransform::NoTransform);
			toggleBtn->setClickedCallback([
				=,
				peerId = post.channel->id.value,
				hidden = post.hidden] {
				SetPeerInCsv(u"feed_hidden_channels"_q, peerId, !hidden);
				rebuildFeed();
			});

			card->widthValue(
			) | rpl::on_next([=](int w) {
				if (w <= 0) {
					return;
				}
				const auto padX = 14;
				const auto padY = 10;
				const auto innerW = std::max(120, w - 2 * padX);
				auto y = padY;

				headerLabel->resizeToWidth(innerW);
				headerLabel->moveToLeft(padX, y, w);
				y += headerLabel->height() + 6;

				bodyLabel->resizeToWidth(innerW);
				bodyLabel->moveToLeft(padX, y, w);
				y += bodyLabel->height() + 10;

				openBtn->moveToLeft(padX, y, w);
				toggleBtn->moveToLeft(padX + openBtn->width() + 8, y, w);
				y += std::max(openBtn->height(), toggleBtn->height()) + padY;

				card->resize(w, y);
			}, card->lifetime());
		}
	}

	_scroll->setOwnedWidget(std::move(container));
	const auto scrollW = _scroll->width() > 0 ? _scroll->width() : width();
	if (_content && scrollW > 0) {
		_content->resizeToWidth(scrollW);
	}
}

void FeedSection::updateControlsGeometry() {
	const auto w = width();
	if (w <= 0) {
		return;
	}
	const auto padX = 14;
	const auto padY = 10;

	const auto refreshW = _refreshButton ? _refreshButton->width() : 0;
	const auto titleW = std::max(100, w - 2 * padX - refreshW - 8);
	_title->resizeToWidth(titleW);
	_title->moveToLeft(padX, padY, w);

	if (_refreshButton) {
		_refreshButton->moveToRight(padX, padY - 2, w);
	}

	auto filterX = padX;
	auto filterY = padY + _title->height() + 10;
	auto rowHeight = 0;
	for (const auto button : _filterButtons) {
		if (filterX > padX && filterX + button->width() + padX > w) {
			filterX = padX;
			filterY += rowHeight + 6;
			rowHeight = 0;
		}
		button->moveToLeft(filterX, filterY, w);
		filterX += button->width() + 6;
		rowHeight = std::max(rowHeight, button->height());
	}

	const auto topBarHeight = filterY + rowHeight + padY;
	_topBar->setGeometry(0, 0, w, topBarHeight);
	_scroll->setGeometry(
		0,
		topBarHeight,
		w,
		std::max(0, height() - topBarHeight));
	if (_content) {
		_content->resizeToWidth(w);
	}
}

bool FeedSection::showInternal(
		not_null<Window::SectionMemento*> memento,
		const Window::SectionShow &params) {
	if (dynamic_cast<FeedMemento*>(memento.get())) {
		rebuildFeed();
		return true;
	}
	return false;
}

bool FeedSection::sameTypeAs(not_null<Window::SectionMemento*> memento) {
	return dynamic_cast<FeedMemento*>(memento.get()) != nullptr;
}

std::shared_ptr<Window::SectionMemento> FeedSection::createMemento() {
	return std::make_shared<FeedMemento>();
}

std::shared_ptr<Window::SectionMemento> FeedSection::createIdentityMemento() {
	return std::make_shared<FeedMemento>();
}

void FeedSection::paintEvent(QPaintEvent *e) {
	if (animatingShow()) {
		Window::SectionWidget::paintEvent(e);
		return;
	}
	QPainter p(this);
	p.fillRect(e->rect(), st::windowBg);
}

void FeedSection::resizeEvent(QResizeEvent *e) {
	Window::SectionWidget::resizeEvent(e);
	updateControlsGeometry();
}

QRect FeedSection::floatPlayerAvailableRect() {
	return _scroll->geometry();
}

bool FeedSection::floatPlayerHandleWheelEvent(QEvent *e) {
	return _scroll->viewportEvent(e);
}

} // namespace Caelestia
