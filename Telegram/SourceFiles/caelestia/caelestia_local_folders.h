#pragma once

#include "base/basic_types.h"
#include "caelestia/caelestia_config.h"
#include "data/data_types.h"
#include "ui/text/text_entity.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <QtCore/QString>

#include <algorithm>
#include <limits>
#include <mutex>
#include <optional>
#include <vector>

namespace Caelestia {

inline constexpr FilterId kLocalFolderMinId = 10000;
inline constexpr int kLocalFolderChatsLimit = 100000;

[[nodiscard]] inline constexpr bool IsLocalFolderId(FilterId id) noexcept {
	return id >= kLocalFolderMinId;
}

[[nodiscard]] inline FilterId NextLocalFolderId(
		const std::vector<FilterId> &existingIds) {
	auto maxId = kLocalFolderMinId - 1;
	for (const auto id : existingIds) {
		if (IsLocalFolderId(id) && id > maxId) {
			maxId = id;
		}
	}
	if (maxId < std::numeric_limits<FilterId>::max()) {
		return maxId + 1;
	}
	for (auto candidate = kLocalFolderMinId;
		candidate < std::numeric_limits<FilterId>::max();
		++candidate) {
		if (std::find(existingIds.begin(), existingIds.end(), candidate)
				== existingIds.end()) {
			return candidate;
		}
	}
	return kLocalFolderMinId;
}

struct LocalFolderRecord {
	FilterId id = 0;
	QString title;
	EntitiesInText titleEntities;
	bool staticTitle = false;
	QString iconEmoji;
	uint16 flags = 0;
	std::optional<uint8> colorIndex;
	std::vector<uint64> always;
	std::vector<uint64> pinned;
	std::vector<uint64> never;
};

struct LocalFoldersAccountData {
	std::vector<LocalFolderRecord> folders;
	std::vector<FilterId> order;
};

namespace detail {

[[nodiscard]] inline std::mutex &LocalFoldersMutex() {
	static std::mutex mutex;
	return mutex;
}

[[nodiscard]] inline QJsonArray SerializePeerIds(
		const std::vector<uint64> &ids) {
	auto arr = QJsonArray();
	for (const auto id : ids) {
		if (id) {
			arr.push_back(QString::number(quint64(id)));
		}
	}
	return arr;
}

[[nodiscard]] inline std::vector<uint64> DeserializePeerIds(
		const QJsonArray &arr) {
	auto result = std::vector<uint64>();
	result.reserve(arr.size());
	for (const auto &value : arr) {
		if (value.isString()) {
			auto ok = false;
			const auto parsed = value.toString().toULongLong(&ok);
			if (ok && parsed) {
				result.push_back(uint64(parsed));
			}
		} else if (value.isDouble()) {
			const auto num = value.toDouble();
			if (num > 0.) {
				result.push_back(static_cast<uint64>(num));
			}
		}
	}
	return result;
}

[[nodiscard]] inline QJsonObject SerializeLocalFolderRecord(
		const LocalFolderRecord &rec) {
	auto obj = QJsonObject();
	obj.insert(u"id"_q, int(rec.id));
	obj.insert(u"title"_q, rec.title);
	if (!rec.titleEntities.isEmpty()) {
		auto entities = QJsonArray();
		for (const auto &entity : rec.titleEntities) {
			if (entity.type() == EntityType::Invalid) {
				continue;
			}
			auto e = QJsonObject();
			e.insert(u"type"_q, int(entity.type()));
			e.insert(u"offset"_q, entity.offset());
			e.insert(u"length"_q, entity.length());
			if (!entity.data().isEmpty()) {
				e.insert(u"data"_q, entity.data());
			}
			entities.push_back(e);
		}
		if (!entities.isEmpty()) {
			obj.insert(u"titleEntities"_q, entities);
		}
	}
	if (rec.staticTitle) {
		obj.insert(u"staticTitle"_q, true);
	}
	if (!rec.iconEmoji.isEmpty()) {
		obj.insert(u"iconEmoji"_q, rec.iconEmoji);
	}
	obj.insert(u"flags"_q, int(rec.flags));
	if (rec.colorIndex.has_value()) {
		obj.insert(u"colorIndex"_q, int(*rec.colorIndex));
	}
	obj.insert(u"always"_q, SerializePeerIds(rec.always));
	obj.insert(u"pinned"_q, SerializePeerIds(rec.pinned));
	obj.insert(u"never"_q, SerializePeerIds(rec.never));
	return obj;
}

[[nodiscard]] inline std::optional<LocalFolderRecord>
DeserializeLocalFolderRecord(const QJsonObject &obj) {
	const auto id = FilterId(obj.value(u"id"_q).toInt(0));
	if (!IsLocalFolderId(id)) {
		return std::nullopt;
	}
	auto rec = LocalFolderRecord();
	rec.id = id;
	rec.title = obj.value(u"title"_q).toString();
	rec.staticTitle = obj.value(u"staticTitle"_q).toBool(false);
	rec.iconEmoji = obj.value(u"iconEmoji"_q).toString();
	const auto rawFlags = obj.value(u"flags"_q).toInt(0);
	rec.flags = static_cast<uint16>(rawFlags & 0xFFFF);
	if (obj.contains(u"colorIndex"_q)
			&& obj.value(u"colorIndex"_q).isDouble()) {
		const auto color = obj.value(u"colorIndex"_q).toInt(-1);
		if (color >= 0 && color <= 255) {
			rec.colorIndex = static_cast<uint8>(color);
		}
	}
	const auto entities = obj.value(u"titleEntities"_q).toArray();
	for (const auto &val : entities) {
		if (!val.isObject()) {
			continue;
		}
		const auto e = val.toObject();
		const auto typeInt = e.value(u"type"_q).toInt(0);
		if (typeInt <= int(EntityType::Invalid)
				|| typeInt > int(EntityType::FormattedDate)) {
			continue;
		}
		const auto entity = EntityInText(
			static_cast<EntityType>(typeInt),
			e.value(u"offset"_q).toInt(0),
			e.value(u"length"_q).toInt(0),
			e.value(u"data"_q).toString());
		if (entity.validForText(rec.title.size())) {
			rec.titleEntities.push_back(entity);
		}
	}
	rec.always = DeserializePeerIds(obj.value(u"always"_q).toArray());
	rec.pinned = DeserializePeerIds(obj.value(u"pinned"_q).toArray());
	rec.never = DeserializePeerIds(obj.value(u"never"_q).toArray());
	return rec;
}

} // namespace detail

[[nodiscard]] inline QString LocalFoldersPath() {
	auto base = Config::Instance().workingDir();
	if (base.isEmpty()) {
		base = QStandardPaths::writableLocation(
			QStandardPaths::AppDataLocation);
	}
	return QDir(base).filePath(u"caelestia_local_folders.json"_q);
}

[[nodiscard]] inline LocalFoldersAccountData LoadLocalFoldersData(
		uint64 userId) {
	auto result = LocalFoldersAccountData();
	if (!userId) {
		return result;
	}
	std::scoped_lock lock(detail::LocalFoldersMutex());
	const auto path = LocalFoldersPath();
	if (path.isEmpty()) {
		return result;
	}
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return result;
	}
	const auto doc = QJsonDocument::fromJson(file.readAll());
	if (!doc.isObject()) {
		return result;
	}
	const auto accounts = doc.object().value(u"accounts"_q).toObject();
	const auto key = QString::number(quint64(userId));
	const auto accountVal = accounts.value(key);
	if (!accountVal.isObject()) {
		return result;
	}
	const auto accountObj = accountVal.toObject();
	const auto foldersArr = accountObj.value(u"folders"_q).toArray();
	result.folders.reserve(foldersArr.size());
	for (const auto &item : foldersArr) {
		if (!item.isObject()) {
			continue;
		}
		if (auto parsed = detail::DeserializeLocalFolderRecord(
				item.toObject())) {
			result.folders.push_back(std::move(*parsed));
		}
	}
	const auto orderArr = accountObj.value(u"order"_q).toArray();
	result.order.reserve(orderArr.size());
	for (const auto &item : orderArr) {
		if (item.isDouble()) {
			result.order.push_back(FilterId(item.toInt(0)));
		}
	}
	return result;
}

