#pragma once

#include "base/timer.h"

#include <QtCore/QJsonObject>
#include <QtCore/QStringList>
#include <QtCore/QTime>

#include <optional>

struct TextWithEntities;

namespace Caelestia {

class Config final {
public:
	[[nodiscard]] static Config &Instance();

	void setWorkingDir(const QString &path);
	[[nodiscard]] QString workingDir() const;

	[[nodiscard]] bool boolValue(
		const QString &key,
		bool fallback = false) const;
	[[nodiscard]] int intValue(
		const QString &key,
		int fallback = 0) const;
	[[nodiscard]] QString stringValue(
		const QString &key,
		const QString &fallback = {}) const;

	void setBool(const QString &key, bool value);
	void setInt(const QString &key, int value);
	void setString(const QString &key, const QString &value);
	[[nodiscard]] QJsonValue valueOf(const QString &key) const;
	void setValue(const QString &key, QJsonValue value);

	[[nodiscard]] rpl::producer<bool> boolChanges(
		const QString &key,
		bool fallback = false) const;
	[[nodiscard]] rpl::producer<int> intChanges(
		const QString &key,
		int fallback = 0) const;
	[[nodiscard]] rpl::producer<QString> stringChanges(
		const QString &key,
		const QString &fallback = {}) const;
	[[nodiscard]] rpl::producer<QString> changes() const;

	[[nodiscard]] QByteArray exportJson() const;
	bool importJson(const QByteArray &data);
	void reset();
	void saveNow();

private:
	Config();

	[[nodiscard]] QJsonValue value(const QString &key) const;
	void set(const QString &key, QJsonValue value);
	void load();
	[[nodiscard]] QString path() const;

	QString _workingDir;
	QString _path;
	QJsonObject _values;
	rpl::event_stream<QString> _changes;
	base::Timer _saveTimer;
	bool _loaded = false;

};

[[nodiscard]] bool Bool(const QString &key, bool fallback = false);
[[nodiscard]] int Int(const QString &key, int fallback = 0);
[[nodiscard]] QString String(const QString &key, const QString &fallback = {});
void Set(const QString &key, const QJsonValue &value);

[[nodiscard]] bool PeerInCsv(const QString &key, uint64 peerId);
void SetPeerInCsv(const QString &key, uint64 peerId, bool present);

[[nodiscard]] bool KeepLocallyFor(uint64 peerId);
void SetKeepLocallyFor(uint64 peerId, bool value);

[[nodiscard]] const QStringList &GhostKeys();
void SetGhostAll(bool enabled);
[[nodiscard]] bool GhostActive();
[[nodiscard]] rpl::producer<bool> GhostActiveValue();
[[nodiscard]] bool GhostForPeer(uint64 peerId);

void AllowGhostRead(uint64 peerId);
[[nodiscard]] bool ConsumeGhostRead(uint64 peerId);

[[nodiscard]] bool GhostRead();
[[nodiscard]] bool GhostStories();
[[nodiscard]] bool GhostOnline();
[[nodiscard]] bool GhostTyping();
[[nodiscard]] bool GhostOffline();
[[nodiscard]] bool GhostReadAfterAction();

[[nodiscard]] bool SaveDeleted();
[[nodiscard]] bool SaveDeletedForPeer(uint64 peerId);
[[nodiscard]] bool EditHistoryEnabled();

[[nodiscard]] int RecentStickersLimit(int serverLimit);
[[nodiscard]] int RecentStickersDisplayLimit(int defaultDisplayLimit);
[[nodiscard]] bool IsRecentStickersExpanded();
[[nodiscard]] int FavedStickersLimit(int serverLimit);
[[nodiscard]] bool IsFavedStickersExpanded();

enum class PhoneMode {
	Shown,
	Spoiler,
	Unknown,
};

[[nodiscard]] PhoneMode SelfPhoneMode();
[[nodiscard]] QString SelfPhoneText(const QString &formatted);

[[nodiscard]] QString FormatWithSeconds(QString format);
[[nodiscard]] QString FormatTime(const QTime &time);

[[nodiscard]] bool HasZalgo(const QString &text);
[[nodiscard]] QString FilterZalgo(QString text);
void FilterZalgo(TextWithEntities &text);

[[nodiscard]] std::optional<QString> InlineMathValue(const QString &text);
[[nodiscard]] std::optional<QString> InlineMathResult(const QString &text);

[[nodiscard]] QString CleanTrackingUrl(const QString &url);

[[nodiscard]] QString PeerNote(uint64 peerId);
void SetPeerNote(uint64 peerId, const QString &note);

[[nodiscard]] QJsonObject SnippetsMap();
void SetSnippetsMap(const QJsonObject &map);
[[nodiscard]] QString ExpandSnippet(const QString &text);

void ApplyBehaviorPreset(int preset);
[[nodiscard]] bool FocusMode();

[[nodiscard]] bool DecoyModeActive();
void SetDecoyModeActive(bool active);
[[nodiscard]] bool VerifyDecoyPasscode(const QString &passcode);
void SetDecoyPasscode(const QString &passcode);
[[nodiscard]] bool IsDecoyHiddenPeer(uint64 peerId);
[[nodiscard]] bool RulesMatchesMessage(uint64 peerId, const QString &text);

[[nodiscard]] bool HideUnreadAll();
[[nodiscard]] bool HideUnreadLogo();
[[nodiscard]] bool HideUnreadAccounts();
[[nodiscard]] bool HideUnreadArchive();
[[nodiscard]] bool HideUnreadGroups();
[[nodiscard]] bool HideUnreadChannels();
[[nodiscard]] bool HideUnreadBots();
[[nodiscard]] bool HideUnreadFolders();
[[nodiscard]] bool HideUnreadJumpDown();
[[nodiscard]] bool HideUnreadTray();
[[nodiscard]] bool HideUnreadTopBar();

[[nodiscard]] int UiLanguageMode(); // 0 = auto (Telegram), 1 = Russian, 2 = English
[[nodiscard]] bool IsRussianUi();
[[nodiscard]] QString Loc(const QString &ru, const QString &en);
[[nodiscard]] int PanelEdgeStyle(); // 0 = Hyprland shadow, 1 = thin border, 2 = none

} // namespace Caelestia
