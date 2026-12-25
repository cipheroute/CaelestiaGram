/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "dialogs/dialogs_widget.h"

#include <algorithm>

#include "api/api_authorizations.h"
#include "api/api_chat_filters.h"
#include "apiwrap.h"
#include "base/qt/qt_key_modifiers.h"
#include "base/call_delayed.h"
#include "base/options.h"
#include "boxes/peers/community_box.h"
#include "boxes/peers/community_pending_requests_box.h"
#include "boxes/peers/edit_peer_requests_box.h"
#include "boxes/choose_filter_box.h"
#include "boxes/contacts_box.h"
#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_theme.h"
#include "base/event_filter.h"
#include "ui/effects/animation_value.h"
#include "chat_helpers/message_field.h"
#include "core/application.h"
#include "core/click_handler_types.h"
#include "core/shortcuts.h"
#include "core/ui_integration.h"
#include "core/update_checker.h"
#include "data/components/recent_peers.h"
#include "data/components/sponsored_messages.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_chat_filters.h"
#include "data/data_download_manager.h"
#include "data/data_folder.h"
#include "data/data_forum.h"
#include "data/data_forum_topic.h"
#include "data/data_histories.h"
#include "data/data_saved_messages.h"
#include "data/data_saved_sublist.h"
#include "data/data_session.h"
#include "data/data_stories.h"
#include "data/data_user.h"
#include "dialogs/ui/chat_search_in.h"
#include "dialogs/ui/dialogs_bottom_button.h"
#include "dialogs/ui/dialogs_stories_content.h"
#include "dialogs/ui/dialogs_stories_list.h"
#include "dialogs/ui/dialogs_suggestions.h"
#include "dialogs/ui/dialogs_top_bar_suggestion_content.h"
#include "dialogs/dialogs_inner_widget.h"
#include "dialogs/dialogs_key.h"
#include "dialogs/dialogs_loading_skeleton.h"
#include "dialogs/dialogs_main_list.h"
#include "dialogs/dialogs_quick_action.h"
#include "dialogs/dialogs_row.h"
#include "dialogs/dialogs_search_from_controllers.h"
#include "dialogs/dialogs_top_bar_suggestion.h"
#include "history/view/history_view_contact_status.h"
#include "history/view/history_view_group_call_bar.h"
#include "history/view/history_view_requests_bar.h"
#include "history/view/history_view_top_bar_widget.h"
#include "history/history.h"
#include "history/history_item.h"
#include "info/downloads/info_downloads_widget.h"
#include "info/profile/info_profile_values.h"
#include "info/info_memento.h"
#include "inline_bots/bot_attach_web_view.h"
#include "main/main_app_config.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "main/main_session_settings.h"
#include "mainwidget.h"
#include "mainwindow.h"
#include "media/stories/media_stories_post.h"
#include "menu/menu_checked_action.h"
#include "settings/sections/settings_caelestia.h"
#include "storage/storage_account.h"
#include "storage/storage_domain.h"
#include "storage/storage_media_prepare.h"
#include "ui/chat/group_call_bar.h"
#include "ui/chat/more_chats_bar.h"
#include "ui/chat/requests_bar.h"
#include "ui/controls/button_context_menu.h"
#include "ui/controls/download_bar.h"
#include "ui/controls/jump_down_button.h"
#include "ui/controls/swipe_handler.h"
#include "ui/effects/ripple_animation.h"
#include "ui/filter_icons.h"
#include "ui/text/text_options.h"
#include "ui/text/text_utilities.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/chat_filters_tabs_strip.h"
#include "ui/widgets/elastic_scroll.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/shadow.h"
#include "ui/widgets/tooltip.h"
#include "ui/wrap/fade_wrap.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/painter.h"
#include "ui/qt_object_factory.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QDateTime>
#include <QtCore/QFileInfo>
#include <QtCore/QFileSystemWatcher>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QPointer>
#include <QtCore/QSet>
#include <QtGui/QFontMetricsF>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>
#include <QtGui/QWheelEvent>

#include <cmath>
#include <memory>
#include <vector>
#include "ui/rect.h"
#include "ui/screen_reader_mode.h"
#include "ui/ui_utility.h"
#include "window/window_columns.h"
#include "window/window_connecting_widget.h"
#include "window/window_controller.h"
#include "window/window_main_menu.h"
#include "window/window_session_controller.h"
#include "window/window_slide_animation.h"

#include "styles/style_chat.h"
#include "styles/style_chat_helpers.h"
#include "styles/style_dialogs.h"
#include "styles/style_dialogs_widget.h"
#include "styles/style_info.h"
#include "styles/style_menu_icons.h"
#include "styles/style_window.h"

#include <QtCore/QMimeData>
#include <QtGui/QShortcut>
#include <QtGui/QTextBlock>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QTextEdit>

namespace Dialogs {
namespace {

constexpr auto kSearchPerPage = 50;
constexpr auto kStoriesExpandDuration = crl::time(200);
constexpr auto kSearchRequestDelay = crl::time(900);

base::options::toggle OptionForumHideChatsList({
	.id = kOptionForumHideChatsList,
	.name = "Hide chat list in forums",
	.description = "Don't keep a narrow column of chat list.",
});

// An invisible, larger hit-area stacked under the main menu toggle so a mouse
// click near the toggle still opens the menu. It duplicates the toggle's action
// and carries no label, so it reports no accessible role - that keeps the screen
// reader's FocusManager from turning it into a second, unnamed Tab stop, while
// mouse clicks keep working.
class MenuUnderButton final : public Ui::AbstractButton {
public:
	using Ui::AbstractButton::AbstractButton;

	QAccessible::Role accessibilityRole() override {
		return QAccessible::NoRole;
	}
};

[[nodiscard]] bool RedirectTextToSearch(const QString &text) {
	for (const auto &ch : text) {
		if (ch.unicode() >= 32) {
			return true;
		}
	}
	return false;
}

void ApplySearchResultsData(
		not_null<Data::Session*> owner,
		const MTPmessages_Messages &result,
		PeerData *inPeer) {
	const auto applyPeers = [&](const auto &data) {
		owner->processUsers(data.vusers());
		owner->processChats(data.vchats());
	};
	result.match([&](const MTPDmessages_messages &data) {
		applyPeers(data);
		if (inPeer) {
			inPeer->processTopics(data.vtopics());
		}
	}, [&](const MTPDmessages_messagesSlice &data) {
		applyPeers(data);
		if (inPeer) {
			inPeer->processTopics(data.vtopics());
		}
	}, [&](const MTPDmessages_channelMessages &data) {
		applyPeers(data);
		if (const auto channel = inPeer ? inPeer->asChannel() : nullptr) {
			channel->ptsReceived(data.vpts().v);
		} else {
			LOG(("API Error: "
				"received messages.channelMessages when no channel "
				"was passed! (Widget::searchReceived)"));
		}
		if (inPeer) {
			inPeer->processTopics(data.vtopics());
		}
	}, [](const MTPDmessages_messagesNotModified &) {
	});
}

class CommunityAddChatNarrowButton final : public Ui::RippleButton {
public:
	explicit CommunityAddChatNarrowButton(not_null<QWidget*> parent);

protected:
	void paintEvent(QPaintEvent *e) override;

	QImage prepareRippleMask() const override;

};

CommunityAddChatNarrowButton::CommunityAddChatNarrowButton(
	not_null<QWidget*> parent)
: Ui::RippleButton(parent, st::defaultRippleAnimation) {
	setCursor(style::cur_pointer);
}

void CommunityAddChatNarrowButton::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	const auto radius = height() / 2.;
	p.setPen(Qt::NoPen);
	p.setBrush(st::activeButtonBg);
	p.drawRoundedRect(rect(), radius, radius);
	paintRipple(p, 0, 0);
	st::communityAddChatButton.icon.paintInCenter(p, rect());
}

QImage CommunityAddChatNarrowButton::prepareRippleMask() const {
	return Ui::RippleAnimation::RoundRectMask(size(), height() / 2);
}

constexpr auto kMaxCaelestiaBarItems = 16;
constexpr auto kCaelestiaConfigDebounceMs = crl::time(35);
constexpr auto kSearchMorphDurationMs = crl::time(280);
constexpr auto kSearchMorphExpressiveDurationMs = crl::time(320);
constexpr auto kBarToggleDurationMs = crl::time(280);
constexpr auto kNarrowMorphDurationMs = crl::time(260);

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

struct CaelestiaBarFolderInfo {
	bool found = false;
	QString plainTitle;
	Data::ChatFilterTitle title;
	const style::icon *normalIcon = nullptr;
	const style::icon *activeIcon = nullptr;
	const style::icon *menuIcon = nullptr;
};

[[nodiscard]] QString CaelestiaConfigFilePath() {
	return QDir::homePath()
		+ u"/.local/share/CaelestiaGram/caelestia_config.json"_q;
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

[[nodiscard]] CaelestiaBarConfig LoadCaelestiaBarConfig(bool forceReload = false) {
	struct CachedBar {
		bool loaded = false;
		bool existed = false;
		qint64 size = -1;
		QDateTime mtime;
		CaelestiaBarConfig cfg;
	};
	static CachedBar sCache;
	const auto path = CaelestiaConfigFilePath();
	const auto info = QFileInfo(path);
	const auto exists = info.exists();
	const auto fileSize = exists ? info.size() : qint64(-1);
	const auto lastModified = exists ? info.lastModified() : QDateTime();
	if (!forceReload
		&& sCache.loaded
		&& sCache.existed == exists
		&& (!exists
			|| (sCache.size == fileSize && sCache.mtime == lastModified))) {
		return sCache.cfg;
	}
	CaelestiaBarConfig result;
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		sCache = CachedBar{ true, exists, fileSize, lastModified, result };
		return result;
	}
	const auto doc = QJsonDocument::fromJson(file.readAll());
	if (!doc.isObject()) {
		sCache = CachedBar{ true, exists, fileSize, lastModified, result };
		return result;
	}
	const auto root = doc.object();
	const auto barIt = root.constFind(QLatin1String("caelestiaBar"));
	if (barIt == root.constEnd() || !barIt->isObject()) {
		sCache = CachedBar{ true, exists, fileSize, lastModified, result };
		return result;
	}
	const auto barObj = barIt->toObject();
	const auto enabledIt = barObj.constFind(QLatin1String("enabled"));
	if (enabledIt != barObj.constEnd() && enabledIt->isBool()) {
		result.enabled = enabledIt->toBool();
	}
	const auto showTitlesIt = barObj.constFind(QLatin1String("showFolderTitles"));
	if (showTitlesIt != barObj.constEnd() && showTitlesIt->isBool()) {
		result.showFolderTitles = showTitlesIt->toBool();
	}
	const auto scrollModeIt = barObj.constFind(QLatin1String("scrollMode"));
	if (scrollModeIt != barObj.constEnd() && scrollModeIt->isBool()) {
		result.scrollMode = scrollModeIt->toBool();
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
			if (loaded.size() >= kMaxCaelestiaBarItems) {
				break;
			}
		}
		result.items = std::move(loaded);
	}
	sCache = CachedBar{ true, exists, fileSize, lastModified, result };
	return result;
}

class CaelestiaBarWidget final
	: public Ui::RpWidget
	, public Ui::AbstractTooltipShower {
public:
	struct Callbacks {
		Main::Session *session = nullptr;
		Fn<void()> focusSearch;
		Fn<void()> onSearchAnimStep;
		Fn<void(const QString &)> executeAction;
		Fn<bool(const QString &)> isItemActive;
		Fn<CaelestiaBarFolderInfo(FilterId)> folderInfoLookup;
		Fn<void(bool enabledChanged)> onConfigChanged;
	};

	CaelestiaBarWidget(not_null<QWidget*> parent, Callbacks callbacks);
	~CaelestiaBarWidget() override;

	[[nodiscard]] bool barEnabled() const {
		return _config.enabled;
	}
	[[nodiscard]] float64 searchProgress() const {
		return _searchProg;
	}
	[[nodiscard]] bool searchExpanded() const {
		return _searchExpanded;
	}
	[[nodiscard]] int searchWidth() const {
		return int(base::SafeRound(
			const_cast<CaelestiaBarWidget*>(this)->computeLayout(false).searchRect.width()));
	}

	void setSearchExpanded(bool expanded);
	void setRightReserved(int px);
	void setOpacityFactor(float64 opacity);
	void setBarTransition(float64 progress);
	void refreshItems(bool animate = false);
	void syncActiveStates();

	QString tooltipText() const override;
	QPoint tooltipPos() const override;
	bool tooltipWindowActive() const override;

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void wheelEvent(QWheelEvent *e) override;
	void leaveEventHook(QEvent *e) override;

private:
	struct DockItem {
		QString id;
		QString label;
		QString tooltip;
		Ui::Text::String richLabel;
		const style::icon *icon = nullptr;
		const style::icon *activeIcon = nullptr;
		const style::icon *menuIcon = nullptr;
		bool isFolder = false;
		bool active = false;
		bool removing = false;
		float64 visProg = 1.0;
		float64 visTarget = 1.0;
		float64 visVel = 0.0;
		float64 activeProg = 0.0;
		float64 activeTarget = 0.0;
		float64 activeVel = 0.0;
		float64 expandProg = 0.0;
		float64 expandTarget = 0.0;
		float64 expandVel = 0.0;
		uint64 lastActivatedSeq = 0;
		float64 expandedW = 0.0;
		bool initialized = false;
	};

	struct Layout {
		QRectF searchRect;
		QRectF capsuleRect;
		QRectF overflowRect;
		std::vector<QRectF> itemRects;
		float64 contentWidth = 0.0;
		float64 maxScroll = 0.0;
		int visibleCount = 0;
		bool overflowNeeded = false;
		bool anyOverflowActive = false;
	};

	void ensureWatcherPaths(bool reattach = false);
	void reloadConfig(bool forceReload = false);
	[[nodiscard]] Layout computeLayout(bool updateTargets = false);
	void ensureTicker();
	void stepSprings(crl::time now);
	void scrollItemIntoView(int idx);
	[[nodiscard]] int hitTest(const QPointF &pos, const Layout &layout) const;
	void showOverflowMenu(const Layout &layout);
	[[nodiscard]] QFont labelFont() const;

	Callbacks _callbacks;
	CaelestiaBarConfig _config;
	std::vector<DockItem> _items;
	QString _configPath;
	QString _watchedParentDir;
	QFileSystemWatcher _watcher;
	base::Timer _reloadTimer;

	float64 _rightReserved = 0.0;
	float64 _rightReservedTarget = 0.0;
	float64 _rightReservedVel = 0.0;
	bool _rightReservedInit = false;
	float64 _opacityFactor = 1.0;
	float64 _barTransition = 1.0;

	bool _searchExpanded = false;
	float64 _searchProg = 0.0;
	float64 _searchLayoutProg = 0.0;
	float64 _searchStart = 0.0;
	float64 _searchTarget = 0.0;
	Ui::Animations::Basic _searchAnim;

	float64 _searchHoverT = 0.0;
	float64 _searchHoverVel = 0.0;
	float64 _searchPressT = 0.0;
	float64 _searchPressVel = 0.0;

	float64 _overflowProg = 0.0;
	float64 _overflowTarget = 0.0;
	float64 _overflowVel = 0.0;
	uint64 _activationSeq = 0;

	float64 _hoverX = 0.0;
	float64 _hoverVelX = 0.0;
	float64 _hoverW = 0.0;
	float64 _hoverVelW = 0.0;
	float64 _hoverOpacity = 0.0;
	bool _hoverInit = false;

	float64 _scrollOffset = 0.0;
	float64 _scrollTarget = 0.0;
	float64 _scrollVel = 0.0;
	bool _scrollCoasting = false;
	bool _dragPossible = false;
	bool _dragActive = false;
	float64 _dragStartX = 0.0;
	float64 _dragLastX = 0.0;
	float64 _dragVelocity = 0.0;
	crl::time _dragLastMs = 0;

	int _hoveredSlot = -1; // -2: search, -1: none, 0..n-1: item, 100: overflow
	int _pressedSlot = -1;

	crl::time _lastTickMs = 0;
	Ui::Animations::Basic _uiTicker;
	base::unique_qptr<Ui::PopupMenu> _overflowMenu;

};

CaelestiaBarWidget::CaelestiaBarWidget(
	not_null<QWidget*> parent,
	Callbacks callbacks)
: RpWidget(parent)
, _callbacks(std::move(callbacks))
, _configPath(CaelestiaConfigFilePath())
, _reloadTimer([=] { reloadConfig(false); }) {
	setMouseTracking(true);
	setCursor(style::cur_pointer);

	_config = LoadCaelestiaBarConfig(true);
	refreshItems(false);
	ensureWatcherPaths(false);

	const auto onFsEvent = [=](const QString &) {
		ensureWatcherPaths(true);
		_reloadTimer.callOnce(kCaelestiaConfigDebounceMs);
	};
	QObject::connect(
		&_watcher,
		&QFileSystemWatcher::directoryChanged,
		this,
		onFsEvent);
	QObject::connect(
		&_watcher,
		&QFileSystemWatcher::fileChanged,
		this,
		onFsEvent);

	Caelestia::Config::Instance().changes(
	) | rpl::filter([](const QString &key) {
		return key == u"caelestia_bar_rev"_q;
	}) | rpl::on_next([=] {
		_reloadTimer.cancel();
		reloadConfig(true);
	}, lifetime());
}

CaelestiaBarWidget::~CaelestiaBarWidget() {
	Ui::Tooltip::Hide();
}

