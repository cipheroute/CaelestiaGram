#include "caelestia/caelestia_e2ee.h"

#include "caelestia/caelestia_config.h"
#include "data/data_peer.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"

#include <QtCore/QByteArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

#include <array>
#include <memory>

namespace Caelestia::E2EE {
namespace {

constexpr auto kKeysConfigKey = "e2ee_keys_json";
constexpr auto kKeyBytes = 32;
constexpr auto kIvBytes = 12;
constexpr auto kTagBytes = 16;
constexpr auto kRandomPassphraseBytes = 24;

using EvpCtxPtr = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;

[[nodiscard]] QJsonObject LoadKeysMap() {
	const auto raw = Caelestia::String(QString::fromLatin1(kKeysConfigKey));
	if (raw.isEmpty()) {
		return {};
	}
	const auto doc = QJsonDocument::fromJson(raw.toUtf8());
	return doc.isObject() ? doc.object() : QJsonObject();
}

void SaveKeysMap(const QJsonObject &obj) {
	if (obj.isEmpty()) {
		Caelestia::Set(QString::fromLatin1(kKeysConfigKey), QString());
		return;
	}
	Caelestia::Set(
		QString::fromLatin1(kKeysConfigKey),
		QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact)));
}

[[nodiscard]] std::array<unsigned char, kKeyBytes> DeriveKey(
		const QString &passphrase) {
	const auto utf8 = passphrase.toUtf8();
	auto key = std::array<unsigned char, kKeyBytes>{};
	SHA256(
		reinterpret_cast<const unsigned char*>(utf8.constData()),
		size_t(utf8.size()),
		key.data());
	return key;
}

} // namespace

bool HasKey(uint64 peerId) {
	return !KeyFor(peerId).isEmpty();
}

QString KeyFor(uint64 peerId) {
	return LoadKeysMap().value(QString::number(peerId)).toString();
}

void SetKey(uint64 peerId, const QString &passphrase) {
	auto map = LoadKeysMap();
	const auto key = QString::number(peerId);
	if (passphrase.isEmpty()) {
		map.remove(key);
	} else {
		map.insert(key, passphrase);
	}
	SaveKeysMap(map);
}

