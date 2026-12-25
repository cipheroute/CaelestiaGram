#pragma once

#include "caelestia/caelestia_config.h"
#include "mtproto/mtproto_proxy_data.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QString>

#include <optional>

namespace Caelestia::AccountProxy {

inline constexpr auto kConfigKey = "account_proxies_json";

enum class Mode {
	Global,
	Disabled,
	Custom,
};

struct Entry {
	Mode mode = Mode::Global;
	MTP::ProxyData proxy;

	[[nodiscard]] bool operator==(const Entry &other) const {
		if (mode != other.mode) {
			return false;
		}
		return (mode != Mode::Custom) || (proxy == other.proxy);
	}
	[[nodiscard]] bool operator!=(const Entry &other) const {
		return !(*this == other);
	}
};

struct Resolved {
	MTP::ProxyData::Settings settings = MTP::ProxyData::Settings::System;
	MTP::ProxyData proxy;
	bool overridden = false;
};

[[nodiscard]] inline QString KeyForUserId(uint64 userId) {
	return QString::number(userId);
}

[[nodiscard]] inline QString KeyForSlot(int slotIndex) {
	return u"slot:"_q + QString::number(slotIndex);
}

[[nodiscard]] inline QString KeyForAccount(uint64 userId, int slotIndex) {
	return userId ? KeyForUserId(userId) : KeyForSlot(slotIndex);
}

[[nodiscard]] inline QString ModeToString(Mode mode) {
	switch (mode) {
	case Mode::Disabled: return u"disabled"_q;
	case Mode::Custom: return u"custom"_q;
	case Mode::Global: break;
	}
	return u"global"_q;
}

[[nodiscard]] inline Mode ModeFromString(const QString &value) {
	const auto lowered = value.trimmed().toLower();
	if (lowered == u"disabled"_q || lowered == u"direct"_q) {
		return Mode::Disabled;
	} else if (lowered == u"custom"_q) {
		return Mode::Custom;
	}
	return Mode::Global;
}

[[nodiscard]] inline QString TypeToString(MTP::ProxyData::Type type) {
	switch (type) {
	case MTP::ProxyData::Type::Socks5: return u"socks5"_q;
	case MTP::ProxyData::Type::Http: return u"http"_q;
	case MTP::ProxyData::Type::Mtproto: return u"mtproto"_q;
	case MTP::ProxyData::Type::Web: return u"web"_q;
	case MTP::ProxyData::Type::None: break;
	}
	return {};
}

[[nodiscard]] inline MTP::ProxyData::Type TypeFromString(
		const QString &value) {
	const auto lowered = value.trimmed().toLower();
	if (lowered == u"socks5"_q) {
		return MTP::ProxyData::Type::Socks5;
	} else if (lowered == u"http"_q) {
		return MTP::ProxyData::Type::Http;
	} else if (lowered == u"mtproto"_q) {
		return MTP::ProxyData::Type::Mtproto;
	} else if (lowered == u"web"_q) {
		return MTP::ProxyData::Type::Web;
	}
	return MTP::ProxyData::Type::None;
}

[[nodiscard]] inline QJsonObject EntryToJson(const Entry &entry) {
	auto obj = QJsonObject();
	obj.insert(u"mode"_q, ModeToString(entry.mode));
	if (entry.mode == Mode::Custom && entry.proxy.valid()) {
		obj.insert(u"type"_q, TypeToString(entry.proxy.type));
		obj.insert(u"host"_q, entry.proxy.host);
		obj.insert(u"port"_q, int(entry.proxy.port));
		if (!entry.proxy.user.isEmpty()) {
			obj.insert(u"user"_q, entry.proxy.user);
		}
		if (!entry.proxy.password.isEmpty()) {
			obj.insert(u"password"_q, entry.proxy.password);
		}
	}
	return obj;
}

[[nodiscard]] inline Entry EntryFromJson(const QJsonObject &obj) {
	auto entry = Entry();
	entry.mode = ModeFromString(obj.value(u"mode"_q).toString());
	if (entry.mode != Mode::Custom) {
		return entry;
	}
	entry.proxy.type = TypeFromString(obj.value(u"type"_q).toString());
	entry.proxy.host = obj.value(u"host"_q).toString().trimmed();
	const auto portVal = obj.value(u"port"_q).toInt(0);
	entry.proxy.port = (portVal > 0 && portVal <= 65535)
		? uint32(portVal)
		: uint32(0);
	entry.proxy.user = obj.value(u"user"_q).toString();
	entry.proxy.password = obj.value(u"password"_q).toString();
	if (!entry.proxy.valid()) {
		entry.mode = Mode::Global;
		entry.proxy = MTP::ProxyData();
	}
	return entry;
}

[[nodiscard]] inline QJsonObject ParseMap(const QString &json) {
	if (json.trimmed().isEmpty()) {
		return {};
	}
	const auto doc = QJsonDocument::fromJson(json.toUtf8());
	return doc.isObject() ? doc.object() : QJsonObject();
}

[[nodiscard]] inline QString SerializeMap(const QJsonObject &map) {
	if (map.isEmpty()) {
		return {};
	}
	return QString::fromUtf8(
		QJsonDocument(map).toJson(QJsonDocument::Compact));
}

[[nodiscard]] inline Entry LoadFromJson(
		const QString &json,
		uint64 userId,
		int slotIndex) {
	const auto map = ParseMap(json);
	if (userId != 0) {
		const auto userKey = KeyForUserId(userId);
		const auto it = map.constFind(userKey);
		if (it != map.constEnd() && it->isObject()) {
			return EntryFromJson(it->toObject());
		}
	}
	const auto slotKey = KeyForSlot(slotIndex);
	const auto it = map.constFind(slotKey);
	if (it != map.constEnd() && it->isObject()) {
		return EntryFromJson(it->toObject());
	}
	return {};
}

[[nodiscard]] inline QString SaveToJson(
		const QString &json,
		uint64 userId,
		int slotIndex,
		const Entry &entry) {
	auto map = ParseMap(json);
	const auto primaryKey = KeyForAccount(userId, slotIndex);
	if (userId != 0) {
		map.remove(KeyForSlot(slotIndex));
	}
	const auto validCustom = (entry.mode == Mode::Custom)
		&& entry.proxy.valid();
	if (entry.mode == Mode::Global
		|| (entry.mode == Mode::Custom && !validCustom)) {
		map.remove(primaryKey);
	} else {
		map.insert(primaryKey, EntryToJson(entry));
	}
	return SerializeMap(map);
}

[[nodiscard]] inline Entry Load(uint64 userId, int slotIndex) {
	return LoadFromJson(
		Caelestia::String(QString::fromLatin1(kConfigKey)),
		userId,
		slotIndex);
}

inline void Save(uint64 userId, int slotIndex, const Entry &entry) {
	const auto key = QString::fromLatin1(kConfigKey);
	const auto updated = SaveToJson(
		Caelestia::String(key),
		userId,
		slotIndex,
		entry);
	Caelestia::Set(key, updated);
}

inline void Clear(uint64 userId, int slotIndex) {
	Save(userId, slotIndex, Entry{ Mode::Global, {} });
}

inline void MigrateSlotToUserId(int slotIndex, uint64 userId) {
	if (userId == 0) {
		return;
	}
	const auto key = QString::fromLatin1(kConfigKey);
	auto map = ParseMap(Caelestia::String(key));
	const auto slotKey = KeyForSlot(slotIndex);
	const auto it = map.constFind(slotKey);
	if (it == map.constEnd()) {
		return;
	}
	const auto userKey = KeyForUserId(userId);
	if (!map.contains(userKey) && it->isObject()) {
		map.insert(userKey, it->toObject());
	}
	map.remove(slotKey);
	Caelestia::Set(key, SerializeMap(map));
}

[[nodiscard]] inline std::optional<MTP::ProxyData::Settings> OverrideSettings(
		const Entry &entry) {
	if (entry.mode == Mode::Custom && entry.proxy.valid()) {
		return MTP::ProxyData::Settings::Enabled;
	} else if (entry.mode == Mode::Disabled) {
		return MTP::ProxyData::Settings::Disabled;
	}
	return std::nullopt;
}

[[nodiscard]] inline Resolved Resolve(
		const Entry &entry,
		MTP::ProxyData::Settings globalSettings,
		const MTP::ProxyData &globalProxy) {
	if (entry.mode == Mode::Custom && entry.proxy.valid()) {
		return {
			.settings = MTP::ProxyData::Settings::Enabled,
			.proxy = entry.proxy,
			.overridden = true,
		};
	} else if (entry.mode == Mode::Disabled) {
		return {
			.settings = MTP::ProxyData::Settings::Disabled,
			.proxy = MTP::ProxyData(),
			.overridden = true,
		};
	}
	return {
		.settings = globalSettings,
		.proxy = (globalSettings == MTP::ProxyData::Settings::Enabled)
			? globalProxy
			: MTP::ProxyData(),
		.overridden = false,
	};
}

[[nodiscard]] inline QString ProxySummary(const MTP::ProxyData &proxy) {
	if (!proxy.valid()) {
		return {};
	}
	const auto typeName = [&] {
		switch (proxy.type) {
		case MTP::ProxyData::Type::Socks5: return u"SOCKS5"_q;
		case MTP::ProxyData::Type::Http: return u"HTTP"_q;
		case MTP::ProxyData::Type::Mtproto: return u"MTProto"_q;
		case MTP::ProxyData::Type::Web: return u"Web"_q;
		case MTP::ProxyData::Type::None: break;
		}
		return QString();
	}();
	if (proxy.type == MTP::ProxyData::Type::Web) {
		return u"%1 %2"_q.arg(typeName, proxy.webAddress());
	}
	return u"%1 %2:%3"_q.arg(typeName, proxy.host).arg(proxy.port);
}

[[nodiscard]] inline QString EntryShortLabel(const Entry &entry) {
	if (entry.mode == Mode::Disabled) {
		return Caelestia::IsRussianUi()
			? u"Напрямую"_q
			: u"Direct"_q;
	} else if (entry.mode == Mode::Custom && entry.proxy.valid()) {
		return ProxySummary(entry.proxy);
	}
	return Caelestia::IsRussianUi()
		? u"Как глобальный"_q
		: u"Follow global"_q;
}

} // namespace Caelestia::AccountProxy