void CaelestiaBarWidget::ensureWatcherPaths(bool reattach) {
	if (_configPath.isEmpty()) {
		return;
	}
	const auto dirPath = QFileInfo(_configPath).absolutePath();
	if (QFileInfo::exists(dirPath)) {
		if (!_watchedParentDir.isEmpty()) {
			if (_watchedParentDir != dirPath
				&& _watcher.directories().contains(_watchedParentDir)) {
				_watcher.removePath(_watchedParentDir);
			}
			_watchedParentDir.clear();
		}
		if (!_watcher.directories().contains(dirPath)) {
			_watcher.addPath(dirPath);
		}
		if (QFileInfo::exists(_configPath)) {
			if (reattach && _watcher.files().contains(_configPath)) {
				_watcher.removePath(_configPath);
			}
			if (!_watcher.files().contains(_configPath)) {
				_watcher.addPath(_configPath);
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
		if (!ancestor.isEmpty() && _watchedParentDir != ancestor) {
			if (!_watchedParentDir.isEmpty()
				&& _watcher.directories().contains(_watchedParentDir)) {
				_watcher.removePath(_watchedParentDir);
			}
			_watchedParentDir = ancestor;
			if (!_watcher.directories().contains(ancestor)) {
				_watcher.addPath(ancestor);
			}
		}
	}
}

void CaelestiaBarWidget::reloadConfig(bool forceReload) {
	const auto next = LoadCaelestiaBarConfig(forceReload);
	const auto enabledChanged = (next.enabled != _config.enabled);
	const auto itemsChanged = (next.items != _config.items);
	const auto titlesChanged = (next.showFolderTitles != _config.showFolderTitles);
	const auto scrollChanged = (next.scrollMode != _config.scrollMode);
	_config = next;
	if (scrollChanged && !_config.scrollMode) {
		_scrollOffset = 0.0;
		_scrollTarget = 0.0;
		_scrollVel = 0.0;
		_scrollCoasting = false;
		_dragPossible = false;
		_dragActive = false;
	}
	if (itemsChanged || titlesChanged || scrollChanged || enabledChanged) {
		refreshItems(true);
		if (_callbacks.onConfigChanged) {
			_callbacks.onConfigChanged(enabledChanged);
		}
		update();
	}
}

QFont CaelestiaBarWidget::labelFont() const {
	auto font = st::semiboldFont->f;
	font.setPixelSize(std::max(10, style::ConvertScale(12)));
	return font;
}

void CaelestiaBarWidget::refreshItems(bool animate) {
	const auto allowAnimate = animate && !anim::Disabled() && isVisible();
	std::vector<DockItem> next;
	next.reserve(_config.items.size() + _items.size());
	const auto font = labelFont();
	const auto metrics = QFontMetricsF(font);
	const auto weak = QPointer<CaelestiaBarWidget>(this);
	const auto folderIconVisualW = float64(style::ConvertScale(26));
	const auto maxFolderLabelW = float64(style::ConvertScale(
		_config.scrollMode ? 112 : 84));
	const auto maxNormalLabelW = float64(style::ConvertScale(72));

	auto consumedPrev = std::vector<bool>(_items.size(), false);
	const auto findPrev = [&](const QString &id) -> int {
		for (auto i = 0; i < int(_items.size()); ++i) {
			if (!consumedPrev[i] && _items[i].id == id) {
				consumedPrev[i] = true;
				return i;
			}
		}
		return -1;
	};

	const auto buildItem = [&](const QString &rawId, bool forceActiveArchive) -> std::optional<DockItem> {
		const auto id = (rawId == u"new_chat"_q) ? u"contacts"_q : rawId;
		DockItem item;
		item.id = id;
		if (id == u"caelestia_settings"_q) {
			item.label = u"Caelestia"_q;
			item.tooltip = u"Настройки CaelestiaGram"_q;
			item.icon = &st::menuIconPalette;
			item.menuIcon = item.icon;
		} else if (id == u"archive"_q) {
			item.label = u"Архив"_q;
			item.tooltip = u"Архив"_q;
			item.icon = &st::menuIconArchive;
			item.activeIcon = &st::menuIconArchiveOpen;
			item.menuIcon = &st::menuIconArchive;
		} else if (id == u"saved"_q) {
			item.label = u"Избранное"_q;
			item.tooltip = u"Избранное"_q;
			item.icon = &st::menuIconSavedMessages;
			item.menuIcon = item.icon;
		} else if (id == u"unread"_q) {
			item.label = u"Непрочит."_q;
			item.tooltip = u"Только непрочитанные"_q;
			item.icon = &st::menuIconMarkUnread;
			item.menuIcon = item.icon;
		} else if (id == u"contacts"_q) {
			item.label = u"Контакты"_q;
			item.tooltip = u"Контакты"_q;
			item.icon = &st::menuIconGroups;
			item.menuIcon = item.icon;
		} else if (id == u"settings"_q) {
			item.label = u"Настройки"_q;
			item.tooltip = u"Настройки Telegram"_q;
			item.icon = &st::menuIconSettings;
			item.menuIcon = item.icon;
		} else if (id.startsWith(u"folder:"_q)) {
			const auto filterId = FilterId(id.mid(7).toInt());
			const auto info = _callbacks.folderInfoLookup
				? _callbacks.folderInfoLookup(filterId)
				: CaelestiaBarFolderInfo{};
			if (!info.found) {
				return std::nullopt;
			}
			item.isFolder = true;
			item.label = info.plainTitle;
			item.tooltip = info.plainTitle;
			item.icon = info.normalIcon ? info.normalIcon : &st::menuIconShowInFolder;
			item.activeIcon = info.activeIcon ? info.activeIcon : item.icon;
			item.menuIcon = info.menuIcon ? info.menuIcon : item.icon;
			if (_callbacks.session && !info.title.text.empty()) {
				const auto context = Core::TextContext({
					.session = _callbacks.session,
					.repaint = [weak] {
						if (weak) {
							weak->update();
						}
					},
					.customEmojiLoopLimit = info.title.isStatic ? -1 : 0,
				});
				item.richLabel.setMarkedText(
					st::semiboldTextStyle,
					info.title.text,
					Ui::NameTextOptions(),
					context);
			}
		} else {
			return std::nullopt;
		}

		const auto active = forceActiveArchive
			? true
			: (_callbacks.isItemActive ? _callbacks.isItemActive(id) : false);
		item.active = active;
		if (id == u"archive"_q && item.active) {
			item.menuIcon = &st::menuIconArchiveOpen;
		}

		const auto rawIconW = item.icon ? float64(item.icon->width()) : 0.0;
		const auto visualIconW = item.isFolder
			? std::min<float64>(rawIconW, folderIconVisualW)
			: rawIconW;
		const auto labelW = (item.isFolder && !item.richLabel.isEmpty())
			? std::min<float64>(
				float64(item.richLabel.maxWidth()),
				maxFolderLabelW)
			: std::min<float64>(
				metrics.horizontalAdvance(item.label),
				maxNormalLabelW);
		item.expandedW = float64(style::ConvertScale(6))
			+ visualIconW
			+ float64(style::ConvertScale(4))
			+ labelW
			+ float64(style::ConvertScale(10));

		const auto prevIdx = findPrev(id);
		if (prevIdx >= 0) {
			const auto &old = _items[prevIdx];
			item.visProg = old.visProg;
			item.visVel = old.visVel;
			item.activeProg = old.activeProg;
			item.activeVel = old.activeVel;
			item.expandProg = old.expandProg;
			item.expandVel = old.expandVel;
			item.lastActivatedSeq = (!old.active && active)
				? ++_activationSeq
				: old.lastActivatedSeq;
			item.initialized = old.initialized;
		} else {
			item.activeProg = item.active ? 1.0 : 0.0;
			item.activeTarget = item.activeProg;
			if (item.active) {
				item.lastActivatedSeq = ++_activationSeq;
			}
			if (allowAnimate) {
				item.visProg = 0.0;
				item.visVel = 0.0;
				item.visTarget = 1.0;
				item.expandProg = 0.0;
				item.initialized = true;
			}
		}
		item.activeTarget = item.active ? 1.0 : 0.0;
		return item;
	};

	for (const auto &rawId : _config.items) {
		if (auto item = buildItem(rawId, false)) {
			next.push_back(std::move(*item));
		}
	}
	if (!_config.items.contains(u"archive"_q)
		&& _callbacks.isItemActive
		&& _callbacks.isItemActive(u"archive"_q)) {
		if (auto item = buildItem(u"archive"_q, true)) {
			next.push_back(std::move(*item));
		}
	}

	if (allowAnimate) {
		for (auto i = 0; i < int(_items.size()); ++i) {
			if (consumedPrev[i]) {
				continue;
			}
			auto ghost = std::move(_items[i]);
			if (ghost.visProg <= 0.02) {
				continue;
			}
			ghost.removing = true;
			ghost.active = false;
			ghost.visTarget = 0.0;
			ghost.activeTarget = 0.0;
			ghost.expandTarget = 0.0;
			ghost.initialized = true;
			const auto insertPos = std::min<int>(i, int(next.size()));
			next.insert(next.begin() + insertPos, std::move(ghost));
		}
	}

	_items = std::move(next);
	[[maybe_unused]] const auto layout = computeLayout(true);
	if (_config.scrollMode) {
		_scrollTarget = std::clamp<float64>(_scrollTarget, 0.0, layout.maxScroll);
		if (!allowAnimate) {
			_scrollOffset = _scrollTarget;
		}
	}
	ensureTicker();
	update();
}

void CaelestiaBarWidget::syncActiveStates() {
	if (!_config.items.contains(u"archive"_q)) {
		const auto archiveOpen = _callbacks.isItemActive
			&& _callbacks.isItemActive(u"archive"_q);
		const auto hasTempArchive = ranges::any_of(_items, [](const DockItem &it) {
			return !it.removing && it.id == u"archive"_q;
		});
		if (archiveOpen != hasTempArchive) {
			refreshItems(true);
			return;
		}
	}
	auto changed = false;
	auto newlyActivatedIdx = -1;
	for (auto i = 0; i < int(_items.size()); ++i) {
		auto &item = _items[i];
		if (item.removing) {
			continue;
		}
		const auto active = _callbacks.isItemActive
			? _callbacks.isItemActive(item.id)
			: false;
		if (item.active != active) {
			item.active = active;
			item.activeTarget = active ? 1.0 : 0.0;
			if (active) {
				item.lastActivatedSeq = ++_activationSeq;
				newlyActivatedIdx = i;
			}
			if (item.id == u"archive"_q) {
				item.menuIcon = active
					? &st::menuIconArchiveOpen
					: &st::menuIconArchive;
			}
			changed = true;
		}
	}
	if (changed) {
		[[maybe_unused]] const auto layout = computeLayout(true);
		if (_config.scrollMode && newlyActivatedIdx >= 0) {
			scrollItemIntoView(newlyActivatedIdx);
		}
		ensureTicker();
		update();
	}
}

void CaelestiaBarWidget::setRightReserved(int px) {
	const auto clamped = float64(std::max(0, px));
	if (!_rightReservedInit) {
		_rightReservedInit = true;
		_rightReserved = clamped;
		_rightReservedTarget = clamped;
		_rightReservedVel = 0.0;
		computeLayout(true);
		update();
		return;
	}
	if (_rightReservedTarget != clamped) {
		_rightReservedTarget = clamped;
		if (anim::Disabled() || !isVisible()) {
			_rightReserved = clamped;
			_rightReservedVel = 0.0;
		}
		computeLayout(true);
		ensureTicker();
		update();
	}
}

void CaelestiaBarWidget::setOpacityFactor(float64 opacity) {
	const auto clamped = std::clamp<float64>(opacity, 0.0, 1.0);
	if (_opacityFactor != clamped) {
		_opacityFactor = clamped;
		update();
	}
}

void CaelestiaBarWidget::setBarTransition(float64 progress) {
	const auto clamped = std::clamp<float64>(progress, 0.0, 1.0);
	if (_barTransition != clamped) {
		_barTransition = clamped;
		update();
	}
}

void CaelestiaBarWidget::setSearchExpanded(bool expanded) {
	if (_searchExpanded == expanded) {
		return;
	}
	_searchExpanded = expanded;
	const auto goal = expanded ? 1.0 : 0.0;
	[[maybe_unused]] const auto layout = computeLayout(true);
	ensureTicker();
	if (anim::Disabled() || !isVisible()) {
		_searchAnim.stop();
		_searchProg = goal;
		_searchLayoutProg = goal;
		_searchStart = goal;
		_searchTarget = goal;
		if (_callbacks.onSearchAnimStep) {
			_callbacks.onSearchAnimStep();
		}
		update();
		return;
	}
	_searchStart = _searchProg;
	_searchTarget = goal;
	const auto expressive = Caelestia::ThemeManager::Instance().expressiveMotion();
	const auto duration = expressive
		? kSearchMorphExpressiveDurationMs
		: kSearchMorphDurationMs;
	const auto weak = QPointer<CaelestiaBarWidget>(this);
	_searchAnim.init([weak, expressive, duration](crl::time now) {
		if (!weak) {
			return false;
		}
		const auto dt = std::clamp<float64>(
			float64(std::max<crl::time>(0, now - weak->_searchAnim.started()))
				/ float64(duration),
			0.0,
			1.0);
		const auto delta = weak->_searchTarget - weak->_searchStart;
		float64 rawVal = weak->_searchTarget;
		if (dt < 1.0) {
			if (expressive) {
				if (delta > 0.0) {
					// Subtle tactile jelly overshoot on expansion.
					const auto back = anim::easeOutBack(delta, dt);
					const auto spatial = anim::expressiveSpatial(delta, dt);
					rawVal = weak->_searchStart + (0.45 * back + 0.55 * spatial);
				} else {
					rawVal = weak->_searchStart + anim::expressiveSpatial(delta, dt);
				}
			} else {
				rawVal = weak->_searchStart + anim::easeOutCubic(delta, dt);
			}
		}
		weak->_searchLayoutProg = std::clamp<float64>(rawVal, 0.0, expressive ? 1.04 : 1.0);
		weak->_searchProg = std::clamp<float64>(rawVal, 0.0, 1.0);
		[[maybe_unused]] const auto l = weak->computeLayout(true);
		weak->ensureTicker();
		if (weak->_callbacks.onSearchAnimStep) {
			weak->_callbacks.onSearchAnimStep();
		}
		weak->update();
		return (dt < 1.0);
	});
	_searchAnim.start();
	if (expanded) {
		Ui::Tooltip::Hide();
		_hoveredSlot = -1;
		_pressedSlot = -1;
	}
}

void CaelestiaBarWidget::scrollItemIntoView(int idx) {
	if (!_config.scrollMode || idx < 0 || idx >= int(_items.size())) {
		return;
	}
	const auto layout = computeLayout(false);
	if (layout.maxScroll <= 0.5 || idx >= int(layout.itemRects.size())) {
		return;
	}
	const auto cap = layout.capsuleRect;
	if (cap.width() <= 2.0) {
		return;
	}
	const auto &itemRect = layout.itemRects[idx];
	const auto pad = float64(style::ConvertScale(10));
	const auto visLeft = cap.left() + pad;
	const auto visRight = cap.right() - pad;
	auto delta = 0.0;
	if (itemRect.left() < visLeft) {
		delta = itemRect.left() - visLeft;
	} else if (itemRect.right() > visRight) {
		delta = itemRect.right() - visRight;
	}
	if (std::abs(delta) > 0.5) {
		_scrollCoasting = false;
		_scrollTarget = std::clamp<float64>(
			_scrollOffset + delta,
			0.0,
			layout.maxScroll);
	}
}

auto CaelestiaBarWidget::computeLayout(bool updateTargets) -> Layout {
	Layout out;
	const auto h = std::max(1, height());
	const auto w = std::max(h, width());
	const auto searchSize = float64(h);
	const auto barGap = float64(style::ConvertScale(8));
	const auto capsulePad = float64(style::ConvertScale(3));
	const auto itemGap = float64(style::ConvertScale(2));
	const auto compactW = float64(style::ConvertScale(34));
	const auto innerH = std::max<float64>(1.0, searchSize - 2.0 * capsulePad);
	const auto minDockW = 2.0 * capsulePad + compactW;
	const auto expressive = Caelestia::ThemeManager::Instance().expressiveMotion();
	const auto expandMax = expressive ? 1.06 : 1.0;

	auto expandedSearchW = float64(w);
	const auto hasLiveItems = ranges::any_of(_items, [](const DockItem &it) {
		return !it.removing;
	});
	if (hasLiveItems && float64(w) >= float64(style::ConvertScale(210))) {
		const auto desired = std::clamp<float64>(
			float64(w) * 0.60,
			float64(style::ConvertScale(156)),
			float64(style::ConvertScale(240)));
		expandedSearchW = std::min<float64>(
			desired,
			std::max<float64>(searchSize, float64(w) - barGap - minDockW));
	}
	const auto searchW = std::clamp<float64>(
		searchSize + (expandedSearchW - searchSize) * _searchLayoutProg,
		searchSize,
		float64(w));
	out.searchRect = QRectF(0.0, 0.0, searchW, searchSize);

	const auto dockStartX = searchW + barGap;
	const auto rightKeep = _searchExpanded ? 0.0 : _rightReserved;
	const auto dockAvailW = std::max<float64>(
		0.0,
		float64(width()) - rightKeep - dockStartX);

	const auto n = int(_items.size());
	std::vector<int> liveIndices;
	liveIndices.reserve(n);
	std::vector<int> activeOrder;
	for (auto i = 0; i < n; ++i) {
		if (_items[i].removing) {
			continue;
		}
		liveIndices.push_back(i);
		if (_items[i].active) {
			activeOrder.push_back(i);
		}
	}
	std::sort(activeOrder.begin(), activeOrder.end(), [&](int a, int b) {
		if (_items[a].lastActivatedSeq != _items[b].lastActivatedSeq) {
			return _items[a].lastActivatedSeq > _items[b].lastActivatedSeq;
		}
		return a < b;
	});

	const auto searchQuiet = !_searchExpanded && _searchProg < 0.15;
	std::vector<bool> expandAllowed(n, false);
	std::vector<bool> itemVisible(n, false);

	if (_config.scrollMode) {
		// Scrollable / swipeable bar mode: no truncation dots, all live items lay out horizontally.
		out.overflowNeeded = false;
		if (liveIndices.empty() || dockAvailW < minDockW) {
			out.visibleCount = 0;
		} else {
			out.visibleCount = int(liveIndices.size());
			for (const auto idx : liveIndices) {
				itemVisible[idx] = true;
				if (searchQuiet) {
					if (_config.showFolderTitles && _items[idx].isFolder) {
						expandAllowed[idx] = true;
					} else if (_items[idx].active) {
						expandAllowed[idx] = true;
					}
				}
			}
		}
	} else {
		auto primaryIdx = -1;
		if (searchQuiet && !activeOrder.empty()) {
			const auto cand = activeOrder[0];
			if ((2.0 * capsulePad + _items[cand].expandedW) <= dockAvailW + 0.5) {
				primaryIdx = cand;
			}
		}
		const auto baseItemW = [&](int idx) {
			if (idx == primaryIdx) {
				return _items[idx].expandedW;
			}
			if (searchQuiet && _config.showFolderTitles && _items[idx].isFolder) {
				return _items[idx].expandedW;
			}
			return compactW;
		};

		auto usedBaseW = 2.0 * capsulePad;
		const auto liveCount = int(liveIndices.size());
		if (liveCount == 0 || dockAvailW < minDockW) {
			out.visibleCount = 0;
			out.overflowNeeded = false;
		} else {
			auto baseAllW = 2.0 * capsulePad;
			for (auto li = 0; li < liveCount; ++li) {
				baseAllW += baseItemW(liveIndices[li]) + (li > 0 ? itemGap : 0.0);
			}
			if (baseAllW <= dockAvailW + 0.5) {
				out.visibleCount = liveCount;
				out.overflowNeeded = false;
				usedBaseW = baseAllW;
			} else {
				out.overflowNeeded = true;
				auto usedW = 2.0 * capsulePad + compactW;
				auto k = 0;
				for (; k < liveCount; ++k) {
					const auto addW = baseItemW(liveIndices[k]) + itemGap;
					if (usedW + addW <= dockAvailW + 0.5) {
						usedW += addW;
					} else {
						break;
					}
				}
				out.visibleCount = k;
				usedBaseW = usedW;
			}
		}

		for (auto li = 0; li < out.visibleCount; ++li) {
			const auto idx = liveIndices[li];
			itemVisible[idx] = true;
			if (searchQuiet && _config.showFolderTitles && _items[idx].isFolder) {
				expandAllowed[idx] = true;
			}
		}
		if (primaryIdx >= 0 && itemVisible[primaryIdx]) {
			expandAllowed[primaryIdx] = true;
		}
		if (searchQuiet && out.visibleCount > 0) {
			auto freeW = std::max<float64>(0.0, dockAvailW - usedBaseW);
			for (const auto idx : activeOrder) {
				if (idx == primaryIdx || !itemVisible[idx] || expandAllowed[idx]) {
					continue;
				}
				const auto extraW = std::max<float64>(
					0.0,
					_items[idx].expandedW - compactW);
				if (extraW <= freeW + 0.5) {
					expandAllowed[idx] = true;
					freeW -= extraW;
				}
			}
		}
		for (auto li = out.visibleCount; li < liveCount; ++li) {
			if (_items[liveIndices[li]].active) {
				out.anyOverflowActive = true;
				break;
			}
		}
	}

	if (updateTargets) {
		const auto ovGoal = out.overflowNeeded ? 1.0 : 0.0;
		_overflowTarget = ovGoal;
		for (auto i = 0; i < n; ++i) {
			const auto visGoal = (!_items[i].removing && itemVisible[i]) ? 1.0 : 0.0;
			_items[i].visTarget = visGoal;
			_items[i].activeTarget = (!_items[i].removing && _items[i].active) ? 1.0 : 0.0;
			_items[i].expandTarget = (!_items[i].removing && expandAllowed[i]) ? 1.0 : 0.0;
			if (!_items[i].initialized) {
				_items[i].visProg = visGoal;
				_items[i].activeProg = _items[i].activeTarget;
				_items[i].expandProg = _items[i].expandTarget;
				_items[i].initialized = true;
			}
		}
		if (_overflowProg == 0.0 && _overflowVel == 0.0 && width() <= 0) {
			_overflowProg = ovGoal;
		}
	}

	out.itemRects.resize(n);
	const auto scrollShift = _config.scrollMode ? _scrollOffset : 0.0;
	auto curX = dockStartX + capsulePad - scrollShift;
	auto contentCurX = capsulePad;
	auto hasAny = false;
	auto prevVis = 0.0;
	for (auto i = 0; i < n; ++i) {
		const auto vis = std::clamp<float64>(_items[i].visProg, 0.0, 1.0);
		if (vis <= 0.005) {
			continue;
		}
		if (hasAny) {
			const auto gap = itemGap * std::min(prevVis, vis);
			curX += gap;
			contentCurX += gap;
		}
		const auto expandT = std::clamp<float64>(_items[i].expandProg, 0.0, expandMax);
		const auto fullItemW = std::max<float64>(
			compactW,
			compactW + (_items[i].expandedW - compactW) * expandT);
		const auto curW = fullItemW * vis;
		out.itemRects[i] = QRectF(curX, capsulePad, curW, innerH);
		curX += curW;
		contentCurX += curW;
		hasAny = true;
		prevVis = vis;
	}

	const auto ovVis = _config.scrollMode
		? 0.0
		: std::clamp<float64>(_overflowProg, 0.0, 1.0);
	if (ovVis > 0.005) {
		if (hasAny) {
			const auto gap = itemGap * std::min(prevVis, ovVis);
			curX += gap;
			contentCurX += gap;
		}
		const auto ovW = compactW * ovVis;
		out.overflowRect = QRectF(curX, capsulePad, ovW, innerH);
		curX += ovW;
		contentCurX += ovW;
		hasAny = true;
	}

	if (hasAny) {
		out.contentWidth = contentCurX + capsulePad;
		const auto capW = std::min<float64>(
			dockAvailW,
			std::max<float64>(0.0, out.contentWidth));
		out.capsuleRect = QRectF(dockStartX, 0.0, capW, searchSize);
		if (_config.scrollMode) {
			out.maxScroll = std::max<float64>(0.0, out.contentWidth - capW);
		}
	}
	return out;
}

void CaelestiaBarWidget::stepSprings(crl::time now) {
	const auto dtSec = (_lastTickMs == 0)
		? 0.008
		: std::clamp<float64>(
			float64(std::max<crl::time>(0, now - _lastTickMs)) / 1000.0,
			0.0,
			0.05);
	_lastTickMs = now;

	const auto expressive = Caelestia::ThemeManager::Instance().expressiveMotion();
	const auto itemStiffness = expressive ? 380.0 : 360.0;
	const auto itemDamping = expressive ? 23.5 : 38.0;
	const auto itemClampMax = expressive ? 1.06 : 1.0;

	const auto stepSpring = [&](
			float64 &val,
			float64 &vel,
			float64 goal,
			float64 stiffness,
			float64 damping,
			float64 epsPos = 0.002,
			float64 epsVel = 0.02) -> bool {
		if (val == goal && vel == 0.0) {
			return false;
		}
		if (anim::Disabled()) {
			val = goal;
			vel = 0.0;
			return true;
		}
		const auto steps = std::max(1, int(std::ceil(dtSec / 0.008)));
		const auto h = dtSec / float64(steps);
		for (auto s = 0; s < steps; ++s) {
			const auto accel = stiffness * (goal - val) - damping * vel;
			vel += accel * h;
			val += vel * h;
		}
		if (std::abs(goal - val) < epsPos && std::abs(vel) < epsVel) {
			val = goal;
			vel = 0.0;
		}
		return true;
	};

	stepSpring(_rightReserved, _rightReservedVel, _rightReservedTarget, 340.0, 34.0, 0.35, 1.5);
	if (_rightReserved < 0.0) {
		_rightReserved = 0.0;
	}

	const auto searchHoverGoal = (_hoveredSlot == -2 && !_searchExpanded) ? 1.0 : 0.0;
	const auto searchPressGoal = (_pressedSlot == -2 && !_searchExpanded) ? 1.0 : 0.0;
	stepSpring(_searchHoverT, _searchHoverVel, searchHoverGoal, 420.0, expressive ? 28.0 : 38.0);
	stepSpring(_searchPressT, _searchPressVel, searchPressGoal, 480.0, expressive ? 30.0 : 40.0);

	for (auto &item : _items) {
		stepSpring(item.visProg, item.visVel, item.visTarget, itemStiffness, itemDamping);
		item.visProg = std::clamp<float64>(item.visProg, 0.0, itemClampMax);
		stepSpring(item.activeProg, item.activeVel, item.activeTarget, 340.0, expressive ? 25.0 : 36.0);
		item.activeProg = std::clamp<float64>(item.activeProg, 0.0, itemClampMax);
		stepSpring(item.expandProg, item.expandVel, item.expandTarget, itemStiffness, itemDamping);
		item.expandProg = std::clamp<float64>(item.expandProg, 0.0, itemClampMax);
	}
	stepSpring(_overflowProg, _overflowVel, _overflowTarget, 340.0, expressive ? 26.0 : 36.0);
	_overflowProg = std::clamp<float64>(_overflowProg, 0.0, itemClampMax);

	// Garbage-collect items that finished animating out.
	auto removedAny = false;
	for (auto it = _items.begin(); it != _items.end();) {
		if (it->removing && it->visProg <= 0.005 && std::abs(it->visVel) < 0.02) {
			it = _items.erase(it);
			removedAny = true;
		} else {
			++it;
		}
	}
	if (removedAny) {
		if (_hoveredSlot >= int(_items.size()) && _hoveredSlot != 100) {
			_hoveredSlot = -1;
		}
		if (_pressedSlot >= int(_items.size()) && _pressedSlot != 100) {
			_pressedSlot = -1;
		}
	}

	// Scrollable bar physics (inertia + rubber-band spring back + smooth wheel target)
	if (_config.scrollMode && !_dragActive) {
		const auto preLayout = computeLayout(false);
		const auto maxScroll = preLayout.maxScroll;
		if (_scrollCoasting) {
			if (anim::Disabled()) {
				_scrollOffset = std::clamp<float64>(_scrollOffset, 0.0, maxScroll);
				_scrollTarget = _scrollOffset;
				_scrollVel = 0.0;
				_scrollCoasting = false;
			} else if (_scrollOffset < 0.0 || _scrollOffset > maxScroll) {
				const auto bound = std::clamp<float64>(_scrollOffset, 0.0, maxScroll);
				stepSpring(_scrollOffset, _scrollVel, bound, 380.0, 32.0, 0.35, 4.0);
				if (_scrollOffset == bound && _scrollVel == 0.0) {
					_scrollTarget = bound;
					_scrollCoasting = false;
				}
			} else {
				_scrollOffset += _scrollVel * dtSec;
				_scrollVel *= std::exp(-dtSec * 6.5);
				if (_scrollOffset < 0.0 || _scrollOffset > maxScroll) {
					_scrollVel *= 0.45;
				}
				if (std::abs(_scrollVel) < 8.0
					&& _scrollOffset >= 0.0
					&& _scrollOffset <= maxScroll) {
					_scrollVel = 0.0;
					_scrollTarget = _scrollOffset;
					_scrollCoasting = false;
				}
			}
		} else {
			_scrollTarget = std::clamp<float64>(_scrollTarget, 0.0, maxScroll);
			stepSpring(
				_scrollOffset,
				_scrollVel,
				_scrollTarget,
				expressive ? 300.0 : 340.0,
				expressive ? 29.0 : 37.0,
				0.35,
				2.0);
		}
	}

	const auto layout = computeLayout(false);

	// Gliding hover pill inside dock
	QRectF hoverTargetRect;
	auto hasHoverRect = false;
	if (!_dragActive && layout.capsuleRect.width() > 2.0) {
		if (_hoveredSlot >= 0
			&& _hoveredSlot < int(layout.itemRects.size())
			&& !_items[_hoveredSlot].removing
			&& layout.itemRects[_hoveredSlot].width() > 1.0) {
			hoverTargetRect = layout.itemRects[_hoveredSlot];
			hasHoverRect = true;
		} else if (_hoveredSlot == 100 && layout.overflowRect.width() > 1.0) {
			hoverTargetRect = layout.overflowRect;
			hasHoverRect = true;
		}
	}
	if (hasHoverRect) {
		if (!_hoverInit || _hoverOpacity < 0.02) {
			_hoverX = hoverTargetRect.x();
			_hoverW = hoverTargetRect.width();
			_hoverVelX = 0.0;
			_hoverVelW = 0.0;
			_hoverInit = true;
		} else {
			const auto hoverStiff = expressive ? 420.0 : 380.0;
			const auto hoverDamp = expressive ? 26.0 : 36.0;
			stepSpring(_hoverX, _hoverVelX, hoverTargetRect.x(), hoverStiff, hoverDamp);
			stepSpring(_hoverW, _hoverVelW, hoverTargetRect.width(), hoverStiff, hoverDamp);
		}
		if (anim::Disabled()) {
			_hoverOpacity = 1.0;
		} else {
			_hoverOpacity += (1.0 - _hoverOpacity)
				* (1.0 - std::exp(-dtSec * 24.0));
			if (std::abs(1.0 - _hoverOpacity) < 0.005) {
				_hoverOpacity = 1.0;
			}
		}
	} else {
		if (anim::Disabled()) {
			_hoverOpacity = 0.0;
		} else {
			_hoverOpacity += (0.0 - _hoverOpacity)
				* (1.0 - std::exp(-dtSec * 14.0));
			if (_hoverOpacity < 0.005) {
				_hoverOpacity = 0.0;
			}
		}
	}
}

void CaelestiaBarWidget::ensureTicker() {
	const auto needsTick = [&]() {
		if (anim::Disabled()) {
			return false;
		}
		if (_rightReserved != _rightReservedTarget || _rightReservedVel != 0.0) {
			return true;
		}
		if (_config.scrollMode
			&& !_dragActive
			&& (_scrollCoasting
				|| std::abs(_scrollOffset - _scrollTarget) > 0.35
				|| std::abs(_scrollVel) > 0.5)) {
			return true;
		}
		if (_searchHoverT != ((_hoveredSlot == -2 && !_searchExpanded) ? 1.0 : 0.0)
			|| _searchHoverVel != 0.0
			|| _searchPressT != ((_pressedSlot == -2 && !_searchExpanded) ? 1.0 : 0.0)
			|| _searchPressVel != 0.0) {
			return true;
		}
		if (_overflowProg != _overflowTarget || _overflowVel != 0.0) {
			return true;
		}
		for (const auto &item : _items) {
			if (item.removing
				|| item.visProg != item.visTarget
				|| item.visVel != 0.0
				|| item.activeProg != item.activeTarget
				|| item.activeVel != 0.0
				|| item.expandProg != item.expandTarget
				|| item.expandVel != 0.0) {
				return true;
			}
		}
		if (_hoverVelX != 0.0
			|| _hoverVelW != 0.0
			|| (_hoverOpacity > 0.0 && _hoverOpacity < 1.0)) {
			return true;
		}
		return false;
	};
	if (!needsTick()) {
		return;
	}
	if (!_uiTicker.animating()) {
		_lastTickMs = crl::now();
		const auto weak = QPointer<CaelestiaBarWidget>(this);
		_uiTicker.init([weak](crl::time now) {
			if (!weak) {
				return false;
			}
			weak->stepSprings(now);
			weak->update();
			const auto keepGoing =
				(weak->_rightReserved != weak->_rightReservedTarget)
				|| (weak->_rightReservedVel != 0.0)
				|| (weak->_config.scrollMode
					&& !weak->_dragActive
					&& (weak->_scrollCoasting
						|| std::abs(weak->_scrollOffset - weak->_scrollTarget) > 0.35
						|| std::abs(weak->_scrollVel) > 0.5))
				|| (weak->_searchHoverVel != 0.0)
				|| (weak->_searchPressVel != 0.0)
				|| (weak->_searchHoverT > 0.0 && weak->_searchHoverT < 1.0)
				|| (weak->_searchPressT > 0.0 && weak->_searchPressT < 1.0)
				|| (weak->_overflowProg != weak->_overflowTarget)
				|| (weak->_overflowVel != 0.0)
				|| (weak->_hoverVelX != 0.0)
				|| (weak->_hoverVelW != 0.0)
				|| (weak->_hoverOpacity > 0.0 && weak->_hoverOpacity < 1.0)
				|| ranges::any_of(weak->_items, [](const DockItem &item) {
					return item.removing
						|| item.visProg != item.visTarget
						|| item.visVel != 0.0
						|| item.activeProg != item.activeTarget
						|| item.activeVel != 0.0
						|| item.expandProg != item.expandTarget
						|| item.expandVel != 0.0;
				});
			if (!keepGoing) {
				weak->_lastTickMs = 0;
			}
			return keepGoing;
		});
		_uiTicker.start();
	}
}

int CaelestiaBarWidget::hitTest(
		const QPointF &pos,
		const Layout &layout) const {
	if (_barTransition < 0.5 || _opacityFactor <= 0.05) {
		return -1;
	}
	if (layout.searchRect.contains(pos)) {
		return -2;
	}
	if (!layout.capsuleRect.contains(pos)) {
		return -1;
	}
	if (!_config.scrollMode
		&& layout.overflowRect.width() > 4.0
		&& layout.overflowRect.contains(pos)) {
		return 100;
	}
	for (auto i = 0; i < int(layout.itemRects.size()); ++i) {
		if (!_items[i].removing
			&& _items[i].visProg > 0.5
			&& layout.itemRects[i].contains(pos)) {
			return i;
		}
	}
	return -1;
}

void CaelestiaBarWidget::paintEvent(QPaintEvent *e) {
	if (_opacityFactor <= 0.005 || width() <= 0 || height() <= 0) {
		return;
	}
	const auto &theme = Caelestia::ThemeManager::Instance();
	const auto layout = computeLayout(false);
	const auto now = crl::now();

	auto p = QPainter(this);
	PainterHighQualityEnabler hq(p);

	// 0. Crossfade standard Telegram search pill during Caelestia Bar enable/disable transition.
	if (_barTransition < 0.995) {
		const auto stdAlpha = std::clamp<float64>(1.0 - _barTransition, 0.0, 1.0);
		if (stdAlpha > 0.005) {
			p.save();
			const auto fullRect = QRectF(0.0, 0.0, float64(width()), float64(height()));
			const auto center = fullRect.center();
			const auto stdScale = 0.94 + 0.06 * stdAlpha;
			const auto stdSlideY = -style::ConvertScaleExact(3.5) * _barTransition;
			p.translate(center.x(), center.y() + stdSlideY);
			p.scale(stdScale, stdScale);
			p.translate(-center.x(), -center.y());
			p.setOpacity(_opacityFactor * stdAlpha);

			const auto radius = fullRect.height() / 2.0;
			p.setPen(Qt::NoPen);
			p.setBrush(theme.surfaceContainerHighColor());
			p.drawRoundedRect(fullRect, radius, radius);

			const auto &fieldSt = st::dialogsFilter;
			const auto textMargins = fieldSt.textMargins + fieldSt.placeholderMargins;
			const auto textRect = fullRect.marginsRemoved(QMarginsF(
				textMargins.left(),
				textMargins.top(),
				textMargins.right(),
				textMargins.bottom()));
			if (textRect.width() > 4.0) {
				p.setFont(fieldSt.placeholderFont);
				p.setPen(st::windowSubTextFg->c);
				const auto placeholder = fieldSt.placeholderFont->elided(
					tr::lng_dlg_filter(tr::now),
					int(textRect.width()));
				p.drawText(
					QRectF(textRect.left(), fullRect.top(), textRect.width(), fullRect.height()),
					Qt::AlignLeft | Qt::AlignVCenter,
					placeholder);
			}
			p.restore();
		}
	}

	const auto barAlpha = _opacityFactor * _barTransition;
	if (barAlpha <= 0.005) {
		return;
	}

	p.save();
	if (_barTransition < 0.999) {
		const auto fullCenter = QPointF(width() / 2.0, height() / 2.0);
		const auto barScale = 0.92 + 0.08 * _barTransition;
		const auto barSlideY = style::ConvertScaleExact(3.5) * (1.0 - _barTransition);
		p.translate(fullCenter.x(), fullCenter.y() + barSlideY);
		p.scale(barScale, barScale);
		p.translate(-fullCenter.x(), -fullCenter.y());
	}
	p.setOpacity(barAlpha);

	// 1. Morphing Action Dock Capsule (stays visible beside expanded search!)
	const auto capsulePad = float64(style::ConvertScale(3));
	const auto compactW = float64(style::ConvertScale(34));
	const auto minDockW = 2.0 * capsulePad + compactW;
	const auto dockAlpha = (layout.capsuleRect.width() < minDockW)
		? std::clamp<float64>(layout.capsuleRect.width() / std::max(1.0, minDockW), 0.0, 1.0)
		: 1.0;
	if (dockAlpha > 0.005 && layout.capsuleRect.width() > 2.0) {
		p.save();
		p.setOpacity(barAlpha * dockAlpha);

		const auto capRadius = layout.capsuleRect.height() / 2.0;
		QPainterPath capPath;
		capPath.addRoundedRect(layout.capsuleRect, capRadius, capRadius);
		const auto capBg = theme.surfaceContainerHighColor();
		p.setPen(Qt::NoPen);
		p.setBrush(capBg);
		p.drawPath(capPath);

		p.save();
		p.setClipPath(capPath, Qt::IntersectClip);

		const auto innerH = std::max<float64>(
			1.0,
			layout.capsuleRect.height() - 2.0 * capsulePad);
		const auto innerR = innerH / 2.0;

		// Gliding hover pill (clean MD3E tonal pill, no harsh border)
		if (_hoverOpacity > 0.005 && _hoverW > 2.0) {
			const auto hoverRect = QRectF(_hoverX, capsulePad, _hoverW, innerH);
			auto hoverFill = theme.surfaceContainerHighestColor();
			hoverFill.setAlphaF(std::clamp<qreal>(0.92 * _hoverOpacity, 0.0, 1.0));
			p.setPen(Qt::NoPen);
			p.setBrush(hoverFill);
			p.drawRoundedRect(hoverRect, innerR, innerR);
		}

		// Dock items (each active item paints its own primaryContainer pill)
		const auto font = labelFont();
		p.setFont(font);
		const auto metrics = QFontMetricsF(font);
		const auto folderIconVisualW = float64(style::ConvertScale(26));
		for (auto i = 0; i < int(_items.size()); ++i) {
			const auto &item = _items[i];
			const auto vis = std::clamp<float64>(item.visProg, 0.0, 1.0);
			const auto &rect = layout.itemRects[i];
			if (vis <= 0.01 || rect.width() <= 1.0) {
				continue;
			}
			if (rect.right() < layout.capsuleRect.left() - 2.0
				|| rect.left() > layout.capsuleRect.right() + 2.0) {
				continue;
			}
			p.save();
			const auto itemCenter = rect.center();
			const auto itemScale = 0.72 + 0.28 * vis;
			p.translate(itemCenter);
			p.scale(itemScale, itemScale);
			p.translate(-itemCenter);
			p.setOpacity(barAlpha * dockAlpha * vis);

			const auto activeT = std::clamp<float64>(item.activeProg, 0.0, 1.0);
			const auto expandT = std::clamp<float64>(item.expandProg, 0.0, 1.0);
			if (activeT > 0.005) {
				auto pillFill = theme.primaryContainerColor();
				pillFill.setAlphaF(std::clamp<qreal>(activeT, 0.0, 1.0));
				p.setPen(Qt::NoPen);
				p.setBrush(pillFill);
				p.drawRoundedRect(rect, innerR, innerR);
			}

			const auto restIconColor = (_hoveredSlot == i && !_dragActive)
				? st::windowFg->c
				: st::windowSubTextFg->c;
			const auto fgColor = anim::color(
				restIconColor,
				theme.onPrimaryContainerColor(),
				activeT);

			const auto *paintIcon = (item.active && item.activeIcon)
				? item.activeIcon
				: item.icon;
			if (paintIcon) {
				const auto rawW = float64(paintIcon->width());
				const auto rawH = float64(paintIcon->height());
				const auto iconScale = item.isFolder
					? std::min<float64>(
						1.0,
						folderIconVisualW / std::max<float64>(1.0, std::max(rawW, rawH)))
					: 1.0;
				const auto iconW = rawW * iconScale;
				const auto iconH = rawH * iconScale;
				const auto compactIconX = rect.x()
					+ std::max<float64>(0.0, (rect.width() - iconW) / 2.0);
				const auto expandedIconX = rect.x() + float64(style::ConvertScale(6));
				const auto iconX = compactIconX
					+ (expandedIconX - compactIconX) * expandT;
				const auto iconY = rect.y()
					+ (rect.height() - iconH) / 2.0;

				if (iconScale < 0.999) {
					p.save();
					p.translate(iconX, iconY);
					p.scale(iconScale, iconScale);
					paintIcon->paint(p, 0, 0, paintIcon->width(), fgColor);
					p.restore();
				} else {
					paintIcon->paint(
						p,
						int(base::SafeRound(iconX)),
						int(base::SafeRound(iconY)),
						width(),
						fgColor);
				}

				if (expandT > 0.05) {
					const auto textLeft = iconX + iconW + float64(style::ConvertScale(3));
					const auto textRight = rect.right() - float64(style::ConvertScale(9));
					const auto textW = textRight - textLeft;
					if (textW > 4.0) {
						p.save();
						p.setOpacity(barAlpha * dockAlpha * vis * expandT);
						p.setPen(fgColor);
						if (item.isFolder && !item.richLabel.isEmpty()) {
							const auto textY = int(base::SafeRound(
								rect.y() + (rect.height() - st::semiboldTextStyle.font->height) / 2.0));
							item.richLabel.draw(p, Ui::Text::PaintContext{
								.position = QPoint(int(base::SafeRound(textLeft)), textY),
								.outerWidth = width(),
								.availableWidth = std::max(1, int(std::ceil(textW))),
								.now = now,
								.elisionLines = 1,
							});
						} else {
							p.setFont(font);
							const auto elided = metrics.elidedText(
								item.label,
								Qt::ElideRight,
								textW);
							p.drawText(
								QRectF(textLeft, rect.y(), textW, rect.height()),
								Qt::AlignLeft | Qt::AlignVCenter,
								elided);
						}
						p.restore();
					}
				}
			}
			p.restore();
		}

		// Soft left/right edge fade masks when scrollable bar is scrolled.
		if (_config.scrollMode && layout.maxScroll > 0.5) {
			const auto fadeW = std::min<float64>(
				layout.capsuleRect.width() * 0.24,
				style::ConvertScaleExact(24.0));
			const auto leftAlpha = std::clamp<float64>(
				_scrollOffset / style::ConvertScaleExact(14.0),
				0.0,
				1.0);
			const auto rightAlpha = std::clamp<float64>(
				(layout.maxScroll - _scrollOffset) / style::ConvertScaleExact(14.0),
				0.0,
				1.0);
			if (leftAlpha > 0.01 && fadeW > 1.0) {
				auto solid = capBg;
				solid.setAlphaF(leftAlpha);
				auto clear = capBg;
				clear.setAlphaF(0.0);
				const auto fadeRect = QRectF(
					layout.capsuleRect.left(),
					layout.capsuleRect.top(),
					fadeW,
					layout.capsuleRect.height());
				QLinearGradient grad(fadeRect.left(), 0.0, fadeRect.right(), 0.0);
				grad.setColorAt(0.0, solid);
				grad.setColorAt(1.0, clear);
				p.setPen(Qt::NoPen);
				p.setBrush(grad);
				p.drawRect(fadeRect);
			}
			if (rightAlpha > 0.01 && fadeW > 1.0) {
				auto solid = capBg;
				solid.setAlphaF(rightAlpha);
				auto clear = capBg;
				clear.setAlphaF(0.0);
				const auto fadeRect = QRectF(
					layout.capsuleRect.right() - fadeW,
					layout.capsuleRect.top(),
					fadeW,
					layout.capsuleRect.height());
				QLinearGradient grad(fadeRect.left(), 0.0, fadeRect.right(), 0.0);
				grad.setColorAt(0.0, clear);
				grad.setColorAt(1.0, solid);
				p.setPen(Qt::NoPen);
				p.setBrush(grad);
				p.drawRect(fadeRect);
			}
		}

		// Animated overflow "⋯" button (compact mode only)
		const auto ovVis = _config.scrollMode
			? 0.0
			: std::clamp<float64>(_overflowProg, 0.0, 1.0);
		if (ovVis > 0.01 && layout.overflowRect.width() > 2.0) {
			p.save();
			const auto &ovRect = layout.overflowRect;
			const auto ovCenter = ovRect.center();
			const auto ovScale = 0.72 + 0.28 * ovVis;
			p.translate(ovCenter);
			p.scale(ovScale, ovScale);
			p.translate(-ovCenter);
			p.setOpacity(barAlpha * dockAlpha * ovVis);

			const auto dotColor = layout.anyOverflowActive
				? theme.primaryColor()
				: (_hoveredSlot == 100 ? st::windowFg->c : st::windowSubTextFg->c);
			const auto dotR = std::max<float64>(1.2, style::ConvertScaleExact(1.65));
			const auto dotStep = style::ConvertScaleExact(4.8);
			p.setPen(Qt::NoPen);
			p.setBrush(dotColor);
			for (const auto dx : { -dotStep, 0.0, dotStep }) {
				p.drawEllipse(
					QPointF(ovCenter.x() + dx, ovCenter.y()),
					dotR,
					dotR);
			}
			if (layout.anyOverflowActive) {
				const auto badgeR = style::ConvertScaleExact(2.2);
				p.setBrush(theme.primaryColor());
				p.drawEllipse(
					QPointF(
						ovRect.right() - style::ConvertScaleExact(6.0),
						ovRect.top() + style::ConvertScaleExact(6.0)),
					badgeR,
					badgeR);
			}
			p.restore();
		}

		p.restore(); // clipPath
		p.restore(); // dock scale/opacity
	}

	// 2. Expandable M3E Search Magnifier Pill (morphs into primaryContainer on expand)
	{
		p.save();
		p.setOpacity(barAlpha);
		const auto searchSize = layout.searchRect.height();
		const auto fullRadius = searchSize / 2.0;
		const auto hoverRadius = std::min<float64>(
			fullRadius,
			style::ConvertScaleExact(16.0));
		const auto pressRadius = std::min<float64>(
			hoverRadius,
			style::ConvertScaleExact(13.0));
		auto collapsedRadius = fullRadius
			+ (hoverRadius - fullRadius) * std::clamp<float64>(_searchHoverT, 0.0, 1.0);
		collapsedRadius = collapsedRadius
			+ (pressRadius - collapsedRadius) * std::clamp<float64>(_searchPressT, 0.0, 1.0);
		const auto radius = collapsedRadius
			+ (fullRadius - collapsedRadius) * _searchProg;

		const auto restFill = anim::color(
			theme.surfaceContainerHighColor(),
			theme.surfaceContainerHighestColor(),
			std::clamp<float64>(_searchHoverT, 0.0, 1.0));
		const auto fillColor = anim::color(
			restFill,
			theme.surfaceContainerHighestColor(),
			_searchProg);

		p.setPen(Qt::NoPen);
		p.setBrush(fillColor);
		p.drawRoundedRect(layout.searchRect, radius, radius);

		const auto rimAlpha = 0.35 * (1.0 - _searchProg);
		if (rimAlpha > 0.01 && Caelestia::PanelEdgeStyle() == 1) {
			auto rimColor = theme.outlineVariantColor();
			rimColor.setAlphaF(std::clamp<qreal>(rimAlpha, 0.0, 1.0));
			p.setBrush(Qt::NoBrush);
			p.setPen(QPen(rimColor, 1.0));
			p.drawRoundedRect(
				layout.searchRect.adjusted(0.5, 0.5, -0.5, -0.5),
				std::max<float64>(0.0, radius - 0.5),
				std::max<float64>(0.0, radius - 0.5));
		}

		// Crisp leading QPainter magnifier (anchored in fixed leading slot)
		const auto restIconColor = anim::color(
			st::windowSubTextFg->c,
			st::windowFg->c,
			std::clamp<float64>(_searchHoverT, 0.0, 1.0));
		const auto iconColor = anim::color(
			restIconColor,
			st::windowFg->c,
			_searchProg);
		const auto cx = searchSize * 0.455;
		const auto cy = searchSize * 0.455;
		const auto lensR = style::ConvertScaleExact(5.4);
		const auto stroke = style::ConvertScaleExact(1.85);
		const auto diag = lensR * 0.70710678;
		const auto handle = style::ConvertScaleExact(4.2) * 0.70710678;
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(iconColor, stroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		p.drawEllipse(QPointF(cx, cy), lensR, lensR);
		p.drawLine(
			QPointF(cx + diag, cy + diag),
			QPointF(cx + diag + handle, cy + diag + handle));

		p.restore();
	}
	p.restore(); // bar transition transform
}

void CaelestiaBarWidget::resizeEvent(QResizeEvent *e) {
	RpWidget::resizeEvent(e);
	const auto layout = computeLayout(true);
	if (_config.scrollMode) {
		_scrollTarget = std::clamp<float64>(_scrollTarget, 0.0, layout.maxScroll);
		_scrollOffset = std::clamp<float64>(_scrollOffset, 0.0, layout.maxScroll);
	}
	ensureTicker();
}

void CaelestiaBarWidget::wheelEvent(QWheelEvent *e) {
	if (!_config.scrollMode || _barTransition < 0.5) {
		RpWidget::wheelEvent(e);
		return;
	}
	const auto layout = computeLayout(false);
	if (layout.maxScroll <= 0.5 || !layout.capsuleRect.contains(e->position())) {
		RpWidget::wheelEvent(e);
		return;
	}
	const auto pixelDelta = e->pixelDelta();
	const auto angleDelta = e->angleDelta();
	auto step = 0.0;
	if (!pixelDelta.isNull()) {
		step = (std::abs(pixelDelta.x()) >= std::abs(pixelDelta.y()))
			? -float64(pixelDelta.x())
			: -float64(pixelDelta.y());
	} else if (!angleDelta.isNull()) {
		const auto dominant = (std::abs(angleDelta.x()) >= std::abs(angleDelta.y()))
			? float64(angleDelta.x())
			: float64(angleDelta.y());
		step = -(dominant / 120.0) * float64(style::ConvertScale(54));
	}
	if (std::abs(step) > 0.1) {
		_scrollCoasting = false;
		_scrollTarget = std::clamp<float64>(
			_scrollTarget + step,
			0.0,
			layout.maxScroll);
		if (anim::Disabled()) {
			_scrollOffset = _scrollTarget;
			_scrollVel = 0.0;
		}
		Ui::Tooltip::Hide();
		ensureTicker();
		update();
		e->accept();
		return;
	}
	RpWidget::wheelEvent(e);
}

void CaelestiaBarWidget::mouseMoveEvent(QMouseEvent *e) {
	const auto pos = e->position();
	const auto layout = computeLayout(false);
	if (_dragPossible && _config.scrollMode) {
		const auto threshold = float64(style::ConvertScale(5));
		if (!_dragActive && std::abs(pos.x() - _dragStartX) >= threshold) {
			_dragActive = true;
			_pressedSlot = -1;
			_hoveredSlot = -1;
			_scrollCoasting = false;
			_scrollVel = 0.0;
			Ui::Tooltip::Hide();
		}
		if (_dragActive) {
			const auto now = crl::now();
			const auto dx = pos.x() - _dragLastX;
			const auto dt = std::max<float64>(0.004, float64(now - _dragLastMs) / 1000.0);
			_dragLastX = pos.x();
			_dragLastMs = now;
			const auto instVel = dx / dt;
			_dragVelocity = _dragVelocity * 0.55 + instVel * 0.45;

			auto nextScroll = _scrollOffset - dx;
			if (nextScroll < 0.0) {
				nextScroll = _scrollOffset - dx * 0.32;
			} else if (nextScroll > layout.maxScroll) {
				nextScroll = _scrollOffset - dx * 0.32;
			}
			_scrollOffset = nextScroll;
			_scrollTarget = std::clamp<float64>(nextScroll, 0.0, layout.maxScroll);
			setCursor(Qt::ClosedHandCursor);
			update();
			return;
		}
	}

	const auto slot = hitTest(pos, layout);
	if (_hoveredSlot != slot) {
		_hoveredSlot = slot;
		setCursor((slot != -1) ? style::cur_pointer : style::cur_default);
		ensureTicker();
		update();
		if (slot != -1) {
			Ui::Tooltip::Show(400, this);
		} else {
			Ui::Tooltip::Hide();
		}
	}
}

void CaelestiaBarWidget::mousePressEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton || _barTransition < 0.5) {
		return;
	}
	const auto pos = e->position();
	const auto layout = computeLayout(false);
	const auto slot = hitTest(pos, layout);
	_pressedSlot = slot;
	_dragPossible = _config.scrollMode
		&& layout.maxScroll > 0.5
		&& layout.capsuleRect.contains(pos);
	_dragActive = false;
	if (_dragPossible) {
		_dragStartX = pos.x();
		_dragLastX = pos.x();
		_dragVelocity = 0.0;
		_dragLastMs = crl::now();
		_scrollCoasting = false;
		_scrollVel = 0.0;
		_scrollTarget = _scrollOffset;
	}
	Ui::Tooltip::Hide();
	ensureTicker();
	update();
}

void CaelestiaBarWidget::mouseReleaseEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton) {
		return;
	}
	const auto wasDragging = _dragActive;
	_dragPossible = false;
	_dragActive = false;

	const auto layout = computeLayout(false);
	if (wasDragging) {
		_pressedSlot = -1;
		_scrollVel = std::clamp<float64>(-_dragVelocity, -1800.0, 1800.0);
		_scrollCoasting = true;
		const auto slot = hitTest(e->position(), layout);
		_hoveredSlot = slot;
		setCursor((slot != -1) ? style::cur_pointer : style::cur_default);
		ensureTicker();
		update();
		return;
	}

	const auto slot = hitTest(e->position(), layout);
	const auto pressed = _pressedSlot;
	_pressedSlot = -1;
	ensureTicker();
	update();

	if (pressed == -1 || pressed != slot) {
		return;
	}
	if (slot == -2) {
		if (_callbacks.focusSearch) {
			_callbacks.focusSearch();
		}
	} else if (slot == 100) {
		showOverflowMenu(layout);
	} else if (slot >= 0 && slot < int(_items.size()) && !_items[slot].removing) {
		_items[slot].lastActivatedSeq = ++_activationSeq;
		if (_config.scrollMode) {
			scrollItemIntoView(slot);
		}
		if (_callbacks.executeAction) {
			_callbacks.executeAction(_items[slot].id);
		}
	}
}

