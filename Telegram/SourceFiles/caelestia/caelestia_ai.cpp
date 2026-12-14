#include "caelestia/caelestia_ai.h"

#include "caelestia/caelestia_config.h"
#include "data/data_peer.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "lang/lang_keys.h"
#include "ui/layers/generic_box.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QPointer>
#include <QtCore/QUrl>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <algorithm>
#include <memory>
#include <vector>

namespace Caelestia::AI {
namespace {

constexpr auto kDefaultEndpoint = "http://127.0.0.1:11434/v1/chat/completions";
constexpr auto kDefaultModel = "llama3.2";
constexpr auto kDigestMaxMessages = 80;
constexpr auto kDigestMaxItemChars = 600;
constexpr auto kRequestTimeoutMs = 60000;

[[nodiscard]] QString ExtractReplyText(const QByteArray &data) {
	const auto doc = QJsonDocument::fromJson(data);
	if (!doc.isObject()) {
		return {};
	}
	const auto obj = doc.object();
	const auto choices = obj.value(u"choices"_q).toArray();
	if (!choices.isEmpty()) {
		const auto first = choices.first().toObject();
		const auto message = first.value(u"message"_q).toObject();
		const auto content = message.value(u"content"_q).toString().trimmed();
		if (!content.isEmpty()) {
			return content;
		}
		const auto text = first.value(u"text"_q).toString().trimmed();
		if (!text.isEmpty()) {
			return text;
		}
	}
	const auto ollamaMsg = obj.value(u"message"_q).toObject();
	if (const auto content = ollamaMsg.value(u"content"_q).toString().trimmed();
		!content.isEmpty()) {
		return content;
	}
	if (const auto response = obj.value(u"response"_q).toString().trimmed();
		!response.isEmpty()) {
		return response;
	}
	return {};
}

[[nodiscard]] QString ExtractErrorText(
		const QByteArray &data,
		const QString &fallback) {
	const auto doc = QJsonDocument::fromJson(data);
	if (doc.isObject()) {
		const auto err = doc.object().value(u"error"_q);
		if (err.isObject()) {
			const auto msg = err.toObject().value(u"message"_q).toString().trimmed();
			if (!msg.isEmpty()) {
				return msg;
			}
		} else if (err.isString()) {
			const auto msg = err.toString().trimmed();
			if (!msg.isEmpty()) {
				return msg;
			}
		}
	}
	return fallback;
}

QNetworkReply *PostChatCompletion(
		not_null<QNetworkAccessManager*> manager,
		const QString &systemPrompt,
		const QString &userPrompt,
		Fn<void(QString result, QString error)> done) {
	auto endpoint = Caelestia::String(
		u"ai_endpoint"_q,
		QString::fromLatin1(kDefaultEndpoint)).trimmed();
	if (endpoint.isEmpty()) {
		endpoint = QString::fromLatin1(kDefaultEndpoint);
	}
	const auto url = QUrl(endpoint);
	if (!url.isValid()) {
		done(
			{},
			Loc(
				u"Некорректный адрес AI-сервера (ai_endpoint)."_q,
				u"Invalid AI server URL (ai_endpoint)."_q));
		return nullptr;
	}

	auto model = Caelestia::String(
		u"ai_model"_q,
		QString::fromLatin1(kDefaultModel)).trimmed();
	if (model.isEmpty()) {
		model = QString::fromLatin1(kDefaultModel);
	}

	QJsonArray messages;
	if (!systemPrompt.isEmpty()) {
		QJsonObject sys;
		sys[u"role"_q] = u"system"_q;
		sys[u"content"_q] = systemPrompt;
		messages.append(sys);
	}
	QJsonObject user;
	user[u"role"_q] = u"user"_q;
	user[u"content"_q] = userPrompt;
	messages.append(user);

	QJsonObject payload;
	payload[u"model"_q] = model;
	payload[u"messages"_q] = messages;
	payload[u"stream"_q] = false;

	QNetworkRequest request(url);
	request.setHeader(
		QNetworkRequest::ContentTypeHeader,
		u"application/json"_q);
	request.setTransferTimeout(kRequestTimeoutMs);

	const auto apiKey = Caelestia::String(u"ai_api_key"_q).trimmed();
	if (!apiKey.isEmpty()) {
		request.setRawHeader(
			"Authorization",
			"Bearer " + apiKey.toUtf8());
	}

	const auto body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
	const auto reply = manager->post(request, body);
	QObject::connect(
		reply,
		&QNetworkReply::finished,
		manager,
		[reply, done = std::move(done)]() {
			reply->deleteLater();
			if (reply->error() == QNetworkReply::OperationCanceledError) {
				return;
			}
			const auto raw = reply->readAll();
			if (reply->error() != QNetworkReply::NoError) {
				done(
					{},
					ExtractErrorText(raw, reply->errorString()));
				return;
			}
			const auto text = ExtractReplyText(raw);
			if (text.isEmpty()) {
				done(
					{},
					ExtractErrorText(
						raw,
						Loc(
							u"Пустой ответ от AI-сервера."_q,
							u"Empty response from AI server."_q)));
				return;
			}
			done(text, {});
		});
	return reply;
}

[[nodiscard]] QString CollectRecentMessagesText(not_null<History*> history) {
	std::vector<QString> lines;
	lines.reserve(kDigestMaxMessages);

	for (auto bi = history->blocks.rbegin();
		bi != history->blocks.rend() && int(lines.size()) < kDigestMaxMessages;
		++bi) {
		const auto &msgs = (*bi)->messages;
		for (auto mi = msgs.rbegin();
			mi != msgs.rend() && int(lines.size()) < kDigestMaxMessages;
			++mi) {
			const auto item = (*mi)->data();
			if (!item->isRegular()) {
				continue;
			}
			auto text = item->originalText().text.simplified();
			if (text.isEmpty()) {
				continue;
			}
			if (text.size() > kDigestMaxItemChars) {
				text = text.left(kDigestMaxItemChars - 3) + u"..."_q;
			}
			const auto sender = item->from()
				? item->from()->name()
				: (history->peer
					? history->peer->name()
					: Loc(u"Участник"_q, u"Member"_q));
			lines.push_back(sender + u": "_q + text);
		}
	}

	std::reverse(lines.begin(), lines.end());
	QString combined;
	for (const auto &line : lines) {
		if (!combined.isEmpty()) {
			combined.append(u'\n');
		}
		combined.append(line);
	}
	return combined;
}

} // namespace

void ShowChatDigestBox(
		not_null<Window::SessionController*> controller,
		not_null<History*> history) {
	const auto messagesText = CollectRecentMessagesText(history);
	if (messagesText.isEmpty()) {
		controller->showToast(Loc(
			u"Нет загруженных текстовых сообщений для анализа."_q,
			u"No loaded text messages to analyze."_q));
		return;
	}

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(
			u"Дайджест чата (AI)"_q,
			u"Chat digest (AI)"_q)));
		box->setWidth(st::boxWideWidth);

		const auto label = box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(Loc(
					u"Анализ переписки..."_q,
					u"Analyzing chat history..."_q)),
				st::boxLabel),
			st::boxRowPadding);
		label->setSelectable(true);

		const auto resultText = std::make_shared<QString>();
		box->addLeftButton(
			rpl::single(Loc(u"Копировать"_q, u"Copy"_q)),
			[=] {
				if (!resultText->isEmpty()) {
					QGuiApplication::clipboard()->setText(*resultText);
				}
			});
		box->addButton(
			rpl::single(Loc(u"Закрыть"_q, u"Close"_q)),
			[=] { box->closeBox(); });

		const auto manager = new QNetworkAccessManager(box.get());
		const auto weakBox = base::make_weak(box);
		const auto weakLabel = base::make_weak(label);

		const auto systemPrompt = Loc(
			u"Ты — полезный ассистент. Составь краткий дайджест переписки на русском языке в виде маркированного списка: основные темы, ссылки и задачи, важные упоминания. Без лишних вступлений."_q,
			u"You are a helpful assistant. Write a concise chat digest in English as a bulleted list: main topics, links and tasks, important mentions. No extra intro."_q);
		const auto userPrompt = Loc(
			u"Сообщения из чата:\n\n"_q,
			u"Chat messages:\n\n"_q) + messagesText;

		PostChatCompletion(
			manager,
			systemPrompt,
			userPrompt,
			[=](QString reply, QString error) {
				if (!weakBox || !weakLabel) {
					return;
				}
				if (!error.isEmpty()) {
					weakLabel->setText(
						Loc(u"Ошибка: "_q, u"Error: "_q) + error);
					return;
				}
				*resultText = reply;
				weakLabel->setText(reply);
			});
	}));
}

