#include "caelestia/caelestia_config.h"

#include "base/flat_set.h"
#include "caelestia/caelestia_streamer.h"
#include "lang/lang_instance.h"
#include "ui/text/text_entity.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QLocale>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>
#include <QtCore/QUrl>
#include <QtCore/QUrlQuery>
#include <rpl/combine.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>

namespace Caelestia {
namespace {

constexpr auto kSaveDelay = crl::time(300);

[[nodiscard]] std::recursive_mutex &ConfigMutex() {
	static std::recursive_mutex mutex;
	return mutex;
}

[[nodiscard]] const QJsonObject &Defaults() {
	static const auto result = QJsonObject{
		// Appearance
		{ u"avatar_corners"_q, 28 },
		{ u"single_corner_radius"_q, true },
		{ u"remove_message_tail"_q, false },
		{ u"name_accent"_q, false },
		{ u"disable_colorful_replies"_q, false },
		{ u"wide_posts"_q, false },
		{ u"wide_bubbles"_q, false },
		{ u"bubble_max_width"_q, 0 },
		{ u"hide_stories"_q, false },
		{ u"hide_status"_q, false },
		{ u"sender_mini_avatars"_q, false },
		{ u"online_indicator"_q, true },
		{ u"system_emoji"_q, false },
		{ u"compact_chats"_q, false },

		// Navigation
		{ u"menu_order"_q, QString() },
		{ u"menu_hidden"_q, QString() },
		{ u"folder_title_style"_q, 0 },
		{ u"folder_counter"_q, 0 },
		{ u"hide_all_chats"_q, false },

		// Ghost Mode & Deleted / Edit History
		{ u"ayu_ghost_read"_q, false },
		{ u"ayu_ghost_stories"_q, false },
		{ u"ayu_ghost_online"_q, false },
		{ u"ayu_ghost_typing"_q, false },
		{ u"ayu_ghost_offline"_q, false },
		{ u"ayu_ghost_read_after"_q, false },
		{ u"ghost_filter_mode"_q, 0 },
		{ u"ghost_filter_peers"_q, QString() },
		{ u"ayu_keep_deleted"_q, false },
		{ u"ayu_edit_history"_q, false },
		{ u"ayu_save_bots"_q, false },
		{ u"deleted_filter_mode"_q, 0 },
		{ u"deleted_filter_peers"_q, QString() },
		{ u"deleted_mark"_q, 1 },
		{ u"translucent_deleted"_q, false },
		{ u"edit_history_diff"_q, true },
		{ u"keep_locally_peers"_q, QString() },

		// Streamer Mode
		{ u"streamer_mode"_q, false },
		{ u"streamer_full"_q, false },
		{ u"streamer_profile"_q, true },
		{ u"streamer_auto_obs"_q, false },
		{ u"streamer_notifications_off"_q, true },
		{ u"streamer_everywhere"_q, false },
		{ u"streamer_phone"_q, 0 },
		{ u"streamer_username"_q, 0 },
		{ u"streamer_id"_q, 0 },
		{ u"streamer_private_avatar"_q, true },
		{ u"streamer_private_name"_q, true },
		{ u"streamer_private_text"_q, true },
		{ u"streamer_bots_avatar"_q, true },
		{ u"streamer_bots_name"_q, true },
		{ u"streamer_bots_text"_q, true },
		{ u"streamer_groups_avatar"_q, true },
		{ u"streamer_groups_name"_q, true },
		{ u"streamer_groups_text"_q, true },
		{ u"streamer_channels_avatar"_q, false },
		{ u"streamer_channels_name"_q, false },
		{ u"streamer_channels_text"_q, true },
		{ u"streamer_shown"_q, QString() },
		{ u"streamer_hidden"_q, QString() },

		// Privacy / Premium / Ads / URL
		{ u"premium_no_ads"_q, true },
		{ u"local_premium"_q, false },
		{ u"disable_telegram_ai"_q, false },
		{ u"capture_protection"_q, false },
		{ u"url_clean_tracking"_q, true },

		// Chats / Input / Context Menu
		{ u"time_with_seconds"_q, false },
		{ u"edited_icon"_q, false },
		{ u"forward_count"_q, true },
		{ u"disable_number_rounding"_q, false },
		{ u"poll_results_before_voting"_q, true },
		{ u"auto_reveal_spoilers"_q, false },
		{ u"inline_math"_q, true },
		{ u"filter_zalgo"_q, true },
		{ u"hide_share_button"_q, false },
		{ u"hide_reactions_private"_q, false },
		{ u"hide_reactions_groups"_q, false },
		{ u"hide_reactions_channels"_q, false },
		{ u"hide_send_as"_q, false },
		{ u"disable_greeting_sticker"_q, false },
		{ u"chars_counter"_q, true },
		{ u"comma_after_mention"_q, false },
		{ u"quote_reply"_q, false },
		{ u"double_click_incoming"_q, 0 },
		{ u"double_click_outgoing"_q, 0 },
		{ u"right_click_incoming"_q, 5 },
		{ u"right_click_outgoing"_q, 5 },
		{ u"select_service"_q, true },
		{ u"hide_copy_toast"_q, false },
		{ u"auto_update"_q, false },
		{ u"gif_bot"_q, QString() },
		{ u"menu_copy_photo"_q, true },
		{ u"menu_save"_q, true },
		{ u"menu_repeat"_q, false },
		{ u"menu_quick_row"_q, true },
		{ u"menu_quick_items"_q, u"reply,delete,copy,forward,pin"_q },
		{ u"menu_history"_q, true },
		{ u"menu_details"_q, true },
		{ u"confirm_sticker"_q, false },
		{ u"confirm_gif"_q, false },
		{ u"confirm_voice"_q, false },
		{ u"confirm_call"_q, false },
		{ u"snippets_enabled"_q, true },
		{ u"snippets_json"_q, QString() },

		// Media / Speed / Stickers
		{ u"download_boost"_q, 0 },
		{ u"upload_boost"_q, false },
		{ u"always_send_hd"_q, true },
		{ u"prefer_original_quality"_q, true },
		{ u"video_seek_step"_q, 5 },
		{ u"pause_on_minimize_video"_q, false },
		{ u"pause_on_minimize_voice"_q, false },
		{ u"pause_on_minimize_round"_q, false },
		{ u"sticker_size"_q, 14 },
		{ u"sticker_time"_q, 0 },
		{ u"unlimited_recent_stickers"_q, true },
		{ u"faved_stickers_limit"_q, 0 },
		{ u"recent_stickers_limit"_q, 200 },
		{ u"profile_gifts_style"_q, 1 },
		{ u"profile_music_cover"_q, true },
		{ u"whisper_command"_q, QString() },

		// Translate
		{ u"translate_provider"_q, 0 },
		{ u"translate_follow_app"_q, false },

		// Profiles / Info
		{ u"show_id_dc"_q, 1 },
		{ u"relative_last_seen"_q, false },
		{ u"full_members"_q, true },
		{ u"hide_phone"_q, false },
		{ u"hide_phone_mode"_q, 0 },
		{ u"peer_notes_json"_q, QString() },

		// System / Presets / IPC
		{ u"behavior_preset"_q, 0 },
		{ u"focus_mode"_q, false },
		{ u"disable_notification_delay"_q, false },
		{ u"notify_sound"_q, QString() },
		{ u"ipc_status_export"_q, true },
		{ u"max_accounts"_q, 10 },
		{ u"account_proxies_json"_q, QString() },

		// Wave 4 additions
		{ u"mono_font_family"_q, QString() },
		{ u"window_opacity"_q, 100 },
		{ u"noforwards_bypass"_q, false },
		{ u"autoplay_disable_gif"_q, false },
		{ u"autoplay_disable_round"_q, false },
		{ u"autoplay_disable_sticker"_q, false },
		{ u"sync_system_dnd"_q, false },
		{ u"auto_clear_cache_days"_q, 0 },
		{ u"search_engine"_q, 0 },
		{ u"recent_chat_tabs"_q, true },

		// Wave 5 Innovations
		{ u"undo_send_seconds"_q, 0 },
		{ u"audio_ducking"_q, false },
		{ u"audio_ducking_level"_q, 20 },
		{ u"adaptive_chat_accent"_q, false },
		{ u"strip_exif"_q, true },
		{ u"auto_convert_media"_q, false },
		{ u"rules_vip_peers"_q, QString() },
		{ u"rules_keywords"_q, QString() },
		{ u"rules_auto_reply"_q, false },
		{ u"rules_auto_reply_text"_q, u"Сейчас занят, отвечу позже."_q },
		{ u"ai_endpoint"_q, u"http://127.0.0.1:11434/v1/chat/completions"_q },
		{ u"ai_model"_q, u"llama3.2"_q },
		{ u"ai_api_key"_q, QString() },
		{ u"decoy_passcode_hash"_q, QString() },
		{ u"decoy_hidden_peers"_q, QString() },
		{ u"e2ee_enabled"_q, false },
		{ u"e2ee_keys_json"_q, QString() },
		{ u"phishing_detector"_q, true },

		// Wave 6 Full Implementations
		{ u"chat_tabs_bar"_q, true },
		{ u"split_view_in_window"_q, true },
		{ u"feed_hidden_channels"_q, QString() },
		{ u"translate_deepl_key"_q, QString() },
		{ u"streamer_auto_portal"_q, false },
		{ u"streamer_hypr_monitor"_q, QString() },
		{ u"streamer_hypr_workspace"_q, QString() },
		{ u"whisper_model"_q, u"ggml-base.bin"_q },
		{ u"caelestia_language"_q, 0 },
		{ u"panel_edge_style"_q, 0 },
	};
	return result;
}

[[nodiscard]] base::flat_set<uint64> &GhostReadAllowed() {
	static auto result = base::flat_set<uint64>();
	return result;
}

[[nodiscard]] const QRegularExpression &ZalgoPattern() {
	static const auto result = QRegularExpression(
		u"\\p{Mn}{3,}|[\\x{202A}-\\x{202E}\\x{2066}-\\x{2069}"
		"\\x{200E}\\x{200F}\\x{061C}]"_q,
		QRegularExpression::UseUnicodePropertiesOption);
	return result;
}

class MathParser final {
public:
	explicit MathParser(const QString &text) : _text(text) {
	}