void CaelestiaBarWidget::leaveEventHook(QEvent *e) {
	RpWidget::leaveEventHook(e);
	if (_dragActive) {
		return;
	}
	if (_hoveredSlot != -1 || _pressedSlot != -1) {
		_hoveredSlot = -1;
		_pressedSlot = -1;
		Ui::Tooltip::Hide();
		ensureTicker();
		update();
	}
}

void CaelestiaBarWidget::showOverflowMenu(const Layout &layout) {
	std::vector<int> liveIndices;
	for (auto i = 0; i < int(_items.size()); ++i) {
		if (!_items[i].removing) {
			liveIndices.push_back(i);
		}
	}
	if (layout.visibleCount >= int(liveIndices.size())) {
		return;
	}
	_overflowMenu = base::make_unique_q<Ui::PopupMenu>(
		this,
		st::popupMenuWithIcons);
	for (auto li = layout.visibleCount; li < int(liveIndices.size()); ++li) {
		const auto &item = _items[liveIndices[li]];
		const auto id = item.id;
		Menu::AddCheckedAction(
			_overflowMenu.get(),
			item.tooltip,
			crl::guard(this, [this, id] {
				if (_callbacks.executeAction) {
					_callbacks.executeAction(id);
				}
			}),
			item.menuIcon ? item.menuIcon : item.icon,
			item.active);
	}
	const auto anchor = QPoint(
		int(base::SafeRound(layout.overflowRect.right())),
		height() + style::ConvertScale(4));
	_overflowMenu->popup(
		Ui::PopupMenu::ConstrainToParentScreen(
			_overflowMenu.get(),
			mapToGlobal(anchor)));
}

QString CaelestiaBarWidget::tooltipText() const {
	if (_hoveredSlot == -2 && !_searchExpanded) {
		return tr::lng_dlg_filter(tr::now);
	} else if (_hoveredSlot == 100) {
		return u"Ещё..."_q;
	} else if (_hoveredSlot >= 0
		&& _hoveredSlot < int(_items.size())
		&& !_items[_hoveredSlot].removing) {
		return _items[_hoveredSlot].tooltip;
	}
	return QString();
}

QPoint CaelestiaBarWidget::tooltipPos() const {
	return QCursor::pos();
}

bool CaelestiaBarWidget::tooltipWindowActive() const {
	return isActiveWindow();
}

struct NarrowMorphState {
	float64 current = 0.0;
	float64 start = 0.0;
	float64 target = 0.0;
	bool initialized = false;
	bool grabbingFrame = false;
	Ui::Animations::Basic anim;
};

struct WidgetCaelestiaState {
	QPointer<CaelestiaBarWidget> bar;
	Fn<void()> syncSearchGeom;
	Fn<void()> syncBarExpansion;
	int barLeft = 0;
	int barTop = 0;
	int barW = 0;
	int barH = 0;
	int filterTop = 0;
	bool barShown = false;
	float64 barVisProg = 1.0;
	float64 barVisStart = 1.0;
	float64 barVisTarget = 1.0;
	bool barVisInitialized = false;
	Ui::Animations::Basic barVisAnim;
	NarrowMorphState narrowMorph;
};

[[nodiscard]] base::flat_map<const Widget*, WidgetCaelestiaState> &sWidgetStates() {
	static base::flat_map<const Widget*, WidgetCaelestiaState> map;
	return map;
}

[[nodiscard]] bool UseCaelestiaBarForFolder(not_null<const Widget*> widget) {
	const auto it = sWidgetStates().find(widget.get());
	return (it != sWidgetStates().end())
		&& it->second.bar
		&& it->second.bar->barEnabled();
}

void RaiseCardOverlay(not_null<QWidget*> widget) {
	if (const auto overlay = widget->findChild<QWidget*>(
			u"caelestia_card_overlay"_q,
			Qt::FindDirectChildrenOnly)) {
		overlay->raise();
	}
}

void ResetNarrowMorph(not_null<const Widget*> widget) {
	if (const auto it = sWidgetStates().find(widget.get());
		it != sWidgetStates().end()) {
		auto &nm = it->second.narrowMorph;
		nm.anim.stop();
		nm.initialized = false;
	}
}

void SyncNarrowMorph(
		not_null<const Widget*> widget,
		not_null<InnerWidget*> inner,
		float64 continuousMorph,
		bool direct = false) {
	auto &st = sWidgetStates()[widget.get()];
	auto &nm = st.narrowMorph;
	if (nm.grabbingFrame) {
		return;
	}
	const auto goal = std::clamp<float64>(continuousMorph, 0.0, 1.0);
	if (!nm.initialized) {
		nm.initialized = true;
		nm.current = goal;
		nm.start = goal;
		nm.target = goal;
		inner->setProperty("caelestia_narrow_morph", goal);
		return;
	}
	const auto sweeping = direct || (goal > 0.001 && goal < 0.999);
	if (sweeping || std::abs(nm.current - goal) < 0.35) {
		nm.anim.stop();
		nm.current = goal;
		nm.start = goal;
		nm.target = goal;
		inner->setProperty("caelestia_narrow_morph", goal);
		inner->update();
		return;
	}
	if (nm.target == goal) {
		return;
	}
	nm.start = nm.current;
	nm.target = goal;
	if (!anim::ExpressiveEnabled() || anim::Disabled()) {
		nm.anim.stop();
		nm.current = goal;
		inner->setProperty("caelestia_narrow_morph", goal);
		inner->update();
		return;
	}
	const auto weakInner = QPointer<QWidget>(inner.get());
	const auto key = widget.get();
	nm.anim.init([weakInner, key](crl::time now) {
		const auto it = sWidgetStates().find(key);
		if (!weakInner || it == sWidgetStates().end()) {
			return false;
		}
		auto &nm = it->second.narrowMorph;
		const auto dt = std::clamp<float64>(
			float64(std::max<crl::time>(0, now - nm.anim.started()))
				/ float64(kNarrowMorphDurationMs),
			0.0,
			1.0);
		const auto val = (dt >= 1.0)
			? nm.target
			: (nm.start + anim::expressiveSpatial(nm.target - nm.start, dt));
		nm.current = std::clamp<float64>(val, 0.0, 1.0);
		weakInner->setProperty("caelestia_narrow_morph", nm.current);
		weakInner->update();
		return (dt < 1.0);
	});
	nm.anim.start();
}

} // namespace

const char kOptionForumHideChatsList[] = "forum-hide-chats-list";

Widget::Widget(
	QWidget *parent,
	not_null<Window::SessionController*> controller,
	Layout layout)
: Window::AbstractSectionWidget(parent, controller, nullptr)
, _api(&controller->session().mtp())
, _chooseByDragTimer([=] { _inner->chooseRow(); })
, _layout(layout)
, _narrowWidth(st::defaultDialogRow.padding.left()
	+ st::defaultDialogRow.photoSize
	+ st::defaultDialogRow.padding.left())
, _searchControls(this)
, _mainMenu({
	.toggle = object_ptr<Ui::IconButton>(
		_searchControls,
		st::dialogsMenuToggle),
	.under = object_ptr<MenuUnderButton>(_searchControls),
})
, _searchForNarrowLayout(_searchControls, st::dialogsSearchForNarrowFilters)
, _search(_searchControls, st::dialogsFilter, tr::lng_dlg_filter())
, _chooseFromUser(
	_searchControls,
	object_ptr<Ui::IconButton>(this, st::dialogsSearchFrom))
, _jumpToDate(
	_searchControls,
	object_ptr<Ui::IconButton>(this, st::dialogsCalendar))
, _cancelSearch(_searchControls, st::dialogsCancelSearch)
, _lockUnlock(
	_searchControls,
	object_ptr<Ui::IconButton>(this, st::dialogsLock))
, _addStory(
	_searchControls,
	object_ptr<Ui::IconButton>(this, st::dialogsAddStory))
, _chatsFilterForTopBarSuggestion(controller->activeChatsFilterCurrent())
, _scroll(this)
, _scrollToTop(_scroll, st::dialogsToUp)
, _stories((_layout != Layout::Child)
	? std::make_unique<Stories::List>(
		this,
		st::dialogsStoriesList,
		_storiesContents.events() | rpl::flatten_latest())
	: nullptr)
, _searchTimer([=] { search(); })
, _peerSearch(&controller->session(), Api::PeerSearch::Type::WithSponsored)
, _singleMessageSearch(&controller->session()) {
	if (_layout != Layout::Child) {
		setAttribute(
			Qt::WA_OpaquePaintEvent,
			!Caelestia::ThemeManager::Instance().floatingPanels());
		Caelestia::ThemeManager::Instance().layoutChanges(
		) | rpl::on_next([=] {
			setAttribute(
				Qt::WA_OpaquePaintEvent,
				!Caelestia::ThemeManager::Instance().floatingPanels());
			update();
		}, lifetime());
		Caelestia::AttachCardOverlay(this, 28);
	}

	const auto makeChildListShown = [](PeerId peerId, float64 shown) {
		return InnerWidget::ChildListShown{ peerId, shown };
	};
	using OverscrollType = Ui::ElasticScroll::OverscrollType;
	_scroll->setOverscrollTypes(
		_stories ? OverscrollType::Virtual : OverscrollType::Real,
		OverscrollType::Real);
	_scroll->setOverscrollPullDistances(st::dialogsStoriesFull.height, 0);
	_innerList = _scroll->setOwnedWidget(
		object_ptr<Ui::VerticalLayout>(this));
	_inner = _innerList->add(object_ptr<InnerWidget>(
		_innerList,
		controller,
		rpl::combine(
			_childListPeerId.value(),
			_childListShown.value(),
			makeChildListShown)));
	_inner->setupSelection(
		this,
		_searchControls,
		[=] {
			if (_inner->selecting()) {
				setInnerFocus(true);
			}
			updateForceDisplayWide();
		});
	controller->activeChatsFilter(
	) | rpl::on_next([=](FilterId id) {
		switchToChatsFilter(id);
	}, lifetime());
	rpl::combine(
		_scroll->heightValue(),
		_topBarSuggestionHeightChanged.events_starting_with(0)
	) | rpl::on_next([=](int height, int topBarHeight) {
		_innerList->setMinimumHeight(height);
		_inner->setMinimumHeight(height - topBarHeight);
		_inner->refresh();
	}, _innerList->lifetime());
	_scroll->widthValue() | rpl::on_next([=](int width) {
		_innerList->resizeToWidth(width);
	}, _innerList->lifetime());
	if (_layout == Layout::Main) {
		SetupLoadingSkeleton(
			_scroll,
			_inner,
			&session(),
			rpl::merge(
				_search->changes() | rpl::filter([=] {
					return !_search->getLastText().isEmpty();
				}) | rpl::to_empty,
				_openedFolderOrForum.value() | rpl::filter([](bool open) {
					return open;
				}) | rpl::to_empty));
	}
	_scrollToTop->raise();
	_lockUnlock->toggle(false, anim::type::instant);
	_addStory->toggle(false, anim::type::instant);

	_inner->updated(
	) | rpl::on_next([=] {
		listScrollUpdated();
	}, lifetime());

	rpl::combine(
		session().api().dialogsLoadMayBlockByDate(),
		session().api().dialogsLoadBlockedByDate()
	) | rpl::on_next([=](bool mayBlock, bool isBlocked) {
		refreshLoadMoreButton(mayBlock, isBlocked);
	}, lifetime());

	session().changes().historyUpdates(
		Data::HistoryUpdate::Flag::MessageSent
	) | rpl::filter([=](const Data::HistoryUpdate &update) {
		if (_openedForum) {
			return (update.history == _openedForum->history());
		} else if (_openedFolder) {
			return (update.history->folder() == _openedFolder)
				&& !update.history->isPinnedDialog(FilterId());
		} else {
			return !update.history->folder()
				&& !update.history->isPinnedDialog(
					controller->activeChatsFilterCurrent());
		}
	}) | rpl::on_next([=](const Data::HistoryUpdate &update) {
		jumpToTop(true);
	}, lifetime());

	_inner->scrollByDeltaRequests(
	) | rpl::on_next([=](int delta) {
		if (_scroll) {
			_scroll->scrollToY(_scroll->scrollTop() + delta);
		}
	}, lifetime());

	_inner->mustScrollTo(
	) | rpl::on_next([=](const Ui::ScrollToRequest &data) {
		if (_scroll) {
			if (_animateNextScrollTo) {
				animateScrollToY(data.ymin, data.ymax);
			} else {
				_scrollToAnimation.stop();
				_scroll->scrollToY(data.ymin, data.ymax);
			}
		}
	}, lifetime());
	_inner->dialogMoved(
	) | rpl::on_next([=](const Ui::ScrollToRequest &data) {
		const auto movedFrom = data.ymin;
		const auto movedTo = data.ymax;
		const auto st = _scroll->scrollTop();
		if (st > movedTo && st < movedFrom) {
			_scroll->scrollToY(st + _inner->st()->height);
		}
	}, lifetime());
	_inner->searchRequests(
	) | rpl::on_next([=](SearchRequestDelay delay) {
		searchRequested(delay);
	}, lifetime());
	_inner->completeHashtagRequests(
	) | rpl::on_next([=](const QString &tag) {
		completeHashtag(tag);
	}, lifetime());
	_inner->refreshHashtagsRequests(
	) | rpl::on_next([=] {
		searchCursorMoved();
	}, lifetime());
	_inner->changeSearchTabRequests(
	) | rpl::filter([=](ChatSearchTab tab) {
		return _searchState.tab != tab;
	}) | rpl::on_next([=](ChatSearchTab tab) {
		auto copy = _searchState;
		copy.tab = tab;
		applySearchState(std::move(copy));
	}, lifetime());
	_inner->changeSearchFilterRequests(
	) | rpl::filter([=](ChatTypeFilter filter) {
		return (_searchState.filter != filter)
			&& (_searchState.tab == ChatSearchTab::MyMessages);
	}) | rpl::on_next([=](ChatTypeFilter filter) {
		auto copy = _searchState;
		copy.filter = filter;
		applySearchState(copy);
	}, lifetime());
	_inner->changeSearchFromArchiveRequests(
	) | rpl::filter([=](bool fromArchive) {
		return (_searchState.fromArchive != fromArchive)
			&& (_searchState.tab == ChatSearchTab::MyMessages);
	}) | rpl::on_next([=](bool fromArchive) {
		auto copy = _searchState;
		copy.fromArchive = fromArchive;
		applySearchState(copy);
	}, lifetime());
	_inner->resetSearchRestrictionsRequests(
	) | rpl::filter([=] {
		return (_searchState.tab == ChatSearchTab::MyMessages)
			&& ((_searchState.filter != ChatTypeFilter::All)
				|| !_searchState.fromArchive);
	}) | rpl::on_next([=] {
		auto copy = _searchState;
		copy.filter = ChatTypeFilter::All;
		copy.fromArchive = true;
		applySearchState(copy);
	}, lifetime());
	_inner->cancelSearchRequests(
	) | rpl::on_next([=] {
		cancelSearch({
			.forceFullCancel = true,
			.jumpBackToSearchedChat = true,
		});
		controller->widget()->setInnerFocus();
	}, lifetime());
	_inner->cancelSearchFromRequests(
	) | rpl::on_next([=] {
		auto copy = _searchState;
		copy.fromPeer = nullptr;
		if (copy.inChat.sublist()) {
			copy.inChat = session().data().history(session().user());
		}
		applySearchState(std::move(copy));
	}, lifetime());
	_inner->changeSearchFromRequests(
	) | rpl::on_next([=] {
		showSearchFrom();
	}, lifetime());
	_inner->chosenRow(
	) | rpl::on_next([=](const ChosenRow &row) {
		chosenRow(row);
	}, lifetime());
	_inner->openBotMainAppRequests(
	) | rpl::on_next([=](UserId userId) {
		if (const auto user = session().data().user(userId)) {
			openBotMainApp(user);
		}
	}, lifetime());

	_scroll->geometryChanged(
	) | rpl::on_next(crl::guard(_inner, [=] {
		_inner->parentGeometryChanged();
	}), lifetime());
	_scroll->scrolls(
	) | rpl::on_next([=] {
		listScrollUpdated();
	}, lifetime());

	if (_layout != Layout::Child) {
		const auto topFade = Ui::CreateChild<Ui::RpWidget>(this);
		topFade->setAttribute(Qt::WA_TransparentForMouseEvents);
		topFade->show();
		const auto bottomFade = Ui::CreateChild<Ui::RpWidget>(this);
		bottomFade->setAttribute(Qt::WA_TransparentForMouseEvents);
		bottomFade->show();
		const auto syncFades = [=] {
			const auto fadeH = style::ConvertScale(18);
			topFade->setGeometry(
				_scroll->x(),
				_scroll->y(),
				_scroll->width(),
				fadeH);
			const auto botFadeH = style::ConvertScale(22);
			bottomFade->setGeometry(
				_scroll->x(),
				_scroll->y() + std::max(0, _scroll->height() - botFadeH),
				_scroll->width(),
				botFadeH);
			topFade->raise();
			bottomFade->raise();
			if (_scrollToTop) {
				_scrollToTop->raise();
			}
			if (_connecting) {
				_connecting->raise();
			}
			if (_childListShadow) {
				_childListShadow->raise();
			}
			if (_childList) {
				_childList->raise();
			}
			if (_hideChildListCanvas) {
				_hideChildListCanvas->raise();
			}
			RaiseCardOverlay(this);
		};
		syncFades();
		_scroll->geometryChanged(
		) | rpl::on_next(syncFades, topFade->lifetime());
		_scroll->scrolls(
		) | rpl::on_next([=] {
			topFade->update();
			bottomFade->update();
		}, topFade->lifetime());
		_scroll->innerResizes(
		) | rpl::on_next([=] {
			bottomFade->update();
		}, bottomFade->lifetime());
		topFade->paintRequest(
		) | rpl::on_next([=] {
			if (!anim::ExpressiveEnabled()
				|| _scroll->isHidden()
				|| _chatsFilterSlideCanvas) {
				return;
			}
			const auto fadeRatio = std::clamp(
				_scroll->scrollTop() / float64(style::ConvertScale(28)),
				0.,
				1.);
			if (fadeRatio <= 0.005) {
				return;
			}
			const auto baseBg = anim::color(
				st::dialogsBg->c,
				Caelestia::ThemeManager::Instance().surfaceContainerColor(),
				0.18 * _childListShown.current());
			auto p = QPainter(topFade);
			auto grad = QLinearGradient(0, 0, 0, topFade->height());
			grad.setColorAt(0.0, anim::with_alpha(baseBg, fadeRatio));
			grad.setColorAt(0.35, anim::with_alpha(baseBg, 0.72 * fadeRatio));
			grad.setColorAt(0.72, anim::with_alpha(baseBg, 0.24 * fadeRatio));
			grad.setColorAt(1.0, anim::with_alpha(baseBg, 0.0));
			p.fillRect(topFade->rect(), grad);
		}, topFade->lifetime());
		bottomFade->paintRequest(
		) | rpl::on_next([=] {
			if (!anim::ExpressiveEnabled()
				|| _scroll->isHidden()
				|| _chatsFilterSlideCanvas) {
				return;
			}
			const auto remaining = _scroll->scrollTopMax() - _scroll->scrollTop();
			const auto fadeRatio = std::clamp(
				remaining / float64(style::ConvertScale(28)),
				0.,
				1.);
			if (fadeRatio <= 0.005) {
				return;
			}
			const auto baseBg = anim::color(
				st::dialogsBg->c,
				Caelestia::ThemeManager::Instance().surfaceContainerColor(),
				0.18 * _childListShown.current());
			auto p = QPainter(bottomFade);
			auto grad = QLinearGradient(0, 0, 0, bottomFade->height());
			grad.setColorAt(0.0, anim::with_alpha(baseBg, 0.0));
			grad.setColorAt(0.28, anim::with_alpha(baseBg, 0.24 * fadeRatio));
			grad.setColorAt(0.65, anim::with_alpha(baseBg, 0.72 * fadeRatio));
			grad.setColorAt(1.0, anim::with_alpha(baseBg, fadeRatio));
			p.fillRect(bottomFade->rect(), grad);
		}, bottomFade->lifetime());
	}

	session().data().chatsListChanges(
	) | rpl::filter([=](Data::Folder *folder) {
		return (folder == _inner->shownFolder());
	}) | rpl::on_next([=] {
		Ui::PostponeCall(this, [=] { listScrollUpdated(); });
	}, lifetime());

	setAttribute(Qt::WA_InputMethodEnabled);
	controller->widget()->imeCompositionStarts(
	) | rpl::filter([=] {
		return redirectImeToSearch();
	}) | rpl::on_next([=] {
		_search->setFocusFast();
	}, lifetime());

	_search->changes(
	) | rpl::on_next([=] {
		crl::on_main(this, [=] { applySearchUpdate(); });
	}, _search->lifetime());

	_search->submits(
	) | rpl::on_next([=] { submit(); }, _search->lifetime());

	_search->setMimeDataHook([=](
			not_null<const QMimeData*> data,
			Ui::InputField::MimeAction action) {
		if (data->hasFormat(u"application/x-telegram-dialog"_q)) {
			if (const auto history = HistoryFromMimeData(data, &session())) {
				if (action != Ui::InputField::MimeAction::Check) {
					controller->searchInChat(history);
				}
				return true;
			}
		}
		return false;
	});

	QObject::connect(
		_search->rawTextEdit().get(),
		&QTextEdit::cursorPositionChanged,
		this,
		[=] { searchCursorMoved(); },
		Qt::QueuedConnection); // So getLastText() works already.

	if (!Core::UpdaterDisabled()) {
		Core::UpdateChecker checker;
		rpl::merge(
			rpl::single(rpl::empty),
			checker.isLatest(),
			checker.failed(),
			checker.ready()
		) | rpl::on_next([=] {
			checkUpdateStatus();
		}, lifetime());
	}

	_cancelSearch->setClickedCallback([=] {
		cancelSearch({ .jumpBackToSearchedChat = true });
	});
	_cancelSearch->setAccessibleName(tr::lng_sr_cancel_search(tr::now));
	_jumpToDate->entity()->setClickedCallback([=] { showCalendar(); });
	_jumpToDate->entity()->setAccessibleName(
		tr::lng_sr_search_date(tr::now));
	_chooseFromUser->entity()->setClickedCallback([=] { showSearchFrom(); });
	_chooseFromUser->entity()->setAccessibleName(
		tr::lng_search_messages_from(tr::now));
	rpl::single(rpl::empty) | rpl::then(
		session().domain().local().localPasscodeChanged()
	) | rpl::on_next([=] {
		updateTopBarActionsVisibility(anim::type::instant);
	}, lifetime());
	const auto lockUnlock = _lockUnlock->entity();
	lockUnlock->setAccessibleName(tr::lng_shortcuts_lock(tr::now));
	lockUnlock->setClickedCallback([=] {
		lockUnlock->setIconOverride(
			&st::dialogsUnlockIcon,
			&st::dialogsUnlockIconOver);
		Core::App().maybeLockByPasscode();
		lockUnlock->setIconOverride(nullptr);
	});
	auto fillPasscodeMenu = [=](not_null<Ui::PopupMenu*> menu) {
		auto openPasscodeSettings = [=] {
			auto context = ClickHandlerContext{
				.sessionWindow = base::make_weak(controller),
			};
			Core::App().openLocalUrl(
				u"tg://settings/privacy?"
				u"highlight=security/passcode"_q,
				QVariant::fromValue(std::move(context)));
		};
		menu->addAction(
			tr::lng_settings_passcode_title(tr::now),
			std::move(openPasscodeSettings),
			&st::menuIconLock);
	};
	Ui::SetupButtonContextMenu(
		lockUnlock,
		&st::popupMenuWithIcons,
		std::move(fillPasscodeMenu));

	setupMainMenuToggle();
	setupShortcuts();
	if (_stories) {
		setupStories();
		setupAddStory();
	}

	_searchForNarrowLayout->setAccessibleName(tr::lng_dlg_filter(tr::now));
	_searchForNarrowLayout->setClickedCallback([=] {
		_search->setFocusFast();
		if (_childList) {
			controller->closeForum();
		}
	});

	setAcceptDrops(true);

	_inner->setLoadMoreFilteredCallback([=] {
		const auto state = _inner->state();
		if (state == WidgetState::Filtered
			&& !_topicSearchFull
			&& searchForTopicsRequired(_topicSearchQuery)) {
			searchTopics();
		}
	});
	_inner->setLoadMoreCallback([=] {
		const auto state = _inner->state();
		const auto process = currentSearchProcess();
		if (state == WidgetState::Filtered
			&& (!process->full
				|| (_searchInMigrated && !_migratedProcess.full))) {
			searchMore();
		} else if (_openedForum && state == WidgetState::Default) {
			_openedForum->requestTopics();
		} else {
			const auto folder = _inner->shownFolder();
			if (!folder || !folder->chatsList()->loaded()) {
				session().api().requestDialogs(folder);
			}
		}
	});
	_inner->listBottomReached(
	) | rpl::on_next([=] {
		loadMoreBlockedByDate();
	}, lifetime());

	_search->customUpDown(true);

	updateJumpToDateVisibility(true);
	updateSearchFromVisibility(true);
	setupSupportMode();
	setupScrollUpButton();
	setupTouchChatPreview();

	const auto overscrollBg = [=] {
		if (anim::ExpressiveEnabled()) {
			return anim::color(
				st::dialogsBg->c,
				Caelestia::ThemeManager::Instance().surfaceContainerColor(),
				0.18 * _childListShown.current());
		}
		return anim::color(
			st::dialogsBg,
			st::dialogsBgOver,
			_childListShown.current());
	};
	_scroll->setOverscrollBg(overscrollBg());
	style::PaletteChanged(
	) | rpl::on_next([=] {
		_scroll->setOverscrollBg(overscrollBg());
	}, lifetime());

	if (_layout != Layout::Child) {
		setupConnectingWidget();

		changeOpenedFolder(
			controller->openedFolder().current(),
			anim::type::instant);

		controller->openedFolder().changes(
		) | rpl::on_next([=](Data::Folder *folder) {
			changeOpenedFolder(folder, anim::type::normal);
		}, lifetime());

		controller->shownForum().changes(
		) | rpl::filter(!rpl::mappers::_1) | rpl::on_next([=] {
			if (_openedForum) {
				changeOpenedForum(nullptr, anim::type::normal);
			} else if (_childList) {
				closeChildList(anim::type::normal);
			}
		}, lifetime());

		changeOpenedCommunity(
			controller->openedCommunity().current(),
			anim::type::instant);

		controller->openedCommunity().changes(
		) | rpl::on_next([=](Data::CommunityInfo *community) {
			changeOpenedCommunity(community, anim::type::normal);
		}, lifetime());

		_childListShown.changes(
		) | rpl::on_next([=] {
			_scroll->setOverscrollBg(overscrollBg());
			updateControlsGeometry();
			update();
			_inner->update();
			_search->setVisible(!_childList || (_childListShown.current() < 1.));
		}, lifetime());

		_childListShown.changes(
		) | rpl::filter((rpl::mappers::_1 == 0.) || (rpl::mappers::_1 == 1.)
		) | rpl::on_next([=](float64 shown) {
			const auto color = (shown > 0.) ? &st::dialogsRippleBg : nullptr;
			_mainMenu.toggle->setRippleColorOverride(color);
			_searchForNarrowLayout->setRippleColorOverride(color);
		}, lifetime());

		setupMoreChatsBar();
		setupDownloadBar();
	}
	setupSwipeBack();

	if (session().settings().dialogsFiltersEnabled()
		&& (Core::App().settings().chatFiltersHorizontal()
			|| !controller->enoughSpaceForFilters())) {
		toggleFiltersMenu(true);
	}

	setupFrozenAccountBar();
	setupTopBarSuggestions();

	lifetime().add([this] {
		sWidgetStates().erase(this);
	});
	auto &cstate = sWidgetStates()[this];
	if (_layout != Layout::Child) {
		const auto computeRightReserved = [=] {
			if (searchHidesTopBarContent()) {
				return 0;
			}
			auto reserve = 0;
			if (_stories
				&& !_stories->empty()
				&& !_stories->isHidden()
				&& !_stories->toggledHidden()) {
				const auto cg = _stories->collapsedGeometryCurrent();
				if (!cg.geometry.isEmpty()) {
					const auto rawReserve = int(std::ceil(
						cg.geometry.width() * (1.0 - cg.expanded)))
						+ style::ConvertScale(6);
					reserve = std::min(rawReserve, style::ConvertScale(84));
				}
			}
			if (!reserve) {
				if (session().domain().local().hasLocalPasscode()
					&& _lockUnlock->toggled()) {
					reserve += _lockUnlock->width() + style::ConvertScale(4);
				}
				if (_addStory && _addStory->toggled()) {
					reserve += _addStory->width()
						+ st::dialogsAddStoryRight
						+ style::ConvertScale(4);
				}
			}
			return reserve;
		};
		const auto contactsBoxOpen = std::make_shared<bool>(false);
		const auto executeBarAction = [=](const QString &id) {
			if (_searchHasFocus
				|| !_searchState.query.isEmpty()
				|| !currentSearchQuery().isEmpty()) {
				cancelSearch({ .forceFullCancel = true });
			}
			if (id == u"caelestia_settings"_q) {
				if (Caelestia::ThemeManager::Instance().caelestiaSettingsOpen()) {
					this->controller()->showBackFromStack();
				} else {
					this->controller()->showSettings(Settings::CaelestiaId());
				}
			} else if (id == u"archive"_q) {
				if (_openedFolder != nullptr) {
					this->controller()->closeFolder();
				} else {
					this->controller()->openFolder(
						session().data().folder(Data::Folder::kId));
				}
			} else if (id == u"saved"_q) {
				const auto &theme = Caelestia::ThemeManager::Instance();
				const auto savedOpen = !theme.caelestiaSettingsOpen()
					&& !theme.telegramSettingsOpen()
					&& (this->controller()->activeChatCurrent().peer() == session().user());
				if (savedOpen) {
					this->controller()->clearSectionStack();
				} else {
					this->controller()->showPeerHistory(session().user());
				}
				if (const auto it = sWidgetStates().find(this);
					it != sWidgetStates().end() && it->second.bar) {
					it->second.bar->syncActiveStates();
				}
			} else if (id == u"unread"_q) {
				_inner->setUnreadOnly(!_inner->unreadOnly());
				if (const auto it = sWidgetStates().find(this);
					it != sWidgetStates().end() && it->second.bar) {
					it->second.bar->syncActiveStates();
				}
			} else if (id == u"contacts"_q || id == u"new_chat"_q) {
				auto box = PrepareContactsBox(this->controller());
				*contactsBoxOpen = true;
				const auto weakThis = QPointer<Widget>(this);
				const auto clearContacts = [weakThis, contactsBoxOpen] {
					if (*contactsBoxOpen) {
						*contactsBoxOpen = false;
						if (weakThis) {
							if (const auto it = sWidgetStates().find(weakThis.data());
								it != sWidgetStates().end() && it->second.bar) {
								it->second.bar->syncActiveStates();
							}
						}
					}
				};
				box->boxClosing() | rpl::on_next(clearContacts, box->lifetime());
				box->lifetime().add(clearContacts);
				this->controller()->show(std::move(box));
				if (const auto it = sWidgetStates().find(this);
					it != sWidgetStates().end() && it->second.bar) {
					it->second.bar->syncActiveStates();
				}
			} else if (id == u"settings"_q) {
				if (Caelestia::ThemeManager::Instance().telegramSettingsOpen()) {
					this->controller()->showBackFromStack();
				} else {
					this->controller()->showSettings();
				}
			} else if (id.startsWith(u"folder:"_q)) {
				const auto fid = FilterId(id.mid(7).toInt());
				if (fid != 0) {
					if (_openedFolder != nullptr) {
						this->controller()->closeFolder();
					}
					const auto defId = session().data().chatsFilters().defaultId();
					const auto nextId = (this->controller()->activeChatsFilterCurrent() == fid
						&& fid != defId)
						? defId
						: fid;
					this->controller()->setActiveChatsFilter(nextId);
					if (const auto it = sWidgetStates().find(this);
						it != sWidgetStates().end() && it->second.bar) {
						it->second.bar->syncActiveStates();
					}
				}
			}
		};
		const auto isBarItemActive = [=](const QString &id) -> bool {
			const auto &theme = Caelestia::ThemeManager::Instance();
			if (id == u"archive"_q) {
				return (this->controller()->openedFolder().current() != nullptr);
			} else if (id == u"unread"_q) {
				return _inner->unreadOnly();
			} else if (id == u"contacts"_q || id == u"new_chat"_q) {
				return *contactsBoxOpen;
			} else if (id == u"caelestia_settings"_q) {
				return theme.caelestiaSettingsOpen();
			} else if (id == u"settings"_q) {
				return !theme.caelestiaSettingsOpen()
					&& theme.telegramSettingsOpen();
			} else if (id == u"saved"_q) {
				return !theme.caelestiaSettingsOpen()
					&& !theme.telegramSettingsOpen()
					&& (this->controller()->activeChatCurrent().peer() == session().user());
			} else if (id.startsWith(u"folder:"_q)) {
				const auto fid = FilterId(id.mid(7).toInt());
				return !this->controller()->openedFolder().current()
					&& (this->controller()->activeChatsFilterCurrent() == fid);
			}
			return false;
		};
		const auto folderInfoLookup = [=](FilterId fid) -> CaelestiaBarFolderInfo {
			for (const auto &filter : session().data().chatsFilters().list()) {
				if (filter.id() == fid) {
					CaelestiaBarFolderInfo info;
					info.found = true;
					info.title = filter.title();
					auto plain = info.title.text.text.trimmed();
					info.plainTitle = plain.isEmpty()
						? (u"Папка "_q + QString::number(fid))
						: plain;
					if (info.title.text.text.trimmed().isEmpty()) {
						info.title.text = TextWithEntities{ info.plainTitle };
					}
					const auto &icons = Ui::LookupFilterIcon(
						Ui::ComputeFilterIcon(filter));
					info.normalIcon = icons.normal;
					info.activeIcon = icons.active;
					info.menuIcon = icons.tabs;
					return info;
				}
			}
			return CaelestiaBarFolderInfo{};
		};
		const auto restoreStandardSearchAppearance = [=] {
			_search->setAttribute(Qt::WA_TransparentForMouseEvents, false);
			if (const auto edit = _search->rawTextEdit()) {
				auto pal = edit->palette();
				if (pal.color(QPalette::Text) != _search->st().textFg->c) {
					pal.setColor(QPalette::Text, _search->st().textFg->c);
					edit->setPalette(pal);
				}
			}
			_jumpToDate->entity()->setIconColorOverride(std::nullopt);
			_chooseFromUser->entity()->setIconColorOverride(std::nullopt);
		};
		const auto startBarVisAnim = [=](bool wantEnabled) {
			const auto it = sWidgetStates().find(this);
			if (it == sWidgetStates().end() || !it->second.bar) {
				return;
			}
			auto &st = it->second;
			const auto goal = wantEnabled ? 1.0 : 0.0;
			if (!st.barVisInitialized) {
				st.barVisInitialized = true;
				st.barVisProg = goal;
				st.barVisStart = goal;
				st.barVisTarget = goal;
				st.bar->setBarTransition(goal);
				if (!wantEnabled) {
					restoreStandardSearchAppearance();
				}
				return;
			}
			if (st.barVisTarget == goal && !st.barVisAnim.animating()) {
				return;
			}
			if (anim::Disabled() || !isVisible()) {
				st.barVisAnim.stop();
				st.barVisProg = goal;
				st.barVisStart = goal;
				st.barVisTarget = goal;
				st.bar->setBarTransition(goal);
				if (!wantEnabled) {
					restoreStandardSearchAppearance();
				}
				updateControlsGeometry();
				updateTopBarActionsPosition();
				update();
				return;
			}
			st.barVisStart = st.barVisProg;
			st.barVisTarget = goal;
			const auto expressive = Caelestia::ThemeManager::Instance().expressiveMotion();
			const auto weakThis = QPointer<Widget>(this);
			st.barVisAnim.init([weakThis, expressive, restoreStandardSearchAppearance](crl::time now) {
				if (!weakThis) {
					return false;
				}
				const auto it = sWidgetStates().find(weakThis.data());
				if (it == sWidgetStates().end() || !it->second.bar) {
					return false;
				}
				auto &st = it->second;
				const auto dt = std::clamp<float64>(
					float64(std::max<crl::time>(0, now - st.barVisAnim.started()))
						/ float64(kBarToggleDurationMs),
					0.0,
					1.0);
				const auto delta = st.barVisTarget - st.barVisStart;
				const auto val = (dt >= 1.0)
					? st.barVisTarget
					: (st.barVisStart + (expressive
						? anim::expressiveSpatial(delta, dt)
						: anim::easeOutCubic(delta, dt)));
				st.barVisProg = std::clamp<float64>(val, 0.0, 1.0);
				st.bar->setBarTransition(st.barVisProg);
				if (dt >= 1.0 && st.barVisTarget <= 0.001) {
					restoreStandardSearchAppearance();
				}
				weakThis->updateControlsGeometry();
				weakThis->updateTopBarActionsPosition();
				weakThis->update();
				return (dt < 1.0);
			});
			st.barVisAnim.start();
		};
		const auto syncSearchGeom = [=] {
			const auto it = sWidgetStates().find(this);
			if (it == sWidgetStates().end()) {
				return;
			}
			const auto &st = it->second;
			if (!st.barShown || !st.bar) {
				return;
			}
			if (st.barVisProg < 0.995 && !st.bar->searchExpanded()) {
				_search->setGeometryToLeft(
					st.barLeft,
					st.filterTop,
					0,
					_search->height());
				_search->setAttribute(Qt::WA_TransparentForMouseEvents, true);
				return;
			}
			const auto searchProg = st.bar->searchProgress();
			const auto barLeft = st.barLeft;
			const auto pillW = std::max(st.barH, st.bar->searchWidth());
			const auto iconPad = style::ConvertScale(20);
			if (searchProg <= 0.02 && !st.bar->searchExpanded()) {
				_search->setGeometryToLeft(
					barLeft + iconPad,
					st.filterTop,
					0,
					_search->height());
				_search->setAttribute(Qt::WA_TransparentForMouseEvents, true);
			} else {
				const auto inputW = std::max(0, pillW - iconPad);
				_search->setGeometryToLeft(
					barLeft + iconPad,
					st.filterTop,
					inputW,
					_search->height());
				_search->setAttribute(Qt::WA_TransparentForMouseEvents, false);
			}
			auto right = barLeft + pillW;
			_cancelSearch->moveToLeft(
				right - _cancelSearch->width(),
				_search->y() + (_search->height() - _cancelSearch->height()) / 2);
			right -= _jumpToDate->width();
			_jumpToDate->moveToLeft(
				right,
				_search->y() + (_search->height() - _jumpToDate->height()) / 2);
			right -= _chooseFromUser->width();
			_chooseFromUser->moveToLeft(
				right,
				_search->y() + (_search->height() - _chooseFromUser->height()) / 2);

			const auto &theme = Caelestia::ThemeManager::Instance();
			const auto onPrimary = (searchProg > 0.25);
			const auto wantText = onPrimary
				? theme.onPrimaryContainerColor()
				: _search->st().textFg->c;
			if (const auto edit = _search->rawTextEdit()) {
				auto pal = edit->palette();
				if (pal.color(QPalette::Text) != wantText) {
					pal.setColor(QPalette::Text, wantText);
					edit->setPalette(pal);
				}
			}
			const auto iconColor = onPrimary
				? std::optional<QColor>(theme.onPrimaryContainerColor())
				: std::nullopt;
			_jumpToDate->entity()->setIconColorOverride(iconColor);
			_chooseFromUser->entity()->setIconColorOverride(iconColor);
		};
		const auto syncBarExpansion = [=] {
			const auto it = sWidgetStates().find(this);
			if (it == sWidgetStates().end() || !it->second.bar) {
				return;
			}
			auto &st = it->second;
			if (!st.barShown) {
				return;
			}
			const auto wantExpanded = st.bar->barEnabled()
				&& (_searchHasFocus
					|| _searchSuggestionsLocked
					|| !_searchState.query.isEmpty()
					|| !currentSearchQuery().isEmpty()
					|| _searchState.inChat);
			st.bar->setRightReserved(computeRightReserved());
			st.bar->setSearchExpanded(wantExpanded);
			syncSearchGeom();
		};
		cstate.syncSearchGeom = syncSearchGeom;
		cstate.syncBarExpansion = syncBarExpansion;

		const auto bar = Ui::CreateChild<CaelestiaBarWidget>(
			_searchControls.data(),
			CaelestiaBarWidget::Callbacks{
				.session = &session(),
				.focusSearch = [=] {
					_search->setFocus();
					syncBarExpansion();
				},
				.onSearchAnimStep = syncSearchGeom,
				.executeAction = executeBarAction,
				.isItemActive = isBarItemActive,
				.folderInfoLookup = folderInfoLookup,
				.onConfigChanged = [=](bool enabledChanged) {
					if (const auto it = sWidgetStates().find(this);
						it != sWidgetStates().end() && it->second.bar) {
						if (enabledChanged) {
							if (!it->second.bar->barEnabled()) {
								it->second.bar->setSearchExpanded(false);
							}
							startBarVisAnim(it->second.bar->barEnabled());
						}
					}
					refreshTopBars();
					updateControlsVisibility(false);
					updateControlsGeometry();
					updateTopBarActionsPosition();
					update();
				},
			});
		bar->stackUnder(_search.data());
		cstate.bar = bar;
		startBarVisAnim(bar->barEnabled());

		base::install_event_filter(_search.data(), [=](not_null<QEvent*> e) {
			if (e->type() != QEvent::Paint) {
				return base::EventFilterResult::Continue;
			}
			const auto it = sWidgetStates().find(this);
			if (it == sWidgetStates().end()
				|| !it->second.barShown
				|| !it->second.bar
				|| it->second.barVisProg <= 0.005) {
				return base::EventFilterResult::Continue;
			}
			const auto prog = it->second.bar->searchProgress();
			if (_search->empty() && prog > 0.15 && it->second.barVisProg > 0.5) {
				const auto phAlpha = std::clamp<float64>((prog - 0.15) / 0.85, 0.0, 1.0)
					* it->second.barVisProg;
				const auto &fieldSt = _search->st();
				const auto margins = fieldSt.textMargins + fieldSt.placeholderMargins;
				const auto rect = _search->rect().marginsRemoved(margins);
				if (rect.width() > 4) {
					auto p = QPainter(_search.data());
					p.setOpacity(phAlpha * 0.72);
					p.setFont(fieldSt.placeholderFont);
					p.setPen(st::windowSubTextFg->c);
					const auto text = fieldSt.placeholderFont->elided(
						tr::lng_dlg_filter(tr::now),
						rect.width());
					p.drawText(
						QPointF(rect.left(), rect.top() + fieldSt.placeholderFont->ascent),
						text);
				}
			}
			return base::EventFilterResult::Cancel;
		});

		base::install_event_filter(_cancelSearch.data(), [=](not_null<QEvent*> e) {
			if (e->type() != QEvent::Paint) {
				return base::EventFilterResult::Continue;
			}
			const auto it = sWidgetStates().find(this);
			if (it != sWidgetStates().end()
				&& it->second.barShown
				&& it->second.bar
				&& it->second.barVisProg > 0.005) {
				const auto prog = it->second.bar->searchProgress();
				if (prog < 0.45) {
					return base::EventFilterResult::Cancel;
				}
				if (_cancelSearch->toggled()) {
					auto p = QPainter(_cancelSearch.data());
					PainterHighQualityEnabler hq(p);
					const auto alpha = std::clamp<float64>((prog - 0.45) / 0.55, 0.0, 1.0)
						* it->second.barVisProg;
					auto col = _cancelSearch->isOver()
						? st::windowFg->c
						: st::windowSubTextFg->c;
					col.setAlphaF(alpha * (_cancelSearch->isOver() ? 1.0 : 0.85));
					const auto c = QRectF(_cancelSearch->rect()).center();
					const auto half = style::ConvertScaleExact(4.5);
					p.setPen(QPen(col, style::ConvertScaleExact(1.8), Qt::SolidLine, Qt::RoundCap));
					p.drawLine(QPointF(c.x() - half, c.y() - half), QPointF(c.x() + half, c.y() + half));
					p.drawLine(QPointF(c.x() + half, c.y() - half), QPointF(c.x() - half, c.y() + half));
					return base::EventFilterResult::Cancel;
				}
			}
			return base::EventFilterResult::Continue;
		});

		session().data().chatsFilters().changed(
		) | rpl::on_next([=] {
			if (const auto it = sWidgetStates().find(this);
				it != sWidgetStates().end() && it->second.bar) {
				it->second.bar->refreshItems(true);
				updateControlsGeometry();
			}
		}, bar->lifetime());

		Caelestia::Config::Instance().boolChanges(
			u"hide_stories"_q
		) | rpl::skip(1) | rpl::on_next([=] {
			updateStoriesVisibility(anim::type::normal);
			if (const auto it = sWidgetStates().find(this);
				it != sWidgetStates().end() && it->second.syncBarExpansion) {
				it->second.syncBarExpansion();
			}
			updateControlsGeometry();
		}, bar->lifetime());

		rpl::merge(
			this->controller()->activeChatsFilter() | rpl::to_empty,
			this->controller()->openedFolder().changes() | rpl::to_empty,
			this->controller()->activeChatChanges() | rpl::to_empty,
			Caelestia::ThemeManager::Instance().caelestiaSettingsOpenChanges() | rpl::to_empty,
			Caelestia::ThemeManager::Instance().telegramSettingsOpenChanges() | rpl::to_empty
		) | rpl::on_next([=] {
			if (const auto it = sWidgetStates().find(this);
				it != sWidgetStates().end() && it->second.bar) {
				it->second.bar->syncActiveStates();
			}
		}, bar->lifetime());

		rpl::merge(
			Caelestia::ThemeManager::Instance().schemeChanges() | rpl::to_empty,
			style::PaletteChanged() | rpl::to_empty
		) | rpl::on_next([=] {
			if (const auto it = sWidgetStates().find(this);
				it != sWidgetStates().end() && it->second.bar) {
				if (it->second.syncSearchGeom) {
					it->second.syncSearchGeom();
				}
				it->second.bar->update();
			}
		}, bar->lifetime());

		if (_stories) {
			rpl::merge(
				_stories->collapsedGeometryChanged(),
				_stories->emptyValue() | rpl::to_empty
			) | rpl::on_next([=] {
				if (const auto it = sWidgetStates().find(this);
					it != sWidgetStates().end()
					&& it->second.barShown
					&& it->second.syncBarExpansion) {
					it->second.syncBarExpansion();
				}
			}, bar->lifetime());
		}
	}
#ifdef _DEBUG
	setupTopBarSuggestionTestHotkeys();
#endif // _DEBUG
}