inline void SaveLocalFoldersData(
		uint64 userId,
		const LocalFoldersAccountData &data) {
	if (!userId) {
		return;
	}
	std::scoped_lock lock(detail::LocalFoldersMutex());
	const auto path = LocalFoldersPath();
	if (path.isEmpty()) {
		return;
	}
	auto root = QJsonObject();
	{
		auto in = QFile(path);
		if (in.open(QIODevice::ReadOnly)) {
			const auto doc = QJsonDocument::fromJson(in.readAll());
			if (doc.isObject()) {
				root = doc.object();
			}
		}
	}
	auto accounts = root.value(u"accounts"_q).toObject();
	const auto key = QString::number(quint64(userId));
	if (data.folders.empty()) {
		accounts.remove(key);
	} else {
		auto accountObj = QJsonObject();
		auto foldersArr = QJsonArray();
		for (const auto &rec : data.folders) {
			if (!IsLocalFolderId(rec.id)) {
				continue;
			}
			foldersArr.push_back(detail::SerializeLocalFolderRecord(rec));
		}
		accountObj.insert(u"folders"_q, foldersArr);
		auto orderArr = QJsonArray();
		for (const auto id : data.order) {
			orderArr.push_back(int(id));
		}
		accountObj.insert(u"order"_q, orderArr);
		accounts.insert(key, accountObj);
	}
	root.insert(u"accounts"_q, accounts);

	const auto dirPath = QFileInfo(path).absolutePath();
	if (!dirPath.isEmpty()) {
		QDir().mkpath(dirPath);
	}
	auto out = QSaveFile(path);
	if (!out.open(QIODevice::WriteOnly)) {
		return;
	}
	out.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
	out.commit();
}

} // namespace Caelestia