	[[nodiscard]] std::optional<double> parse() {
		const auto result = expression();
		skipSpaces();
		if (!result || _position != _text.size()) {
			return std::nullopt;
		}
		return result;
	}

private:
	void skipSpaces() {
		while (_position < _text.size() && _text[_position].isSpace()) {
			++_position;
		}
	}

	[[nodiscard]] bool take(QChar ch) {
		skipSpaces();
		if (_position < _text.size() && _text[_position] == ch) {
			++_position;
			return true;
		}
		return false;
	}

	[[nodiscard]] std::optional<double> number() {
		skipSpaces();
		const auto start = _position;
		while (_position < _text.size()
			&& (_text[_position].isDigit()
				|| _text[_position] == '.'
				|| _text[_position] == ',')) {
			++_position;
		}
		if (start == _position) {
			return std::nullopt;
		}
		auto ok = false;
		const auto value = _text.mid(start, _position - start).replace(
			',',
			'.').toDouble(&ok);
		return ok ? std::make_optional(value) : std::nullopt;
	}

	[[nodiscard]] std::optional<double> factor() {
		if (take('-')) {
			const auto value = factor();
			return value ? std::make_optional(-*value) : std::nullopt;
		} else if (take('(')) {
			const auto value = expression();
			return (value && take(')')) ? value : std::nullopt;
		}
		return number();
	}