void Widget::setupSwipeBack() {
	const auto isMainList = [=] {
		const auto current = controller()->activeChatsFilterCurrent();
		const auto &chatsFilters = session().data().chatsFilters();
		if (chatsFilters.has()) {
			return chatsFilters.defaultId() == current;
		}
		return !current;
	};

	auto update = [=](Ui::Controls::SwipeContextData data) {
		data.cursorTop -= _inner->y();
		if (data.translation != 0) {
			if (data.translation < 0
				&& _inner
				&& !_swipeSearchTabs
				&& (Core::App().settings().quickDialogAction()
					!= Ui::QuickDialogAction::Disabled)) {
				_inner->setSwipeContextData(data.msgBareId, std::move(data));
			} else {
				if (!_swipeBackData.callback) {
					_swipeBackData = Ui::Controls::SetupSwipeBack(
						this,
						[]() -> std::pair<QColor, QColor> {
							return {
								st::historyForwardChooseBg->c,
								st::historyForwardChooseFg->c,
							};
						},
						_swipeBackMirrored,
						_swipeBackIconMirrored);
				}
				_swipeBackData.callback(data);
			}
			return;
		} else {
			if (_swipeBackData.lifetime) {
				_swipeBackData = {};
			}
			if (_inner) {
				_inner->setSwipeContextData(data.msgBareId, std::nullopt);
				_inner->update();
			}
		}
	};

	auto init = [=](Ui::Controls::SwipeHandlerInitData data) {
		const auto top = data.cursorPosition.y() - _inner->y();
		_swipeBackIconMirrored = false;
		_swipeBackMirrored = false;
		_swipeSearchTabs = false;
		if (_childListShown.current() || _inner->selecting()) {
			return Ui::Controls::SwipeHandlerFinishData();
		}
		const auto isRightToLeft = data.direction == Qt::RightToLeft;
		if (_suggestions && _suggestions->tabsOnly()) {
			_swipeSearchTabs = true;
			_swipeBackMirrored = !isRightToLeft;
			return _suggestions->swipeTabFinishData(data.direction, [=] {
				_swipeBackData = {};
			});
		}
		const auto action = Core::App().settings().quickDialogAction();
		const auto isDisabled = action == Ui::QuickDialogAction::Disabled;
		if (_inner) {
			_inner->clearQuickActions();
			if (!isRightToLeft) {
				if (const auto key = _inner->calcSwipeKey(top);
						key
						&& !isDisabled
						&& _inner->prepareQuickAction(key, action)) {
					return Ui::Controls::SwipeHandlerFinishData{
						.callback = [=, session = &session()] {
							auto callback = [=, peerId = PeerId(key)] {
								PerformQuickDialogAction(
									controller(),
									session->data().peer(peerId),
									action,
									_inner->filterId());
							};
							base::call_delayed(
								st::slideWrapDuration,
								session,
								std::move(callback));
						},
						.msgBareId = key,
						.speedRatio = 1.,
						.reachRatioDuration = crl::time(
							st::slideWrapDuration),
						.provideReachOutRatio = true,
					};
				}
			}
		}
		if (controller()->openedFolder().current()) {
			if (!isRightToLeft) {
				return Ui::Controls::SwipeHandlerFinishData();
			}
			return Ui::Controls::DefaultSwipeBackHandlerFinishData([=] {
				_swipeBackData = {};
				if (controller()->openedFolder().current()) {
					if (!controller()->windowId().folder()) {
						controller()->closeFolder();
					}
				}
			});
		}
		if (controller()->shownForum().current()) {
			if (!isRightToLeft) {
				return Ui::Controls::SwipeHandlerFinishData();
			}
			const auto id = controller()->windowId();
			const auto initial = id.forum();
			if (initial) {
				return Ui::Controls::SwipeHandlerFinishData();
			}
			return Ui::Controls::DefaultSwipeBackHandlerFinishData([=] {
				_swipeBackData = {};
				if (controller()->shownForum().current()) {
					controller()->closeForum();
				}
			});
		}
		if (controller()->openedCommunity().current()) {
			if (!isRightToLeft) {
				return Ui::Controls::SwipeHandlerFinishData();
			}
			return Ui::Controls::DefaultSwipeBackHandlerFinishData([=] {
				_swipeBackData = {};
				if (controller()->openedCommunity().current()) {
					if (!controller()->windowId().community()) {
						controller()->closeCommunity();
					}
				}
			});
		}
		if (isRightToLeft && isMainList()) {
			_swipeBackIconMirrored = true;
			return Ui::Controls::DefaultSwipeBackHandlerFinishData([=] {
				_swipeBackIconMirrored = false;
				_swipeBackData = {};
				if (isMainList()) {
					showMainMenu();
				}
			});
		}
		if (session().data().chatsFilters().has() && isDisabled) {
			_swipeBackMirrored = !isRightToLeft;
			using namespace Window;
			const auto next = !isRightToLeft;
			if (CheckAndJumpToNearChatsFilter(controller(), next, false)) {
				return Ui::Controls::DefaultSwipeBackHandlerFinishData([=] {
					_swipeBackData = {};
					_chatsFilterSwipeSwitch = true;
					CheckAndJumpToNearChatsFilter(controller(), next, true);
					_chatsFilterSwipeSwitch = false;
				});
			}
		}

		return Ui::Controls::SwipeHandlerFinishData();
	};

	Ui::Controls::SetupSwipeHandler({
		.widget = _innerList,
		.scroll = _scroll.data(),
		.update = std::move(update),
		.init = std::move(init),
	});

}

void Widget::chosenRow(const ChosenRow &row) {
	storiesToggleExplicitExpand(false);

	if (!row.sponsoredRandomId.isEmpty()) {
		auto &messages = session().sponsoredMessages();
		messages.clicked(row.sponsoredRandomId, false, false);
	} else if (!_searchState.query.isEmpty()) {
		if (const auto history = row.key.history()) {
			session().recentPeers().bump(history->peer);
		}
	}

	const auto history = row.key.history();
	const auto topicJump = history
		? history->peer->forumTopicFor(row.topicJumpRootId)
		: nullptr;
	const auto sublistJump = history
		? history->peer->monoforumSublistFor(row.sublistJumpPeerId)
		: nullptr;
	const auto userpicCommunity = [&]() -> ChannelData* {
		if (!history
			|| !(row.userpicClick || row.communityBadgeClick)
			|| (row.message.fullId.msg != ShowAtUnreadMsgId)) {
			return nullptr;
		}
		const auto communityId = Data::PeerLinkedCommunityId(history->peer);
		if (!communityId) {
			return nullptr;
		}
		const auto community = session().data().channel(communityId);
		const auto info = community->communityInfo();
		return (info && controller()->openedCommunity().current() != info)
			? community.get()
			: nullptr;
	}();

	if (topicJump) {
		if (controller()->shownForum().current() == topicJump->forum()) {
			controller()->closeForum();
		} else if (row.newWindow) {
			controller()->showInNewWindow(Window::SeparateId(topicJump));
		} else {
			if (!controller()->adaptive().isOneColumn()
				&& !topicJump->peer()->useSubsectionTabs()) {
				controller()->showForum(
					topicJump->forum(),
					Window::SectionShow().withChildColumn());
			}
			controller()->showThread(
				topicJump,
				ShowAtUnreadMsgId,
				Window::SectionShow::Way::ClearStack);
		}
		return;
	} else if (sublistJump) {
		if (row.newWindow) {
			controller()->showInNewWindow(Window::SeparateId(sublistJump));
		} else {
			controller()->showThread(
				sublistJump,
				ShowAtUnreadMsgId,
				Window::SectionShow::Way::ClearStack);
		}
		return;
	} else if (const auto topic = row.key.topic()) {
		auto params = Window::SectionShow(
			Window::SectionShow::Way::ClearStack);
		params.highlight = Window::SearchHighlightId(_searchState.query);
		if (row.newWindow) {
			controller()->showInNewWindow(
				Window::SeparateId(topic),
				row.message.fullId.msg,
				params.highlight);
		} else {
			session().data().saveViewAsMessages(topic->forum(), false);
			controller()->showThread(topic, row.message.fullId.msg, params);
		}
	} else if (history
		&& row.userpicClick
		&& (row.message.fullId.msg == ShowAtUnreadMsgId)
		&& history->peer->hasActiveStories()
		&& !history->peer->isSelf()) {
		controller()->openPeerStories(history->peer->id);
		return;
	} else if (userpicCommunity) {
		controller()->showPeerInfo(userpicCommunity);
		return;
	} else if (history
		&& !row.message.fullId
		&& history->peer->asChannel()
		&& history->peer->asChannel()->isCommunity()) {
		if (row.newWindow) {
			controller()->showInNewWindow(Window::SeparateId(
				Window::SeparateType::Community,
				history));
		} else if (const auto info
				= history->peer->asChannel()->communityInfo()) {
			if (controller()->openedCommunity().current() == info) {
				controller()->closeCommunity();
			} else {
				controller()->openCommunity(info);
				hideChildList();
			}
		}
		return;
	} else if (history
		&& history->isForum()
		&& !row.message.fullId
		&& (!controller()->adaptive().isOneColumn()
			|| !history->peer->viewForumAsMessages()
			|| history->peer->useSubsectionTabs())) {
		const auto forum = history->peer->forum();
		if (controller()->shownForum().current() == forum) {
			controller()->closeForum();
		} else if (row.newWindow) {
			const auto type = forum->peer()->useSubsectionTabs()
				? Window::SeparateType::Chat
				: Window::SeparateType::Forum;
			controller()->showInNewWindow(Window::SeparateId(type, history));
		} else {
			controller()->showForum(
				forum,
				Window::SectionShow(
					Window::SectionShow::Way::ClearStack).withChildColumn());
			if (controller()->shownForum().current() == forum
				&& forum->peer()->viewForumAsMessages()) {
				controller()->showThread(
					history,
					ShowAtUnreadMsgId,
					Window::SectionShow::Way::ClearStack);
			}
		}
		return;
	} else if (history
		&& history->amMonoforumAdmin()
		&& !row.message.fullId) {
		const auto monoforum = history->peer->monoforum();
		if (row.newWindow) {
			controller()->showInNewWindow(
				Window::SeparateId(Window::SeparateType::Chat, history));
		} else {
			if (const auto active = monoforum->activeSubsectionThread()) {
				controller()->showThread(
					active,
					ShowAtUnreadMsgId,
					Window::SectionShow::Way::ClearStack);
			} else {
				controller()->showPeerHistory(
					history,
					Window::SectionShow::Way::ClearStack);
			}
		}
		return;
	} else if (history) {
		const auto peer = history->peer;
		const auto showAtMsgId = controller()->uniqueChatsInSearchResults(
			_searchState
		) ? ShowAtUnreadMsgId : row.message.fullId.msg;
		auto params = Window::SectionShow(
			Window::SectionShow::Way::ClearStack);
		params.highlight = Window::SearchHighlightId(_searchState.query);
		if (row.newWindow) {
			controller()->showInNewWindow(peer, showAtMsgId, params.highlight);
			closeSuggestions();
		} else {
			controller()->showThread(history, showAtMsgId, params);
			hideChildList();
		}
	} else if (const auto folder = row.key.folder()) {
		if (row.userpicClick) {
			const auto list = Data::StorySourcesList::Hidden;
			const auto &sources = session().data().stories().sources(list);
			if (!sources.empty()) {
				controller()->openPeerStories(sources.front().id, list);
				return;
			}
		}
		if (row.newWindow) {
			controller()->showInNewWindow(Window::SeparateId(
				Window::SeparateType::Archive,
				&session()));
			return;
		}
		controller()->openFolder(folder);
		hideChildList();
	}
	if (row.filteredRow && !session().supportMode()) {
		if (_subsectionTopBar) {
			_subsectionTopBar->toggleSearch(false, anim::type::instant);
		} else {
			escape({ .jumpBackToSearchedChat = true, .leaveSearch = true });
		}
	}
	updateForceDisplayWide();
}

void Widget::setGeometryWithTopMoved(
		const QRect &newGeometry,
		int topDelta) {
	_topDelta = topDelta;
	bool willBeResized = (size() != newGeometry.size());
	if (geometry() != newGeometry) {
		auto weak = base::make_weak(this);
		setGeometry(newGeometry);
		if (!weak) {
			return;
		}
	}
	if (!willBeResized) {
		resizeEvent(nullptr);
	}
	_topDelta = 0;
}

void Widget::scrollToDefaultChecked(bool verytop) {
	if (_scrollToAnimation.animating()) {
		return;
	}
	scrollToDefault(verytop);
}

void Widget::setupScrollUpButton() {
	// The button floats over the bottom of the list, but it is created long
	// before it, so the scroll has to order the two - and it is an overlay,
	// not something laid out beside the list.
	_scroll->setVisualTabOrder(true);
	_scrollToTop->setVisualTabOrderOverlay(true);

	_scrollToTop->setClickedCallback([=] { scrollToDefaultChecked(); });
	_scrollToTop->setAccessibleName(tr::lng_sr_scroll_to_top(tr::now));
	trackScroll(_scrollToTop);
	trackScroll(this);
	updateScrollUpVisibility();
}

void Widget::setupTouchChatPreview() {
	_scroll->setCustomTouchProcess([=](not_null<QTouchEvent*> e) {
		return _inner->processTouchEvent(e);
	});
	_inner->touchCancelRequests() | rpl::on_next([=] {
		QTouchEvent ev(QEvent::TouchCancel);
		ev.setTimestamp(crl::now());
		QGuiApplication::sendEvent(_scroll, &ev);
	}, _inner->lifetime());
}

void Widget::setupFrozenAccountBar() {
	session().frozenValue(
	) | rpl::on_next([=] {
		updateFrozenAccountBar();
		updateControlsGeometry();
	}, lifetime());
}

void Widget::setupTopBarSuggestions() {
	if (_layout == Layout::Child || !controller()->windowId().primary()) {
		return;
	}
	using namespace rpl::mappers;
	crl::on_main(_innerList, [=] {
		const auto owner = &session().data();
		session().api().authorizations().unreviewedChanges(
		) | rpl::on_next([=] {
			updateForceDisplayWide();
		}, lifetime());
		(owner->chatsListLoaded(nullptr)
			? rpl::single<Data::Folder*>(nullptr)
			: owner->chatsListLoadedEvents()
		) | rpl::filter(_1 == nullptr) | rpl::map([=] {
			auto on = rpl::combine(
				_chatsFilterForTopBarSuggestion.value(),
				_openedFolderOrForum.value(),
				_searchStateForTopBarSuggestion.events_starting_with(
					!_searchState.query.isEmpty()),
				_jumpToDate->toggledValue()
			) | rpl::map([=](
					FilterId id,
					bool folderOrForum,
					bool search,
					bool searchInPeer) {
				return !folderOrForum
					&& !search
					&& !searchInPeer
					&& (id == owner->chatsFilters().defaultId());
			});
			return TopBarSuggestionValue(
				this,
				&session(),
				std::move(on),
				_childListShown.value(),
				_prepareTopBarSnapshot.events());
		}) | rpl::flatten_latest() | rpl::on_next([=](
				Ui::SlideWrap<Ui::RpWidget> *raw) {
			if (raw) {
				_topBarSuggestion.reset(raw);
				MountTopBarSuggestion({
					.scroll = _scroll,
					.innerList = _innerList,
					.wrap = _topBarSuggestion.get(),
					.placeholder = &_topBarSuggestionPlaceholder,
					.heightChanged = [=](int h) {
						_topBarSuggestionHeightChanged.fire_copy(h);
					},
				});
			} else {
				_topBarSuggestionPlaceholder = nullptr;
				_topBarSuggestion = nullptr;
				_scroll->setBarTopInset(0);
				_topBarSuggestionHeightChanged.fire(0);
			}
		}, lifetime());
	});
}

void Widget::updateFrozenAccountBar() {
	if (_layout == Layout::Child
		|| _openedForum
		|| _openedFolder
		|| _openedCommunity
		|| !session().frozen()) {
		_frozenAccountBar = nullptr;
	} else if (!_frozenAccountBar) {
		_frozenAccountBar = FrozenWriteRestriction(
			this,
			controller()->uiShow(),
			FrozenWriteRestrictionType::DialogsList);
		_frozenAccountBar->show();
	}
}

void Widget::updateTopBarSuggestions() {
	_openedFolderOrForum = (_openedFolder
		|| _openedForum
		|| _openedCommunity);
}

bool Widget::communityOverlaysShown() const {
	return _openedCommunity
		&& !_openedForum
		&& (_inner->state() == WidgetState::Default);
}

void Widget::updateCommunityOverlaysVisibility() {
	if (_communityRequests) {
		_communityRequests->toggle(
			communityOverlaysShown() && (_communityRequestsCount > 0),
			anim::type::instant);
	}
	if (_communityAddChat) {
		_communityAddChatRefresh.fire({});
	}
}

void Widget::updateCommunityRequestsBubble() {
	_communityRequestsLifetime.destroy();
	_communityRequestsPlaceholder = nullptr;
	_communityRequests = nullptr;
	_communityRequestsCount = 0;

	const auto channel = _openedCommunity
		? _openedCommunity->channel().get()
		: nullptr;
	if (!channel || !channel->canManageLinkedPeers()) {
		_scroll->setBarTopInset(0);
		_topBarSuggestionHeightChanged.fire(0);
		return;
	}

	auto count = Info::Profile::PendingRequestsCountValue(
		channel
	) | rpl::start_spawning(_communityRequestsLifetime);

	const auto content = Ui::CreateChild<TopBarSuggestionContent>(this);
	const auto &margins = st::dialogsTopBarSuggestionMargins;
	content->setGeometryOverride({
		.cardInnerHeight = st::dialogsCommunityRequestsBubbleHeight,
		.iconLeft = st::dialogsCommunityRequestsBubbleIconMargin
			+ margins.left(),
		.leadingTextSkip = st::dialogsCommunityRequestsBubbleTextSkip
			+ margins.left(),
		.rightInset = st::dialogsCommunityRequestsBubbleRightInset
			+ margins.right(),
		.cornerRadius = st::dialogsCommunityRequestsBubbleRadius,
		.centerSingleLineTitle = true,
	});
	content->setLeadingWidget(CreateRequestsBubbleIcon(content));
	content->setContent(
		tr::lng_community_requests_title(tr::now, tr::marked),
		TextWithEntities());
	const auto open = [=] {
		ShowCommunityPendingRequestsBox(controller(), channel);
	};
	content->setRightBadge(rpl::duplicate(count));
	content->setClickedCallback(open);

	_communityRequests.reset(Ui::CreateChild<Ui::SlideWrap<Ui::RpWidget>>(
		this,
		object_ptr<Ui::RpWidget>::fromRaw(content)));
	_communityRequests->toggle(false, anim::type::instant);

	MountTopBarSuggestion({
		.scroll = _scroll,
		.innerList = _innerList,
		.wrap = _communityRequests.get(),
		.placeholder = &_communityRequestsPlaceholder,
		.heightChanged = [=](int h) {
			_topBarSuggestionHeightChanged.fire_copy(h);
		},
	});

	std::move(count) | rpl::on_next([=](int c) {
		_communityRequestsCount = c;
		updateCommunityOverlaysVisibility();
	}, _communityRequestsLifetime);
}

void Widget::updateCommunityAddChatButton() {
	_communityAddChatLifetime.destroy();
	_communityAddChatPlaceholder = nullptr;
	_communityAddChat = nullptr;
	_communityAddChatNarrow = nullptr;

	const auto channel = _openedCommunity
		? _openedCommunity->channel().get()
		: nullptr;
	if (!channel || !channel->canManageLinkedPeers()) {
		_scroll->setBarBottomInset(0);
		return;
	}

	auto wrap = object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
		this,
		object_ptr<Ui::VerticalLayout>(this));
	const auto entity = wrap->entity();
	const auto row = entity->add(
		object_ptr<Ui::RpWidget>(entity),
		st::communityAddChatButtonMargin);
	const auto button = MakeCommunityAddChatButton(row, [=] {
		ShowChooseChatToAddBox(controller(), channel);
	});
	row->resize(row->width(), st::communityAddChatButton.height);
	row->widthValue() | rpl::on_next([=](int width) {
		button->setFullWidth(width);
		button->moveToLeft(0, 0, width);
	}, row->lifetime());
	entity->paintOn([=](QPainter &p) {
		const auto fadeHeight = st::communityAddChatButtonMargin.top()
			+ st::communityAddChatButton.height
			+ st::communityAddChatButtonMargin.bottom();
		PaintBottomFade(p, entity->width(), fadeHeight, st::dialogsBg);
	});

	_communityAddChat.reset(wrap.release());
	const auto raw = _communityAddChat.get();

	_communityAddChatPlaceholder.reset(_innerList->add(
		object_ptr<Ui::RpWidget>(_innerList)));
	const auto placeholder = _communityAddChatPlaceholder.get();
	placeholder->paintOn([placeholder](QPainter &p) {
		p.fillRect(placeholder->rect(), st::dialogsBg);
	});

	raw->setParent(_scroll);
	raw->raise();

	const auto narrowButton = Ui::CreateChild<CommunityAddChatNarrowButton>(
		_scroll.data());
	_communityAddChatNarrow.reset(narrowButton);
	narrowButton->setClickedCallback([=] {
		ShowChooseChatToAddBox(controller(), channel);
	});
	narrowButton->resize(
		st::communityAddChatButton.height + st::communityAddChatNarrowAddedWidth,
		st::communityAddChatButton.height);
	narrowButton->raise();
	narrowButton->hide();

	const auto pinToBottom = [=] {
		const auto shown = communityOverlaysShown();
		const auto narrow
			= (_scroll->width() < st::columnMinimalWidthLeft / 2);
		const auto buttonHeight = st::communityAddChatButton.height;
		const auto buttonWidth = buttonHeight
			+ st::communityAddChatNarrowAddedWidth;
		const auto stripHeight = buttonHeight
			+ st::defaultDialogRow.padding.top()
			+ st::defaultDialogRow.padding.bottom();
		if (!shown) {
			raw->toggle(false, anim::type::instant);
			narrowButton->hide();
			placeholder->resize(placeholder->width(), 0);
		} else if (narrow) {
			placeholder->resize(placeholder->width(), stripHeight);
			const auto bottom = std::max(0, _scroll->height() - stripHeight);
			raw->toggle(false, anim::type::instant);
			narrowButton->moveToLeft(
				(_scroll->width() - buttonWidth) / 2,
				bottom + st::defaultDialogRow.padding.top());
			narrowButton->show();
		} else {
			narrowButton->hide();
			raw->toggle(true, anim::type::instant);
			raw->resizeToWidth(_scroll->width());
			const auto height = raw->height();
			placeholder->resize(placeholder->width(), height);
			const auto bottom = std::max(0, _scroll->height() - height);
			raw->moveToLeft(0, bottom);
		}
		_scroll->setBarBottomInset(shown
			? (st::communityAddChatButtonMargin.top()
				+ buttonHeight
				+ st::communityAddChatButtonMargin.bottom())
			: 0);
	};
	rpl::merge(
		_scroll->sizeValue() | rpl::to_empty,
		raw->heightValue() | rpl::to_empty,
		_communityAddChatRefresh.events()
	) | rpl::on_next(pinToBottom, _communityAddChatLifetime);
	pinToBottom();
}

void Widget::setupMoreChatsBar() {
	if (_layout == Layout::Child) {
		return;
	}
	controller()->activeChatsFilter(
	) | rpl::on_next([=](FilterId id) {
		storiesToggleExplicitExpand(false);
		const auto cancelled = cancelSearch({ .forceFullCancel = true });
		const auto guard = gsl::finally([&] {
			if (cancelled) {
				controller()->content()->dialogsCancelled();
			}
		});

		if (!id) {
			_moreChatsBar = nullptr;
			updateControlsGeometry();
			return;
		}
		const auto filters = &session().data().chatsFilters();
		_moreChatsBar = std::make_unique<Ui::MoreChatsBar>(
			this,
			filters->moreChatsContent(id));

		trackScroll(_moreChatsBar->wrap());

		_moreChatsBar->barClicks(
		) | rpl::on_next([=] {
			if (const auto missing = filters->moreChats(id)
				; !missing.empty()) {
				Api::ProcessFilterUpdate(controller(), id, missing);
			}
		}, _moreChatsBar->lifetime());

		_moreChatsBar->closeClicks(
		) | rpl::on_next([=] {
			Api::ProcessFilterUpdate(controller(), id, {});
		}, _moreChatsBar->lifetime());

		if (_showAnimation) {
			_moreChatsBar->hide();
		} else {
			_moreChatsBar->show();
			_moreChatsBar->finishAnimating();
		}

		_moreChatsBar->heightValue(
		) | rpl::on_next([=] {
			updateControlsGeometry();
		}, _moreChatsBar->lifetime());
	}, lifetime());
}

void Widget::setupDownloadBar() {
	if (_layout == Layout::Child) {
		return;
	}

	Data::MakeDownloadBarContent(
	) | rpl::on_next([=](Ui::DownloadBarContent &&content) {
		const auto create = (content.count && !_downloadBar);
		if (create) {
			_downloadBar = std::make_unique<Ui::DownloadBar>(
				this,
				Data::MakeDownloadBarProgress());
		}
		if (_downloadBar) {
			_downloadBar->show(std::move(content));
		}
		if (create) {
			_downloadBar->heightValue(
			) | rpl::on_next([=] {
				updateControlsGeometry();
			}, _downloadBar->lifetime());

			_downloadBar->shownValue(
			) | rpl::filter(
				!rpl::mappers::_1
			) | rpl::on_next([=] {
				_downloadBar = nullptr;
				updateControlsGeometry();
			}, _downloadBar->lifetime());

			_downloadBar->clicks(
			) | rpl::on_next([=] {
				auto &&list = Core::App().downloadManager().loadingList();
				const auto guard = gsl::finally([] {
					Core::App().downloadManager().clearIfFinished();
				});
				auto first = (HistoryItem*)nullptr;
				for (const auto id : list) {
					if (!first) {
						first = id->object.item;
					} else {
						controller()->showSection(
							Info::Downloads::Make(
								controller()->session().user()));
						return;
					}
				}
				if (first && first->isHistoryEntry()) {
					controller()->showMessage(first);
				} else if (first) {
					controller()->showSection(
						Info::Downloads::Make(
							controller()->session().user()));
				}
			}, _downloadBar->lifetime());

			if (_connecting) {
				_connecting->raise();
			}
		}
	}, lifetime());
}