QString GenerateRandomKey() {
	auto buf = std::array<unsigned char, kRandomPassphraseBytes>{};
	if (RAND_bytes(buf.data(), int(buf.size())) != 1) {
		return {};
	}
	return QString::fromLatin1(
		QByteArray(
			reinterpret_cast<const char*>(buf.data()),
			int(buf.size())).toBase64(
				QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

std::optional<QString> Encrypt(uint64 peerId, const QString &plain) {
	const auto passphrase = KeyFor(peerId);
	if (passphrase.isEmpty()) {
		return std::nullopt;
	}
	const auto key = DeriveKey(passphrase);
	auto iv = std::array<unsigned char, kIvBytes>{};
	if (RAND_bytes(iv.data(), kIvBytes) != 1) {
		return std::nullopt;
	}

	auto ctx = EvpCtxPtr(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
	if (!ctx) {
		return std::nullopt;
	}
	if (EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1
		|| EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_IVLEN, kIvBytes, nullptr) != 1
		|| EVP_EncryptInit_ex(ctx.get(), nullptr, nullptr, key.data(), iv.data()) != 1) {
		return std::nullopt;
	}

	const auto plainBytes = plain.toUtf8();
	auto cipherBytes = QByteArray(plainBytes.size() + EVP_MAX_BLOCK_LENGTH, Qt::Uninitialized);
	auto outLen = 0;
	if (!plainBytes.isEmpty()) {
		if (EVP_EncryptUpdate(
				ctx.get(),
				reinterpret_cast<unsigned char*>(cipherBytes.data()),
				&outLen,
				reinterpret_cast<const unsigned char*>(plainBytes.constData()),
				plainBytes.size()) != 1) {
			return std::nullopt;
		}
	}
	auto finalLen = 0;
	if (EVP_EncryptFinal_ex(
			ctx.get(),
			reinterpret_cast<unsigned char*>(cipherBytes.data()) + outLen,
			&finalLen) != 1) {
		return std::nullopt;
	}
	cipherBytes.resize(outLen + finalLen);

	auto tag = std::array<unsigned char, kTagBytes>{};
	if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, kTagBytes, tag.data()) != 1) {
		return std::nullopt;
	}

	auto packed = QByteArray();
	packed.reserve(kIvBytes + kTagBytes + cipherBytes.size());
	packed.append(reinterpret_cast<const char*>(iv.data()), kIvBytes);
	packed.append(reinterpret_cast<const char*>(tag.data()), kTagBytes);
	packed.append(cipherBytes);

	return QString::fromUtf8(kPrefix) + QString::fromLatin1(packed.toBase64());
}

std::optional<QString> Decrypt(uint64 peerId, const QString &cipher) {
	const auto prefix = QString::fromUtf8(kPrefix);
	if (!cipher.startsWith(prefix)) {
		return std::nullopt;
	}
	const auto passphrase = KeyFor(peerId);
	if (passphrase.isEmpty()) {
		return std::nullopt;
	}

	const auto packed = QByteArray::fromBase64(cipher.mid(prefix.size()).toLatin1());
	if (packed.size() < kIvBytes + kTagBytes) {
		return std::nullopt;
	}

	const auto *ivPtr = reinterpret_cast<const unsigned char*>(packed.constData());
	const auto *tagPtr = ivPtr + kIvBytes;
	const auto *cipherPtr = tagPtr + kTagBytes;
	const auto cipherLen = packed.size() - kIvBytes - kTagBytes;
	const auto key = DeriveKey(passphrase);

	auto ctx = EvpCtxPtr(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
	if (!ctx) {
		return std::nullopt;
	}
	if (EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1
		|| EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_IVLEN, kIvBytes, nullptr) != 1
		|| EVP_DecryptInit_ex(ctx.get(), nullptr, nullptr, key.data(), ivPtr) != 1) {
		return std::nullopt;
	}

	auto plainBytes = QByteArray(cipherLen, Qt::Uninitialized);
	auto outLen = 0;
	if (cipherLen > 0) {
		if (EVP_DecryptUpdate(
				ctx.get(),
				reinterpret_cast<unsigned char*>(plainBytes.data()),
				&outLen,
				cipherPtr,
				cipherLen) != 1) {
			return std::nullopt;
		}
	}
	if (EVP_CIPHER_CTX_ctrl(
			ctx.get(),
			EVP_CTRL_GCM_SET_TAG,
			kTagBytes,
			const_cast<unsigned char*>(tagPtr)) != 1) {
		return std::nullopt;
	}
	auto finalLen = 0;
	if (EVP_DecryptFinal_ex(
			ctx.get(),
			reinterpret_cast<unsigned char*>(plainBytes.data()) + outLen,
			&finalLen) <= 0) {
		return std::nullopt;
	}
	plainBytes.resize(outLen + finalLen);

	return QString::fromUtf8(plainBytes);
}

void ShowKeyBox(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	const auto peerId = peer->id.value;
	const auto peerName = peer->name();
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Ключ шифрования (E2EE)"_q));
		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(u"Чат: "_q + peerName),
				st::boxLabel),
			st::boxRowPadding);
		const auto field = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				rpl::single(u"Парольная фраза..."_q),
				KeyFor(peerId)),
			st::boxRowPadding);
		const auto generateButton = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(u"Сгенерировать"_q),
				st::settingsButtonNoIcon),
			QMargins(0, st::boxRowPadding.top(), 0, 0));
		generateButton->setClickedCallback([=] {
			field->setText(GenerateRandomKey());
		});
		box->setFocusCallback([=] {
			field->setFocusFast();
		});
		box->addLeftButton(rpl::single(u"Очистить"_q), [=] {
			SetKey(peerId, QString());
			box->closeBox();
		});
		box->addButton(rpl::single(u"Сохранить"_q), [=] {
			SetKey(peerId, field->getLastText().trimmed());
			box->closeBox();
		});
		box->addButton(rpl::single(u"Отмена"_q), [=] {
			box->closeBox();
		});
	}));
}

} // namespace Caelestia::E2EE