	[[nodiscard]] std::optional<double> power() {
		auto left = factor();
		if (left && take('^')) {
			const auto right = power();
			return right
				? std::make_optional(std::pow(*left, *right))
				: std::nullopt;
		}
		return left;
	}

	[[nodiscard]] std::optional<double> term() {
		auto left = power();
		while (left) {
			if (take('*') || take(QChar(0x00D7))) {
				const auto right = power();
				left = right ? std::make_optional(*left * *right) : std::nullopt;
			} else if (take('/') || take(QChar(0x00F7))) {
				const auto right = power();
				left = (right && *right != 0.)
					? std::make_optional(*left / *right)
					: std::nullopt;
			} else if (take('%')) {
				const auto right = power();
				left = (right && *right != 0.)
					? std::make_optional(std::fmod(*left, *right))
					: std::nullopt;
			} else {
				break;
			}
		}
		return left;
	}

	[[nodiscard]] std::optional<double> expression() {
		auto left = term();
		while (left) {
			if (take('+')) {
				const auto right = term();
				left = right ? std::make_optional(*left + *right) : std::nullopt;
			} else if (take('-')) {
				const auto right = term();
				left = right ? std::make_optional(*left - *right) : std::nullopt;
			} else {
				break;
			}
		}
		return left;
	}