void Widget::updateScrollUpVisibility() {
	if (_scrollToAnimation.animating()) {
		return;
	}

	startScrollUpButtonAnimation(
		(_scroll->scrollTop() > (st::historyToDownShownAfter / 2))
		&& (_scroll->scrollTop() < _scroll->scrollTopMax()));
}

void Widget::startScrollUpButtonAnimation(bool shown) {
	const auto smallColumn = (width() < st::columnMinimalWidthLeft)
		|| _childList;
	shown &= !smallColumn;
	if (_scrollToTopIsShown == shown) {
		return;
	}
	_scrollToTopIsShown = shown;
	_scrollToTopShown.start(
		[=] { updateScrollUpPosition(); },
		_scrollToTopIsShown ? 0. : 1.,
		_scrollToTopIsShown ? 1. : 0.,
		smallColumn ? 0 : st::historyToDownDuration);
}

void Widget::updateScrollUpPosition() {
	// _scrollToTop is a child widget of _scroll, not me.
	auto top = anim::interpolate(
		0,
		_scrollToTop->height() + st::connectingMargin.top(),
		_scrollToTopShown.value(_scrollToTopIsShown ? 1. : 0.));
	_scrollToTop->moveToRight(
		st::historyToDownPosition.x(),
		_scroll->height() - top);
	const auto shouldBeHidden
		= !_scrollToTopIsShown && !_scrollToTopShown.animating();
	if (shouldBeHidden != _scrollToTop->isHidden()) {
		_scrollToTop->setVisible(!shouldBeHidden);
	}
}

void Widget::setupConnectingWidget() {
	_connecting = std::make_unique<Window::ConnectionState>(
		this,
		&session().account(),
		controller()->adaptive().oneColumnValue());
}

void Widget::setupSupportMode() {
	if (!session().supportMode()) {
		return;
	}

	fullSearchRefreshOn(session().settings().supportAllSearchResultsValue(
	) | rpl::to_empty);
}

void Widget::setupMainMenuToggle() {
	_mainMenu.under->setClickedCallback([=] {
		_mainMenu.toggle->clicked({}, Qt::LeftButton);
	});
	_mainMenu.under->stackUnder(_mainMenu.toggle);
	_mainMenu.toggle->setClickedCallback([=] { showMainMenu(); });
	_mainMenu.toggle->setIsMenuButton(true);
	_mainMenu.toggle->setAccessibleName(tr::lng_main_menu(tr::now));

	rpl::single(rpl::empty) | rpl::then(
		controller()->filtersMenuChanged()
	) | rpl::on_next([=] {
		const auto filtersHidden = !controller()->filtersWidth();
		_mainMenu.toggle->setVisible(filtersHidden);
		_mainMenu.under->setVisible(filtersHidden);
		_searchForNarrowLayout->setVisible(!filtersHidden);
		updateControlsGeometry();
	}, lifetime());

	rpl::combine(
		Window::OtherAccountsUnreadState(&controller()->session().account()),
		rpl::single(rpl::empty) | rpl::then(
			Caelestia::Config::Instance().changes(
			) | rpl::filter([](const QString &key) {
				return key == u"hide_unread_logo"_q
					|| key == u"hide_unread_all"_q;
			}) | rpl::to_empty
		)
	) | rpl::on_next([=](const Window::OthersUnreadState &state, rpl::empty_value) {
		const auto icon = (Caelestia::HideUnreadLogo() || !state.count)
			? nullptr
			: !state.allMuted
			? &st::dialogsMenuToggleUnread
			: &st::dialogsMenuToggleUnreadMuted;
		_mainMenu.toggle->setIconOverride(icon, icon);
	}, _mainMenu.toggle->lifetime());

	Caelestia::Config::Instance().changes(
	) | rpl::on_next([=](const QString &key) {
		if (key.startsWith(u"hide_unread_"_q)) {
			_inner->update();
		}
	}, lifetime());
}

void Widget::setupStories() {
	_stories->verticalScrollEvents(
	) | rpl::on_next([=](not_null<QWheelEvent*> e) {
		_scroll->viewportEvent(e);
	}, _stories->lifetime());

	if (!Core::App().settings().storiesClickTooltipHidden()) {
		// Don't create tooltip
		// until storiesClickTooltipHidden can be returned to false.
		const auto hideTooltip = [=] {
			Core::App().settings().setStoriesClickTooltipHidden(true);
			Core::App().saveSettingsDelayed();
		};
		InvokeQueued(_stories.get(), [=] {
			_stories->setShowTooltip(
				controller()->content(),
				rpl::combine(
					Core::App().settings().storiesClickTooltipHiddenValue(),
					shownValue(),
					!rpl::mappers::_1 && rpl::mappers::_2),
				hideTooltip);
		});
	}

	_storiesContents.fire(Stories::ContentForSession(
		&controller()->session(),
		Data::StorySourcesList::NotHidden));

	const auto currentSource = [=] {
		using List = Data::StorySourcesList;
		return _openedFolder ? List::Hidden : List::NotHidden;
	};

	rpl::combine(
		_scroll->positionValue(),
		_scroll->movementValue(),
		_storiesExplicitExpandValue.value()
	) | rpl::on_next([=](
			Ui::ElasticScrollPosition position,
			Ui::ElasticScrollMovement movement,
			int explicitlyExpanded) {
		if (_stories->isHidden()) {
			return;
		}
		const auto overscrollTop = std::max(-position.overscroll, 0);
		if (overscrollTop > 0 && _storiesExplicitExpand) {
			_scroll->setOverscrollDefaults(
				-st::dialogsStoriesFull.height,
				0,
				true);
		}
		if (explicitlyExpanded > 0 && explicitlyExpanded < overscrollTop) {
			_storiesExplicitExpandAnimation.stop();
			_storiesExplicitExpand = false;
			_storiesExplicitExpandValue = 0;
			return;
		}
		const auto above = std::max(explicitlyExpanded, overscrollTop);
		if (_aboveScrollAdded != above) {
			_aboveScrollAdded = above;
			if (_updateScrollGeometryCached) {
				_updateScrollGeometryCached();
			}
		}
		using Phase = Ui::ElasticScrollMovement;
		_stories->setExpandedHeight(
			_aboveScrollAdded,
			((movement == Phase::Momentum || movement == Phase::Returning)
				&& (explicitlyExpanded < above)));
		if (position.overscroll > 0
			|| (position.value
				> (_storiesExplicitExpandScrollTop
					+ st::dialogsRowHeight))) {
			storiesToggleExplicitExpand(false);
		}
		updateTopBarActionsPosition();
	}, lifetime());

	_stories->collapsedGeometryChanged(
	) | rpl::on_next([=] {
		updateTopBarActionsPosition();
		updateStoriesTitleShown();
	}, lifetime());

	_stories->clicks(
	) | rpl::on_next([=](uint64 id) {
		const auto peerId = PeerId(int64(id));
		const auto peer = session().data().peer(peerId);
		if (Media::Stories::CanPostStory(peer)
			&& peer->isSelf()
			&& !session().data().stories().source(peerId)) {
			Media::Stories::PostStory(controller(), peer);
		} else {
			controller()->openPeerStories(peerId, currentSource());
		}
	}, lifetime());

	_stories->addStoryClicks(
	) | rpl::on_next([=](uint64 id) {
		const auto peer = session().data().peer(PeerId(int64(id)));
		if (Media::Stories::CanPostStory(peer)) {
			Media::Stories::PostStory(controller(), peer);
		}
	}, lifetime());

	_stories->showMenuRequests(
	) | rpl::on_next([=](const Stories::ShowMenuRequest &request) {
		FillSourceMenu(controller(), request);
	}, lifetime());

	_stories->cancelUploadRequests(
	) | rpl::on_next([=](uint64 uploadId) {
		Stories::ConfirmCancelUpload(controller(), uploadId);
	}, lifetime());

	_stories->loadMoreRequests(
	) | rpl::on_next([=] {
		session().data().stories().loadMore(currentSource());
	}, lifetime());

	_stories->toggleExpandedRequests(
	) | rpl::on_next([=](bool expanded) {
		const auto position = _scroll->position();
		if (!expanded) {
			_scroll->setOverscrollDefaults(0, 0);
		} else if (position.value > 0 || position.overscroll >= 0) {
			storiesToggleExplicitExpand(true);
			_scroll->setOverscrollDefaults(0, 0);
		} else {
			_scroll->setOverscrollDefaults(
				-st::dialogsStoriesFull.height,
				0);
		}
	}, lifetime());

	_stories->emptyValue() | rpl::skip(1) | rpl::on_next([=] {
		updateStoriesVisibility();
	}, lifetime());

	_stories->widthValue() | rpl::on_next([=] {
		updateTopBarActionsPosition();
	}, lifetime());
}

void Widget::setupAddStory() {
	const auto button = _addStory->entity();
	button->setAccessibleName(tr::lng_story_add_button(tr::now));
	Ui::InstallTooltip(button, [] {
		return tr::lng_story_add_button(tr::now);
	});
	button->setClickedCallback([=] {
		const auto self = session().user();
		if (Media::Stories::CanPostStory(self)) {
			Media::Stories::PostStory(controller(), self);
		}
	});
	Ui::SetupButtonContextMenu(
		button,
		&st::popupMenuWithIcons,
		[=](not_null<Ui::PopupMenu*> menu) {
			menu->addAction(
				tr::lng_translate_menu_hide(tr::now),
				[=] {
					Stories::SetAddStoryButtonHidden(
						true);
					updateTopBarActionsVisibility(
						anim::type::normal);
				},
				&st::menuIconStealth);
			menu->setForcedOrigin(
				Ui::PanelAnimation::Origin::TopRight);
		},
		[=](not_null<Ui::PopupMenu*> menu) {
			const auto extend
				= Ui::BoxShadow::ExtendFor(menu->st().shadow);
			const auto skip = st::dialogsAddStoryMenuSkip;
			const auto anchor = QPoint(
				button->width() + extend.right(),
				button->height() + skip);
			return Ui::PopupMenu::ConstrainToParentScreen(
				menu,
				button->mapToGlobal(anchor));
		});

	rpl::merge(
		session().data().stories().sourcesChanged(
			Data::StorySourcesList::NotHidden),
		session().appConfig().refreshed()
	) | rpl::on_next([=] {
		updateTopBarActionsVisibility(anim::type::normal);
	}, _addStory->lifetime());
}

void Widget::storiesToggleExplicitExpand(bool expand) {
	if (_storiesExplicitExpand == expand) {
		if (!expand && _scroll->position().overscroll < 0) {
			_scroll->setOverscrollDefaults(0, 0);
			_scroll->returnToOverscrollDefaults();
		}
		return;
	}
	_storiesExplicitExpand = expand;
	if (!expand) {
		_scroll->setOverscrollDefaults(0, 0, true);
	}
	const auto height = st::dialogsStoriesFull.height;
	const auto duration = kStoriesExpandDuration;
	_storiesExplicitExpandScrollTop = _scroll->position().value;
	_storiesExplicitExpandAnimation.start([=](float64 value) {
		_storiesExplicitExpandValue = int(base::SafeRound(value));
	}, expand ? 0 : height, expand ? height : 0, duration, anim::sineInOut);
}

void Widget::trackScroll(not_null<Ui::RpWidget*> widget) {
	widget->events(
	) | rpl::on_next([=](not_null<QEvent*> e) {
		const auto type = e->type();
		if (type == QEvent::TouchBegin
			|| type == QEvent::TouchUpdate
			|| type == QEvent::TouchEnd
			|| type == QEvent::TouchCancel
			|| type == QEvent::Wheel) {
			_scroll->viewportEvent(e);
		}
	}, widget->lifetime());
}

void Widget::setupShortcuts() {
	const auto install = [=](not_null<QWidget*> target) {
		const auto shortcut = Ui::CreateChild<QShortcut>(target);
		shortcut->setKey(QKeySequence(Qt::SHIFT | Qt::Key_Space));
		shortcut->setContext(Qt::WidgetShortcut);
		shortcut->setAutoRepeat(false);
		QObject::connect(
			shortcut,
			&QShortcut::activated,
			this,
			[=] { _inner->toggleChatByKey(Qt::ShiftModifier); });
		return shortcut;
	};
	install(this);
	const auto searchShortcut = install(_search->rawTextEdit());
	_search->changes() | rpl::on_next([=] {
		searchShortcut->setEnabled(_search->getLastText().isEmpty());
	}, _search->lifetime());

	Shortcuts::Requests(
	) | rpl::filter([=] {
		return isActiveWindow()
			&& Ui::InFocusChain(this)
			&& !_childList
			&& !controller()->isLayerShown()
			&& !controller()->window().locked();
	}) | rpl::on_next([=](not_null<Shortcuts::Request*> request) {
		using Command = Shortcuts::Command;

		const auto active = controller()->activeChatCurrent();
		if (!active || _inner->selecting()) {
			request->check(Command::ShowChatMenu, 1)
			&& request->handle([=] {
				Window::ActivateWindow(controller());
				_inner->showPeerMenu();
				return true;
			});
		}
		if (!active) {
			request->check(Command::Search) && request->handle([=] {
				if (const auto forum = _openedForum) {
					const auto history = forum->history();
					controller()->searchInChat(history);
					return true;
				} else if (_openedFolder && _subsectionTopBar) {
					if (!_subsectionTopBar->searchSetFocus()) {
						controller()->searchInChat(_openedFolder);
					}
					return true;
				} else if (const auto community = _openedCommunity) {
					if (!_subsectionTopBar->searchSetFocus()) {
						const auto history = session().data().history(
							community->channel());
						controller()->searchInChat(history);
					}
					return true;
				} else if (!_childList && _search->isVisible()) {
					_search->setFocus();
					return true;
				}
				return false;
			});
			request->check(Command::ShowChatPreview, 1)
			&& request->handle([=] {
				if (_inner) {
					Window::ActivateWindow(controller());
					return _inner->showChatPreview();
				}
				return true;
			});
		}
	}, lifetime());
}

void Widget::fullSearchRefreshOn(rpl::producer<> events) {
	std::move(
		events
	) | rpl::filter([=] {
		return !_searchQuery.isEmpty();
	}) | rpl::on_next([=] {
		_searchTimer.cancel();
		_searchProcess.cache.clear();
		const auto queries = base::take(_searchProcess.queries);
		for (const auto &[requestId, query] : queries) {
			session().api().request(requestId).cancel();
		}
		_singleMessageSearch.clear();
		_searchQuery = QString();
		_scroll->scrollToY(0);
		cancelSearchRequest();
		search();
	}, lifetime());
}

void Widget::updateControlsVisibility(bool fast) {
	updateLoadMoreChatsVisibility();
	if (_suggestions) {
		_suggestions->setVisible(!_showAnimation);
	}
	for (const auto &suggestions : _hidingSuggestions) {
		suggestions->setVisible(!_showAnimation);
	}
	_scroll->setVisible(!suggestionsCoverList() && _hidingSuggestions.empty());
	updateStoriesVisibility(fast
		? anim::type::instant
		: anim::type::normal);
	if ((_subsectionTopBar) && _searchHasFocus) {
		setInnerFocus();
	}
	if (_updateTelegram) {
		_updateTelegram->show();
	}
	const auto useSubsectionBar = (_openedFolder && !UseCaelestiaBarForFolder(this))
		|| _openedForum
		|| _openedCommunity;
	_searchControls->setVisible(!useSubsectionBar);
	if (_moreChatsBar) {
		_moreChatsBar->show();
	}
	if (_frozenAccountBar) {
		_frozenAccountBar->show();
	}
	if (_chatFilters) {
		_chatFilters->setVisible(!_openedForum);
	}
	updateCommunityOverlaysVisibility();
	if (useSubsectionBar && _subsectionTopBar) {
		_subsectionTopBar->show();
		if (_forumTopShadow) {
			_forumTopShadow->show();
		}
		if (_forumGroupCallBar) {
			_forumGroupCallBar->show();
		}
		if (_forumRequestsBar) {
			_forumRequestsBar->show();
		}
		if (_forumReportBar) {
			_forumReportBar->show();
		}
	} else {
		updateJumpToDateVisibility(fast);
		updateSearchFromVisibility(fast);
	}
	if (_connecting) {
		_connecting->setForceHidden(false);
	}
	if (_childList && !_hideChildListCanvas) {
		_childList->show();
		_childListShadow->show();
	} else if (_childList) {
		_childList->hide();
		if (_childListShadow) {
			_childListShadow->hide();
		}
	}
	if (_hideChildListCanvas) {
		_hideChildListCanvas->show();
	}
	if (_childList && !_hideChildListCanvas && _searchHasFocus) {
		setInnerFocus();
	}
	updateTopBarActionsPosition();
}

void Widget::updateTopBarActionsPosition() {
	const auto stories
		= (_stories && !_stories->empty() && !_stories->isHidden())
		? _stories->collapsedGeometryCurrent()
		: Stories::List::CollapsedGeometry();
	const auto barIt = sWidgetStates().find(this);
	const auto searchRight = (barIt != sWidgetStates().end()
		&& barIt->second.barShown
		&& barIt->second.bar)
		? (barIt->second.barLeft + barIt->second.barW)
		: (_search->x() + _search->width());
	const auto lockRight = stories.geometry.isEmpty()
		? searchRight
		: anim::interpolate(
			stories.geometry.x(),
			searchRight,
			stories.expanded);
	const auto lockLeft = lockRight - _lockUnlock->width();
	_lockUnlock->move(lockLeft, st::dialogsFilterPadding.y());

	const auto storyRight = session().domain().local().hasLocalPasscode()
		? lockLeft
		: searchRight;
	_addStory->move(
		storyRight - st::dialogsAddStoryRight - _addStory->width(),
		_search->y() + (_search->height() - _addStory->height()) / 2);
}

void Widget::updateHasFocus(not_null<QWidget*> focused) {
	const auto has = (focused == _search.data())
		|| (focused == _search->rawTextEdit());
	if (_searchHasFocus != has) {
		_searchHasFocus = has;
		if (has) {
			_inner->clearChatSelection();
		}
		if (_postponeProcessSearchFocusChange) {
			return;
		} else if (has) {
			processSearchFocusChange();
		} else {
			// Search field may loose focus from the destructor of some
			// widget, in that case we don't want to destroy _suggestions
			// synchronously, because it may lead to a crash.
			crl::on_main(this, [=] { processSearchFocusChange(); });
		}
	}
}

void Widget::toggleFiltersMenu(bool enabled) {
	if (_layout == Layout::Child) {
		enabled = false;
	}
	if (const auto id = controller()->windowId()
		; id.forum() || id.folder() || id.community()) {
		enabled = false;
	}
	if (!enabled == !_chatFilters) {
		return;
	} else if (enabled) {
		class NoScrollPropagationWidget final : public Ui::RpWidget {
		public:
			using Ui::RpWidget::RpWidget;

		protected:
			void touchEvent(QTouchEvent *e) {
				e->accept();
			}
			void wheelEvent(QWheelEvent *e) override final {
				e->accept();
			}

		};

		_chatFilters = base::make_unique_q<NoScrollPropagationWidget>(this);
		const auto raw = _chatFilters.get();
		const auto inner = Ui::AddChatFiltersTabsStrip(
			_chatFilters.get(),
			&session(),
			[this](FilterId id) {
				if (controller()->activeChatsFilterCurrent() != id) {
					controller()->setActiveChatsFilter(id);
				} else {
					_scroll->scrollToY(0);
				}
			},
			Window::GifPauseReason::Any,
			controller(),
			true);
		raw->setVisible(_searchState.query.isEmpty()
			&& !_openedForum
			&& !_searchState.community
			&& !searchInPeer());
		raw->stackUnder(_scroll);
		raw->resizeToWidth(width());
		const auto shadow = Ui::CreateChild<Ui::PlainShadow>(raw);
		shadow->show();
		inner->sizeValue() | rpl::on_next([=, this](const QSize &s) {
			raw->resize(s);
			shadow->setGeometry(
				0,
				s.height() - shadow->height(),
				s.width(),
				shadow->height());
			updateControlsGeometry();
		}, _chatFilters->lifetime());
		updateControlsGeometry();
	} else {
		_chatFilters = nullptr;
	}
}

bool Widget::cancelSearchByMouseBack() {
	return _searchHasFocus
		&& !_searchSuggestionsLocked
		&& !_searchState.inChat
		&& cancelSearch({ .jumpBackToSearchedChat = true });
}

void Widget::processSearchFocusChange() {
	_searchSuggestionsLocked = _suggestions && _suggestions->persist();
	updateCancelSearch();
	updateForceDisplayWide();
	updateSuggestions(anim::type::normal);
	if (const auto it = sWidgetStates().find(this);
		it != sWidgetStates().end() && it->second.syncBarExpansion) {
		it->second.syncBarExpansion();
	}
}

bool Widget::searchActive() const {
	return Ui::ScreenReaderModeActive() ? _searchEngaged : _searchHasFocus;
}

void Widget::updateSuggestions(anim::type animated) {
	const auto suggest = (searchActive() || _searchSuggestionsLocked)
		&& !_searchState.inChat;
	if (_showAnimation
		|| anim::Disabled()
		|| !session().data().chatsListLoaded()) {
		animated = anim::type::instant;
	}
	if (!suggest && _suggestions) {
		const auto wasTabsOnly = _suggestions->tabsOnly();
		if (animated == anim::type::normal && !wasTabsOnly) {
			auto taken = base::take(_suggestions);
			taken->setVisible(false);
			storiesExplicitCollapse();
			updateStoriesVisibility();
			startWidthAnimation();
			taken->setVisible(true);
			_suggestions = base::take(taken);

			_suggestions->hide(animated, [=, raw = _suggestions.get()] {
				stopWidthAnimation();
				_hidingSuggestions.erase(
					ranges::remove(
						_hidingSuggestions,
						raw,
						&std::unique_ptr<Suggestions>::get),
					end(_hidingSuggestions));
				updateControlsVisibility();
			});
			_hidingSuggestions.push_back(std::move(_suggestions));
		} else {
			_suggestions = nullptr;
			_hidingSuggestions.clear();
			stopWidthAnimation();
			storiesExplicitCollapse();
			updateControlsVisibility();
			_scroll->show();
			if (wasTabsOnly) {
				updateControlsGeometry();
			}
		}
	} else if (!suggest
		&& !_hidingSuggestions.empty()
		&& (animated == anim::type::instant)) {
		_hidingSuggestions.clear();
		stopWidthAnimation();
		updateControlsVisibility();
		_scroll->show();
	} else if (suggest && !_suggestions) {
		_hidingSuggestions.clear();
		const auto tabsOnly = (_inner->state() != WidgetState::Default);
		if (animated == anim::type::normal && !tabsOnly) {
			startWidthAnimation();
		}
		// Hides stories and passcode lock.
		updateStoriesVisibility();
		_suggestions = std::make_unique<Suggestions>(
			this,
			controller(),
			TopPeersContent(&session()),
			RecentPeersContent(&session()));
		if (tabsOnly) {
			_suggestions->setTabsOnly(true);
			_suggestions->consumeSearchQuery(currentSearchQuery());
		}
		_suggestions->clearSearchQueryRequests() | rpl::on_next([=] {
			setSearchQuery(QString());
		}, _suggestions->lifetime());
		_suggestions->reapplySearchQueryRequests() | rpl::on_next([=] {
			applySearchUpdate();
		}, _suggestions->lifetime());
		_searchSuggestionsLocked = false;

		rpl::merge(
			_suggestions->topPeerChosen(),
			_suggestions->recentPeerChosen(),
			_suggestions->myChannelChosen(),
			_suggestions->recommendationChosen(),
			_suggestions->globalChannelChosen()
		) | rpl::on_next([=](not_null<PeerData*> peer) {
			if (_searchSuggestionsLocked
				&& (!_suggestions || !_suggestions->persist())) {
				processSearchFocusChange();
			}
			chosenRow({
				.key = peer->owner().history(peer),
				.newWindow = base::IsCtrlPressed(),
			});
			if (!_searchSuggestionsLocked && _searchHasFocus) {
				setFocus();
				controller()->widget()->setInnerFocus();
			}
		}, _suggestions->lifetime());

		rpl::merge(
			_suggestions->openBotMainAppRequests(),
			_suggestions->recentAppChosen()
		) | rpl::on_next([=](not_null<PeerData*> peer) {
			if (const auto user = peer->asUser()) {
				if (const auto info = user->botInfo.get()) {
					if (info->hasMainApp) {
						openBotMainApp(user);
						return;
					}
				}
			}
			chosenRow({
				.key = peer->owner().history(peer),
				.newWindow = base::IsCtrlPressed(),
			});
		}, _suggestions->lifetime());

		rpl::merge(
			_suggestions->popularAppChosen(),
			_suggestions->globalAppChosen()
		) | rpl::on_next([=](not_null<PeerData*> peer) {
			controller()->showPeerInfo(peer);
		}, _suggestions->lifetime());

		_suggestions->closeRequests() | rpl::on_next([=] {
			closeSuggestions();
		}, _suggestions->lifetime());

		_suggestions->persistReleased() | rpl::on_next([=] {
			processSearchFocusChange();
		}, _suggestions->lifetime());

		updateControlsGeometry();

		_suggestions->show(
			tabsOnly ? anim::type::instant : animated,
			[=] { stopWidthAnimation(); });
		if (_showAnimation) {
			_suggestions->setVisible(false);
		}
		if (!tabsOnly) {
			_scroll->hide();
		}
	} else {
		if (suggest && _suggestions) {
			const auto tabsOnly = (_inner->state() != WidgetState::Default);
			if (_suggestions->tabsOnly() != tabsOnly) {
				_suggestions->setTabsOnly(tabsOnly);
				stopWidthAnimation();
				updateControlsGeometry();
				updateControlsVisibility();
			}
		}
		updateStoriesVisibility();
	}
	_inner->setDeselectOnTopUp(_suggestions && _suggestions->tabsOnly());
}

bool Widget::suggestionsCoverList() const {
	return _suggestions && !_suggestions->tabsOnly();
}

void Widget::closeSuggestions() {
	if (_suggestions && _suggestions->ownsSearchQuery(currentSearchQuery())) {
		_suggestions->consumeSearchQuery(QString());
		setSearchQuery(QString());
	}
	_searchSuggestionsLocked = false;
	_searchHasFocus = false;
	setFocus();
	updateForceDisplayWide();
	updateCancelSearch();
	updateSuggestions(anim::type::normal);
}

void Widget::openBotMainApp(not_null<UserData*> bot) {
	session().attachWebView().open({
		.bot = bot,
		.context = {
			.controller = controller(),
			.maySkipConfirmation = true,
		},
		.source = InlineBots::WebViewSourceBotProfile(),
	});
}

void Widget::changeOpenedSubsection(
		FnMut<void()> change,
		bool fromRight,
		anim::type animated) {
	if (isHidden()) {
		animated = anim::type::instant;
	}
	_chatsFilterSlideCanvas = nullptr;
	auto oldContentCache = QPixmap();
	const auto showDirection = fromRight
		? Window::SlideDirection::FromRight
		: Window::SlideDirection::FromLeft;
	if (animated == anim::type::normal) {
		if (_connecting) {
			_connecting->setForceHidden(true);
		}
		oldContentCache = grabForFolderSlideAnimation();
	}
	//_scroll->verticalScrollBar()->setMinimum(0);
	_showAnimation = nullptr;
	destroyChildListCanvas();
	change();
	refreshTopBars();
	updateSuggestions(anim::type::instant);
	updateControlsVisibility(true);
	_peerSearch.clear();
	_api.request(base::take(_topicSearchRequest)).cancel();
	if (animated == anim::type::normal) {
		if (_connecting) {
			_connecting->setForceHidden(true);
		}
		auto newContentCache = grabForFolderSlideAnimation();
		if (_connecting) {
			_connecting->setForceHidden(false);
		}
		startSlideAnimation(
			std::move(oldContentCache),
			std::move(newContentCache),
			showDirection);
	}
}

void Widget::destroyChildListCanvas() {
	const auto guard = base::take(_hideChildListCanvas);
	_inner->setProperty("caelestia_child_list_slide", false);
	ResetNarrowMorph(this);
	_childListShown = _childList ? 1. : 0.;
	if (_childList) {
		_childList->show();
		if (_childListShadow) {
			_childListShadow->show();
		}
	}
	updateControlsGeometry();
	if (_childList && Ui::InFocusChain(this)) {
		setInnerFocus();
	}
}

void Widget::changeOpenedFolder(Data::Folder *folder, anim::type animated) {
	if (_openedFolder == folder) {
		return;
	}
	if (UseCaelestiaBarForFolder(this)) {
		const auto doSlide = (animated == anim::type::normal)
			&& !isHidden()
			&& !_showAnimation
			&& !_scroll->isHidden();
		_chatsFilterSlideCanvas = nullptr;
		if (doSlide) {
			_innerList->resizeToWidth(_scroll->width());
		}
		auto wasCache = doSlide ? grabForChatsFilterSlide() : QPixmap();
		_showAnimation = nullptr;
		destroyChildListCanvas();
		cancelSearch({ .forceFullCancel = true });
		closeChildList(anim::type::instant);
		controller()->closeForum();
		_openedFolder = folder;
		_inner->changeOpenedFolder(folder);
		if (_stories) {
			_stories->setShowTitle(false);
			storiesExplicitCollapse();
		}
		updateFrozenAccountBar();
		updateTopBarSuggestions();
		refreshTopBars();
		updateSuggestions(anim::type::instant);
		updateControlsVisibility(true);
		_peerSearch.clear();
		_api.request(base::take(_topicSearchRequest)).cancel();
		if (const auto it = sWidgetStates().find(this);
			it != sWidgetStates().end() && it->second.bar) {
			it->second.bar->syncActiveStates();
		}
		if (doSlide && !wasCache.isNull()) {
			startChatsFilterSlide(
				std::move(wasCache),
				grabForChatsFilterSlide(),
				(folder == nullptr),
				st::dialogsFilterSlideDuration);
		}
		return;
	}
	changeOpenedSubsection([&] {
		cancelSearch({ .forceFullCancel = true });
		closeChildList(anim::type::instant);
		controller()->closeForum();
		_openedFolder = folder;
		_inner->changeOpenedFolder(folder);
		if (_stories) {
			_stories->setShowTitle(folder != nullptr);
			storiesExplicitCollapse();
		}
		updateFrozenAccountBar();
		updateTopBarSuggestions();
	}, (folder != nullptr), animated);
}

void Widget::storiesExplicitCollapse() {
	if (_storiesExplicitExpand) {
		storiesToggleExplicitExpand(false);
	} else if (_stories) {
		using Type = Ui::ElasticScroll::OverscrollType;
		_scroll->clearOverscroll();
		_scroll->setOverscrollTypes(
			_stories->isHidden() ? Type::Real : Type::Virtual,
			Type::Real);
	}
	_storiesExplicitExpandAnimation.stop();
	_storiesExplicitExpandValue = 0;

	using List = Data::StorySourcesList;
	collectStoriesUserpicsViews(_openedFolder
		? List::NotHidden
		: List::Hidden);
	_storiesContents.fire(Stories::ContentForSession(
		&session(),
		_openedFolder ? List::Hidden : List::NotHidden));
}

void Widget::collectStoriesUserpicsViews(Data::StorySourcesList list) {
	auto &map = (list == Data::StorySourcesList::Hidden)
		? _storiesUserpicsViewsHidden
		: _storiesUserpicsViewsShown;
	map.clear();
	const auto &owner = session().data();
	for (const auto &source : owner.stories().sources(list)) {
		if (const auto peer = owner.peerLoaded(source.id)) {
			if (auto view = peer->activeUserpicView(); view.cloud) {
				map.emplace(source.id, std::move(view));
			}
		}
	}
}

void Widget::changeOpenedForum(Data::Forum *forum, anim::type animated) {
	if (_openedForum == forum) {
		return;
	}
	_childListPostponed = false;
	changeOpenedSubsection([&] {
		cancelSearch({ .forceFullCancel = true });
		closeChildList(anim::type::instant);
		_openedForum = forum;
		_searchState.tab = forum
			? ChatSearchTab::ThisPeer
			: ChatSearchTab::MyMessages;
		_searchWithPostsPreview = computeSearchWithPostsPreview();
		_api.request(base::take(_topicSearchRequest)).cancel();
		_inner->changeOpenedForum(forum);
		storiesToggleExplicitExpand(false);
		updateFrozenAccountBar();
		updateTopBarSuggestions();
		updateStoriesVisibility();
	}, (forum != nullptr), animated);
}

void Widget::changeOpenedCommunity(
		Data::CommunityInfo *community,
		anim::type animated) {
	if (_openedCommunity == community) {
		return;
	}
	changeOpenedSubsection([&] {
		cancelSearch({ .forceFullCancel = true });
		closeChildList(anim::type::instant);
		controller()->closeForum();
		_openedCommunity = community;
		_inner->changeOpenedCommunity(community);
		updateFrozenAccountBar();
		updateTopBarSuggestions();
		updateCommunityRequestsBubble();
		updateCommunityAddChatButton();
	}, (community != nullptr), animated);
}

void Widget::hideChildList() {
	if (_childList) {
		controller()->closeForum();
	}
}

void Widget::refreshTopBars() {
	const auto needSubsectionBar = (_openedFolder && !UseCaelestiaBarForFolder(this))
		|| _openedForum
		|| _openedCommunity;
	if (needSubsectionBar) {
		if (!_subsectionTopBar) {
			_subsectionTopBar.create(this, controller());
			if (_stories) {
				_stories->raise();
			}
			_subsectionTopBar->searchCancelled(
			) | rpl::on_next([=] {
				escape();
			}, _subsectionTopBar->lifetime());
			_subsectionTopBar->searchSubmitted(
			) | rpl::on_next([=] {
				submit();
			}, _subsectionTopBar->lifetime());
			_subsectionTopBar->searchQuery(
			) | rpl::on_next([=](QString query) {
				applySearchUpdate();
			}, _subsectionTopBar->lifetime());
			_subsectionTopBar->searchModeChanges(
			) | rpl::on_next([=](bool) {
				updateStoriesVisibility();
			}, _subsectionTopBar->lifetime());
			_subsectionTopBar->jumpToDateRequest(
			) | rpl::on_next([=] {
				showCalendar();
			}, _subsectionTopBar->lifetime());
			_subsectionTopBar->chooseFromUserRequest(
			) | rpl::on_next([=] {
				showSearchFrom();
			}, _subsectionTopBar->lifetime());
			updateControlsGeometry();
		}
		const auto communityHistory = _openedCommunity
			? session().data().history(_openedCommunity->channel()).get()
			: nullptr;
		const auto history = _openedForum
			? _openedForum->history().get()
			: communityHistory;
		_subsectionTopBar->setActiveChat(
			HistoryView::TopBarWidget::ActiveChat{
				.key = (history
					? Dialogs::Key(history)
					: Dialogs::Key(_openedFolder)),
				.section = Dialogs::EntryState::Section::ChatsList,
			}, history ? history->sendActionPainter() : nullptr);
		if (_forumSearchRequested) {
			showSearchInTopBar(anim::type::instant);
		}
	} else if (_subsectionTopBar) {
		if (_subsectionTopBar->searchHasFocus()) {
			setFocus();
		}
		_subsectionTopBar.destroy();
		updateSearchFromVisibility(true);
	}
	_forumSearchRequested = false;
	if (_openedForum && _openedForum->peer()->isChannel()) {
		const auto peer = _openedForum->peer();
		peer->updateFull();

		_forumReportBar = std::make_unique<HistoryView::ContactStatus>(
			controller(),
			this,
			peer,
			true);
		_forumRequestsBar = std::make_unique<Ui::RequestsBar>(
			this,
			HistoryView::RequestsBarContentByPeer(
				peer,
				st::historyRequestsUserpics.size,
				true));
		_forumGroupCallBar = std::make_unique<Ui::GroupCallBar>(
			this,
			HistoryView::GroupCallBarContentByPeer(
				peer,
				st::historyGroupCallUserpics.size,
				true),
			Core::App().appDeactivatedValue());
		_forumTopShadow = std::make_unique<Ui::PlainShadow>(this);

		_forumRequestsBar->barClicks(
		) | rpl::on_next([=] {
			RequestsBoxController::Start(controller(), peer);
		}, _forumRequestsBar->lifetime());

		rpl::merge(
			_forumGroupCallBar->barClicks(),
			_forumGroupCallBar->joinClicks()
		) | rpl::on_next([=] {
			if (peer->groupCall()) {
				controller()->startOrJoinGroupCall(peer);
			}
		}, _forumGroupCallBar->lifetime());

		if (_showAnimation) {
			_forumTopShadow->hide();
			_forumGroupCallBar->hide();
			_forumRequestsBar->hide();
			_forumReportBar->bar().hide();
		} else {
			_forumTopShadow->show();
			_forumGroupCallBar->show();
			_forumRequestsBar->show();
			_forumReportBar->show();
			_forumGroupCallBar->finishAnimating();
			_forumRequestsBar->finishAnimating();
		}

		rpl::combine(
			_forumGroupCallBar->heightValue(),
			_forumRequestsBar->heightValue(),
			_forumReportBar->bar().heightValue()
		) | rpl::on_next([=] {
			updateControlsGeometry();
		}, _forumRequestsBar->lifetime());
	} else {
		_forumTopShadow = nullptr;
		_forumGroupCallBar = nullptr;
		_forumRequestsBar = nullptr;
		_forumReportBar = nullptr;
		updateControlsGeometry();
	}
}

