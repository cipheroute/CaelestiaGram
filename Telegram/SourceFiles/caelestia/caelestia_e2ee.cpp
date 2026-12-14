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

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

#include <array>
#include <memory>

namespace Caelestia::E2EE {
namespace {

constexpr auto kKeysConfigKey = "e2ee_keys_json";
constexpr auto kPrefixV2 = "🔒cg2:";
constexpr auto kKeyBytes = 32;
constexpr auto kSaltBytes = 16;
constexpr auto kPbkdf2Iterations = 100000;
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

[[nodiscard]] std::array<unsigned char, kKeyBytes> DeriveKeyLegacy(
		const QString &passphrase) {
	const auto utf8 = passphrase.toUtf8();
	auto key = std::array<unsigned char, kKeyBytes>{};
	SHA256(
		reinterpret_cast<const unsigned char*>(utf8.constData()),
		size_t(utf8.size()),
		key.data());
	return key;
}

[[nodiscard]] bool DeriveKeyV2(
		const QString &passphrase,
		const unsigned char *salt,
		int saltLen,
		std::array<unsigned char, kKeyBytes> &key) {
	const auto utf8 = passphrase.toUtf8();
	return PKCS5_PBKDF2_HMAC(
		utf8.constData(),
		int(utf8.size()),
		salt,
		saltLen,
		kPbkdf2Iterations,
		EVP_sha256(),
		kKeyBytes,
		key.data()) == 1;
}

[[nodiscard]] std::optional<QString> DecryptAesGcm(
		const std::array<unsigned char, kKeyBytes> &key,
		const unsigned char *ivPtr,
		const unsigned char *tagPtr,
		const unsigned char *cipherPtr,
		int cipherLen) {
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
	auto salt = std::array<unsigned char, kSaltBytes>{};
	auto iv = std::array<unsigned char, kIvBytes>{};
	if (RAND_bytes(salt.data(), kSaltBytes) != 1
		|| RAND_bytes(iv.data(), kIvBytes) != 1) {
		return std::nullopt;
	}
	auto key = std::array<unsigned char, kKeyBytes>{};
	if (!DeriveKeyV2(passphrase, salt.data(), kSaltBytes, key)) {
		OPENSSL_cleanse(key.data(), key.size());
		return std::nullopt;
	}

	auto ctx = EvpCtxPtr(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
	if (!ctx) {
		OPENSSL_cleanse(key.data(), key.size());
		return std::nullopt;
	}
	if (EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1
		|| EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_IVLEN, kIvBytes, nullptr) != 1
		|| EVP_EncryptInit_ex(ctx.get(), nullptr, nullptr, key.data(), iv.data()) != 1) {
		OPENSSL_cleanse(key.data(), key.size());
		return std::nullopt;
	}
	OPENSSL_cleanse(key.data(), key.size());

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
	packed.reserve(kSaltBytes + kIvBytes + kTagBytes + cipherBytes.size());
	packed.append(reinterpret_cast<const char*>(salt.data()), kSaltBytes);
	packed.append(reinterpret_cast<const char*>(iv.data()), kIvBytes);
	packed.append(reinterpret_cast<const char*>(tag.data()), kTagBytes);
	packed.append(cipherBytes);

	return QString::fromUtf8(kPrefixV2) + QString::fromLatin1(packed.toBase64());
}

std::optional<QString> Decrypt(uint64 peerId, const QString &cipher) {
	const auto prefixV2 = QString::fromUtf8(kPrefixV2);
	const auto prefixV1 = QString::fromUtf8(kPrefix);
	const auto isV2 = cipher.startsWith(prefixV2);
	const auto isV1 = !isV2 && cipher.startsWith(prefixV1);
	if (!isV2 && !isV1) {
		return std::nullopt;
	}
	const auto passphrase = KeyFor(peerId);
	if (passphrase.isEmpty()) {
		return std::nullopt;
	}

	const auto payloadStart = isV2 ? prefixV2.size() : prefixV1.size();
	const auto packed = QByteArray::fromBase64(cipher.mid(payloadStart).toLatin1());
	if (isV2) {
		if (packed.size() < kSaltBytes + kIvBytes + kTagBytes) {
			return std::nullopt;
		}
		const auto *saltPtr = reinterpret_cast<const unsigned char*>(packed.constData());
		const auto *ivPtr = saltPtr + kSaltBytes;
		const auto *tagPtr = ivPtr + kIvBytes;
		const auto *cipherPtr = tagPtr + kTagBytes;
		const auto cipherLen = int(packed.size() - kSaltBytes - kIvBytes - kTagBytes);
		auto key = std::array<unsigned char, kKeyBytes>{};
		if (!DeriveKeyV2(passphrase, saltPtr, kSaltBytes, key)) {
			OPENSSL_cleanse(key.data(), key.size());
			return std::nullopt;
		}
		auto result = DecryptAesGcm(key, ivPtr, tagPtr, cipherPtr, cipherLen);
		OPENSSL_cleanse(key.data(), key.size());
		return result;
	}

	if (packed.size() < kIvBytes + kTagBytes) {
		return std::nullopt;
	}
	const auto *ivPtr = reinterpret_cast<const unsigned char*>(packed.constData());
	const auto *tagPtr = ivPtr + kIvBytes;
	const auto *cipherPtr = tagPtr + kTagBytes;
	const auto cipherLen = int(packed.size() - kIvBytes - kTagBytes);
	auto key = DeriveKeyLegacy(passphrase);
	auto result = DecryptAesGcm(key, ivPtr, tagPtr, cipherPtr, cipherLen);
	OPENSSL_cleanse(key.data(), key.size());
	return result;
}

void ShowKeyBox(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	const auto peerId = peer->id.value;
	const auto peerName = peer->name();
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(
			u"Ключ шифрования (E2EE)"_q,
			u"Encryption key (E2EE)"_q)));
		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(Loc(u"Чат: "_q, u"Chat: "_q) + peerName),
				st::boxLabel),
			st::boxRowPadding);
		const auto field = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				rpl::single(Loc(u"Парольная фраза..."_q, u"Passphrase..."_q)),
				KeyFor(peerId)),
			st::boxRowPadding);
		const auto generateButton = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(Loc(u"Сгенерировать"_q, u"Generate"_q)),
				st::settingsButtonNoIcon),
			QMargins(0, st::boxRowPadding.top(), 0, 0));
		generateButton->setClickedCallback([=] {
			field->setText(GenerateRandomKey());
		});
		box->setFocusCallback([=] {
			field->setFocusFast();
		});
		box->addLeftButton(
			rpl::single(Loc(u"Очистить"_q, u"Clear"_q)),
			[=] {
				SetKey(peerId, QString());
				box->closeBox();
			});
		box->addButton(
			rpl::single(Loc(u"Сохранить"_q, u"Save"_q)),
			[=] {
				SetKey(peerId, field->getLastText().trimmed());
				box->closeBox();
			});
		box->addButton(
			rpl::single(Loc(u"Отмена"_q, u"Cancel"_q)),
			[=] {
				box->closeBox();
			});
	}));
}

} // namespace Caelestia::E2EE