	const QString _text;
	int _position = 0;

};

[[nodiscard]] bool IsTrackingParam(const QString &key) {
	const auto lower = key.toLower();
	if (lower.startsWith(u"utm_"_q)) {
		return true;
	}
	static const auto params = QSet<QString>{
		u"si"_q,
		u"fbclid"_q,
		u"yclid"_q,
		u"igshid"_q,
		u"gclid"_q,
		u"dclid"_q,
		u"msclkid"_q,
		u"mc_cid"_q,
		u"mc_eid"_q,
		u"ref_src"_q,
		u"ref_url"_q,
		u"spm"_q,
		u"_hsenc"_q,
		u"_hsmi"_q,
		u"mkt_tok"_q,
	};
	return params.contains(lower);
}

} // namespace

Config &Config::Instance() {
	static const auto result = new Config();
	return *result;
}

Config::Config()
: _saveTimer([=] { saveNow(); }) {
}

void Config::setWorkingDir(const QString &path) {
	std::scoped_lock lock(ConfigMutex());
	_workingDir = path;
	_path = path + u"tdata/caelestia_features.json"_q;
	_loaded = false;
	_values = QJsonObject();
	load();
}

QString Config::workingDir() const {
	std::scoped_lock lock(ConfigMutex());
	return _workingDir;
}

QString Config::path() const {
	std::scoped_lock lock(ConfigMutex());
	return _path;
}

void Config::load() {
	std::scoped_lock lock(ConfigMutex());
	if (_loaded) {
		return;
	}
	if (_path.isEmpty()) {
		return;
	}
	_loaded = true;
	auto file = QFile(path());
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	const auto document = QJsonDocument::fromJson(file.readAll());
	if (document.isObject()) {
		_values = document.object();
	}
}

QJsonValue Config::valueOf(const QString &key) const {
	return value(key);
}

void Config::setValue(const QString &key, QJsonValue value) {
	set(key, std::move(value));
}

QJsonValue Config::value(const QString &key) const {
	std::scoped_lock lock(ConfigMutex());
	const_cast<Config*>(this)->load();
	const auto i = _values.constFind(key);
	if (i != _values.constEnd()) {
		return *i;
	}
	return Defaults().value(key);
}

void Config::set(const QString &key, QJsonValue value) {
	{
		std::scoped_lock lock(ConfigMutex());
		load();
		const auto def = Defaults().value(key);
		if (!def.isUndefined() && value == def) {
			if (!_values.contains(key)) {
				return;
			}
			_values.remove(key);
		} else if (_values.value(key) == value) {
			return;
		} else {
			_values.insert(key, value);
		}
	}
	_saveTimer.callOnce(kSaveDelay);
	_changes.fire_copy(key);
}

bool Config::boolValue(const QString &key, bool fallback) const {
	const auto v = value(key);
	if (v.isBool()) {
		return v.toBool();
	}
	return fallback;
}

int Config::intValue(const QString &key, int fallback) const {
	const auto v = value(key);
	if (v.isDouble()) {
		return v.toInt();
	}
	return fallback;
}

QString Config::stringValue(const QString &key, const QString &fallback) const {
	const auto v = value(key);
	if (v.isString()) {
		return v.toString();
	}
	return fallback;
}

void Config::setBool(const QString &key, bool value) {
	set(key, value);
}

void Config::setInt(const QString &key, int value) {
	set(key, value);
}

void Config::setString(const QString &key, const QString &value) {
	set(key, value);
}

rpl::producer<bool> Config::boolChanges(
		const QString &key,
		bool fallback) const {
	return rpl::single(
		boolValue(key, fallback)
	) | rpl::then(_changes.events(
	) | rpl::filter([key](const QString &changed) {
		return changed == key;
	}) | rpl::map([=] {
		return boolValue(key, fallback);
	})) | rpl::distinct_until_changed();
}

rpl::producer<int> Config::intChanges(
		const QString &key,
		int fallback) const {
	return rpl::single(
		intValue(key, fallback)
	) | rpl::then(_changes.events(
	) | rpl::filter([key](const QString &changed) {
		return changed == key;
	}) | rpl::map([=] {
		return intValue(key, fallback);
	})) | rpl::distinct_until_changed();
}

rpl::producer<QString> Config::stringChanges(
		const QString &key,
		const QString &fallback) const {
	return rpl::single(
		stringValue(key, fallback)
	) | rpl::then(_changes.events(
	) | rpl::filter([key](const QString &changed) {
		return changed == key;
	}) | rpl::map([=] {
		return stringValue(key, fallback);
	})) | rpl::distinct_until_changed();
}

rpl::producer<QString> Config::changes() const {
	return _changes.events();
}

QByteArray Config::exportJson() const {
	std::scoped_lock lock(ConfigMutex());
	const_cast<Config*>(this)->load();
	return QJsonDocument(_values).toJson(QJsonDocument::Indented);
}

bool Config::importJson(const QByteArray &data) {
	const auto document = QJsonDocument::fromJson(data);
	if (!document.isObject()) {
		return false;
	}
	const auto imported = document.object();
	auto autoUpdateNotified = false;
	{
		std::scoped_lock lock(ConfigMutex());
		load();
	}
	for (auto i = imported.begin(); i != imported.end(); ++i) {
		if (Defaults().contains(i.key())) {
			const auto prev = value(i.key());
			set(i.key(), i.value());
			if (i.key() == u"auto_update"_q && prev != value(i.key())) {
				autoUpdateNotified = true;
			}
		}
	}
	if (!autoUpdateNotified) {
		_changes.fire_copy(u"auto_update"_q);
	}
	return true;
}

void Config::reset() {
	QStringList keys;
	{
		std::scoped_lock lock(ConfigMutex());
		load();
		keys = _values.keys();
	}
	auto autoUpdateNotified = false;
	for (const auto &key : keys) {
		if (Defaults().contains(key)) {
			const auto prev = value(key);
			const auto def = Defaults().value(key);
			set(key, def);
			if (key == u"auto_update"_q && prev != value(key)) {
				autoUpdateNotified = true;
			}
		} else {
			{
				std::scoped_lock lock(ConfigMutex());
				_values.remove(key);
			}
			if (key == u"auto_update"_q) {
				autoUpdateNotified = true;
			}
			_changes.fire_copy(key);
		}
	}
	_saveTimer.callOnce(kSaveDelay);
	if (!autoUpdateNotified) {
		_changes.fire_copy(u"auto_update"_q);
	}
}

void Config::saveNow() {
	_saveTimer.cancel();
	QString filePath;
	QByteArray payload;
	{
		std::scoped_lock lock(ConfigMutex());
		filePath = _path;
		if (filePath.isEmpty()) {
			return;
		}
		payload = QJsonDocument(_values).toJson(QJsonDocument::Indented);
	}
	const auto dirPath = QFileInfo(filePath).absolutePath();
	if (!dirPath.isEmpty()) {
		QDir().mkpath(dirPath);
	}
	auto file = QSaveFile(filePath);
	if (!file.open(QIODevice::WriteOnly)) {
		return;
	}
	file.write(payload);
	file.commit();
}

bool Bool(const QString &key, bool fallback) {
	return Config::Instance().boolValue(key, fallback);
}

int Int(const QString &key, int fallback) {
	return Config::Instance().intValue(key, fallback);
}

QString String(const QString &key, const QString &fallback) {
	return Config::Instance().stringValue(key, fallback);
}

void Set(const QString &key, const QJsonValue &value) {
	Config::Instance().setValue(key, value);
}

bool PeerInCsv(const QString &key, uint64 peerId) {
	return String(key).split(',', Qt::SkipEmptyParts)
		.contains(QString::number(peerId));
}

void SetPeerInCsv(const QString &key, uint64 peerId, bool present) {
	auto list = String(key).split(',', Qt::SkipEmptyParts);
	const auto idStr = QString::number(peerId);
	if (present == list.contains(idStr)) {
		return;
	}
	if (present) {
		list.push_back(idStr);
	} else {
		list.removeAll(idStr);
	}
	Config::Instance().setString(key, list.join(','));
}

const QStringList &GhostKeys() {
	static const auto result = QStringList{
		u"ayu_ghost_read"_q,
		u"ayu_ghost_stories"_q,
		u"ayu_ghost_online"_q,
		u"ayu_ghost_typing"_q,
		u"ayu_ghost_offline"_q,
	};
	return result;
}

void SetGhostAll(bool enabled) {
	for (const auto &key : GhostKeys()) {
		Config::Instance().setBool(key, enabled);
	}
}

bool GhostActive() {
	for (const auto &key : GhostKeys()) {
		if (Bool(key)) {
			return true;
		}
	}
	return false;
}

rpl::producer<bool> GhostActiveValue() {
	auto list = std::vector<rpl::producer<bool>>();
	for (const auto &key : GhostKeys()) {
		list.push_back(Config::Instance().boolChanges(key));
	}
	return rpl::combine(
		std::move(list)
	) | rpl::map([](const std::vector<bool> &values) {
		return std::any_of(values.begin(), values.end(), [](bool v) { return v; });
	}) | rpl::distinct_until_changed();
}

bool GhostForPeer(uint64 peerId) {
	const auto mode = Int(u"ghost_filter_mode"_q, 0);
	if (mode == 1) {
		return PeerInCsv(u"ghost_filter_peers"_q, peerId);
	} else if (mode == 2) {
		return !PeerInCsv(u"ghost_filter_peers"_q, peerId);
	}
	return true;
}

void AllowGhostRead(uint64 peerId) {
	GhostReadAllowed().emplace(peerId);
}

bool ConsumeGhostRead(uint64 peerId) {
	return GhostReadAllowed().erase(peerId) > 0;
}

bool GhostRead() {
	return Bool(u"ayu_ghost_read"_q);
}

bool GhostStories() {
	return Bool(u"ayu_ghost_stories"_q);
}

bool GhostOnline() {
	return Bool(u"ayu_ghost_online"_q);
}

bool GhostTyping() {
	return Bool(u"ayu_ghost_typing"_q);
}

bool GhostOffline() {
	return Bool(u"ayu_ghost_offline"_q);
}

bool GhostReadAfterAction() {
	return GhostRead() && Bool(u"ayu_ghost_read_after"_q);
}

bool SaveDeleted() {
	return Bool(u"ayu_keep_deleted"_q);
}

bool SaveDeletedForPeer(uint64 peerId) {
	if (!SaveDeleted()) {
		return false;
	}
	const auto mode = Int(u"deleted_filter_mode"_q, 0);
	if (mode == 1) {
		return PeerInCsv(u"deleted_filter_peers"_q, peerId);
	} else if (mode == 2) {
		return !PeerInCsv(u"deleted_filter_peers"_q, peerId);
	}
	return true;
}

bool EditHistoryEnabled() {
	return Bool(u"ayu_edit_history"_q);
}

bool KeepLocallyFor(uint64 peerId) {
	return PeerInCsv(u"keep_locally_peers"_q, peerId);
}

void SetKeepLocallyFor(uint64 peerId, bool value) {
	SetPeerInCsv(u"keep_locally_peers"_q, peerId, value);
}

int RecentStickersLimit(int serverLimit) {
	const auto configured = Int(u"recent_stickers_limit"_q, 200);
	if (configured < 0) {
		return std::numeric_limits<int>::max();
	} else if (configured == 0) {
		return serverLimit;
	}
	return std::max(serverLimit, configured);
}

int RecentStickersDisplayLimit(int defaultDisplayLimit) {
	const auto configured = Int(u"recent_stickers_limit"_q, 200);
	if (configured < 0) {
		return std::numeric_limits<int>::max();
	} else if (configured == 0) {
		return defaultDisplayLimit;
	}
	return configured;
}

bool IsRecentStickersExpanded() {
	return Int(u"recent_stickers_limit"_q, 200) != 0;
}

int FavedStickersLimit(int serverLimit) {
	const auto configured = Int(u"faved_stickers_limit"_q, 0);
	if (configured < 0) {
		return std::numeric_limits<int>::max();
	} else if (configured == 0) {
		return serverLimit;
	}
	return std::max(serverLimit, configured);
}

bool IsFavedStickersExpanded() {
	return Int(u"faved_stickers_limit"_q, 0) != 0;
}

PhoneMode SelfPhoneMode() {
	if (Bool(u"streamer_mode"_q)) {
		if (Bool(u"streamer_full"_q)) {
			return PhoneMode::Unknown;
		}
		switch (Int(u"streamer_phone"_q, 0)) {
		case 0: return PhoneMode::Unknown;
		case 1: return PhoneMode::Spoiler;
		default: break;
		}
	}
	if (!Bool(u"hide_phone"_q)) {
		return PhoneMode::Shown;
	}
	return (Int(u"hide_phone_mode"_q) == 1)
		? PhoneMode::Unknown
		: PhoneMode::Spoiler;
}

QString SelfPhoneText(const QString &formatted) {
	if (Streamer::DemoMode()) {
		return Streamer::SelfPhoneText(formatted);
	}
	const auto mode = SelfPhoneMode();
	if (mode == PhoneMode::Shown) {
		return formatted;
	} else if (mode == PhoneMode::Unknown) {
		return Loc(u"Скрытый номер"_q, u"Hidden number"_q);
	}
	auto result = formatted;
	auto digits = 0;
	for (auto &ch : result) {
		if (ch.isDigit() && (++digits > 1)) {
			ch = QChar(0x2022);
		}
	}
	return result;
}

QString FormatWithSeconds(QString format) {
	if (format.contains(u"ss"_q)) {
		return format;
	}
	const auto minutes = format.indexOf(u"mm"_q);
	if (minutes < 0) {
		return format;
	}
	format.insert(minutes + 2, u":ss"_q);
	return format;
}

QString FormatTime(const QTime &time) {
	const auto locale = QLocale();
	if (!Bool(u"time_with_seconds"_q)) {
		return locale.toString(time, QLocale::ShortFormat);
	}
	return locale.toString(
		time,
		FormatWithSeconds(locale.timeFormat(QLocale::ShortFormat)));
}

bool HasZalgo(const QString &text) {
	return Bool(u"filter_zalgo"_q, true) && ZalgoPattern().match(text).hasMatch();
}

QString FilterZalgo(QString text) {
	if (HasZalgo(text)) {
		text.remove(ZalgoPattern());
	}
	return text;
}

void FilterZalgo(TextWithEntities &text) {
	if (!HasZalgo(text.text)) {
		return;
	}
	const auto size = int(text.text.size());
	auto marks = std::vector<bool>(size, false);
	auto matches = ZalgoPattern().globalMatch(text.text);
	while (matches.hasNext()) {
		const auto match = matches.next();
		for (auto i = match.capturedStart(); i != match.capturedEnd(); ++i) {
			marks[i] = true;
		}
	}
	auto shift = std::vector<int>(size + 1, 0);
	auto result = QString();
	result.reserve(size);
	for (auto i = 0; i != size; ++i) {
		shift[i] = int(result.size());
		if (!marks[i]) {
			result.append(text.text[i]);
		}
	}
	shift[size] = int(result.size());
	auto entities = EntitiesInText();
	entities.reserve(text.entities.size());
	for (const auto &entity : text.entities) {
		const auto from = std::clamp(entity.offset(), 0, size);
		const auto till = std::clamp(entity.offset() + entity.length(), from, size);
		const auto length = shift[till] - shift[from];
		if (length > 0) {
			entities.push_back(EntityInText(
				entity.type(),
				shift[from],
				length,
				entity.data()));
		}
	}
	text.text = std::move(result);
	text.entities = std::move(entities);
}

std::optional<QString> InlineMathValue(const QString &text) {
	if (!Bool(u"inline_math"_q, true) || !text.endsWith('=')) {
		return std::nullopt;
	}
	const auto body = text.left(text.size() - 1);
	auto start = body.size();
	while (start > 0) {
		const auto ch = body[start - 1];
		if (ch.isDigit() || ch.isSpace() || QString(u"+-*/^%().,"_q).contains(ch)
			|| ch == QChar(0x00D7) || ch == QChar(0x00F7)) {
			--start;
		} else {
			break;
		}
	}
	const auto expression = body.mid(start).trimmed();
	if (expression.isEmpty()
		|| !std::any_of(expression.begin(), expression.end(), [](QChar ch) {
			return QString(u"+-*/^%"_q).contains(ch)
				|| ch == QChar(0x00D7)
				|| ch == QChar(0x00F7);
		})) {
		return std::nullopt;
	}
	const auto value = MathParser(expression).parse();
	if (!value || !std::isfinite(*value)) {
		return std::nullopt;
	}
	const auto rounded = std::round(*value * 1e9) / 1e9;
	return QString::number(rounded, 'g', 15);
}

std::optional<QString> InlineMathResult(const QString &text) {
	if (!text.endsWith(u"= "_q)) {
		return std::nullopt;
	}
	const auto withEquals = text.left(text.size() - 1);
	if (const auto value = InlineMathValue(withEquals)) {
		return withEquals + *value + ' ';
	}
	return std::nullopt;
}

QString CleanTrackingUrl(const QString &url) {
	if (!Bool(u"url_clean_tracking"_q, true) || url.isEmpty()) {
		return url;
	}
	const auto parsed = QUrl(url);
	if (!parsed.isValid()) {
		return url;
	}
	const auto scheme = parsed.scheme().toLower();
	if (scheme != u"http"_q && scheme != u"https"_q) {
		return url;
	}
	auto query = QUrlQuery(parsed);
	if (query.isEmpty()) {
		return url;
	}
	const auto items = query.queryItems(QUrl::FullyEncoded);
	auto filtered = QList<std::pair<QString, QString>>();
	auto changed = false;
	for (const auto &item : items) {
		if (IsTrackingParam(item.first)) {
			changed = true;
		} else {
			filtered.append(item);
		}
	}
	if (!changed) {
		return url;
	}
	auto clean = parsed;
	if (filtered.isEmpty()) {
		clean.setQuery(QString());
	} else {
		auto newQuery = QUrlQuery();
		newQuery.setQueryItems(filtered);
		clean.setQuery(newQuery);
	}
	return clean.toString(QUrl::FullyEncoded);
}

QString PeerNote(uint64 peerId) {
	const auto raw = String(u"peer_notes_json"_q);
	if (raw.isEmpty()) {
		return {};
	}
	const auto doc = QJsonDocument::fromJson(raw.toUtf8());
	if (!doc.isObject()) {
		return {};
	}
	return doc.object().value(QString::number(peerId)).toString();
}

void SetPeerNote(uint64 peerId, const QString &note) {
	const auto raw = String(u"peer_notes_json"_q);
	auto obj = QJsonObject();
	if (!raw.isEmpty()) {
		const auto doc = QJsonDocument::fromJson(raw.toUtf8());
		if (doc.isObject()) {
			obj = doc.object();
		}
	}
	const auto key = QString::number(peerId);
	if (note.trimmed().isEmpty()) {
		obj.remove(key);
	} else {
		obj.insert(key, note.trimmed());
	}
	Config::Instance().setString(
		u"peer_notes_json"_q,
		QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact)));
}