void Widget::showSearchInTopBar(anim::type animated) {
	if (!_subsectionTopBar) {
		_search->setFocus();
		updateForceDisplayWide();
		return;
	}

	_subsectionTopBar->toggleSearch(true, animated);
	updateForceDisplayWide();
}

void Widget::switchToChatsFilter(FilterId id) {
	const auto was = _inner->filterId();
	_chatsFilterForTopBarSuggestion = id;
	const auto animated = (was != id)
		&& !isHidden()
		&& !_showAnimation
		&& !_scroll->isHidden()
		&& (anim::ExpressiveEnabled()
			|| _chatsFilterSwipeSwitch
			|| (_chatFilters && !_chatFilters->isHidden()));
	if (!animated) {
		_inner->switchToFilter(id);
		return;
	}
	const auto &list = session().data().chatsFilters().list();
	const auto indexOf = [&](FilterId filterId) {
		return int(ranges::find(list, filterId, &Data::ChatFilter::id)
			- begin(list));
	};
	const auto slideLeft = (indexOf(id) < indexOf(was));
	const auto duration = _chatsFilterSwipeSwitch
		? st::dialogsFilterSwipeSlideDuration
		: st::dialogsFilterSlideDuration;
	_chatsFilterSlideCanvas = nullptr;
	_innerList->resizeToWidth(_scroll->width());
	auto wasCache = grabForChatsFilterSlide();
	_inner->switchToFilter(id);
	if (_inner->filterId() == was) {
		return;
	}
	startChatsFilterSlide(
		std::move(wasCache),
		grabForChatsFilterSlide(),
		slideLeft,
		duration);
}

QPixmap Widget::grabForChatsFilterSlide() {
	const auto hidden = _scrollToTop->isHidden();
	if (!hidden) {
		_scrollToTop->hide();
	}
	auto result = Ui::GrabOpaque(
		_scroll.data(),
		_scroll->rect(),
		st::dialogsBg->c);
	if (!hidden) {
		_scrollToTop->show();
	}
	return result;
}

void Widget::startChatsFilterSlide(
		QPixmap wasCache,
		QPixmap nowCache,
		bool slideLeft,
		crl::time duration) {
	const auto floating = (_layout != Layout::Child)
		&& (y() > 0)
		&& Caelestia::ThemeManager::Instance().floatingPanels();
	const auto expressive = anim::ExpressiveEnabled();
	_chatsFilterSlideCanvas = base::make_unique_q<Ui::RpWidget>(
		_scroll.data());
	const auto canvas = _chatsFilterSlideCanvas.get();
	canvas->setAttribute(Qt::WA_TransparentForMouseEvents);
	canvas->setAttribute(Qt::WA_OpaquePaintEvent, !floating);
	canvas->setGeometry(_scroll->rect());
	const auto animation
		= canvas->lifetime().make_state<Window::SlideAnimation>();
	animation->setDirection(slideLeft
		? Window::SlideDirection::FromLeft
		: Window::SlideDirection::FromRight);
	animation->setWithFade(expressive);
	animation->setPixmaps(std::move(wasCache), std::move(nowCache));
	animation->setDuration(expressive
		? std::max<crl::time>(duration, 260)
		: duration);
	canvas->paintOn([=](QPainter &p) {
		if (floating) {
			const auto cardRect = rect().translated(
				canvas->mapFrom(this, QPoint()));
			const auto cardRadius = std::min(
				float64(style::ConvertScale(28)),
				std::min(width(), height()) / 2.);
			if (cardRadius > 0.) {
				PainterHighQualityEnabler hq(p);
				auto path = QPainterPath();
				path.addRoundedRect(QRectF(cardRect), cardRadius, cardRadius);
				p.setClipPath(path, Qt::IntersectClip);
			}
		}
		p.fillRect(canvas->rect(), st::dialogsBg);
		animation->paintContents(p);
	});
	canvas->show();
	if (_connecting) {
		_connecting->raise();
	}
	animation->setRepaintCallback([=] { canvas->update(); });
	animation->setFinishedCallback([=] { _chatsFilterSlideCanvas = nullptr; });
	animation->start();
}

QPixmap Widget::grabForFolderSlideAnimation() {
	const auto hidden = _scrollToTop->isHidden();
	if (!hidden) {
		_scrollToTop->hide();
	}

	const auto rect = QRect(0, 0, width(), rect::bottom(_scroll));
	auto result = Ui::GrabWidget(this, rect);

	if (!hidden) {
		_scrollToTop->show();
	}
	return result;
}

void Widget::checkUpdateStatus() {
	Expects(!Core::UpdaterDisabled());

	if (_layout == Layout::Child) {
		return;
	}

	using Checker = Core::UpdateChecker;
	if (Checker().state() == Checker::State::Ready) {
		if (_updateTelegram) {
			return;
		}
		_updateTelegram.create(
			this,
			tr::lng_update_telegram(tr::now),
			st::dialogsUpdateButton,
			st::dialogsInstallUpdate,
			st::dialogsInstallUpdateOver,
			true);
		_updateTelegram->show();
		_updateTelegram->setClickedCallback([] {
			Core::checkReadyUpdate();
			Core::Restart();
		});
		if (_connecting) {
			_connecting->raise();
		}
	} else {
		if (!_updateTelegram) {
			return;
		}
		_updateTelegram.destroy();
	}
	updateControlsGeometry();
}

void Widget::setInnerFocus(bool unfocusSearch) {
	if (_childList && !_hideChildListCanvas) {
		_childList->setInnerFocus();
	} else if (_subsectionTopBar && _subsectionTopBar->searchSetFocus()) {
		return;
	} else if (!unfocusSearch
		&& (!_search->getLastText().isEmpty()
			|| _searchState.inChat
			|| _searchHasFocus
			|| _searchSuggestionsLocked)) {
		_search->setFocus();
	} else if (Ui::ScreenReaderModeActive()) {
		// Focus the chat list itself, so the screen reader announces the list
		// and its selected chat, instead of the unnamed dialogs container.
		_inner->setFocus();
	} else {
		setFocus();
	}
}

bool Widget::searchHasFocus() const {
	return _searchHasFocus;
}

Data::Forum *Widget::openedForum() const {
	return _openedForum;
}

void Widget::checkActivation() {
	_inner->checkActivation();
}

void Widget::jumpToTop(bool belowPinned) {
	if (session().supportMode()) {
		return;
	}
	if ((_searchState.query.trimmed().isEmpty() && !_searchState.inChat)) {
		auto to = 0;
		if (belowPinned) {
			const auto list = _openedForum
				? _openedForum->topicsList()
				: controller()->activeChatsFilterCurrent()
				? session().data().chatsFilters().chatsList(
					controller()->activeChatsFilterCurrent())
				: session().data().chatsList(_openedFolder);
			const auto count = int(list->pinned()->order().size());
			const auto row = _inner->st()->height;
			const auto min = (row * (count * 2 + 1) - _scroll->height()) / 2;
			if (_scroll->scrollTop() <= min) {
				return;
			}
			// Don't jump too high up, below the pinned chats.
			to = std::max(min, to);
		}
		_scrollToAnimation.stop();
		_scroll->scrollToY(to);
	}
}

void Widget::raiseWithTooltip() {
	raise();
	if (_stories) {
		Ui::PostponeCall(this, [=] {
			_stories->raiseTooltip();
		});
	}
}

void Widget::scrollToDefault(bool verytop) {
	if (verytop) {
		//_scroll->verticalScrollBar()->setMinimum(0);
	}
	_scrollToAnimation.stop();
	auto scrollTop = _scroll->scrollTop();
	const auto scrollTo = 0;
	if (scrollTop == scrollTo) {
		return;
	}
	const auto maxAnimatedDelta = _scroll->height();
	if (scrollTo + maxAnimatedDelta < scrollTop) {
		scrollTop = scrollTo + maxAnimatedDelta;
		_scroll->scrollToY(scrollTop);
	}

	startScrollUpButtonAnimation(false);

	const auto scroll = [=] {
		const auto animated
			= int(base::SafeRound(_scrollToAnimation.value(scrollTo)));
		const auto animatedDelta = animated - scrollTo;
		const auto realDelta = _scroll->scrollTop() - scrollTo;
		if (base::OppositeSigns(realDelta, animatedDelta)) {
			// We scrolled manually to the other side of target 'scrollTo'.
			_scrollToAnimation.stop();
		} else if (std::abs(realDelta) > std::abs(animatedDelta)) {
			// We scroll by animation only if it gets us closer to target.
			_scroll->scrollToY(animated);
		}
	};

	_scrollAnimationTo = scrollTo;
	_scrollToAnimation.start(
		scroll,
		scrollTop,
		scrollTo,
		st::slideDuration,
		anim::sineInOut);
}

void Widget::animateScrollToY(int ymin, int ymax) {
	if (!_scroll) {
		return;
	}
	const auto curTop = _scroll->scrollTop();
	const auto viewH = _scroll->height();
	auto scrollTo = curTop;
	if (ymax < 0) {
		scrollTo = ymin;
	} else if (ymin < curTop) {
		scrollTo = ymin;
	} else if (ymax > curTop + viewH) {
		scrollTo = ymax - viewH;
	}
	scrollTo = std::clamp(scrollTo, 0, _scroll->scrollTopMax());
	if (scrollTo == curTop) {
		return;
	}
	if (anim::Disabled()) {
		_scrollToAnimation.stop();
		_scroll->scrollToY(scrollTo);
		return;
	}
	_scrollToAnimation.stop();
	auto startTop = curTop;
	const auto maxAnimatedDelta = std::max(viewH * 6, 1);
	if (std::abs(scrollTo - startTop) > maxAnimatedDelta) {
		startTop = scrollTo + ((startTop > scrollTo) ? maxAnimatedDelta : -maxAnimatedDelta);
		_scroll->scrollToY(startTop);
	}
	const auto scroll = [=] {
		const auto animated
			= int(base::SafeRound(_scrollToAnimation.value(scrollTo)));
		const auto animatedDelta = animated - scrollTo;
		const auto realDelta = _scroll->scrollTop() - scrollTo;
		if (base::OppositeSigns(realDelta, animatedDelta)) {
			_scrollToAnimation.stop();
		} else if (std::abs(realDelta) > std::abs(animatedDelta)) {
			_scroll->scrollToY(animated);
		}
		if (!_scrollToAnimation.animating()) {
			updateScrollUpVisibility();
		}
	};
	_scrollAnimationTo = scrollTo;
	_scrollToAnimation.start(
		scroll,
		startTop,
		scrollTo,
		st::slideDuration,
		anim::sineInOut);
}

QPixmap Widget::grabNonNarrowScrollFrame() {
	auto scrollGeometry = _scroll->geometry();
	const auto top = _searchControls->y() + _searchControls->height();
	const auto skip = scrollGeometry.y() - top;
	auto wideGeometry = QRect(
		scrollGeometry.x(),
		scrollGeometry.y(),
		std::max(scrollGeometry.width(), st::columnMinimalWidthLeft),
		scrollGeometry.height());
	_scroll->setGeometry(wideGeometry);
	_inner->resize(wideGeometry.width(), _inner->height());
	_inner->setNarrowRatio(0.);
	if (const auto it = sWidgetStates().find(this);
		it != sWidgetStates().end()) {
		it->second.narrowMorph.grabbingFrame = true;
	}
	const auto savedMorph = _inner->property("caelestia_narrow_morph");
	_inner->setProperty("caelestia_narrow_morph", 0.0);
	const auto morphGuard = gsl::finally([&] {
		_inner->setProperty("caelestia_narrow_morph", savedMorph);
		if (const auto it = sWidgetStates().find(this);
			it != sWidgetStates().end()) {
			it->second.narrowMorph.grabbingFrame = false;
		}
	});
	Ui::SendPendingMoveResizeEvents(_scroll);
	const auto grabSize = QSize(
		wideGeometry.width(),
		skip + wideGeometry.height());
	auto image = QImage(
		grabSize * style::DevicePixelRatio(),
		QImage::Format_ARGB32_Premultiplied);
	image.setDevicePixelRatio(style::DevicePixelRatio());
	image.fill(Qt::transparent);
	{
		QPainter p(&image);
		Ui::RenderWidget(
			p,
			this,
			QPoint(),
			QRect(0, top, wideGeometry.width(), skip));
		if (_chatFilters
			&& _searchState.query.isEmpty()
			&& !_openedForum
			&& !_searchState.community
			&& !searchInPeer()) {
			Ui::RenderWidget(
				p,
				_chatFilters,
				QPoint(0, skip - _chatFilters->height()));
		}
		Ui::RenderWidget(p, _scroll, QPoint(0, skip));
	}
	if (scrollGeometry != wideGeometry) {
		_scroll->setGeometry(scrollGeometry);
		updateControlsGeometry();
	}
	return Ui::PixmapFromImage(std::move(image));
}

void Widget::startWidthAnimation() {
	if (!_widthAnimationCache.isNull()) {
		return;
	}
	_widthAnimationCache = grabNonNarrowScrollFrame();
	_scroll->hide();
	if (_frozenAccountBar) {
		_frozenAccountBar->hide();
	}
	if (_chatFilters) {
		_chatFilters->hide();
	}
	updateStoriesVisibility();
}

void Widget::stopWidthAnimation() {
	_widthAnimationCache = QPixmap();
	if (!_showAnimation) {
		_scroll->setVisible(!suggestionsCoverList());
		if (_frozenAccountBar) {
			_frozenAccountBar->setVisible(!suggestionsCoverList());
		}
		if (_chatFilters) {
			_chatFilters->setVisible(!suggestionsCoverList() && !_openedForum);
		}
	}
	updateStoriesVisibility();
	update();
}

void Widget::updateStoriesVisibility(anim::type animated) {
	updateTopBarActionsVisibility(animated);
	if (!_stories) {
		return;
	}
	const auto widthAnimation = !_widthAnimationCache.isNull();
	const auto hideStoriesSetting = Caelestia::Bool(u"hide_stories"_q);
	const auto hiddenAnimated = searchHidesTopBarContent()
		|| (_openedFolder
			&& _subsectionTopBar
			&& _subsectionTopBar->searchMode())
		|| hideStoriesSetting;
	const auto pulledDown = _scroll->position().overscroll
		< -st::dialogsFilterSkip;
	const auto hiddenInstant = _showAnimation
		|| _openedForum
		|| _openedCommunity
		|| showingSuggestionsDuringWidthAnimation()
		|| (widthAnimation && _openedFolder)
		|| _childList
		|| _stories->empty()
		|| (hideStoriesSetting && animated == anim::type::instant)
		|| (pulledDown && hiddenAnimated);
	const auto hidden = hiddenInstant || hiddenAnimated;
	const auto changed = (_stories->toggledHidden() != hidden);
	if (changed
		&& hidden
		&& (_storiesExplicitExpand
			|| _storiesExplicitExpandValue.current() > 0)) {
		storiesExplicitCollapse();
	}
	_stories->setToggledHidden(hiddenInstant, hiddenAnimated);
	if (changed) {
		using Type = Ui::ElasticScroll::OverscrollType;
		if (hidden) {
			_scroll->clearOverscroll();
			_scroll->setOverscrollTypes(Type::Real, Type::Real);
			_scroll->update();
		} else {
			_scroll->setOverscrollDefaults(0, 0);
			_scroll->setOverscrollTypes(Type::Virtual, Type::Real);
			_storiesExplicitExpandValue.force_assign(
				_storiesExplicitExpandValue.current());
		}
		if (_aboveScrollAdded > 0 && _updateScrollGeometryCached) {
			_updateScrollGeometryCached();
		}
		updateTopBarActionsPosition();
	}
	updateStoriesTitleShown();
}

void Widget::updateStoriesTitleShown() {
	if (!_subsectionTopBar || !_openedFolder) {
		return;
	}
	const auto shown = !_widthAnimationCache.isNull()
		? 0.
		: (!_stories || _stories->empty() || _stories->toggledHidden())
		? 1.
		: _stories->collapsedGeometryCurrent().expanded;
	_subsectionTopBar->setTitleShownRatio(shown);
}

void Widget::showFast() {
	if (isHidden()) {
		_inner->clearSelection();
	}
	show();
}

rpl::producer<float64> Widget::shownProgressValue() const {
	return _shownProgressValue.value();
}

void Widget::showAnimated(
		Window::SlideDirection direction,
		const Window::SectionSlideParams &params) {
	_showAnimation = nullptr;
	_chatsFilterSlideCanvas = nullptr;

	auto oldContentCache = params.oldContentCache;
	showFast();
	auto newContentCache = Ui::GrabWidget(this);

	if (_updateTelegram) {
		_updateTelegram->hide();
	}
	if (_connecting) {
		_connecting->setForceHidden(true);
	}
	if (_childList) {
		_childList->hide();
		_childListShadow->hide();
	}
	_shownProgressValue = 0.;
	startSlideAnimation(
		std::move(oldContentCache),
		std::move(newContentCache),
		direction);
}

void Widget::startSlideAnimation(
		QPixmap oldContentCache,
		QPixmap newContentCache,
		Window::SlideDirection direction) {
	if (_suggestions) {
		_suggestions->setVisible(false);
	}
	for (const auto &suggestions : _hidingSuggestions) {
		suggestions->setVisible(false);
	}
	_scroll->hide();
	if (_stories) {
		_stories->setToggledHidden(true, false);
	}
	_searchControls->hide();
	if (_subsectionTopBar) {
		_subsectionTopBar->hide();
	}
	if (_moreChatsBar) {
		_moreChatsBar->hide();
	}
	if (_frozenAccountBar) {
		_frozenAccountBar->hide();
	}
	if (_chatFilters) {
		_chatFilters->hide();
	}
	if (_forumTopShadow) {
		_forumTopShadow->hide();
	}
	if (_forumGroupCallBar) {
		_forumGroupCallBar->hide();
	}
	if (_forumRequestsBar) {
		_forumRequestsBar->hide();
	}
	if (_forumReportBar) {
		_forumReportBar->bar().hide();
	}

	_showAnimation = std::make_unique<Window::SlideAnimation>();
	_showAnimation->setDirection(direction);
	_showAnimation->setRepaintCallback([=] {
		if (_shownProgressValue.current() < 1.) {
			_shownProgressValue = _showAnimation->progress();
		}
		update();
	});
	_showAnimation->setFinishedCallback([=] { slideFinished(); });
	_showAnimation->setPixmaps(oldContentCache, newContentCache);
	_showAnimation->start();
}

bool Widget::floatPlayerHandleWheelEvent(QEvent *e) {
	return _scroll->viewportEvent(e);
}

QRect Widget::floatPlayerAvailableRect() {
	return mapToGlobal(_scroll->geometry());
}

void Widget::slideFinished() {
	_showAnimation = nullptr;
	_shownProgressValue = 1.;
	updateControlsVisibility(true);
	if ((!_subsectionTopBar || !_subsectionTopBar->searchHasFocus())
		&& !_searchHasFocus) {
		controller()->widget()->setInnerFocus();
	}
}

void Widget::escape() {
	escape({ .jumpBackToSearchedChat = true });
}

void Widget::escape(CancelSearchOptions options) {
	if (_inner->selecting()) {
		_inner->clearChatSelection();
		return;
	}
	if (!cancelSearch(options)) {
		if (const auto forum = controller()->shownForum().current()) {
			const auto id = controller()->windowId();
			const auto initial = id.forum();
			if (!initial) {
				controller()->closeForum();
			} else if (initial != forum) {
				controller()->showForum(initial);
			}
		} else if (controller()->openedFolder().current()) {
			if (!controller()->windowId().folder()) {
				controller()->closeFolder();
			}
		} else if (controller()->openedCommunity().current()) {
			if (!controller()->windowId().community()) {
				controller()->closeCommunity();
			}
		} else if (controller()->activeChatEntryCurrent().key) {
			controller()->content()->dialogsCancelled();
		} else if (controller()->isPrimary()) {
			const auto filters = &session().data().chatsFilters();
			const auto &list = filters->list();
			auto first = list.empty() ? FilterId() : list.front().id();
			if (!first && Caelestia::Bool(u"hide_all_chats"_q)) {
				for (const auto &filter : list) {
					if (filter.id()) {
						first = filter.id();
						break;
					}
				}
			}
			if (controller()->activeChatsFilterCurrent() != first) {
				controller()->setActiveChatsFilter(first);
			}
		}
	} else if (!_searchState.inChat
		&& controller()->activeChatEntryCurrent().key) {
		controller()->content()->dialogsCancelled();
	}
}

void Widget::submit() {
	if (suggestionsCoverList()) {
		_suggestions->chooseRow();
		return;
	} else if (_inner->chooseRow()) {
		return;
	}
	const auto state = _inner->state();
	if (state == WidgetState::Default
		|| (state == WidgetState::Filtered
			&& _inner->hasFilteredResults())) {
		_inner->selectSkip(1);
		_inner->chooseRow();
	} else {
		search();
	}
}

void Widget::refreshLoadMoreButton(bool mayBlock, bool isBlocked) {
	if (_layout == Layout::Child) {
		return;
	}

	if (!mayBlock) {
		if (_loadMoreChats) {
			_loadMoreChats.destroy();
			updateControlsGeometry();
		}
		return;
	}
	if (!_loadMoreChats) {
		_loadMoreChats.create(
			this,
			"Load more",
			st::dialogsLoadMoreButton,
			st::dialogsLoadMore,
			st::dialogsLoadMore,
			false);
		_loadMoreChats->show();
		_loadMoreChats->addClickHandler([=] {
			loadMoreBlockedByDate();
		});
		updateControlsGeometry();
	}
	const auto loading = !isBlocked;
	_loadMoreChats->setDisabled(loading);
	_loadMoreChats->setText(loading ? "Loading..." : "Load more");
}

void Widget::loadMoreBlockedByDate() {
	if (!_loadMoreChats
		|| _loadMoreChats->isDisabled()
		|| _loadMoreChats->isHidden()) {
		return;
	}
	session().api().requestMoreBlockedByDateDialogs();
}

bool Widget::search(bool inCache, SearchRequestDelay delay) {
	_processingSearch = true;
	const auto guard = gsl::finally([&] {
		_processingSearch = false;
		listScrollUpdated();
	});

	auto result = false;
	const auto query = _searchState.query.trimmed();
	const auto trimmed = (query.isEmpty() || query[0] != '#')
		? query
		: query.mid(1).trimmed();
	const auto inPeer = searchInPeer();
	const auto fromPeer = searchFromPeer();
	const auto &inTags = searchInTags();
	const auto tab = _searchState.tab;
	const auto community = _searchState.community
		? _searchState.community
		: _openedCommunity
		? _openedCommunity->channel().get()
		: nullptr;
	const auto filter = _searchState.filter;
	const auto fromArchive = _searchState.fromArchive;
	const auto fromStartType = SearchRequestType{
		.start = true,
		.peer = (inPeer != nullptr),
	};
	if (trimmed.isEmpty() && !fromPeer && inTags.empty()) {
		cancelSearchRequest();

		// Otherwise inside first searchApplyEmpty we call searchMode(),
		// which tries to load migrated search results for empty query.
		_migratedProcess.full = true;

		searchApplyEmpty(fromStartType, currentSearchProcess());
		if (_searchInMigrated) {
			const auto type = SearchRequestType{
				.migrated = true,
				.start = true,
			};
			searchApplyEmpty(type, &_migratedProcess);
		}
		if (_searchWithPostsPreview) {
			searchApplyEmpty(
				{ .posts = true, .start = true },
				&_postsProcess);
		}
		_peerSearch.clear();
		_api.request(base::take(_topicSearchRequest)).cancel();
		peerSearchReceived({});
		return true;
	} else if (inCache) {
		const auto success = _singleMessageSearch.lookup(query, [=] {
			searchRequested(delay);
		});
		if (!success) {
			return false;
		}
		const auto process = currentSearchProcess();
		const auto i = process->cache.find(query);
		if (i != process->cache.end()) {
			_searchQuery = query;
			_searchQueryFrom = fromPeer;
			_searchQueryTags = inTags;
			_searchQueryTab = tab;
			_searchQueryCommunity = community;
			_searchQueryFilter = filter;
			_searchQueryFromArchive = fromArchive;
			process->nextRate = 0;
			process->full = false;
			_migratedProcess.full = false;
			_migratedProcess.lastId = 0;
			cancelSearchRequest();
			searchReceived(fromStartType, i->second, process, true);
			result = true;
		}
	} else if (_searchQuery != query
		|| _searchQueryFrom != fromPeer
		|| _searchQueryTags != inTags
		|| _searchQueryTab != tab
		|| _searchQueryCommunity != community
		|| _searchQueryFilter != filter
		|| _searchQueryFromArchive != fromArchive) {
		const auto process = currentSearchProcess();
		_searchQuery = query;
		_searchQueryFrom = fromPeer;
		_searchQueryTags = inTags;
		_searchQueryTab = tab;
		_searchQueryCommunity = community;
		_searchQueryFilter = filter;
		_searchQueryFromArchive = fromArchive;
		process->nextRate = 0;
		process->full = false;
		_migratedProcess.full = false;
		_migratedProcess.lastId = 0;
		cancelSearchRequest();
		if (inPeer) {
			const auto topic = searchInTopic();
			auto &histories = session().data().histories();
			const auto type = Data::Histories::RequestType::History;
			const auto history = session().data().history(inPeer);
			const auto sublist = _openedForum
				? nullptr
				: _searchState.inChat.sublist();
			const auto fromPeer = sublist ? nullptr : _searchQueryFrom;
			const auto savedPeer = sublist
				? sublist->sublistPeer().get()
				: nullptr;
			_historiesRequest = histories.sendRequest(history, type, [=](
					Fn<void()> finish) {
				const auto type = SearchRequestType{
					.start = true,
					.peer = true,
				};
				using Flag = MTPmessages_Search::Flag;
				process->requestId = session().api().request(
					MTPmessages_Search(
						MTP_flags((topic ? Flag::f_top_msg_id : Flag())
							| (fromPeer ? Flag::f_from_id : Flag())
							| (savedPeer ? Flag::f_saved_peer_id : Flag())
							| (_searchQueryTags.empty()
								? Flag()
								: Flag::f_saved_reaction)),
						inPeer->input(),
						MTP_string(_searchQuery),
						(fromPeer ? fromPeer->input() : MTP_inputPeerEmpty()),
						(savedPeer ? savedPeer->input() : MTP_inputPeerEmpty()),
						MTP_vector_from_range(
							_searchQueryTags | ranges::views::transform(
								Data::ReactionToMTP
							)),
						MTP_int(topic ? topic->rootId() : 0),
						MTP_inputMessagesFilterEmpty(),
						MTP_int(0), // min_date
						MTP_int(0), // max_date
						MTP_int(0), // offset_id
						MTP_int(0), // add_offset
						MTP_int(kSearchPerPage),
						MTP_int(0), // max_id
						MTP_int(0), // min_id
						MTP_long(0)) // hash
				).done([=](const MTPmessages_Messages &result) {
					_historiesRequest = 0;
					searchReceived(type, result, process);
					finish();
				}).fail([=](const MTP::Error &error) {
					_historiesRequest = 0;
					searchFailed(type, error, process);
					finish();
				}).send();
				process->queries.emplace(process->requestId, _searchQuery);
				return process->requestId;
			});
		} else if (_searchState.tab == ChatSearchTab::PublicPosts) {
			requestPublicPosts(true);
		} else {
			requestMessages(true);
		}
		_inner->searchRequested(true);
	} else {
		_inner->searchRequested(false);
	}
	if (peerSearchRequired()) {
		const auto requestType = inCache
			? Api::PeerSearch::RequestType::CacheOnly
			: Api::PeerSearch::RequestType::CacheOrRemote;
		_peerSearch.request(query, [=](Api::PeerSearchResult result) {
			peerSearchReceived(result);
		}, requestType);
	} else {
		_peerSearch.clear();
		peerSearchReceived({});
	}
	const auto peerQuery = Api::ConvertPeerSearchQuery(query);
	if (searchForTopicsRequired(peerQuery)) {
		if (inCache) {
			if (_topicSearchQuery != peerQuery) {
				result = false;
			}
		} else if (_topicSearchQuery != peerQuery) {
			_topicSearchQuery = peerQuery;
			_topicSearchFull = false;
			searchTopics();
		}
	} else {
		_api.request(base::take(_topicSearchRequest)).cancel();
		_topicSearchQuery = peerQuery;
		_topicSearchFull = true;
	}
	return result;
}

bool Widget::peerSearchRequired() const {
	return _searchState.filterChatsList() && !_openedForum;
}

bool Widget::searchForTopicsRequired(const QString &query) const {
	return _searchState.filterChatsList()
		&& _openedForum
		&& (IsHashOrCashtagSearchQuery(query) == HashOrCashtag::None)
		&& !TextUtilities::PrepareSearchWords(query).isEmpty()
		&& !_openedForum->topicsList()->loaded();
}

void Widget::searchRequested(SearchRequestDelay delay) {
	if (search(true, delay)) {
		return;
	} else if (delay == SearchRequestDelay::Instant) {
		_searchTimer.cancel();
		search();
	} else {
		_searchTimer.callOnce(kSearchRequestDelay);
	}
}

void Widget::showMainMenu() {
	controller()->widget()->showMainMenu();
}

void Widget::searchMessages(SearchState state) {
	if (const auto peer = state.inChat.peer()) {
		if (_openedForum && peer->forum() != _openedForum) {
			controller()->closeForum();
		}
		const auto channel = peer->asChannel();
		if (_openedCommunity
			&& channel
			&& channel->isCommunity()
			&& channel != _openedCommunity->channel()
			&& controller()->windowId().type
				!= Window::SeparateType::Community) {
			controller()->closeCommunity();
		}
	} else if (state.query.isEmpty()) {
		if (_childList) {
			hideChildList();
		}
		if (_openedForum) {
			controller()->closeForum();
		}
		if (_layout == Layout::Main
			&& (!_openedFolder || state.inChat.folder() != _openedFolder)) {
			controller()->closeFolder();
		}
	}
	applySearchState(std::move(state));
	session().local().saveRecentSearchHashtags(_searchState.query);

	if (_childList) {
		_childList->setInnerFocus();
	} else if (_subsectionTopBar) {
		if (!_subsectionTopBar->searchSetFocus()
			&& !_subsectionTopBar->searchHasFocus()) {
			_subsectionTopBar->toggleSearch(true, anim::type::normal);
		}
	} else {
		_search->setFocus();
	}
}

void Widget::searchTopics() {
	if (_topicSearchRequest || _topicSearchFull) {
		return;
	}
	_api.request(base::take(_topicSearchRequest)).cancel();
	_topicSearchRequest = _api.request(MTPmessages_GetForumTopics(
		MTP_flags(MTPmessages_GetForumTopics::Flag::f_q),
		_openedForum->peer()->input(),
		MTP_string(_topicSearchQuery),
		MTPlong(), // icon_emoji_id
		MTPBool(), // closed
		MTP_int(_topicSearchOffsetDate),
		MTP_int(_topicSearchOffsetId),
		MTP_int(_topicSearchOffsetTopicId),
		MTP_int(kSearchPerPage)
	)).done([=](const MTPmessages_ForumTopics &result) {
		_topicSearchRequest = 0;
		const auto weak = base::make_weak(this);
		const auto forum = _openedForum;
		const auto showsForum = [&] {
			return weak && (_openedForum == forum);
		};
		const auto savedTopicId = _topicSearchOffsetTopicId;
		const auto byCreation = result.data().is_order_by_create_date();
		const auto applied = forum->applyReceivedTopics(result, [&](
				not_null<Data::ForumTopic*> topic) {
			if (!showsForum()) {
				return;
			}
			_topicSearchOffsetTopicId = topic->rootId();
			if (byCreation) {
				_topicSearchOffsetDate = topic->creationDate();
				if (const auto last = topic->lastServerMessage()) {
					_topicSearchOffsetId = last->id;
				}
			} else if (const auto last = topic->lastServerMessage()) {
				_topicSearchOffsetId = last->id;
				_topicSearchOffsetDate = last->date();
			}
			_inner->appendToFiltered(topic);
		});
		if (!applied || !showsForum()) {
			return;
		}
		if (_topicSearchOffsetTopicId != savedTopicId) {
			_inner->refresh();
		} else {
			_topicSearchFull = true;
		}
	}).fail([=] {
		_topicSearchFull = true;
	}).send();
}

void Widget::searchMore() {
	const auto process = currentSearchProcess();
	if (process->requestId
		|| _historiesRequest
		|| _searchTimer.isActive()) {
		return;
	} else if (!process->full) {
		if (const auto peer = searchInPeer()) {
			auto &histories = session().data().histories();
			const auto topic = searchInTopic();
			const auto type = Data::Histories::RequestType::History;
			const auto history = session().data().history(peer);
			const auto sublist = _openedForum
				? nullptr
				: _searchState.inChat.sublist();
			const auto fromPeer = sublist ? nullptr : _searchQueryFrom;
			const auto savedPeer = sublist
				? sublist->sublistPeer().get()
				: nullptr;
			_historiesRequest = histories.sendRequest(history, type, [=](
					Fn<void()> finish) {
				const auto type = SearchRequestType{
					.start = !process->lastId,
					.peer = true,
				};
				using Flag = MTPmessages_Search::Flag;
				process->requestId = session().api().request(
					MTPmessages_Search(
						MTP_flags((topic ? Flag::f_top_msg_id : Flag())
							| (fromPeer ? Flag::f_from_id : Flag())
							| (savedPeer ? Flag::f_saved_peer_id : Flag())
							| (_searchQueryTags.empty()
								? Flag()
								: Flag::f_saved_reaction)),
						peer->input(),
						MTP_string(_searchQuery),
						(fromPeer ? fromPeer->input() : MTP_inputPeerEmpty()),
						(savedPeer
							? savedPeer->input()
							: MTP_inputPeerEmpty()),
						MTP_vector_from_range(
							_searchQueryTags | ranges::views::transform(
								Data::ReactionToMTP
							)),
						MTP_int(topic ? topic->rootId() : 0),
						MTP_inputMessagesFilterEmpty(),
						MTP_int(0), // min_date
						MTP_int(0), // max_date
						MTP_int(process->lastId),
						MTP_int(0), // add_offset
						MTP_int(kSearchPerPage),
						MTP_int(0), // max_id
						MTP_int(0), // min_id
						MTP_long(0)) // hash
				).done([=](const MTPmessages_Messages &result) {
					const auto weak = base::make_weak(this);
					const auto historiesRequest = _historiesRequest;
					searchReceived(type, result, process);
					if (weak && _historiesRequest == historiesRequest) {
						_historiesRequest = 0;
						listScrollUpdated();
					}
					finish();
				}).fail([=](const MTP::Error &error) {
					searchFailed(type, error, process);
					_historiesRequest = 0;
					finish();
				}).send();
				if (!process->lastId) {
					process->queries.emplace(
						process->requestId,
						_searchQuery);
				}
				return process->requestId;
			});
		} else if (_searchState.tab == ChatSearchTab::PublicPosts) {
			requestPublicPosts(false);
		} else {
			requestMessages(false);
		}
	} else if (_searchInMigrated && !_migratedProcess.full) {
		auto &histories = session().data().histories();
		const auto type = Data::Histories::RequestType::History;
		const auto history = _searchInMigrated;
		_historiesRequest = histories.sendRequest(history, type, [=](
				Fn<void()> finish) {
			const auto type = SearchRequestType{
				.migrated = true,
				.start = !_migratedProcess.lastId,
			};
			const auto flags = _searchQueryFrom
				? MTP_flags(MTPmessages_Search::Flag::f_from_id)
				: MTP_flags(0);
			_migratedProcess.requestId = session().api().request(
				MTPmessages_Search(
					flags,
					_searchInMigrated->peer->input(),
					MTP_string(_searchQuery),
					(_searchQueryFrom
						? _searchQueryFrom->input()
						: MTP_inputPeerEmpty()),
					MTPInputPeer(), // saved_peer_id
					MTPVector<MTPReaction>(), // saved_reaction
					MTPint(), // top_msg_id
					MTP_inputMessagesFilterEmpty(),
					MTP_int(0), // min_date
					MTP_int(0), // max_date
					MTP_int(_migratedProcess.lastId),
					MTP_int(0), // add_offset
					MTP_int(kSearchPerPage),
					MTP_int(0), // max_id
					MTP_int(0), // min_id
					MTP_long(0)) // hash
			).done([=](const MTPmessages_Messages &result) {
				const auto weak = base::make_weak(this);
				const auto historiesRequest = _historiesRequest;
				searchReceived(type, result, &_migratedProcess);
				if (weak && _historiesRequest == historiesRequest) {
					_historiesRequest = 0;
					listScrollUpdated();
				}
				finish();
			}).fail([=](const MTP::Error &error) {
				searchFailed(type, error, &_migratedProcess);
				_historiesRequest = 0;
				finish();
			}).send();
			return _migratedProcess.requestId;
		});
	}
}