void ShowRewriteBox(
		not_null<Window::SessionController*> controller,
		QString originalText,
		Fn<void(QString)> apply) {
	if (originalText.trimmed().isEmpty()) {
		controller->showToast(Loc(
			u"Сначала введите текст."_q,
			u"Enter some text first."_q));
		return;
	}

	controller->show(Box([
		originalText = std::move(originalText),
		apply = std::move(apply)
	](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(
			u"Улучшить текст (AI)"_q,
			u"Improve text (AI)"_q)));
		box->setWidth(st::boxWideWidth);

		const auto manager = new QNetworkAccessManager(box.get());
		const auto activeReply = std::make_shared<QPointer<QNetworkReply>>();
		const auto resultText = std::make_shared<QString>();

		struct ToneOption {
			QString title;
			QString instruction;
		};
		const std::vector<ToneOption> tones = {
			{
				Loc(u"Исправить опечатки"_q, u"Fix typos"_q),
				Loc(
					u"Исправь орфографические, грамматические и пунктуационные ошибки. Сохрани смысл, стиль и язык оригинала. Верни только исправленный текст без комментариев."_q,
					u"Fix spelling, grammar, and punctuation errors. Preserve the original meaning, style, and language. Return only the corrected text without commentary."_q),
			},
			{
				Loc(u"Сделать короче"_q, u"Make shorter"_q),
				Loc(
					u"Сократи текст, оставив только главную мысль. Сохрани язык оригинала. Верни только итоговый текст без комментариев."_q,
					u"Shorten the text, keeping only the main point. Preserve the original language. Return only the final text without commentary."_q),
			},
			{
				Loc(u"Деловой стиль"_q, u"Professional tone"_q),
				Loc(
					u"Перепиши текст в вежливом деловом стиле. Сохрани смысл и язык оригинала. Верни только итоговый текст без комментариев."_q,
					u"Rewrite the text in a polite professional tone. Preserve the original meaning and language. Return only the final text without commentary."_q),
			},
			{
				Loc(u"Дружелюбнее"_q, u"Friendlier tone"_q),
				Loc(
					u"Перепиши текст в более тёплом и дружелюбном тоне. Сохрани смысл и язык оригинала. Верни только итоговый текст без комментариев."_q,
					u"Rewrite the text in a warmer and friendlier tone. Preserve the original meaning and language. Return only the final text without commentary."_q),
			},
		};

		const auto previewLabelPtr = std::make_shared<QPointer<Ui::FlatLabel>>();
		const auto weakBox = base::make_weak(box);

		for (const auto &tone : tones) {
			const auto button = box->addRow(
				object_ptr<Ui::SettingsButton>(
					box,
					rpl::single(tone.title),
					st::settingsButtonNoIcon),
				QMargins());
			button->setClickedCallback([=, instruction = tone.instruction] {
				if (!weakBox) {
					return;
				}
				if (*activeReply) {
					(*activeReply)->abort();
					*activeReply = nullptr;
				}
				*resultText = QString();
				if (const auto label = previewLabelPtr->data()) {
					label->setText(Loc(u"Генерация..."_q, u"Generating..."_q));
				}
				*activeReply = PostChatCompletion(
					manager,
					instruction,
					originalText,
					[=](QString reply, QString error) {
						const auto label = previewLabelPtr->data();
						if (!weakBox || !label) {
							return;
						}
						*activeReply = nullptr;
						if (!error.isEmpty()) {
							label->setText(
								Loc(u"Ошибка: "_q, u"Error: "_q) + error);
							return;
						}
						*resultText = reply;
						label->setText(reply);
					});
			});
		}

		Ui::AddSkip(box->verticalLayout());
		Ui::AddDivider(box->verticalLayout());
		Ui::AddSkip(box->verticalLayout());

		const auto previewLabel = box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(originalText),
				st::boxLabel),
			st::boxRowPadding);
		previewLabel->setSelectable(true);
		*previewLabelPtr = previewLabel;

		box->addButton(
			rpl::single(Loc(u"Применить"_q, u"Apply"_q)),
			[=] {
				if (!resultText->isEmpty() && apply) {
					apply(*resultText);
					box->closeBox();
				}
			});
		box->addButton(
			rpl::single(Loc(u"Отмена"_q, u"Cancel"_q)),
			[=] { box->closeBox(); });
	}));
}

} // namespace Caelestia::AI