QJsonObject SnippetsMap() {
	const auto raw = String(u"snippets_json"_q);
	if (raw.isEmpty()) {
		return {};
	}
	const auto doc = QJsonDocument::fromJson(raw.toUtf8());
	return doc.isObject() ? doc.object() : QJsonObject();
}

void SetSnippetsMap(const QJsonObject &map) {
	Config::Instance().setString(
		u"snippets_json"_q,
		QString::fromUtf8(QJsonDocument(map).toJson(QJsonDocument::Compact)));
}

QString ExpandSnippet(const QString &text) {
	if (!Bool(u"snippets_enabled"_q, true)) {
		return text;
	}
	const auto trimmed = text.trimmed();
	if (!trimmed.startsWith('/')) {
		return text;
	}
	const auto map = SnippetsMap();
	const auto key = trimmed.mid(1);
	if (map.contains(key)) {
		return map.value(key).toString();
	}
	return text;
}

void ApplyBehaviorPreset(int preset) {
	Config::Instance().setInt(u"behavior_preset"_q, preset);
	if (preset == 0) {
		SetGhostAll(false);
		Config::Instance().setBool(u"streamer_mode"_q, false);
		Config::Instance().setBool(u"focus_mode"_q, false);
	} else if (preset == 1) {
		SetGhostAll(true);
		Config::Instance().setBool(u"focus_mode"_q, false);
	} else if (preset == 2) {
		Config::Instance().setBool(u"streamer_mode"_q, true);
		Config::Instance().setBool(u"focus_mode"_q, false);
	} else if (preset == 3) {
		Config::Instance().setBool(u"focus_mode"_q, true);
	}
}