void Widget::requestPublicPosts(bool fromStart) {
	if (!_postsProcess.lastId || !_postsProcess.lastPeer) {
		fromStart = true;
	}
	const auto type = SearchRequestType{
		.posts = true,
		.start = fromStart,
	};
	using Flag = MTPchannels_SearchPosts::Flag;
	_postsProcess.requestId = session().api().request(
		MTPchannels_SearchPosts(
			MTP_flags(Flag::f_hashtag),
			MTP_string(_searchState.query.trimmed().mid(1)),
			MTP_string(), // query
			MTP_int(fromStart ? 0 : _postsProcess.nextRate),
			(fromStart
				? MTP_inputPeerEmpty()
				: _postsProcess.lastPeer->input()),
			MTP_int(fromStart ? 0 : _postsProcess.lastId),
			MTP_int(kSearchPerPage),
			MTP_long(0)) // allow_paid_stars
	).done([=](const MTPmessages_Messages &result) {
		searchReceived(type, result, &_postsProcess);
	}).fail([=](const MTP::Error &error) {
		searchFailed(type, error, &_postsProcess);
	}).send();
	if (fromStart) {
		_postsProcess.queries.emplace(_postsProcess.requestId, _searchQuery);
	}
}

void Widget::requestMessages(bool fromStart) {
	if (!_searchProcess.lastId || !_searchProcess.lastPeer) {
		fromStart = true;
	}
	const auto type = SearchRequestType{
		.start = fromStart,
	};
	using Flag = MTPmessages_SearchGlobal::Flag;
	const auto community = (_searchQueryTab == ChatSearchTab::ThisCommunity)
		? _searchQueryCommunity
		: nullptr;
	const auto restrictFolder = (_searchQueryTab == ChatSearchTab::Archive)
		|| !_searchQueryFromArchive;
	const auto flags = (community
		? Flag::f_community
		: restrictFolder
		? Flag::f_folder_id
		: Flag())
		| (_searchQueryFilter == ChatTypeFilter::Private
			? Flag::f_users_only
			: _searchQueryFilter == ChatTypeFilter::Groups
			? Flag::f_groups_only
			: _searchQueryFilter == ChatTypeFilter::Channels
			? Flag::f_broadcasts_only
			: Flag());
	const auto folderId = (_searchQueryTab == ChatSearchTab::Archive)
		? Data::Folder::kId
		: 0;
	_searchProcess.requestId = session().api().request(
		MTPmessages_SearchGlobal(
			MTP_flags(flags),
			MTP_int(folderId),
			(community ? community->inputChannel() : MTPInputChannel()),
			MTP_string(_searchQuery),
			MTP_inputMessagesFilterEmpty(),
			MTP_int(0), // min_date
			MTP_int(0), // max_date
			MTP_int(fromStart ? 0 : _searchProcess.nextRate),
			(fromStart
				? MTP_inputPeerEmpty()
				: _searchProcess.lastPeer->input()),
			MTP_int(fromStart ? 0 : _searchProcess.lastId),
			MTP_int(kSearchPerPage))
	).done([=](const MTPmessages_Messages &result) {
		searchReceived(type, result, &_searchProcess);
	}).fail([=](const MTP::Error &error) {
		searchFailed(type, error, &_searchProcess);
	}).send();
	if (!_searchProcess.lastId) {
		_searchProcess.queries.emplace(
			_searchProcess.requestId,
			_searchQuery);
	}
	if (fromStart && _searchWithPostsPreview) {
		requestPublicPosts(true);
	}
}

auto Widget::currentSearchProcess() -> not_null<SearchProcessState*> {
	return (_searchState.tab == ChatSearchTab::PublicPosts)
		? &_postsProcess
		: &_searchProcess;
}

bool Widget::computeSearchWithPostsPreview() const {
	return 	(_searchHashOrCashtag != HashOrCashtag::None)
		&& (_searchState.tab == ChatSearchTab::MyMessages)
		&& !_searchState.inChat;
}

void Widget::searchReceived(
		SearchRequestType type,
		const MTPmessages_Messages &result,
		not_null<SearchProcessState*> process,
		bool cacheResults) {
	const auto state = _inner->state();
	if (!cacheResults
		&& (state == WidgetState::Filtered)
		&& type.start) {
		const auto i = process->queries.find(process->requestId);
		if (i != process->queries.end()) {
			process->cache[i->second] = result;
			process->queries.erase(i);
		}
	}
	if (cacheResults && process->requestId) {
		return;
	}
	if (!cacheResults) {
		// Don't apply cached data!
		const auto weak = base::make_weak(this);
		const auto generation = _searchGeneration;
		const auto owner = &session().data();
		const auto inPeer = searchInPeer();
		ApplySearchResultsData(owner, result, inPeer);

		// Applying the data may destroy this widget or cancel its search.
		if (!weak || _searchGeneration != generation) {
			return;
		}
	}
	const auto inject = (type.start && !type.posts && !type.migrated)
		? *_singleMessageSearch.lookup(_searchQuery)
		: nullptr;
	if (type.start) {
		process->lastPeer = nullptr;
		process->lastId = 0;
	}
	const auto processList = [&](const MTPVector<MTPMessage> &messages) {
		auto result = std::vector<not_null<HistoryItem*>>();
		for (const auto &message : messages.v) {
			const auto msgId = IdFromMessage(message);
			const auto peerId = PeerFromMessage(message);
			const auto lastDate = DateFromMessage(message);
			if (const auto peer = session().data().peerLoaded(peerId)) {
				if (lastDate) {
					const auto item = session().data().addNewMessage(
						message,
						MessageFlags(),
						NewMessageType::Existing);
					result.push_back(item);
				}
				process->lastPeer = peer;
			} else {
				LOG(("API Error: a search results with not loaded peer %1"
					).arg(peerId.value));
			}
			process->lastId = msgId;
		}
		return result;
	};
	auto fullCount = 0;
	auto messages = result.match([&](const MTPDmessages_messages &data) {
		process->full = true;
		auto list = processList(data.vmessages());
		fullCount = list.size();
		return list;
	}, [&](const MTPDmessages_messagesSlice &data) {
		auto list = processList(data.vmessages());
		const auto nextRate = data.vnext_rate();
		const auto rateUpdated = nextRate
			&& (nextRate->v != process->nextRate);
		const auto finished = (type.peer || type.migrated || type.posts)
			? list.empty()
			: !rateUpdated;
		if (rateUpdated) {
			process->nextRate = nextRate->v;
		}
		if (finished) {
			process->full = true;
		}
		fullCount = data.vcount().v;
		return list;
	}, [&](const MTPDmessages_channelMessages &data) {
		auto list = processList(data.vmessages());
		if (list.empty()) {
			process->full = true;
		}
		fullCount = data.vcount().v;
		return list;
	}, [&](const MTPDmessages_messagesNotModified &) {
		LOG(("API Error: received messages.messagesNotModified! "
			"(Widget::searchReceived)"));
		process->full = true;
		return std::vector<not_null<HistoryItem*>>();
	});
	_inner->searchReceived(messages, inject, type, fullCount);

	process->requestId = 0;
	listScrollUpdated();
	update();
}

void Widget::peerSearchReceived(Api::PeerSearchResult result) {
	_inner->peerSearchReceived(std::move(result));
	listScrollUpdated();
	update();
}

void Widget::searchApplyEmpty(
		SearchRequestType type,
		not_null<SearchProcessState*> process) {
	process->full = true;
	searchReceived(
		type,
		MTP_messages_messages(
			MTP_vector<MTPMessage>(),
			MTP_vector<MTPForumTopic>(),
			MTP_vector<MTPChat>(),
			MTP_vector<MTPUser>()),
		process);
}

void Widget::searchFailed(
		SearchRequestType type,
		const MTP::Error &error,
		not_null<SearchProcessState*> process) {
	if (error.type() == u"SEARCH_QUERY_EMPTY"_q) {
		searchApplyEmpty(type, process);
	} else {
		process->requestId = 0;
		process->full = true;
	}
}

void Widget::dragEnterEvent(QDragEnterEvent *e) {
	using namespace Storage;

	const auto data = e->mimeData();
	_dragInScroll = false;
	_dragForward = data->hasFormat(u"application/x-td-forward"_q);
	if (_dragForward) {
		e->setDropAction(Qt::CopyAction);
		e->accept();
		updateDragInScroll(_scroll->geometry().contains(e->pos()));
	} else if (Media::Stories::CanDropStoryMedia(session().user(), data)
		|| ComputeMimeDataState(data) != MimeDataState::None) {
		e->setDropAction(Qt::CopyAction);
		e->accept();
	} else if (data->hasText()
		&& !data->hasFormat(u"application/x-telegram-dialog"_q)) {
		e->setDropAction(Qt::CopyAction);
		e->accept();
	}
	_chooseByDragTimer.cancel();
}

void Widget::dragMoveEvent(QDragMoveEvent *e) {
	if (_scroll->geometry().contains(e->pos())) {
		if (_dragForward) {
			updateDragInScroll(true);
		} else {
			_chooseByDragTimer.callOnce(ChoosePeerByDragTimeout);
		}
		const auto global = mapToGlobal(e->pos());
		const auto thread = suggestionsCoverList()
			? _suggestions->updateFromParentDrag(global)
			: _inner->updateFromParentDrag(global);
		if (_stories) {
			_stories->dragLeft();
		}
		addStoryDragLeft();
		e->setDropAction(thread ? Qt::CopyAction : Qt::IgnoreAction);
	} else {
		if (_dragForward) {
			updateDragInScroll(false);
		}
		if (_suggestions) {
			_suggestions->dragLeft();
		}
		_inner->dragLeft();
		const auto stories = updateStoriesDrag(e);
		const auto addStory = updateAddStoryDrag(e);
		if (!stories && !addStory) {
			e->setDropAction(Qt::IgnoreAction);
		}
	}
	e->accept();
}

bool Widget::updateStoriesDrag(not_null<QDragMoveEvent*> e) {
	if (!_stories || _stories->isHidden()) {
		return false;
	}
	const auto peer = session().data().peer(session().userPeerId());
	if (!Media::Stories::CanPostStory(peer)) {
		return false;
	}
	if (!_stories->geometry().contains(e->pos())) {
		_stories->dragLeft();
		return false;
	}
	if (!Media::Stories::CanDropStoryMedia(peer, e->mimeData())) {
		_stories->dragLeft();
		return false;
	}
	_stories->updateFromParentDrag(mapToGlobal(e->pos()));
	e->setDropAction(Qt::CopyAction);
	return true;
}

bool Widget::addStoryDragAccepted(not_null<QDropEvent*> e) const {
	return _addStory->toggled()
		&& !_addStory->isHidden()
		&& _addStory->geometry().translated(
			_searchControls->pos()).contains(e->pos())
		&& Media::Stories::CanPostStory(session().user())
		&& Media::Stories::CanDropStoryMedia(session().user(), e->mimeData());
}

bool Widget::updateAddStoryDrag(not_null<QDragMoveEvent*> e) {
	if (!addStoryDragAccepted(e)) {
		addStoryDragLeft();
		return false;
	}
	_addStory->entity()->setForceRippled(true);
	e->setDropAction(Qt::CopyAction);
	return true;
}

void Widget::addStoryDragLeft() {
	_addStory->entity()->setForceRippled(false);
}

void Widget::dragLeaveEvent(QDragLeaveEvent *e) {
	if (_dragForward) {
		updateDragInScroll(false);
	} else {
		_chooseByDragTimer.cancel();
	}
	if (_suggestions) {
		_suggestions->dragLeft();
	}
	_inner->dragLeft();
	if (_stories) {
		_stories->dragLeft();
	}
	addStoryDragLeft();
	e->accept();
}

void Widget::updateDragInScroll(bool inScroll) {
	if (!controller()->adaptive().isOneColumn()
		&& _dragInScroll != inScroll) {
		_dragInScroll = inScroll;
		if (_dragInScroll) {
			controller()->content()->showDragForwardInfo();
		} else {
			controller()->content()->dialogsCancelled();
		}
	}
}

void Widget::dropEvent(QDropEvent *e) {
	using namespace Storage;

	_chooseByDragTimer.cancel();
	const auto addStory = addStoryDragAccepted(e);
	addStoryDragLeft();
	if (addStory) {
		e->setDropAction(Qt::CopyAction);
		e->accept();
		Media::Stories::PostStoryWithMimeData(
			controller(),
			session().user(),
			e->mimeData());
	} else if (_scroll->geometry().contains(e->pos())) {
		if (_stories) {
			_stories->dragLeft();
		}
		const auto globalPosition = mapToGlobal(e->pos());
		const auto thread = suggestionsCoverList()
			? _suggestions->updateFromParentDrag(globalPosition)
			: _inner->updateFromParentDrag(globalPosition);
		if (thread) {
			e->setDropAction(Qt::CopyAction);
			e->accept();
			const auto data = e->mimeData();
			if (!data->hasFormat(u"application/x-td-forward"_q)
				&& !data->hasFormat(u"application/x-telegram-dialog"_q)
				&& ComputeMimeDataState(data) == MimeDataState::None
				&& data->hasText()) {
				controller()->content()->textDrop(thread, data);
			} else {
				controller()->content()->filesOrForwardDrop(thread, data);
			}
			if (!thread->owningHistory()->isForum()) {
				hideChildList();
			}
			controller()->widget()->raise();
			controller()->widget()->activateWindow();
		}
	} else if (_stories && !_stories->isHidden()
		&& _stories->geometry().contains(e->pos())) {
		const auto id = _stories->finishDropAt(mapToGlobal(e->pos()));
		const auto peer = id
			? session().data().peer(PeerId(int64(id))).get()
			: nullptr;
		if (peer
			&& Media::Stories::CanPostStory(peer)
			&& Media::Stories::CanDropStoryMedia(peer, e->mimeData())) {
			e->setDropAction(Qt::CopyAction);
			e->accept();
			Media::Stories::PostStoryWithMimeData(
				controller(),
				peer,
				e->mimeData());
			return;
		}
		e->setDropAction(Qt::IgnoreAction);
	}
}

void Widget::listScrollUpdated() {
	const auto scrollTop = _scroll->scrollTop();
	_inner->setVisibleTopBottom(scrollTop, scrollTop + _scroll->height());
	updateScrollUpVisibility();

	// Fix button rendering glitch, Qt bug with WA_OpaquePaintEvent widgets.
	_scrollToTop->update();
}

void Widget::updateCancelSearch() {
	const auto shown = !_searchState.query.isEmpty()
		|| (!_searchState.inChat
			&& (searchActive() || _searchSuggestionsLocked));
	_cancelSearch->toggle(shown, anim::type::normal);
	if (_searchState.inChat) {
		_cancelSearch->setAccessibleName(shown
			? tr::lng_sr_clear_search(tr::now)
			: tr::lng_sr_cancel_search(tr::now));
	}
}

QString Widget::validateSearchQuery() {
	const auto query = currentSearchQuery();
	if (!_subsectionTopBar
		&& _suggestions
		&& _suggestions->consumeSearchQuery(query)) {
		return QString();
	} else if (_searchState.tab == ChatSearchTab::PublicPosts) {
		if (_searchHashOrCashtag == HashOrCashtag::None) {
			_searchHashOrCashtag = HashOrCashtag::Hashtag;
		}
		const auto fixed = FixHashtagSearchQuery(
			query,
			currentSearchQueryCursorPosition(),
			_searchHashOrCashtag);
		if (fixed.text != query) {
			setSearchQuery(fixed.text, fixed.cursorPosition);
		}
		return fixed.text;
	} else {
		_searchHashOrCashtag = IsHashOrCashtagSearchQuery(query);
	}
	_searchWithPostsPreview = computeSearchWithPostsPreview();
	return query;
}

void Widget::applySearchUpdate() {
	auto copy = _searchState;
	copy.query = validateSearchQuery();
	if (Ui::ScreenReaderModeActive() && !copy.query.isEmpty()) {
		_searchEngaged = true;
	}
	applySearchState(std::move(copy));

	if (_chooseFromUser->toggled()
		|| _searchState.fromPeer
		|| !_searchState.tags.empty()) {
		auto switchToChooseFrom = HistoryView::SwitchToChooseFromQuery();
		if (_lastSearchText != switchToChooseFrom
			&& switchToChooseFrom.startsWith(_lastSearchText)
			&& _searchState.query == switchToChooseFrom) {
			showSearchFrom();
		}
	}
	_lastSearchText = _searchState.query;
}

void Widget::updateForceDisplayWide() {
	if (_childList) {
		_childList->updateForceDisplayWide();
		return;
	}
	controller()->setChatsForceDisplayWide(_searchHasFocus
		|| _inner->selecting()
		|| (_subsectionTopBar && _subsectionTopBar->searchHasFocus())
		|| _searchSuggestionsLocked
		|| !_searchState.query.isEmpty()
		|| _searchState.inChat
		|| !session().api().authorizations().unreviewed().empty());
}

void Widget::showForum(
		not_null<Data::Forum*> forum,
		const Window::SectionShow &params) {
	if (_openedForum == forum) {
		return;
	}
	const auto nochat = !controller()->mainSectionShown();
	if (!params.childColumn
		|| (_layout != Layout::Main)
		|| OptionForumHideChatsList.value()) {
		changeOpenedForum(forum, params.animated);
		return;
	} else if (controller()->columns().dialogsWidthRatio(nochat) == 0.) {
		changeOpenedForum(forum, params.animated);
		_childListPostponed = true;
		return;
	}
	cancelSearch({ .forceFullCancel = true });
	openChildList(forum, params);
}

void Widget::openChildList(
		not_null<Data::Forum*> forum,
		const Window::SectionShow &params) {
	const auto prevShown = _hideChildListCanvas
		? _childListShown.current()
		: 0.;
	const auto animated = !_childList
		&& (params.animated == anim::type::normal)
		&& !anim::Disabled();
	_hideChildListCanvas = nullptr;
	_inner->setProperty("caelestia_child_list_slide", false);
	auto copy = params;
	copy.childColumn = false;
	copy.animated = anim::type::instant;
	{
		if (_childList && InFocusChain(_childList.get())) {
			setFocus();
		}
		_childList = std::make_unique<Widget>(
			this,
			controller(),
			Layout::Child);
		_childList->showForum(forum, copy);
		_childListPeerId = forum->peer()->id;
		controller()->setSearchInChat(_searchState.inChat);
	}

	_childListShadow = std::make_unique<Ui::RpWidget>(this);
	const auto shadow = _childListShadow.get();
	const auto opacity = shadow->lifetime().make_state<float64>(0.);
	shadow->setAttribute(Qt::WA_TransparentForMouseEvents);
	shadow->paintRequest(
	) | rpl::on_next([=](QRect clip) {
		auto p = QPainter(shadow);
		p.setOpacity(*opacity);
		if (anim::ExpressiveEnabled() && shadow->width() > st::lineWidth) {
			const auto target = st::dialogsBg->c;
			auto grad = QLinearGradient(0, 0, shadow->width(), 0);
			grad.setColorAt(0.0, anim::with_alpha(target, 0.0));
			grad.setColorAt(0.55, anim::with_alpha(target, 0.45));
			grad.setColorAt(1.0, target);
			p.fillRect(clip, grad);
		} else {
			p.fillRect(clip, st::shadowFg);
		}
	}, shadow->lifetime());
	_childListShown.value() | rpl::on_next([=](float64 value) {
		*opacity = value;
		shadow->update();
	}, shadow->lifetime());

	_prepareTopBarSnapshot.fire({});

	auto forumCache = QPixmap();
	auto forumGeometry = QRect();
	if (animated && width() > 0 && height() > 0) {
		_hideChildListCanvas = std::make_unique<Ui::RpWidget>(this);
		_hideChildListCanvas->setGeometry(rect());
		_childListShown = prevShown;
		updateControlsGeometry();
		updateControlsVisibility(true);
		forumGeometry = _childList->geometry();
		if (!forumGeometry.isEmpty()) {
			_childList->showFast();
			forumCache = Ui::GrabWidget(
				_childList.get(),
				QRect(),
				st::dialogsBg->c);
			_childList->hide();
			_childListShadow->hide();
		}
		if (forumCache.isNull()) {
			_hideChildListCanvas = nullptr;
		}
	}

	if (!forumCache.isNull()) {
		struct SlideAnimState {
			Ui::Animations::Simple anim;
			QPixmap forumCache;
			int startX = 0;
			int forumY = 0;
			float64 startShown = 0.;
		};
		const auto state = _hideChildListCanvas->lifetime().make_state<
			SlideAnimState
		>();
		state->forumCache = std::move(forumCache);
		state->startX = anim::interpolate(
			width(),
			forumGeometry.x(),
			prevShown);
		state->forumY = forumGeometry.y();
		state->startShown = prevShown;
		const auto canvas = _hideChildListCanvas.get();
		canvas->paintRequest(
		) | rpl::on_next([=] {
			auto p = QPainter(canvas);
			const auto floating = (_layout != Layout::Child)
				&& (y() > 0)
				&& Caelestia::ThemeManager::Instance().floatingPanels();
			if (floating) {
				const auto cardRadius = std::min(
					float64(style::ConvertScale(28)),
					std::min(width(), height()) / 2.);
				PainterHighQualityEnabler hq(p);
				auto path = QPainterPath();
				path.addRoundedRect(QRectF(rect()), cardRadius, cardRadius);
				p.setClipPath(path, Qt::IntersectClip);
			}
			const auto retina = style::DevicePixelRatio();
			const auto progress = state->anim.value(1.);
			const auto currentShown = anim::interpolate(
				state->startShown,
				1.,
				progress);
			const auto targetX = _childList
				? _childList->x()
				: std::min(_narrowWidth, width());
			const auto forumX = anim::interpolate(
				state->startX,
				targetX,
				progress);
			const auto forumSize = state->forumCache.size() / retina;
			if (forumX < width()) {
				const auto shadowH = forumSize.height();
				if (anim::ExpressiveEnabled()) {
					const auto shadowW = style::ConvertScale(10);
					const auto shadowLeft = forumX - shadowW;
					p.save();
					p.setOpacity(currentShown);
					const auto target = st::dialogsBg->c;
					auto grad = QLinearGradient(
						shadowLeft,
						0,
						forumX,
						0);
					grad.setColorAt(0.0, anim::with_alpha(target, 0.0));
					grad.setColorAt(0.55, anim::with_alpha(target, 0.45));
					grad.setColorAt(1.0, target);
					p.fillRect(
						QRect(shadowLeft, state->forumY, shadowW, shadowH),
						grad);
					p.restore();
				} else {
					p.save();
					p.setOpacity(currentShown);
					st::slideShadow.fill(
						p,
						QRect(
							forumX - st::slideShadow.width(),
							state->forumY,
							st::slideShadow.width(),
							shadowH));
					p.restore();
				}
				p.drawPixmap(
					QRect(QPoint(forumX, state->forumY), forumSize),
					state->forumCache,
					QRect(QPoint(), state->forumCache.size()));
			}
		}, canvas->lifetime());

		canvas->raise();
		RaiseCardOverlay(this);
		canvas->show();

		const auto expressive = anim::ExpressiveEnabled();
		const auto curve = expressive
			? anim::transition(anim::emphasizedDecelerate)
			: Window::SlideAnimation::transition();
		const auto baseDuration = expressive
			? std::max<crl::time>(st::slideDuration, 320)
			: st::slideDuration;
		const auto duration = std::max<crl::time>(
			1,
			crl::time(base::SafeRound(baseDuration * (1. - prevShown))));
		state->anim.start(
			[=] {
				const auto p = state->anim.value(1.);
				if (state->anim.animating()) {
					_childListShown = anim::interpolate(
						state->startShown,
						1.,
						p);
					canvas->update();
				} else {
					destroyChildListCanvas();
				}
			},
			0.,
			1.,
			duration,
			curve);
	} else {
		ResetNarrowMorph(this);
		_childListShown = 1.;
		updateControlsGeometry();
		updateControlsVisibility(true);
		if (hasFocus()) {
			setInnerFocus();
		}
	}
	updateForceDisplayWide();
}

void Widget::closeChildList(anim::type animated) {
	if (!_childList) {
		return;
	}
	const auto geometry = _childList->geometry();
	const auto shown = _childListShown.current();
	_hideChildListCanvas = nullptr;
	_inner->setProperty("caelestia_child_list_slide", false);
	auto oldContentCache = QPixmap();
	if (animated == anim::type::normal
		&& !anim::Disabled()
		&& shown > 0.
		&& !geometry.isEmpty()) {
		if (_childList->_showAnimation) {
			_childList->_showAnimation = nullptr;
			_childList->updateControlsVisibility(true);
		}
		const auto wasHidden = _childList->isHidden();
		if (wasHidden) {
			_childList->showFast();
		}
		oldContentCache = Ui::GrabWidget(
			_childList.get(),
			QRect(),
			st::dialogsBg->c);
		if (wasHidden) {
			_childList->hide();
		}
	}
	if (InFocusChain(_childList.get())) {
		setFocus();
	}
	_childList = nullptr;
	_childListShadow = nullptr;
	// A destroyed child can't reset the search scope it published.
	controller()->setSearchInChat(_searchState.inChat);
	if (!oldContentCache.isNull()) {
		struct HideAnimState {
			Ui::Animations::Simple anim;
			QPixmap forumCache;
			int startX = 0;
			int forumY = 0;
			float64 shown = 1.;
		};
		_hideChildListCanvas = std::make_unique<Ui::RpWidget>(this);
		_hideChildListCanvas->setAttribute(Qt::WA_TransparentForMouseEvents);
		_hideChildListCanvas->setGeometry(rect());
		const auto state = _hideChildListCanvas->lifetime().make_state<
			HideAnimState
		>();
		state->forumCache = std::move(oldContentCache);
		state->startX = anim::interpolate(width(), geometry.x(), shown);
		state->forumY = geometry.y();
		state->shown = shown;
		const auto canvas = _hideChildListCanvas.get();
		canvas->paintRequest(
		) | rpl::on_next([=] {
			auto p = QPainter(canvas);
			const auto floating = (_layout != Layout::Child)
				&& (y() > 0)
				&& Caelestia::ThemeManager::Instance().floatingPanels();
			if (floating) {
				const auto cardRadius = std::min(
					float64(style::ConvertScale(28)),
					std::min(width(), height()) / 2.);
				PainterHighQualityEnabler hq(p);
				auto path = QPainterPath();
				path.addRoundedRect(QRectF(rect()), cardRadius, cardRadius);
				p.setClipPath(path, Qt::IntersectClip);
			}
			const auto retina = style::DevicePixelRatio();
			const auto progress = state->anim.value(1.);
			const auto remaining = (1. - progress) * state->shown;
			const auto forumX = anim::interpolate(
				state->startX,
				width(),
				progress);
			const auto forumSize = state->forumCache.size() / retina;
			if (forumX < width()) {
				const auto shadowH = forumSize.height();
				if (anim::ExpressiveEnabled()) {
					const auto shadowW = style::ConvertScale(10);
					const auto shadowLeft = forumX - shadowW;
					p.save();
					p.setOpacity(remaining);
					const auto target = st::dialogsBg->c;
					auto grad = QLinearGradient(
						shadowLeft,
						0,
						forumX,
						0);
					grad.setColorAt(0.0, anim::with_alpha(target, 0.0));
					grad.setColorAt(0.55, anim::with_alpha(target, 0.45));
					grad.setColorAt(1.0, target);
					p.fillRect(
						QRect(shadowLeft, state->forumY, shadowW, shadowH),
						grad);
					p.restore();
				} else {
					p.save();
					p.setOpacity(remaining);
					st::slideShadow.fill(
						p,
						QRect(
							forumX - st::slideShadow.width(),
							state->forumY,
							st::slideShadow.width(),
							shadowH));
					p.restore();
				}
				p.drawPixmap(
					QRect(QPoint(forumX, state->forumY), forumSize),
					state->forumCache,
					QRect(QPoint(), state->forumCache.size()));
			}
		}, canvas->lifetime());

		_childListShown = shown;
		_search->setVisible(true);
		updateControlsGeometry();
		if (hasFocus()) {
			setInnerFocus();
			_search->finishAnimating();
		}
		_hideChildListCanvas->raise();
		RaiseCardOverlay(this);
		_hideChildListCanvas->show();

		const auto expressive = anim::ExpressiveEnabled();
		const auto curve = expressive
			? anim::transition(anim::emphasizedDecelerate)
			: Window::SlideAnimation::transition();
		const auto baseDuration = expressive
			? std::max<crl::time>(st::slideDuration, 320)
			: st::slideDuration;
		const auto duration = std::max<crl::time>(
			1,
			crl::time(base::SafeRound(baseDuration * shown)));
		state->anim.start(
			[=] {
				const auto p = state->anim.value(1.);
				if (state->anim.animating()) {
					_childListShown = (1. - p) * state->shown;
					canvas->update();
				} else {
					destroyChildListCanvas();
				}
			},
			0.,
			1.,
			duration,
			curve);
	} else {
		ResetNarrowMorph(this);
		_childListShown = 0.;
		_search->setVisible(true);
		updateControlsGeometry();
		if (hasFocus()) {
			setInnerFocus();
			_search->finishAnimating();
		}
	}
	updateStoriesVisibility();
	updateForceDisplayWide();
}

bool Widget::applySearchState(SearchState state) {
	if (_searchState == state) {
		return true;
	} else if (_childList) {
		if (_childList->applySearchState(state)) {
			return true;
		}
		hideChildList();
	}
	if (state.inChat
		&& _layout == Layout::Main
		&& state.inChat.folder() != _openedFolder) {
		controller()->closeFolder();
	}

	// Adjust state to be consistent.
	if (const auto topic = state.inChat.topic()) {
		if (topic->creating()) {
			// A discarded creating topic never fires destroyed().
			state.inChat = topic->owningHistory();
		}
	}
	if (const auto peer = state.inChat.peer()) {
		if (const auto to = peer->migrateTo()) {
			state.inChat = peer->owner().history(to);
		}
	}
	const auto peer = state.inChat.peer();
	const auto topic = state.inChat.topic();
	const auto forum = peer ? peer->forum() : nullptr;
	const auto folder = state.inChat.folder();
	const auto channel = peer ? peer->asChannel() : nullptr;
	const auto community = (channel && channel->isCommunity())
		? channel
		: nullptr;
	if (community) {
		state.community = community;
	} else if (peer) {
		state.community = nullptr;
	}
	if (folder || (forum && !topic) || community) {
		state.inChat = {};
	}
	if (!state.inChat && !forum && !_openedForum) {
		state.fromPeer = nullptr;
	}
	if (state.tab == ChatSearchTab::PublicPosts
		&& IsHashOrCashtagSearchQuery(state.query) == HashOrCashtag::None) {
		state.tab = (_openedForum && !state.inChat)
			? ChatSearchTab::ThisPeer
			: _openedFolder
			? ChatSearchTab::Archive
			: (state.community || _openedCommunity)
			? ChatSearchTab::ThisCommunity
			: ChatSearchTab::MyMessages;
	} else if (!state.inChat
		&& _searchHashOrCashtag == HashOrCashtag::None) {
		const auto archive = _openedFolder
			&& ((folder == _openedFolder)
				|| (state.tab == ChatSearchTab::Archive));
		const auto communityScope = (state.community || _openedCommunity)
			&& (community
				|| (state.tab == ChatSearchTab::ThisCommunity));
		state.tab = (forum || _openedForum)
			? ChatSearchTab::ThisPeer
			: archive
			? ChatSearchTab::Archive
			: communityScope
			? ChatSearchTab::ThisCommunity
			: ChatSearchTab::MyMessages;
	}
	if (!state.tags.empty()) {
		state.inChat = session().data().history(session().user());
	}

	const auto clearQuery = state.fromPeer
		&& (_lastSearchText == HistoryView::SwitchToChooseFromQuery());
	if (clearQuery) {
		state.query = _lastSearchText = QString();
	}

	const auto inChatChanged = (_searchState.inChat != state.inChat);
	const auto communityChanged = (_searchState.community != state.community);
	const auto fromPeerChanged = (_searchState.fromPeer != state.fromPeer);
	const auto tagsChanged = (_searchState.tags != state.tags);
	const auto queryChanged = (_searchState.query != state.query);
	const auto tabChanged = (_searchState.tab != state.tab);
	const auto queryEmptyChanged = queryChanged
		? (_searchState.query.isEmpty() != state.query.isEmpty())
		: false;
	if (queryEmptyChanged || tabChanged) {
		state.filter = ChatTypeFilter::All;
		state.fromArchive = true;
	}
	const auto filterChanged = (_searchState.filter != state.filter);
	const auto fromArchiveChanged = (_searchState.fromArchive
		!= state.fromArchive);

	if (forum) {
		if (_openedForum == forum) {
			showSearchInTopBar(anim::type::normal);
		} else if (_layout == Layout::Main) {
			_forumSearchRequested = true;
			auto params = Window::SectionShow(
				Window::SectionShow::Way::ClearStack);
			params.forceTopicsList = true;
			controller()->showForum(forum, params);
		} else {
			return false;
		}
	} else if ((folder && folder == _openedFolder)
		|| (peer
			&& _openedCommunity
			&& (!community
				|| community == _openedCommunity->channel()))) {
		showSearchInTopBar(anim::type::normal);
	} else if (peer && (_layout != Layout::Main)) {
		return false;
	}

	if ((state.tab == ChatSearchTab::ThisTopic
		&& !state.inChat.topic())
		|| (state.tab == ChatSearchTab::ThisPeer
			&& !state.inChat
			&& !_openedForum)
		|| (state.tab == ChatSearchTab::Archive
			&& (!_openedFolder || state.inChat))
		|| (state.tab == ChatSearchTab::ThisCommunity
			&& ((!state.community && !_openedCommunity) || state.inChat))
		|| (state.tab == ChatSearchTab::PublicPosts
			&& _searchHashOrCashtag == HashOrCashtag::None)) {
		state.tab = state.inChat.topic()
			? ChatSearchTab::ThisTopic
			: (state.inChat.owningHistory() || state.inChat.sublist())
			? ChatSearchTab::ThisPeer
			: ChatSearchTab::MyMessages;
		state.community = nullptr;
	}

	const auto migrateFrom = (peer
		&& !topic
		&& state.tab == ChatSearchTab::ThisPeer)
		? peer->migrateFrom()
		: nullptr;
	_searchInMigrated = migrateFrom
		? peer->owner().history(migrateFrom).get()
		: nullptr;
	_searchState = state;
	if (inChatChanged && _searchState.inChat && _stories) {
		storiesExplicitCollapse();
	}
	if (_chatFilters
		&& (queryEmptyChanged || inChatChanged || communityChanged)) {
		_chatFilters->setVisible(_searchState.query.isEmpty()
			&& !_openedForum
			&& !_searchState.community
			&& !searchInPeer());
		updateControlsGeometry();
	}
	if (queryEmptyChanged) {
		_searchStateForTopBarSuggestion.fire(!_searchState.query.isEmpty());
	}
	_searchWithPostsPreview = computeSearchWithPostsPreview();
	if (queryChanged) {
		updateLoadMoreChatsVisibility();
	}
	if (inChatChanged) {
		controller()->setSearchInChat(_searchState.inChat);
		trackSearchInChatDestroyed();
	}
	if (queryChanged || inChatChanged) {
		updateCancelSearch();
		updateStoriesVisibility();
	}
	updateJumpToDateVisibility();
	updateSearchFromVisibility();
	updateTopBarActionsPosition();

	const auto searchCleared = state.query.isEmpty()
		&& !state.fromPeer
		&& state.tags.empty();
	if (searchCleared
		|| inChatChanged
		|| communityChanged
		|| fromPeerChanged
		|| filterChanged
		|| fromArchiveChanged
		|| tagsChanged
		|| tabChanged) {
		clearSearchCache(searchCleared);
	}
	if (state.query.isEmpty()) {
		_peerSearch.clear();
	}

	const auto queryTakenBySuggestions = _suggestions
		&& _searchState.query.isEmpty()
		&& !_searchState.inChat
		&& _suggestions->ownsSearchQuery(currentSearchQuery());
	if (_searchState.query != currentSearchQuery()
		&& !queryTakenBySuggestions) {
		setSearchQuery(_searchState.query);
	}
	_inner->applySearchState(_searchState);
	updateCommunityOverlaysVisibility();

	if (!_postponeProcessSearchFocusChange) {
		// Suggestions depend on _inner->state(), not on _searchState.
		updateSuggestions(anim::type::instant);
	}

	_searchTagsLifetime = _inner->searchTagsChanges(
	) | rpl::on_next([=](std::vector<Data::ReactionId> &&list) {
		auto copy = _searchState;
		copy.tags = std::move(list);
		applySearchState(std::move(copy));
	});
	if (_subsectionTopBar) {
		_subsectionTopBar->searchEnableJumpToDate(
			_openedForum || _searchState.inChat);
	}
	if (!_searchState.inChat && _searchState.query.isEmpty()) {
		if (!_widthAnimationCache.isNull()) {
			stopWidthAnimation();
		}
		setInnerFocus();
	} else if (!_subsectionTopBar) {
		_search->setFocus();
	} else if (_openedForum && !_subsectionTopBar->searchSetFocus()) {
		_subsectionTopBar->toggleSearch(true, anim::type::normal);
	}
	updateForceDisplayWide();
	applySearchUpdate();
	if (const auto it = sWidgetStates().find(this);
		it != sWidgetStates().end() && it->second.syncBarExpansion) {
		it->second.syncBarExpansion();
	}
	return true;
}