bool FocusMode() {
	return Bool(u"focus_mode"_q);
}

namespace {
bool &DecoyState() {
	static bool active = false;
	return active;
}

[[nodiscard]] QString HashPasscode(const QString &passcode) {
	return QString::fromLatin1(QCryptographicHash::hash(
		passcode.toUtf8(),
		QCryptographicHash::Sha256).toHex());
}
} // namespace

bool DecoyModeActive() {
	return DecoyState();
}

void SetDecoyModeActive(bool active) {
	DecoyState() = active;
}

bool VerifyDecoyPasscode(const QString &passcode) {
	const auto expected = String(u"decoy_passcode_hash"_q);
	return !expected.isEmpty() && !passcode.isEmpty()
		&& (HashPasscode(passcode) == expected);
}

void SetDecoyPasscode(const QString &passcode) {
	Config::Instance().setString(
		u"decoy_passcode_hash"_q,
		passcode.isEmpty() ? QString() : HashPasscode(passcode));
}

bool IsDecoyHiddenPeer(uint64 peerId) {
	return PeerInCsv(u"decoy_hidden_peers"_q, peerId);
}

bool RulesMatchesMessage(uint64 peerId, const QString &text) {
	if (PeerInCsv(u"rules_vip_peers"_q, peerId)) {
		return true;
	}
	const auto raw = String(u"rules_keywords"_q);
	if (raw.isEmpty() || text.isEmpty()) {
		return false;
	}
	for (const auto &word : raw.split(',', Qt::SkipEmptyParts)) {
		const auto trimmed = word.trimmed();
		if (!trimmed.isEmpty()
			&& text.contains(trimmed, Qt::CaseInsensitive)) {
			return true;
		}
	}
	return false;
}

bool HideUnreadAll() {
	return Bool(u"hide_unread_all"_q, false);
}

bool HideUnreadLogo() {
	return HideUnreadAll() || Bool(u"hide_unread_logo"_q, true);
}

bool HideUnreadAccounts() {
	return HideUnreadAll() || Bool(u"hide_unread_accounts"_q, false);
}

bool HideUnreadArchive() {
	return HideUnreadAll() || Bool(u"hide_unread_archive"_q, false);
}

bool HideUnreadGroups() {
	return HideUnreadAll() || Bool(u"hide_unread_groups"_q, false);
}

bool HideUnreadChannels() {
	return HideUnreadAll() || Bool(u"hide_unread_channels"_q, false);
}

bool HideUnreadBots() {
	return HideUnreadAll() || Bool(u"hide_unread_bots"_q, false);
}

bool HideUnreadFolders() {
	return HideUnreadAll() || Bool(u"hide_unread_folders"_q, false);
}

bool HideUnreadJumpDown() {
	return HideUnreadAll() || Bool(u"hide_unread_jump_down"_q, false);
}

bool HideUnreadTray() {
	return HideUnreadAll() || Bool(u"hide_unread_tray"_q, false);
}

bool HideUnreadTopBar() {
	return HideUnreadAll() || Bool(u"hide_unread_topbar"_q, false);
}

int UiLanguageMode() {
	const auto mode = Int(u"caelestia_language"_q, 0);
	return (mode >= 0 && mode <= 2) ? mode : 0;
}

bool IsRussianUi() {
	const auto mode = UiLanguageMode();
	if (mode == 1) {
		return true;
	} else if (mode == 2) {
		return false;
	}
	const auto &lang = Lang::GetInstance();
	return lang.id().startsWith(u"ru"_q)
		|| lang.baseId().startsWith(u"ru"_q);
}

QString Loc(const QString &ru, const QString &en) {
	return IsRussianUi() ? ru : en;
}

int PanelEdgeStyle() {
	const auto style = Int(u"panel_edge_style"_q, 0);
	return (style >= 0 && style <= 2) ? style : 0;
}

} // namespace Caelestia