void Widget::trackSearchInChatDestroyed() {
	_searchInChatLifetime.destroy();
	const auto cancel = [=] {
		cancelSearch({ .forceFullCancel = true });
	};
	if (const auto topic = _searchState.inChat.topic()) {
		_searchInChatLifetime = topic->destroyed() | rpl::on_next(cancel);
	} else if (const auto sublist = _searchState.inChat.sublist()) {
		_searchInChatLifetime = sublist->destroyed() | rpl::on_next(cancel);
	}
}

void Widget::clearSearchCache(bool clearPosts) {
	_searchProcess.cache.clear();
	_singleMessageSearch.clear();
	const auto queries = base::take(_searchProcess.queries);
	for (const auto &[requestId, query] : queries) {
		session().api().request(requestId).cancel();
	}
	_searchQuery = QString();
	_searchQueryFrom = nullptr;
	_searchQueryTags.clear();
	if (clearPosts) {
		_postsProcess.cache.clear();
		const auto queries = base::take(_postsProcess.queries);
		for (const auto &[requestId, query] : queries) {
			session().api().request(requestId).cancel();
		}
	}
	_topicSearchQuery = QString();
	_topicSearchOffsetDate = 0;
	_topicSearchOffsetId = _topicSearchOffsetTopicId = 0;
	_api.request(base::take(_topicSearchRequest)).cancel();
	_peerSearch.clear();
	cancelSearchRequest();
}

void Widget::showCalendar() {
	const auto chat = (!_searchState.inChat && _openedForum)
		? Key(_openedForum->history())
		: _searchState.inChat;
	if (chat) {
		controller()->showCalendar({ chat });
	}
}

void Widget::showSearchFrom() {
	if (const auto peer = searchInPeer()) {
		const auto chat = (!_searchState.inChat && _openedForum)
			? Key(_openedForum->history())
			: _searchState.inChat;
		const auto weak = base::make_weak(chat.entry());
		auto box = SearchFromBox(
			peer,
			crl::guard(this, [=](not_null<PeerData*> from) {
				controller()->hideLayer();
				if (const auto strong = weak.get()) {
					auto copy = _searchState;
					copy.inChat = strong;
					copy.fromPeer = from;
					applySearchState(std::move(copy));
				}
			}),
			crl::guard(this, [=] { _search->setFocus(); }));
		if (box) {
			controller()->show(std::move(box));
		}
	}
}

void Widget::searchCursorMoved() {
	const auto to = _search->textCursor().position();
	const auto text = _search->getLastText();
	auto hashtag = QStringView();
	for (int start = to; start > 0;) {
		--start;
		if (text.size() <= start) {
			break;
		}
		const auto ch = text[start];
		if (ch == '#') {
			hashtag = base::StringViewMid(text, start, to - start);
			break;
		} else if (!ch.isLetterOrNumber() && ch != '_') {
			break;
		}
	}
	_inner->onHashtagFilterUpdate(hashtag);
}

void Widget::completeHashtag(QString tag) {
	const auto t = _search->getLastText();
	auto cur = _search->textCursor().position();
	auto hashtag = QString();
	for (int start = cur; start > 0;) {
		--start;
		if (t.size() <= start) {
			break;
		} else if (t.at(start) == '#') {
			if (cur == start + 1
				|| base::StringViewMid(t, start + 1, cur - start - 1)
					== base::StringViewMid(tag, 0, cur - start - 1)) {
				while (cur < t.size() && cur - start - 1 < tag.size()) {
					if (t.at(cur) != tag.at(cur - start - 1)) {
						break;
					}
					++cur;
				}
				if (cur - start - 1 == tag.size()
					&& cur < t.size()
					&& t.at(cur) == ' ') {
					++cur;
				}
				hashtag = t.mid(0, start + 1) + tag + ' ' + t.mid(cur);
				setSearchQuery(hashtag, start + 1 + tag.size() + 1);
				applySearchUpdate();
				return;
			}
			break;
		} else if (!t.at(start).isLetterOrNumber() && t.at(start) != '_') {
			break;
		}
	}
	setSearchQuery(
		t.mid(0, cur) + '#' + tag + ' ' + t.mid(cur),
		cur + 1 + tag.size() + 1);
	applySearchUpdate();
}

void Widget::resizeEvent(QResizeEvent *e) {
	updateControlsGeometry();
	if (_childListPostponed) {
		const auto nochat = !controller()->mainSectionShown();
		if (controller()->columns().dialogsWidthRatio(nochat) > 0.) {
			const auto forum = not_null(_openedForum);
			changeOpenedForum(nullptr, anim::type::instant);
			showForum(
				forum,
				Window::SectionShow(anim::type::instant).withChildColumn());
		}
	}
}

bool Widget::showingSuggestionsDuringWidthAnimation() const {
	return !_widthAnimationCache.isNull()
		&& _suggestions
		&& _hidingSuggestions.empty();
}

bool Widget::searchHidesTopBarContent() const {
	return _searchHasFocus
		|| _searchSuggestionsLocked
		|| !_searchState.query.isEmpty()
		|| _searchState.inChat;
}

void Widget::updateTopBarActionsVisibility(anim::type animated) {
	if (_showAnimation) {
		return;
	}
	const auto hiddenInstant = _openedForum
		|| showingSuggestionsDuringWidthAnimation()
		|| _childList;
	const auto hiddenAnimated = searchHidesTopBarContent();
	const auto hideStoriesSetting = Caelestia::Bool(u"hide_stories"_q);
	const auto hasStories = _stories && !_stories->empty();
	const auto lockHiddenInstant = hiddenInstant
		|| !session().domain().local().hasLocalPasscode()
		|| (hasStories
			&& !hideStoriesSetting
			&& _scroll->position().overscroll
				< -st::dialogsFilterSkip);
	const auto storyHiddenInstant = hiddenInstant
		|| !_stories
		|| hasStories
		|| !session().data().stories().sourcesKnown(
			Data::StorySourcesList::NotHidden)
		|| !Media::Stories::CanPostStory(session().user())
		|| Stories::AddStoryButtonHidden();
	const auto lockWaitsForSuggestions = storyHiddenInstant
		&& !hasStories
		&& !_widthAnimationCache.isNull();

	_lockUnlock->toggle(
		!lockHiddenInstant
			&& !hiddenAnimated
			&& !lockWaitsForSuggestions,
		lockHiddenInstant ? anim::type::instant : animated);
	_addStory->toggle(
		!storyHiddenInstant && !hiddenAnimated && !hideStoriesSetting,
		storyHiddenInstant ? anim::type::instant : animated);
	updateTopBarActionsPosition();
}

void Widget::updateLoadMoreChatsVisibility() {
	if (_showAnimation || !_loadMoreChats) {
		return;
	}
	const auto hidden = (_openedFolder != nullptr)
		|| (_openedForum != nullptr)
		|| (_openedCommunity != nullptr)
		|| !_searchState.query.isEmpty();
	if (_loadMoreChats->isHidden() != hidden) {
		_loadMoreChats->setVisible(!hidden);
		updateControlsGeometry();
	}
}

void Widget::updateJumpToDateVisibility(bool fast) {
	if (_showAnimation) {
		return;
	}

	_jumpToDate->toggle(
		(searchInPeer() && _searchState.query.isEmpty()),
		fast ? anim::type::instant : anim::type::normal);
}

void Widget::updateSearchFromVisibility(bool fast) {
	auto visible = [&] {
		if (const auto peer = searchInPeer()) {
			if (peer->isChat() || peer->isMegagroup()) {
				return !_searchState.fromPeer;
			}
		}
		return false;
	}();
	const auto changed = (visible == !_chooseFromUser->toggled());
	_chooseFromUser->toggle(
		visible,
		fast ? anim::type::instant : anim::type::normal);
	if (_subsectionTopBar) {
		_subsectionTopBar->searchEnableChooseFromUser(true, visible);
	} else if (changed) {
		auto additional = QMargins();
		if (visible) {
			additional.setRight(_chooseFromUser->width());
		}
		_search->setAdditionalMargins(additional);
	}
}

void Widget::updateControlsGeometry() {
	if (width() <= 0) {
		return;
	}
	auto filterAreaTop = 0;

	const auto narrowBase = std::min(_narrowWidth, width());
	const auto ratiow = anim::interpolate(
		width(),
		narrowBase,
		_childListShown.current());
	const auto smallw = st::columnMinimalWidthLeft - _narrowWidth;
	const auto narrowRatio = (smallw > _narrowWidth && ratiow < smallw)
		? std::clamp(
			(smallw - ratiow) / float64(smallw - _narrowWidth),
			0.,
			1.)
		: 0.;

	const auto baseFilterLeft = (controller()->filtersWidth()
		? st::dialogsFilterSkip
		: (st::dialogsFilterPadding.x() + _mainMenu.toggle->width()))
		+ st::dialogsFilterPadding.x();
	auto filterLeft = baseFilterLeft;
	const auto filterRight = st::dialogsFilterSkip
		+ st::dialogsFilterPadding.x();
	const auto childListSliding = (_hideChildListCanvas != nullptr);
	const auto filterWidth = std::max(ratiow, smallw)
		- filterLeft
		- filterRight;
	const auto barFilterWidth = childListSliding
		? (std::max(width(), smallw) - baseFilterLeft - filterRight)
		: filterWidth;
	const auto filterAreaHeight = st::topBarHeight;
	_searchControls->setGeometry(0, filterAreaTop, ratiow, filterAreaHeight);
	if (_subsectionTopBar) {
		_subsectionTopBar->setGeometryWithNarrowRatio(
			_searchControls->geometry(),
			_narrowWidth,
			narrowRatio);
	}

	auto filterTop = (filterAreaHeight - _search->height()) / 2;
	filterLeft = anim::interpolate(filterLeft, _narrowWidth, narrowRatio);

	const auto narrowThreshold = (_layout == Layout::Child)
		? smallw
		: st::columnMinimalWidthLeft;
	const auto fullNarrowMorph = (narrowThreshold > _narrowWidth)
		? std::clamp<float64>(
			float64(narrowThreshold - ratiow)
				/ float64(narrowThreshold - _narrowWidth),
			0.0,
			1.0)
		: 0.0;

	auto barShown = false;
	auto barEnabled = false;
	auto barOpacity = 0.0;
	if (_layout != Layout::Child) {
		if (const auto it = sWidgetStates().find(this);
			it != sWidgetStates().end() && it->second.bar) {
			auto &st = it->second;
			barEnabled = st.bar->barEnabled();
			const auto barH = style::ConvertScale(38);
			const auto barY = (filterAreaHeight - barH) / 2;
			const auto barW = std::max(barH, int(base::SafeRound(barFilterWidth)));
			const auto barActiveOrAnimating = barEnabled || (st.barVisProg > 0.005);
			barShown = barActiveOrAnimating
				&& (barFilterWidth >= style::ConvertScale(84))
				&& (childListSliding
					|| ((fullNarrowMorph < 0.65) && !_childList));
			const auto barLeftPos = childListSliding
				? baseFilterLeft
				: filterLeft;
			barOpacity = childListSliding
				? (_searchHasFocus
					? 1.0
					: std::clamp<float64>(
						(0.95 - _childListShown.current()) * 3.5,
						0.0,
						1.0))
				: (1.0 - std::clamp<float64>(fullNarrowMorph * 1.8, 0.0, 1.0));
			st.barShown = barShown;
			st.barLeft = barLeftPos;
			st.barTop = barY;
			st.barW = barW;
			st.barH = barH;
			st.filterTop = filterTop;
			if (barShown) {
				st.bar->setGeometry(barLeftPos, barY, barW, barH);
				st.bar->setOpacityFactor(barOpacity);
				st.bar->setBarTransition(st.barVisProg);
				st.bar->setAttribute(
					Qt::WA_TransparentForMouseEvents,
					st.barVisProg < 0.5);
				st.bar->show();
			} else {
				st.bar->hide();
				_search->setAttribute(
					Qt::WA_TransparentForMouseEvents,
					barEnabled && !_searchHasFocus);
			}
		}
	}
	if (!barShown) {
		if (barEnabled
			&& !_searchHasFocus
			&& _searchState.query.isEmpty()
			&& currentSearchQuery().isEmpty()) {
			_search->setGeometryToLeft(
				filterLeft,
				filterTop,
				0,
				_search->height());
		} else {
			_search->setGeometryToLeft(
				filterLeft,
				filterTop,
				filterWidth,
				_search->height());
		}
	}

	auto mainMenuLeft = anim::interpolate(
		st::dialogsFilterPadding.x(),
		(narrowBase - _mainMenu.toggle->width()) / 2,
		narrowRatio);
	_mainMenu.toggle->moveToLeft(mainMenuLeft, st::dialogsFilterPadding.y());
	_mainMenu.under->setGeometry(
		0,
		0,
		(barShown && childListSliding) ? baseFilterLeft : filterLeft,
		_mainMenu.toggle->y()
			+ _mainMenu.toggle->height()
			+ st::dialogsFilterPadding.y());
	const auto showNarrowSearch = (controller()->filtersWidth() > 0)
		&& !(barShown && childListSliding && (barOpacity > 0.01));
	_searchForNarrowLayout->setVisible(showNarrowSearch);
	const auto searchLeft = anim::interpolate(
		-_searchForNarrowLayout->width(),
		(narrowBase - _searchForNarrowLayout->width()) / 2,
		narrowRatio);
	_searchForNarrowLayout->moveToLeft(
		searchLeft,
		st::dialogsFilterPadding.y());

	if (!barShown) {
		auto right = filterLeft + filterWidth;
		_cancelSearch->moveToLeft(
			right - _cancelSearch->width(),
			_search->y() + (_search->height() - _cancelSearch->height()) / 2);
		right -= _jumpToDate->width();
		_jumpToDate->moveToLeft(
			right,
			_search->y() + (_search->height() - _jumpToDate->height()) / 2);
		right -= _chooseFromUser->width();
		_chooseFromUser->moveToLeft(
			right,
			_search->y() + (_search->height() - _chooseFromUser->height()) / 2);
	}

	const auto barw = width();
	const auto expandedStoriesTop = filterAreaTop + filterAreaHeight;
	const auto storiesHeight = 2 * st::dialogsStories.photoTop
		+ st::dialogsStories.photo;
	const auto added = (st::dialogsFilter.heightMin - storiesHeight) / 2;
	if (_stories) {
		const auto inFolderTitle = _openedFolder && _subsectionTopBar;
		const auto storiesLeft = inFolderTitle
			? anim::interpolate(
				(_subsectionTopBar->titleLeft()
					- st::dialogsStories.left
					- st::dialogsStories.photoLeft),
				_narrowWidth,
				narrowRatio)
			: childListSliding
			? (baseFilterLeft + barFilterWidth)
			: (filterLeft + filterWidth);
		_stories->setLayoutConstraints(
			{ storiesLeft, filterTop + added },
			inFolderTitle ? style::al_left : style::al_right,
			{ 0, expandedStoriesTop, barw, st::dialogsStoriesFull.height });
	}
	if (barShown) {
		if (const auto it = sWidgetStates().find(this);
			it != sWidgetStates().end() && it->second.syncBarExpansion) {
			it->second.syncBarExpansion();
		}
	}
	if (_forumTopShadow) {
		_forumTopShadow->setGeometry(
			0,
			expandedStoriesTop,
			barw,
			st::lineWidth);
	}

	updateTopBarActionsPosition();

	auto bottomSkip = 0;
	const auto putBottomButton = [&](auto &button) {
		if (button && !button->isHidden()) {
			const auto buttonHeight = button->height();
			bottomSkip += buttonHeight;
			button->setGeometry(
				0,
				height() - bottomSkip,
				barw,
				buttonHeight);
		}
	};
	putBottomButton(_updateTelegram);
	putBottomButton(_downloadBar);
	putBottomButton(_loadMoreChats);
	if (_connecting) {
		_connecting->setBottomSkip(bottomSkip);
	}
	if (_layout != Layout::Child) {
		controller()->setConnectingBottomSkip(bottomSkip);
	}

	const auto wasScrollTop = _scroll->scrollTop();
	const auto newScrollTop = (wasScrollTop == 0)
		? wasScrollTop
		: (_topDelta < 0 && wasScrollTop <= 0)
		? wasScrollTop
		: (wasScrollTop + _topDelta);

	const auto scrollWidth = (_childList && !childListSliding)
		? narrowBase
		: barw;
	if (_moreChatsBar) {
		_moreChatsBar->resizeToWidth(barw);
	}
	if (_forumGroupCallBar) {
		_forumGroupCallBar->resizeToWidth(barw);
	}
	if (_forumRequestsBar) {
		_forumRequestsBar->resizeToWidth(barw);
	}
	if (_chatFilters) {
		_chatFilters->resizeToWidth(barw);
	}
	if (_frozenAccountBar) {
		_frozenAccountBar->resize(barw, _frozenAccountBar->height());
	}
	_updateScrollGeometryCached = [=] {
		const auto frozenBarTop = expandedStoriesTop
			+ ((!_stories || _stories->isHidden()) ? 0 : _aboveScrollAdded);
		if (_frozenAccountBar) {
			_frozenAccountBar->move(0, frozenBarTop);
		}
		const auto moreChatsBarTop = frozenBarTop
			+ (_frozenAccountBar ? _frozenAccountBar->height() : 0);
		if (_moreChatsBar) {
			_moreChatsBar->move(0, moreChatsBarTop);
		}
		const auto forumGroupCallTop = moreChatsBarTop
			+ (_moreChatsBar ? _moreChatsBar->height() : 0);
		if (_forumGroupCallBar) {
			_forumGroupCallBar->move(0, forumGroupCallTop);
		}
		const auto forumRequestsTop = forumGroupCallTop
			+ (_forumGroupCallBar ? _forumGroupCallBar->height() : 0);
		if (_forumRequestsBar) {
			_forumRequestsBar->move(0, forumRequestsTop);
		}
		const auto forumReportTop = forumRequestsTop
			+ (_forumRequestsBar ? _forumRequestsBar->height() : 0);
		if (_forumReportBar) {
			_forumReportBar->bar().move(0, forumReportTop);
		}
		const auto chatFiltersTop = forumReportTop
			+ (_forumReportBar ? _forumReportBar->bar().height() : 0);
		if (_chatFilters) {
			_chatFilters->move(0, chatFiltersTop);
		}
		const auto scrollTop = chatFiltersTop
			+ ((_chatFilters
				&& _searchState.query.isEmpty()
				&& !_openedForum
				&& !_searchState.community
				&& !searchInPeer())
				? (_chatFilters->height() * (1. - narrowRatio))
				: 0);
		const auto tabsSkip = (_suggestions && _suggestions->tabsOnly())
			? _suggestions->tabsHeight()
			: 0;
		if (tabsSkip) {
			_suggestions->setGeometry(0, scrollTop, scrollWidth, tabsSkip);
		}
		const auto scrollHeight = std::max(
			0,
			int(height() - scrollTop - tabsSkip - bottomSkip));
		const auto wasScrollHeight = _scroll->height();
		_scroll->setGeometry(
			0,
			scrollTop + tabsSkip,
			scrollWidth,
			scrollHeight);
		if (_chatsFilterSlideCanvas) {
			_chatsFilterSlideCanvas->setGeometry(_scroll->rect());
		}
		if (scrollHeight != wasScrollHeight) {
			controller()->floatPlayerAreaUpdated();
		}
	};
	_updateScrollGeometryCached();

	if (suggestionsCoverList()) {
		_suggestions->setGeometry(
			0,
			expandedStoriesTop,
			scrollWidth,
			std::max(0, height() - expandedStoriesTop - bottomSkip));
	}

	_inner->resize(scrollWidth, _inner->height());
	_inner->setNarrowRatio(narrowRatio);
	_inner->setProperty("caelestia_child_list_slide", childListSliding);
	SyncNarrowMorph(
		this,
		_inner,
		childListSliding ? _childListShown.current() : fullNarrowMorph,
		childListSliding);
	if (newScrollTop != wasScrollTop) {
		_scroll->scrollToY(newScrollTop);
	} else {
		listScrollUpdated();
	}
	if (_scrollToTopIsShown) {
		updateScrollUpPosition();
	}

	if (_childList) {
		const auto childw = std::max(_narrowWidth, width() - narrowBase);
		const auto childh = _scroll->y() + _scroll->height();
		const auto childx = width() - childw;
		_childList->setGeometryWithTopMoved(
			{ childx, 0, childw, childh },
			_topDelta);
		const auto line = anim::ExpressiveEnabled()
			? style::ConvertScale(10)
			: st::lineWidth;
		_childListShadow->setGeometry(childx - line, 0, line, childh);
		if (!childListSliding) {
			_childListShadow->raise();
			_childList->raise();
			RaiseCardOverlay(this);
		}
	}
	if (_hideChildListCanvas) {
		_hideChildListCanvas->setGeometry(rect());
		_hideChildListCanvas->raise();
		RaiseCardOverlay(this);
	}
}

RowDescriptor Widget::resolveChatNext(RowDescriptor from) const {
	return _inner->resolveChatNext(from);
}

RowDescriptor Widget::resolveChatPrevious(RowDescriptor from) const {
	return _inner->resolveChatPrevious(from);
}

void Widget::keyPressEvent(QKeyEvent *e) {
	if (e->key() == Qt::Key_Escape) {
		escape();
		//if (_openedForum) {
		//	controller()->closeForum();
		//} else if (_openedFolder) {
		//	controller()->closeFolder();
		//} else {
		//	e->ignore();
		//}
	} else if ((e->key() == Qt::Key_Backspace
			|| (e->key() == Qt::Key_Tab && !Ui::ScreenReaderModeActive()))
		&& _searchHasFocus
		&& !_searchState.inChat
		&& _searchState.query.isEmpty()) {
		escape();
	} else if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
		submit();
	} else if (suggestionsCoverList()
		&& (e->key() == Qt::Key_Down
			|| e->key() == Qt::Key_Up
			|| e->key() == Qt::Key_Left
			|| e->key() == Qt::Key_Right)) {
		_suggestions->selectJump(Qt::Key(e->key()));
	} else if (suggestionsCoverList()
		&& (e->key() == Qt::Key_PageDown
			|| e->key() == Qt::Key_PageUp)) {
		_suggestions->selectJump(
			(e->key() == Qt::Key_PageDown) ? Qt::Key_Down : Qt::Key_Up,
			_scroll->height());
	} else if (_inner->processKeyDispatch(e)) {
	} else if (redirectKeyToSearch(e)) {
		// This delay in search focus processing allows us not to create
		// _suggestions in case the event inserts some non-whitespace search
		// query while still show _suggestions animated, if it is a space.
		_postponeProcessSearchFocusChange = true;
		_search->setFocusFast();
		if (e->key() != Qt::Key_Space) {
			QCoreApplication::sendEvent(_search->rawTextEdit(), e);
		}
		_postponeProcessSearchFocusChange = false;
		processSearchFocusChange();
	} else {
		e->ignore();
	}
}

void Widget::inputMethodEvent(QInputMethodEvent *e) {
	const auto cursor = _search->rawTextEdit()->textCursor();
	bool isGettingInput = !e->commitString().isEmpty()
		|| e->preeditString() != cursor.block().layout()->preeditAreaText()
		|| e->replacementLength() > 0;

	if (!isGettingInput || _postponeProcessSearchFocusChange) {
		Window::AbstractSectionWidget::inputMethodEvent(e);
		return;
	}

	if (e->commitString() == u" "_q
		&& e->preeditString().isEmpty()
		&& cursor.block().layout()->preeditAreaText().isEmpty()
		&& !e->replacementLength()
		&& (base::IsShiftPressed() || _inner->selecting())
		&& _inner->toggleChatByKey(QGuiApplication::keyboardModifiers())) {
		e->accept();
		return;
	}

	// This delay in search focus processing allows us not to create
	// _suggestions in case the event inserts some non-whitespace search
	// query while still show _suggestions animated, if it is a space.
	_postponeProcessSearchFocusChange = true;
	_search->setFocusFast();
	QCoreApplication::sendEvent(_search->rawTextEdit(), e);
	_postponeProcessSearchFocusChange = false;
	processSearchFocusChange();
}

QVariant Widget::inputMethodQuery(Qt::InputMethodQuery query) const {
	return _search->rawTextEdit()->inputMethodQuery(query);
}

bool Widget::redirectToSearchPossible() const {
	return !_openedFolder
		&& !_openedForum
		&& !_openedCommunity
		&& !_childList
		&& _search->isVisible()
		&& !_search->hasFocus()
		&& (hasFocus() || _inner->hasFocus());
}

bool Widget::redirectKeyToSearch(QKeyEvent *e) const {
	if (!redirectToSearchPossible()) {
		return false;
	}
	const auto character = !(e->modifiers() & ~Qt::ShiftModifier)
		&& (e->key() != Qt::Key_Shift)
		&& (e->text() != u"?"_q)
		&& RedirectTextToSearch(e->text());
	if (character) {
		return true;
	} else if (e != QKeySequence::Paste) {
		return false;
	}
	const auto useSelectionMode = (e->key() == Qt::Key_Insert)
		&& (e->modifiers() == (Qt::CTRL | Qt::SHIFT))
		&& QGuiApplication::clipboard()->supportsSelection();
	const auto pasteMode = useSelectionMode
		? QClipboard::Selection
		: QClipboard::Clipboard;
	const auto data = QGuiApplication::clipboard()->mimeData(pasteMode);
	return data && data->hasText();
}

bool Widget::redirectImeToSearch() const {
	return redirectToSearchPossible();
}

void Widget::paintEvent(QPaintEvent *e) {
	if (controller()->contentOverlapped(this, e)) {
		return;
	}

	auto p = QPainter(this);
	QRect r(e->rect());
	if (r != rect()) {
		p.setClipRect(r);
	}
	const auto floating = (_layout != Layout::Child)
		&& (y() > 0)
		&& Caelestia::ThemeManager::Instance().floatingPanels();
	if (floating) {
		const auto cardRadius = std::min(
			float64(style::ConvertScale(28)),
			std::min(width(), height()) / 2.);
		PainterHighQualityEnabler hq(p);
		auto path = QPainterPath();
		path.addRoundedRect(QRectF(rect()), cardRadius, cardRadius);
		p.setClipPath(path, Qt::IntersectClip);
	}
	if (_showAnimation) {
		_showAnimation->paintContents(p);
		return;
	}
	const auto bg = anim::ExpressiveEnabled()
		? QBrush(anim::color(
			st::dialogsBg->c,
			Caelestia::ThemeManager::Instance().surfaceContainerColor(),
			0.18 * _childListShown.current()))
		: anim::brush(
			st::dialogsBg,
			st::dialogsBgOver,
			_childListShown.current());
	auto above = QRect(0, 0, width(), _scroll->y());
	if (above.intersects(r)) {
		p.fillRect(above.intersected(r), bg);
	}

	auto belowTop = _scroll->y() + _scroll->height();
	if (!_widthAnimationCache.isNull()) {
		const auto suggestionsShown = _suggestions
			? _suggestions->shownOpacity()
			: !_hidingSuggestions.empty()
			? _hidingSuggestions.back()->shownOpacity()
			: 0.;
		const auto suggestionsSkip = suggestionsShown
			* (st::topPeers.height + st::searchedBarHeight);
		const auto top = _searchControls->y()
			+ _searchControls->height()
			+ suggestionsSkip;
		const auto aboveBottom = above.y() + above.height();
		if (top > aboveBottom) {
			p.fillRect(0, aboveBottom, width(), top - aboveBottom, bg);
		}
		Ui::DrawPixmapLeft(p, 0, top, width(), _widthAnimationCache);
		belowTop = top
			+ (_widthAnimationCache.height() / style::DevicePixelRatio());
	}

	auto below = QRect(0, belowTop, width(), height() - belowTop);
	if (below.intersects(r)) {
		p.fillRect(below.intersected(r), bg);
	}
}

void Widget::scrollToEntry(const RowDescriptor &entry) {
	_animateNextScrollTo = true;
	const auto guard = gsl::finally([&] {
		_animateNextScrollTo = false;
	});
	_inner->scrollToEntry(entry);
}

void Widget::cancelSearchRequest() {
	++_searchGeneration;
	session().api().request(base::take(_searchProcess.requestId)).cancel();
	session().api().request(base::take(_migratedProcess.requestId)).cancel();
	session().api().request(base::take(_postsProcess.requestId)).cancel();
	session().data().histories().cancelRequest(
		base::take(_historiesRequest));
}

PeerData *Widget::searchInPeer() const {
	return (_searchState.tab == ChatSearchTab::MyMessages
		|| _searchState.tab == ChatSearchTab::PublicPosts
		|| _searchState.tab == ChatSearchTab::Archive
		|| _searchState.tab == ChatSearchTab::ThisCommunity)
		? nullptr
		: _openedForum
		? _openedForum->peer().get()
		: _searchState.inChat.sublist()
		? _searchState.inChat.sublist()->owningHistory()->peer.get()
		: _searchState.inChat.peer();
}

Data::ForumTopic *Widget::searchInTopic() const {
	return (_searchState.tab != ChatSearchTab::ThisTopic)
		? nullptr
		: _searchState.inChat.topic();
}

PeerData *Widget::searchFromPeer() const {
	if (const auto peer = searchInPeer()) {
		if (peer->isChat() || peer->isMegagroup()) {
			return _searchState.fromPeer;
		}
	}
	return nullptr;
}

const std::vector<Data::ReactionId> &Widget::searchInTags() const {
	if (const auto peer = searchInPeer()) {
		if (peer->isSelf() && _searchState.tab == ChatSearchTab::ThisPeer) {
			return _searchState.tags;
		}
	}
	static const auto kEmpty = std::vector<Data::ReactionId>();
	return kEmpty;
}

QString Widget::currentSearchQuery() const {
	return _subsectionTopBar
		? _subsectionTopBar->searchQueryCurrent()
		: _search->getLastText();
}

int Widget::currentSearchQueryCursorPosition() const {
	return _subsectionTopBar
		? _subsectionTopBar->searchQueryCursorPosition()
		: _search->textCursor().position();
}

void Widget::clearSearchField() {
	if (_subsectionTopBar) {
		_subsectionTopBar->searchClear();
	} else {
		_search->clear();
	}
}

void Widget::setSearchQuery(const QString &query, int cursorPosition) {
	if (query.isEmpty()) {
		clearSearchField();
		return;
	}
	if (cursorPosition < 0) {
		cursorPosition = query.size();
	}
	if (_subsectionTopBar) {
		_subsectionTopBar->searchSetText(query, cursorPosition);
	} else {
		_search->setText(query);
		_search->setCursorPosition(cursorPosition);
	}
}

bool Widget::cancelSearch(CancelSearchOptions options) {
	_searchEngaged = false;
	const auto clearingSuggestionsQuery = _suggestions
		&& (_suggestions->consumeSearchQuery(QString())
			|| _suggestions->tabsOnly());
	if (clearingSuggestionsQuery) {
		setSearchQuery(QString());
		if (!options.forceFullCancel && !options.leaveSearch) {
			return true;
		}
	}
	cancelSearchRequest();
	auto updatedState = _searchState;
	const auto clearingQuery = clearingSuggestionsQuery
		|| !updatedState.query.isEmpty();
	const auto forceFullCancel = options.forceFullCancel;
	auto clearingInChat = (forceFullCancel || !clearingQuery)
		&& (updatedState.inChat
			|| updatedState.fromPeer
			|| !updatedState.tags.empty());
	if (clearingQuery) {
		updatedState.query = QString();
	}
	if (clearingInChat) {
		if (options.jumpBackToSearchedChat
			&& updatedState.inChat
			&& controller()->adaptive().isOneColumn()) {
			if (const auto thread = updatedState.inChat.thread()) {
				controller()->showThread(thread);
			} else {
				Unexpected("Empty key in cancelSearch().");
			}
		}
		updatedState.inChat = {};
		updatedState.fromPeer = nullptr;
		updatedState.tags = {};
	}
	if (!clearingQuery
		&& _subsectionTopBar
		&& _subsectionTopBar->toggleSearch(false, anim::type::normal)) {
		setInnerFocus(true);
		clearingInChat = true;
	}
	if ((updatedState.tab == ChatSearchTab::Archive
		|| updatedState.tab == ChatSearchTab::ThisCommunity
		|| updatedState.tab == ChatSearchTab::PublicPosts)
		&& (forceFullCancel || !clearingQuery)) {
		updatedState.tab = ChatSearchTab::MyMessages;
	}
	if (forceFullCancel || !clearingQuery) {
		updatedState.community = nullptr;
	}
	const auto clearSearchFocus = (forceFullCancel || !updatedState.inChat)
		&& (_searchHasFocus || _searchSuggestionsLocked);
	if (!updatedState.inChat && _suggestions) {
		_suggestions->clearPersistance();
		_searchSuggestionsLocked = false;
	}
	if (!_suggestions && clearSearchFocus) {
		// Don't create suggestions in unfocus case.
		setInnerFocus(true);
	}
	_searchProcess.lastPeer = nullptr;
	_searchProcess.lastId = 0;
	_migratedProcess.lastPeer = nullptr;
	_migratedProcess.lastId = 0;
	_postsProcess.lastPeer = nullptr;
	_postsProcess.lastId = 0;
	_inner->clearFilter();
	applySearchState(std::move(updatedState));
	if (_suggestions && clearSearchFocus) {
		const auto clearLockedFocus = !_searchHasFocus;
		setInnerFocus(true);
		if (clearLockedFocus) {
			processSearchFocusChange();
		}
	}
	updateForceDisplayWide();
	if (clearingInChat) {
		if (const auto forum = controller()->shownForum().current()) {
			if (forum->peer()->useSubsectionTabs()) {
				const auto id = controller()->windowId();
				const auto initial = id.forum();
				if (!initial) {
					controller()->closeForum();
				} else if (initial != forum) {
					controller()->showForum(initial);
				}
			}
		}
	}
	if (const auto it = sWidgetStates().find(this);
		it != sWidgetStates().end() && it->second.syncBarExpansion) {
		it->second.syncBarExpansion();
	}
	return clearingQuery || clearingInChat || clearSearchFocus;
}

Widget::~Widget() {
	cancelSearchRequest();

	// Destructor may hide the bar and attempt to double-destroy it.
	base::take(_downloadBar);

	// Destroying a row of _innerList removes it from the layout, resizing
	// the layout and firing _scroll position updates into subscriptions
	// that live in lifetime() and die after most of the fields, like the
	// one from setupStories that uses the already destroyed _stories.
	//
	// So destroy the whole scroll now, while all the fields are alive.
	_scroll.destroy();
}

} // namespace Dialogs
