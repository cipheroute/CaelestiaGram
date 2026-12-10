#include "caelestia/caelestia_innovations.h"

#include "base/flat_set.h"
#include "base/unixtime.h"
#include "caelestia/caelestia_config.h"
#include "calls/calls_instance.h"
#include "core/application.h"
#include "core/click_handler_types.h"
#include "data/data_channel.h"
#include "data/data_document.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_indexed_list.h"
#include "dialogs/dialogs_main_list.h"
#include "dialogs/dialogs_row.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "mainwidget.h"
#include "media/audio/media_audio.h"
#include "media/player/media_player_instance.h"
#include "settings/settings_common.h"
#include "ui/layers/generic_box.h"
#include "ui/text/text_entity.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_separate_id.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLocale>
#include <QtCore/QProcess>
#include <QtCore/QProcessEnvironment>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <QtCore/QUrl>
#include <QtCore/QUuid>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include <QtGui/QImage>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

namespace Caelestia {
namespace {

constexpr auto kMaxSearchResults = 50;
constexpr auto kMaxDiffLines = 350;
constexpr auto kFfmpegTimeoutMs = 20000;

struct DuckingState {
	bool voiceOrRoundActive = false;
	bool callActive = false;
	bool ducked = false;
	std::unordered_map<QString, int> savedVolumes;
};

[[nodiscard]] bool IsExcludedFromDucking(
		const QString &block,
		const QString &selfPid) {
	const auto pidMarker1 = u"application.process.id = \""_q
		+ selfPid
		+ u"\""_q;
	const auto pidMarker2 = u"pipewire.sec.pid = \""_q
		+ selfPid
		+ u"\""_q;
	if (block.contains(pidMarker1)
		|| block.contains(pidMarker2)
		|| block.contains(u"caelestia-gram"_q, Qt::CaseInsensitive)
		|| block.contains(u"caelestiagram"_q, Qt::CaseInsensitive)
		|| block.contains(u"telegram"_q, Qt::CaseInsensitive)) {
		return true;
	}
	if (block.contains(u"media.role = \"Notification\""_q, Qt::CaseInsensitive)
		|| block.contains(u"media.role = \"Event\""_q, Qt::CaseInsensitive)
		|| block.contains(u"application.name = \"pw-play\""_q, Qt::CaseInsensitive)
		|| block.contains(u"application.name = \"paplay\""_q, Qt::CaseInsensitive)
		|| block.contains(u"application.name = \"canberra\""_q, Qt::CaseInsensitive)
		|| block.contains(u"libcanberra"_q, Qt::CaseInsensitive)) {
		return true;
	}
	if (block.contains(u"node.virtual = \"true\""_q, Qt::CaseInsensitive)
		|| block.contains(u"node.loopback = \"true\""_q, Qt::CaseInsensitive)
		|| block.contains(u"application.name = \"all\""_q, Qt::CaseInsensitive)
		|| block.contains(u"media.name = \"all\""_q, Qt::CaseInsensitive)
		|| block.contains(u"pw-loopback"_q, Qt::CaseInsensitive)
		|| block.contains(u"loopback-"_q, Qt::CaseInsensitive)
		|| block.contains(u"linuxsoundboard"_q, Qt::CaseInsensitive)
		|| block.contains(u"easyeffects"_q, Qt::CaseInsensitive)) {
		return true;
	}
	return false;
}

[[nodiscard]] int ParseSinkInputVolumePercent(const QString &block) {
	static const auto kVolRe = QRegularExpression(
		uR"(Volume:[^\n]*?\b(\d+)%)"_q);
	const auto match = kVolRe.match(block);
	if (!match.hasMatch()) {
		return 100;
	}
	auto ok = false;
	const auto pct = match.captured(1).toInt(&ok);
	return ok ? std::clamp(pct, 0, 150) : 100;
}

void RestoreDuckedVolumes(const std::shared_ptr<DuckingState> &state) {
	for (const auto &[id, origPercent] : state->savedVolumes) {
		QProcess::startDetached(
			u"pactl"_q,
			{ u"set-sink-input-volume"_q,
			  id,
			  QString::number(std::clamp(origPercent, 0, 150)) + u"%"_q });
	}
	state->savedVolumes.clear();
}

void ApplyAudioDucking(
		const std::shared_ptr<DuckingState> &state,
		int targetPercent) {
	const auto clampedTarget = std::clamp(targetPercent, 0, 100);
	const auto proc = new QProcess();
	auto env = QProcessEnvironment::systemEnvironment();
	env.insert(u"LC_ALL"_q, u"C"_q);
	env.insert(u"LANG"_q, u"C"_q);
	proc->setProcessEnvironment(env);

	const auto handled = std::make_shared<bool>(false);
	const auto selfPid = QString::number(QCoreApplication::applicationPid());
	const auto finish = [=](int exitCode, QProcess::ExitStatus status) {
		if (*handled) {
			return;
		}
		*handled = true;
		if (status == QProcess::NormalExit && exitCode == 0 && state->ducked) {
			const auto output = QString::fromUtf8(proc->readAllStandardOutput());
			const auto blocks = output.split(u"Sink Input #"_q, Qt::SkipEmptyParts);
			for (const auto &block : blocks) {
				const auto nl = block.indexOf(u'\n');
				const auto id = (nl > 0 ? block.left(nl) : block).trimmed();
				if (id.isEmpty() || !std::all_of(id.begin(), id.end(), [](QChar c) {
					return c.isDigit();
				})) {
					continue;
				}
				if (IsExcludedFromDucking(block, selfPid)) {
					continue;
				}
				const auto origPercent = ParseSinkInputVolumePercent(block);
				auto it = state->savedVolumes.find(id);
				if (it == state->savedVolumes.end()) {
					it = state->savedVolumes.emplace(id, origPercent).first;
				}
				const auto base = it->second;
				const auto desired = std::min(base, clampedTarget);
				if (desired < base || it != state->savedVolumes.end()) {
					QProcess::startDetached(
						u"pactl"_q,
						{ u"set-sink-input-volume"_q,
						  id,
						  QString::number(desired) + u"%"_q });
				}
			}
		}
		proc->deleteLater();
	};
	QObject::connect(proc, &QProcess::finished, finish);
	QObject::connect(proc, &QProcess::errorOccurred, [=](QProcess::ProcessError) {
		if (!*handled) {
			*handled = true;
			proc->deleteLater();
		}
	});
	proc->start(u"pactl"_q, { u"list"_q, u"sink-inputs"_q });
}

[[nodiscard]] QString SwitchKeyboardLayout(const QString &input) {
	static const auto kEn = QString::fromUtf8(
		"`qwertyuiop[]asdfghjkl;'zxcvbnm,./"
		"~QWERTYUIOP{}ASDFGHJKL:\"ZXCVBNM<>?");
	static const auto kRu = QString::fromUtf8(
		"ёйцукенгшщзхъфывапролджэячсмитьбю."
		"ЁЙЦУКЕНГШЩЗХЪФЫВАПРОЛДЖЭЯЧСМИТЬБЮ,");
	QString out;
	out.reserve(input.size());
	for (const auto ch : input) {
		if (const auto idx = kEn.indexOf(ch); idx >= 0 && idx < kRu.size()) {
			out.append(kRu.at(idx));
		} else if (const auto ridx = kRu.indexOf(ch);
			ridx >= 0 && ridx < kEn.size()) {
			out.append(kEn.at(ridx));
		} else {
			out.append(ch);
		}
	}
	return out;
}

[[nodiscard]] bool ItemHasCode(not_null<HistoryItem*> item) {
	const auto &text = item->originalText();
	for (const auto &entity : text.entities) {
		if (entity.type() == EntityType::Code
			|| entity.type() == EntityType::Pre) {
			return true;
		}
	}
	return text.text.contains(u"```"_q);
}

[[nodiscard]] bool ItemHasLink(not_null<HistoryItem*> item) {
	const auto &text = item->originalText();
	for (const auto &entity : text.entities) {
		if (entity.type() == EntityType::Url
			|| entity.type() == EntityType::CustomUrl) {
			return true;
		}
	}
	return text.text.contains(u"http://"_q, Qt::CaseInsensitive)
		|| text.text.contains(u"https://"_q, Qt::CaseInsensitive);
}

[[nodiscard]] bool ItemHasFile(not_null<HistoryItem*> item) {
	if (const auto media = item->media()) {
		return media->document() != nullptr;
	}
	return false;
}

[[nodiscard]] QString ScratchpadPath() {
	return cWorkingDir() + u"tdata/caelestia_scratchpad.json"_q;
}

[[nodiscard]] QJsonObject LoadScratchpadRoot() {
	QFile file(ScratchpadPath());
	if (!file.open(QIODevice::ReadOnly)) {
		return {};
	}
	const auto doc = QJsonDocument::fromJson(file.readAll());
	return doc.isObject() ? doc.object() : QJsonObject();
}

void SaveScratchpadRoot(const QJsonObject &root) {
	const auto path = ScratchpadPath();
	QDir().mkpath(QFileInfo(path).absolutePath());
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly)) {
		return;
	}
	file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
	file.commit();
}

[[nodiscard]] QString ExtractCodeFromItem(not_null<HistoryItem*> item) {
	const auto &text = item->originalText();
	QStringList parts;
	for (const auto &entity : text.entities) {
		if (entity.type() == EntityType::Pre
			|| entity.type() == EntityType::Code) {
			const auto slice = text.text.mid(entity.offset(), entity.length());
			if (!slice.trimmed().isEmpty()) {
				parts.push_back(slice);
			}
		}
	}
	if (!parts.isEmpty()) {
		return parts.join(u"\n\n"_q);
	}
	return text.text;
}

[[nodiscard]] HistoryItem *FindPreviousCodeItem(not_null<HistoryItem*> item) {
	const auto history = item->history();
	auto passedTarget = false;
	for (auto bi = history->blocks.rbegin();
		bi != history->blocks.rend();
		++bi) {
		const auto &msgs = (*bi)->messages;
		for (auto mi = msgs.rbegin(); mi != msgs.rend(); ++mi) {
			const auto cur = (*mi)->data();
			if (!passedTarget) {
				if (cur == item) {
					passedTarget = true;
				}
				continue;
			}
			if (cur->isRegular() && ItemHasCode(cur)) {
				return cur;
			}
		}
	}
	return nullptr;
}

[[nodiscard]] QString BuildLineDiff(
		const QString &oldText,
		const QString &newText) {
	auto a = oldText.split(u'\n');
	auto b = newText.split(u'\n');
	if (a.size() > kMaxDiffLines) {
		a = a.mid(0, kMaxDiffLines);
	}
	if (b.size() > kMaxDiffLines) {
		b = b.mid(0, kMaxDiffLines);
	}
	const auto n = int(a.size());
	const auto m = int(b.size());
	std::vector<std::vector<int>> dp(n + 1, std::vector<int>(m + 1, 0));
	for (auto i = n - 1; i >= 0; --i) {
		for (auto j = m - 1; j >= 0; --j) {
			if (a[i] == b[j]) {
				dp[i][j] = 1 + dp[i + 1][j + 1];
			} else {
				dp[i][j] = std::max(dp[i + 1][j], dp[i][j + 1]);
			}
		}
	}
	QStringList out;
	auto i = 0;
	auto j = 0;
	while (i < n && j < m) {
		if (a[i] == b[j]) {
			out.push_back(u"  "_q + a[i]);
			++i;
			++j;
		} else if (dp[i + 1][j] >= dp[i][j + 1]) {
			out.push_back(u"- "_q + a[i]);
			++i;
		} else {
			out.push_back(u"+ "_q + b[j]);
			++j;
		}
	}
	while (i < n) {
		out.push_back(u"- "_q + a[i++]);
	}
	while (j < m) {
		out.push_back(u"+ "_q + b[j++]);
	}
	return out.join(u'\n');
}

[[nodiscard]] bool LooksLikeMermaid(const QString &code) {
	const auto trimmed = code.trimmed();
	static const QStringList kPrefixes = {
		u"graph "_q,
		u"flowchart "_q,
		u"sequenceDiagram"_q,
		u"classDiagram"_q,
		u"stateDiagram"_q,
		u"erDiagram"_q,
		u"gantt"_q,
		u"pie "_q,
		u"mindmap"_q,
		u"timeline"_q,
		u"gitGraph"_q,
	};
	for (const auto &prefix : kPrefixes) {
		if (trimmed.startsWith(prefix, Qt::CaseInsensitive)) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] std::vector<PeerData*> CollectRecentAndLoadedPeers(
		not_null<Main::Session*> session) {
	auto result = std::vector<PeerData*>();
	base::flat_set<PeerId> seen;
	for (const auto row : *session->data().chatsList()->indexed()) {
		if (const auto history = row->history()) {
			const auto peer = history->peer;
			if (!peer->name().isEmpty() && seen.insert(peer->id).second) {
				result.push_back(peer.get());
			}
		}
	}
	const auto appendPeer = [&](not_null<PeerData*> peer) {
		if (!peer->name().isEmpty() && seen.insert(peer->id).second) {
			result.push_back(peer.get());
		}
	};
	session->data().enumerateUsers(appendPeer);
	session->data().enumerateGroups(appendPeer);
	session->data().enumerateBroadcasts([&](not_null<ChannelData*> channel) {
		appendPeer(channel);
	});
	return result;
}

void PopulatePeerCsvChecklist(
		not_null<Ui::GenericBox*> box,
		not_null<Main::Session*> session,
		const QString &peersKey) {
	const auto peers = CollectRecentAndLoadedPeers(session);
	for (const auto peer : peers) {
		const auto peerId = peer->id.value;
		const auto check = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				peer->name(),
				PeerInCsv(peersKey, peerId),
				st::defaultBoxCheckbox),
			st::boxRowPadding + QMargins(0, 4, 0, 4));
		check->checkedChanges() | rpl::on_next([=](bool checked) {
			SetPeerInCsv(peersKey, peerId, checked);
		}, check->lifetime());
	}
}

[[nodiscard]] QString ExtractRawHost(const QString &url) {
	auto rest = url.trimmed();
	const auto schemeIdx = rest.indexOf(u"://"_q);
	if (schemeIdx >= 0) {
		rest = rest.mid(schemeIdx + 3);
	}
	const auto atIdx = rest.indexOf(u'@');
	const auto slashIdx = rest.indexOf(u'/');
	if (atIdx >= 0 && (slashIdx < 0 || atIdx < slashIdx)) {
		rest = rest.mid(atIdx + 1);
	}
	const auto endIdx = rest.indexOf(QRegularExpression(u"[/?#:]"_q));
	if (endIdx >= 0) {
		rest = rest.left(endIdx);
	}
	return rest;
}

} // namespace

void StartInnovations() {
	static auto started = false;
	if (started) {
		return;
	}
	started = true;

	static auto lifetime = rpl::lifetime();
	const auto state = std::make_shared<DuckingState>();
	const auto updateDucking = [=] {
		const auto wantDuck = Bool(u"audio_ducking"_q)
			&& (state->voiceOrRoundActive || state->callActive);
		if (wantDuck == state->ducked) {
			return;
		}
		state->ducked = wantDuck;
		if (wantDuck) {
			const auto level = std::clamp(Int(u"audio_ducking_level"_q, 20), 0, 100);
			ApplyAudioDucking(state, level);
		} else {
			RestoreDuckedVolumes(state);
		}
	};

	Media::Player::instance()->updatedNotifier(
	) | rpl::on_next([=](const Media::Player::TrackState &track) {
		const auto type = track.id.type();
		const auto isVoiceOrRound = (type == AudioMsgId::Type::Voice)
			|| (type == AudioMsgId::Type::Video);
		state->voiceOrRoundActive = isVoiceOrRound
			&& Media::Player::IsActive(track.state);
		updateDucking();
	}, lifetime);

	Core::App().calls().currentCallValue(
	) | rpl::on_next([=](Calls::Call *call) {
		state->callActive = (call != nullptr);
		updateDucking();
	}, lifetime);

	Config::Instance().changes(
	) | rpl::on_next([=](const QString &key) {
		if (key == u"audio_ducking"_q || key == u"audio_ducking_level"_q) {
			if (!Bool(u"audio_ducking"_q) && state->ducked) {
				state->ducked = false;
				RestoreDuckedVolumes(state);
			} else if (state->ducked && key == u"audio_ducking_level"_q) {
				ApplyAudioDucking(
					state,
					std::clamp(Int(u"audio_ducking_level"_q, 20), 0, 100));
			} else {
				updateDucking();
			}
		}
	}, lifetime);

	if (const auto app = QCoreApplication::instance()) {
		QObject::connect(app, &QCoreApplication::aboutToQuit, [=] {
			if (state->ducked || !state->savedVolumes.empty()) {
				state->ducked = false;
				RestoreDuckedVolumes(state);
			}
		});
	}
}

void ShowSmartSearchBox(not_null<Window::SessionController*> controller) {
	const auto session = &controller->session();
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Умный поиск"_q));
		box->setWidth(st::boxWideWidth);

		const auto queryField = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				rpl::single(
					u"Запрос, /regex/, has:link, has:file, has:code"_q)),
			st::boxRowPadding + QMargins(0, 0, 0, 6));
		box->setFocusCallback([=] {
			queryField->setFocusFast();
		});

		const auto layoutCheck = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				u"Учитывать раскладку (QWERTY↔ЙЦУКЕН)"_q,
				true,
				st::defaultBoxCheckbox),
			st::boxRowPadding + QMargins(0, 2, 0, 4));

		const auto switchBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(u"Переключить раскладку текста"_q),
				st::settingsButtonNoIcon),
			QMargins());
		switchBtn->setClickedCallback([=] {
			queryField->setText(SwitchKeyboardLayout(queryField->getLastText()));
		});

		Ui::AddDivider(box->verticalLayout());
		Ui::AddSkip(box->verticalLayout());

		const auto resultsWrap = box->addRow(
			object_ptr<Ui::VerticalLayout>(box),
			QMargins());

		const auto runSearch = [=] {
			while (resultsWrap->count() > 0) {
				delete resultsWrap->widgetAt(0);
			}
			const auto rawQuery = queryField->getLastText().trimmed();
			if (rawQuery.isEmpty()) {
				resultsWrap->add(
					object_ptr<Ui::FlatLabel>(
						resultsWrap,
						rpl::single(
							u"Введите текст, /regex/ или фильтры has:link / has:file / has:code"_q),
						st::boxLabel),
					st::boxRowPadding);
				return;
			}

			auto wantLink = false;
			auto wantFile = false;
			auto wantCode = false;
			QStringList restTokens;
			const auto tokens = rawQuery.split(
				QRegularExpression(u"\\s+"_q),
				Qt::SkipEmptyParts);
			for (const auto &tok : tokens) {
				if (tok.compare(u"has:link"_q, Qt::CaseInsensitive) == 0) {
					wantLink = true;
				} else if (tok.compare(u"has:file"_q, Qt::CaseInsensitive) == 0) {
					wantFile = true;
				} else if (tok.compare(u"has:code"_q, Qt::CaseInsensitive) == 0) {
					wantCode = true;
				} else {
					restTokens.push_back(tok);
				}
			}
			const auto textQuery = restTokens.join(u' ');
			std::optional<QRegularExpression> regex;
			if (textQuery.size() >= 2
				&& textQuery.startsWith(u'/')
				&& textQuery.endsWith(u'/')) {
				const auto pattern = textQuery.mid(1, textQuery.size() - 2);
				QRegularExpression re(
					pattern,
					QRegularExpression::CaseInsensitiveOption);
				if (re.isValid()) {
					regex = std::move(re);
				}
			}
			const auto altQuery = layoutCheck->checked()
				? SwitchKeyboardLayout(textQuery)
				: QString();

			auto histories = std::vector<not_null<History*>>();
			base::flat_set<not_null<History*>> seenHistories;
			for (const auto row : *session->data().chatsList()->indexed()) {
				if (const auto h = row->history()) {
					if (seenHistories.insert(h).second) {
						histories.push_back(h);
					}
				}
			}
			const auto collectPeer = [&](not_null<PeerData*> peer) {
				if (const auto h = session->data().historyLoaded(peer)) {
					if (seenHistories.insert(h).second) {
						histories.push_back(h);
					}
				}
			};
			session->data().enumerateUsers(collectPeer);
			session->data().enumerateGroups(collectPeer);
			session->data().enumerateBroadcasts([&](not_null<ChannelData*> ch) {
				collectPeer(ch);
			});

			auto found = 0;
			for (const auto history : histories) {
				if (found >= kMaxSearchResults) {
					break;
				}
				for (auto bi = history->blocks.rbegin();
					bi != history->blocks.rend() && found < kMaxSearchResults;
					++bi) {
					const auto &msgs = (*bi)->messages;
					for (auto mi = msgs.rbegin();
						mi != msgs.rend() && found < kMaxSearchResults;
						++mi) {
						const auto item = (*mi)->data();
						if (!item->isRegular()) {
							continue;
						}
						if (wantLink && !ItemHasLink(item)) {
							continue;
						}
						if (wantFile && !ItemHasFile(item)) {
							continue;
						}
						if (wantCode && !ItemHasCode(item)) {
							continue;
						}
						const auto &plain = item->originalText().text;
						if (!textQuery.isEmpty()) {
							if (regex) {
								if (!regex->match(plain).hasMatch()) {
									continue;
								}
							} else {
								const auto matched = plain.contains(
									textQuery,
									Qt::CaseInsensitive)
									|| (!altQuery.isEmpty()
										&& plain.contains(
											altQuery,
											Qt::CaseInsensitive));
								if (!matched) {
									continue;
								}
							}
						}
						const auto peer = history->peer;
						const auto msgId = item->id;
						const auto dateStr = QLocale().toString(
							base::unixtime::parse(item->date()),
							u"dd.MM HH:mm"_q);
						const auto btn = resultsWrap->add(
							object_ptr<Ui::SettingsButton>(
								resultsWrap,
								rpl::single(peer->name()),
								st::settingsButtonNoIcon),
							QMargins());
						Settings::CreateRightLabel(
							btn,
							rpl::single(dateStr),
							st::settingsButtonNoIcon,
							rpl::single(peer->name()));
						btn->setClickedCallback([=] {
							box->closeBox();
							controller->showPeerHistory(
								peer,
								Window::SectionShow::Way::ClearStack,
								msgId);
						});
						auto preview = plain.simplified();
						if (preview.isEmpty()) {
							preview = u"[Медиа]"_q;
						} else if (preview.size() > 140) {
							preview = preview.left(137) + u"..."_q;
						}
						resultsWrap->add(
							object_ptr<Ui::FlatLabel>(
								resultsWrap,
								rpl::single(preview),
								st::boxLabel),
							st::boxRowPadding + QMargins(0, 0, 0, 8));
						++found;
					}
				}
			}

			if (found == 0) {
				resultsWrap->add(
					object_ptr<Ui::FlatLabel>(
						resultsWrap,
						rpl::single(u"Ничего не найдено среди загруженных сообщений."_q),
						st::boxLabel),
					st::boxRowPadding);
			}
		};

		queryField->changes() | rpl::on_next(runSearch, queryField->lifetime());
		layoutCheck->checkedChanges(
		) | rpl::on_next([=](bool) { runSearch(); }, layoutCheck->lifetime());
		runSearch();

		box->addButton(rpl::single(u"Закрыть"_q), [=] { box->closeBox(); });
	}));
}

void PinMessageToScratchpad(
		uint64 peerId,
		MsgId msgId,
		const QString &preview) {
	const auto key = QString::number(peerId);
	auto root = LoadScratchpadRoot();
	auto entry = root.value(key).toObject();
	auto pins = entry.value(u"pins"_q).toArray();
	const auto idVal = qint64(msgId.bare);
	for (const auto &p : pins) {
		if (p.toObject().value(u"msgId"_q).toInteger() == idVal) {
			return;
		}
	}
	QJsonObject pinObj;
	pinObj.insert(u"msgId"_q, idVal);
	auto cleanPreview = preview.simplified();
	if (cleanPreview.isEmpty()) {
		cleanPreview = u"[Сообщение]"_q;
	} else if (cleanPreview.size() > 140) {
		cleanPreview = cleanPreview.left(137) + u"..."_q;
	}
	pinObj.insert(u"preview"_q, cleanPreview);
	pins.append(pinObj);
	entry.insert(u"pins"_q, pins);
	root.insert(key, entry);
	SaveScratchpadRoot(root);
}

void ShowScratchpadBox(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	const auto peerId = peer->id.value;
	const auto key = QString::number(peerId);
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Блокнот: "_q + peer->name()));
		box->setWidth(st::boxWideWidth);

		const auto root0 = LoadScratchpadRoot();
		const auto entry0 = root0.value(key).toObject();

		const auto notesField = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				Ui::InputField::Mode::MultiLine,
				rpl::single(u"Заметки по чату..."_q),
				entry0.value(u"notes"_q).toString()),
			st::boxRowPadding);

		notesField->changes() | rpl::on_next([=] {
			auto root = LoadScratchpadRoot();
			auto entry = root.value(key).toObject();
			entry.insert(u"notes"_q, notesField->getLastText());
			root.insert(key, entry);
			SaveScratchpadRoot(root);
		}, notesField->lifetime());

		Ui::AddDivider(box->verticalLayout());
		Ui::AddSkip(box->verticalLayout());

		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(u"Задачи"_q),
				st::boxTitle),
			st::boxRowPadding + QMargins(0, 0, 0, 4));

		const auto tasksWrap = box->addRow(
			object_ptr<Ui::VerticalLayout>(box),
			QMargins());

		const auto newTaskField = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				rpl::single(u"Новая задача..."_q)),
			st::boxRowPadding + QMargins(0, 4, 0, 4));

		const auto addTaskBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(u"+ Добавить задачу"_q),
				st::settingsButtonNoIcon),
			QMargins());

		const auto rebuildTasks = std::make_shared<Fn<void()>>();
		*rebuildTasks = [=] {
			while (tasksWrap->count() > 0) {
				delete tasksWrap->widgetAt(0);
			}
			const auto root = LoadScratchpadRoot();
			const auto tasks = root.value(key).toObject()
				.value(u"tasks"_q).toArray();
			for (auto i = 0; i < tasks.size(); ++i) {
				const auto obj = tasks.at(i).toObject();
				const auto text = obj.value(u"text"_q).toString();
				const auto done = obj.value(u"done"_q).toBool();
				const auto check = tasksWrap->add(
					object_ptr<Ui::Checkbox>(
						tasksWrap,
						text,
						done,
						st::defaultBoxCheckbox),
					st::boxRowPadding + QMargins(0, 2, 0, 2));
				check->checkedChanges() | rpl::on_next([=](bool checked) {
					auto r = LoadScratchpadRoot();
					auto e = r.value(key).toObject();
					auto arr = e.value(u"tasks"_q).toArray();
					if (i >= 0 && i < arr.size()) {
						auto t = arr.at(i).toObject();
						t.insert(u"done"_q, checked);
						arr[i] = t;
						e.insert(u"tasks"_q, arr);
						r.insert(key, e);
						SaveScratchpadRoot(r);
					}
				}, check->lifetime());
			}
		};
		(*rebuildTasks)();

		addTaskBtn->setClickedCallback([=] {
			const auto txt = newTaskField->getLastText().trimmed();
			if (txt.isEmpty()) {
				return;
			}
			auto r = LoadScratchpadRoot();
			auto e = r.value(key).toObject();
			auto arr = e.value(u"tasks"_q).toArray();
			QJsonObject taskObj;
			taskObj.insert(u"text"_q, txt);
			taskObj.insert(u"done"_q, false);
			arr.append(taskObj);
			e.insert(u"tasks"_q, arr);
			r.insert(key, e);
			SaveScratchpadRoot(r);
			newTaskField->setText(QString());
			(*rebuildTasks)();
		});

		const auto clearDoneBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(u"Удалить выполненные задачи"_q),
				st::settingsButtonNoIcon),
			QMargins());
		clearDoneBtn->setClickedCallback([=] {
			auto r = LoadScratchpadRoot();
			auto e = r.value(key).toObject();
			const auto arr = e.value(u"tasks"_q).toArray();
			QJsonArray kept;
			for (const auto &v : arr) {
				if (!v.toObject().value(u"done"_q).toBool()) {
					kept.append(v);
				}
			}
			e.insert(u"tasks"_q, kept);
			r.insert(key, e);
			SaveScratchpadRoot(r);
			(*rebuildTasks)();
		});

		Ui::AddDivider(box->verticalLayout());
		Ui::AddSkip(box->verticalLayout());

		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(u"Закреплённые сообщения"_q),
				st::boxTitle),
			st::boxRowPadding + QMargins(0, 0, 0, 4));

		const auto pinsWrap = box->addRow(
			object_ptr<Ui::VerticalLayout>(box),
			QMargins());

		const auto rebuildPins = std::make_shared<Fn<void()>>();
		*rebuildPins = [=] {
			while (pinsWrap->count() > 0) {
				delete pinsWrap->widgetAt(0);
			}
			const auto root = LoadScratchpadRoot();
			const auto pins = root.value(key).toObject()
				.value(u"pins"_q).toArray();
			if (pins.isEmpty()) {
				pinsWrap->add(
					object_ptr<Ui::FlatLabel>(
						pinsWrap,
						rpl::single(u"Нет закреплённых сообщений."_q),
						st::boxLabel),
					st::boxRowPadding);
				return;
			}
			for (const auto &p : pins) {
				const auto obj = p.toObject();
				const auto msgId = MsgId(obj.value(u"msgId"_q).toInteger());
				const auto preview = obj.value(u"preview"_q).toString();
				const auto btn = pinsWrap->add(
					object_ptr<Ui::SettingsButton>(
						pinsWrap,
						rpl::single(preview),
						st::settingsButtonNoIcon),
					QMargins());
				btn->setClickedCallback([=] {
					box->closeBox();
					controller->showPeerHistory(
						peer,
						Window::SectionShow::Way::ClearStack,
						msgId);
				});
			}
		};
		(*rebuildPins)();

		const auto clearPinsBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(u"Очистить закреплённые"_q),
				st::settingsButtonNoIcon),
			QMargins());
		clearPinsBtn->setClickedCallback([=] {
			auto r = LoadScratchpadRoot();
			auto e = r.value(key).toObject();
			e.insert(u"pins"_q, QJsonArray());
			r.insert(key, e);
			SaveScratchpadRoot(r);
			(*rebuildPins)();
		});

		box->addButton(rpl::single(u"Закрыть"_q), [=] { box->closeBox(); });
	}));
}

void ShowCodeDiffBox(
		not_null<Window::SessionController*> controller,
		not_null<HistoryItem*> item) {
	const auto curCode = ExtractCodeFromItem(item);
	const auto prevItem = FindPreviousCodeItem(item);
	const auto prevCode = prevItem ? ExtractCodeFromItem(prevItem) : QString();

	QJsonParseError jsonError;
	const auto jsonDoc = QJsonDocument::fromJson(curCode.toUtf8(), &jsonError);
	const auto isValidJson = !jsonDoc.isNull()
		&& (jsonError.error == QJsonParseError::NoError);
	const auto prettyJson = isValidJson
		? QString::fromUtf8(jsonDoc.toJson(QJsonDocument::Indented))
		: QString();

	const auto isMermaid = LooksLikeMermaid(curCode);
	const auto mermaidUrl = isMermaid
		? (u"https://mermaid.ink/img/"_q
			+ QString::fromLatin1(
				curCode.trimmed().toUtf8().toBase64(
					QByteArray::Base64UrlEncoding
						| QByteArray::OmitTrailingEquals)))
		: QString();

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Код / Diff / Инспектор"_q));
		box->setWidth(st::boxWideWidth);

		if (prevItem) {
			box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(u"Сравнение с предыдущим кодом в чате:"_q),
					st::boxTitle),
				st::boxRowPadding + QMargins(0, 0, 0, 4));
			const auto diffText = BuildLineDiff(prevCode, curCode);
			const auto diffLabel = box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(diffText),
					st::boxLabel),
				st::boxRowPadding + QMargins(0, 0, 0, 8));
			diffLabel->setSelectable(true);
		} else {
			box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(u"Предыдущий блок кода в загруженной истории не найден."_q),
					st::boxLabel),
				st::boxRowPadding + QMargins(0, 0, 0, 8));
		}

		if (isValidJson) {
			Ui::AddDivider(box->verticalLayout());
			Ui::AddSkip(box->verticalLayout());
			box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(u"Форматированный JSON:"_q),
					st::boxTitle),
				st::boxRowPadding + QMargins(0, 0, 0, 4));
			const auto jsonLabel = box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(prettyJson),
					st::boxLabel),
				st::boxRowPadding + QMargins(0, 0, 0, 8));
			jsonLabel->setSelectable(true);

			const auto copyJsonBtn = box->addRow(
				object_ptr<Ui::SettingsButton>(
					box,
					rpl::single(u"Копировать форматированный JSON"_q),
					st::settingsButtonNoIcon),
				QMargins());
			copyJsonBtn->setClickedCallback([=] {
				QGuiApplication::clipboard()->setText(prettyJson);
				controller->showToast(u"JSON скопирован"_q);
			});
		}

		if (isMermaid) {
			Ui::AddDivider(box->verticalLayout());
			Ui::AddSkip(box->verticalLayout());
			const auto mermaidBtn = box->addRow(
				object_ptr<Ui::SettingsButton>(
					box,
					rpl::single(u"Открыть диаграмму (mermaid.ink)"_q),
					st::settingsButtonNoIcon),
				QMargins());
			mermaidBtn->setClickedCallback([=] {
				UrlClickHandler::Open(mermaidUrl);
			});
		}

		const auto copyCodeBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(u"Копировать исходный код"_q),
				st::settingsButtonNoIcon),
			QMargins());
		copyCodeBtn->setClickedCallback([=] {
			QGuiApplication::clipboard()->setText(curCode);
			controller->showToast(u"Код скопирован"_q);
		});

		box->addButton(rpl::single(u"Закрыть"_q), [=] { box->closeBox(); });
	}));
}

void ShowSplitViewBox(
		not_null<Window::SessionController*> controller,
		PeerData *preferredPeer) {
	const auto inWindow = Bool(u"split_view_in_window"_q, true);
	if (preferredPeer) {
		if (inWindow) {
			controller->content()->showCaelestiaSplitChat(
				preferredPeer->owner().history(preferredPeer));
		} else {
			controller->showInNewWindow(Window::SeparateId(preferredPeer));
		}
		return;
	}
	const auto session = &controller->session();
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(inWindow
			? u"Разделённый просмотр чата"_q
			: u"Открыть чат в отдельном окне"_q));
		box->setWidth(st::boxWideWidth);

		const auto separateWindowCheck = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				u"Открыть в отдельном окне"_q,
				!inWindow,
				st::defaultBoxCheckbox),
			st::boxRowPadding + QMargins(0, 4, 0, 8));

		auto peers = CollectRecentAndLoadedPeers(session);
		if (peers.size() > 40) {
			peers.resize(40);
		}
		if (peers.empty()) {
			box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(u"Нет доступных диалогов."_q),
					st::boxLabel),
				st::boxRowPadding);
		} else {
			for (const auto peer : peers) {
				const auto btn = box->addRow(
					object_ptr<Ui::SettingsButton>(
						box,
						rpl::single(peer->name()),
						st::settingsButtonNoIcon),
					QMargins());
				btn->setClickedCallback([=] {
					const auto separate = separateWindowCheck->checked();
					box->closeBox();
					if (separate) {
						controller->showInNewWindow(Window::SeparateId(peer));
					} else {
						controller->content()->showCaelestiaSplitChat(
							peer->owner().history(peer));
					}
				});
			}
		}

		box->addButton(rpl::single(u"Закрыть"_q), [=] { box->closeBox(); });
	}));
}

std::optional<QString> CheckSuspiciousUrl(const QString &url) {
	const auto parsed = QUrl::fromUserInput(url);
	const auto rawHost = ExtractRawHost(url);
	const auto host = parsed.host().toLower();
	const auto encodedUrl = QString::fromLatin1(parsed.toEncoded());

	if (url.contains(u"xn--"_q, Qt::CaseInsensitive)
		|| host.contains(u"xn--"_q, Qt::CaseInsensitive)
		|| encodedUrl.contains(u"xn--"_q, Qt::CaseInsensitive)) {
		return u"Обнаружен Punycode (xn--) — возможна подмена домена (IDN-фишинг)."_q;
	}

	auto hasLatin = false;
	auto hasCyrillic = false;
	for (const auto ch : rawHost) {
		const auto code = ch.unicode();
		if ((code >= 'A' && code <= 'Z') || (code >= 'a' && code <= 'z')) {
			hasLatin = true;
		} else if (code >= 0x0400 && code <= 0x04FF) {
			hasCyrillic = true;
		}
	}
	if (hasLatin && hasCyrillic) {
		return u"В домене смешаны латиница и кириллица (homograph-атака)."_q;
	}

	static const QStringList kShorteners = {
		u"bit.ly"_q,
		u"tinyurl.com"_q,
		u"t.co"_q,
		u"clck.ru"_q,
		u"goo.su"_q,
		u"is.gd"_q,
		u"rb.gy"_q,
		u"cutt.ly"_q,
	};
	for (const auto &shortener : kShorteners) {
		if (host == shortener || host.endsWith(u'.' + shortener)) {
			return u"Сокращённая ссылка ("_q
				+ host
				+ u") скрывает конечный адрес."_q;
		}
	}

	return std::nullopt;
}

void ShowPhishingWarningBox(
		not_null<Window::SessionController*> controller,
		const QString &url,
		const QString &reason,
		Fn<void()> openAnyway) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Подозрительная ссылка"_q));
		box->setWidth(st::boxWideWidth);

		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(reason),
				st::boxLabel),
			st::boxRowPadding + QMargins(0, 0, 0, 6));

		const auto urlLabel = box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(url),
				st::boxLabel),
			st::boxRowPadding + QMargins(0, 0, 0, 8));
		urlLabel->setSelectable(true);

		const auto statusLabel = box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(QString()),
				st::boxLabel),
			st::boxRowPadding + QMargins(0, 0, 0, 8));
		statusLabel->setSelectable(true);

		const auto nam = Ui::CreateChild<QNetworkAccessManager>(box);
		const auto checkBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(u"Проверить редирект (HEAD)"_q),
				st::settingsButtonNoIcon),
			QMargins());
		checkBtn->setClickedCallback([=] {
			statusLabel->setText(u"Проверка редиректа..."_q);
			QNetworkRequest req(QUrl::fromUserInput(url));
			req.setAttribute(
				QNetworkRequest::RedirectPolicyAttribute,
				QNetworkRequest::ManualRedirectPolicy);
			const auto reply = nam->head(req);
			QObject::connect(reply, &QNetworkReply::finished, box, [=] {
				const auto code = reply->attribute(
					QNetworkRequest::HttpStatusCodeAttribute).toInt();
				const auto target = reply->attribute(
					QNetworkRequest::RedirectionTargetAttribute).toUrl();
				if (reply->error() != QNetworkReply::NoError && code == 0) {
					statusLabel->setText(
						u"Ошибка проверки: "_q + reply->errorString());
				} else if (!target.isEmpty()) {
					const auto resolved = reply->url().resolved(target);
					statusLabel->setText(
						u"HTTP "_q
						+ QString::number(code)
						+ u" → "_q
						+ resolved.toString());
				} else {
					statusLabel->setText(
						u"HTTP "_q
						+ QString::number(code)
						+ u" (редирект не обнаружен)"_q);
				}
				reply->deleteLater();
			});
		});

		box->addButton(rpl::single(u"Всё равно открыть"_q), [=] {
			box->closeBox();
			if (openAnyway) {
				openAnyway();
			}
		});
		box->addButton(rpl::single(u"Отмена"_q), [=] { box->closeBox(); });
	}));
}

void ShowDecoySettingsBox(not_null<Window::SessionController*> controller) {
	const auto session = &controller->session();
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Ложный код-пароль (Decoy Mode)"_q));
		box->setWidth(st::boxWideWidth);

		const auto passField = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				rpl::single(u"Новый ложный код-пароль..."_q)),
			st::boxRowPadding + QMargins(0, 0, 0, 6));

		const auto setPassBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(u"Установить ложный код-пароль"_q),
				st::settingsButtonNoIcon),
			QMargins());
		setPassBtn->setClickedCallback([=] {
			const auto code = passField->getLastText().trimmed();
			if (code.isEmpty()) {
				controller->showToast(u"Введите непустой код-пароль"_q);
				return;
			}
			SetDecoyPasscode(code);
			passField->setText(QString());
			controller->showToast(u"Ложный код-пароль сохранён"_q);
		});

		const auto clearPassBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(u"Сбросить ложный код-пароль"_q),
				st::settingsButtonNoIcon),
			QMargins());
		clearPassBtn->setClickedCallback([=] {
			SetDecoyPasscode(QString());
			SetDecoyModeActive(false);
			controller->showToast(u"Ложный код-пароль удалён"_q);
		});

		const auto activeCheck = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				u"Decoy Mode активен сейчас"_q,
				DecoyModeActive(),
				st::defaultBoxCheckbox),
			st::boxRowPadding + QMargins(0, 4, 0, 4));
		activeCheck->checkedChanges() | rpl::on_next([=](bool checked) {
			SetDecoyModeActive(checked);
		}, activeCheck->lifetime());

		Ui::AddDivider(box->verticalLayout());
		Ui::AddSkip(box->verticalLayout());

		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(u"Чаты, скрываемые в Decoy Mode:"_q),
				st::boxTitle),
			st::boxRowPadding + QMargins(0, 0, 0, 4));

		PopulatePeerCsvChecklist(box, session, u"decoy_hidden_peers"_q);

		box->addButton(rpl::single(u"Закрыть"_q), [=] { box->closeBox(); });
	}));
}

void ShowRulesBox(not_null<Window::SessionController*> controller) {
	const auto session = &controller->session();
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Правила и автоответчик"_q));
		box->setWidth(st::boxWideWidth);

		const auto keywordsField = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				rpl::single(u"Ключевые слова через запятую..."_q),
				String(u"rules_keywords"_q)),
			st::boxRowPadding + QMargins(0, 0, 0, 6));
		keywordsField->changes() | rpl::on_next([=] {
			Config::Instance().setString(
				u"rules_keywords"_q,
				keywordsField->getLastText());
		}, keywordsField->lifetime());

		const auto autoReplyCheck = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				u"Автоответ при срабатывании правила"_q,
				Bool(u"rules_auto_reply"_q),
				st::defaultBoxCheckbox),
			st::boxRowPadding + QMargins(0, 4, 0, 4));
		autoReplyCheck->checkedChanges() | rpl::on_next([=](bool checked) {
			Config::Instance().setBool(u"rules_auto_reply"_q, checked);
		}, autoReplyCheck->lifetime());

		const auto replyTextField = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				Ui::InputField::Mode::MultiLine,
				rpl::single(u"Текст автоответа..."_q),
				String(u"rules_auto_reply_text"_q)),
			st::boxRowPadding + QMargins(0, 4, 0, 6));
		replyTextField->changes() | rpl::on_next([=] {
			Config::Instance().setString(
				u"rules_auto_reply_text"_q,
				replyTextField->getLastText());
		}, replyTextField->lifetime());

		Ui::AddDivider(box->verticalLayout());
		Ui::AddSkip(box->verticalLayout());

		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(u"VIP-чаты (правило срабатывает всегда):"_q),
				st::boxTitle),
			st::boxRowPadding + QMargins(0, 0, 0, 4));

		PopulatePeerCsvChecklist(box, session, u"rules_vip_peers"_q);

		box->addButton(rpl::single(u"Закрыть"_q), [=] { box->closeBox(); });
	}));
}

QString StripImageExifToTemp(const QString &sourcePath) {
	const auto suffix = QFileInfo(sourcePath).suffix().toLower();
	QString outExt;
	const char *format = nullptr;
	if (suffix == u"jpg"_q || suffix == u"jpeg"_q) {
		outExt = u"jpg"_q;
		format = "JPEG";
	} else if (suffix == u"png"_q) {
		outExt = u"png"_q;
		format = "PNG";
	} else if (suffix == u"webp"_q) {
		outExt = u"webp"_q;
		format = "WEBP";
	} else {
		return sourcePath;
	}

	QImage image(sourcePath);
	if (image.isNull()) {
		return sourcePath;
	}
	const auto outPath = QDir::tempPath()
		+ u"/caelestia_clean_"_q
		+ QUuid::createUuid().toString(QUuid::WithoutBraces)
		+ u"."_q
		+ outExt;
	if (!image.save(outPath, format, 95)) {
		return sourcePath;
	}
	return outPath;
}

QString MaybeConvertMediaWithFfmpeg(const QString &sourcePath) {
	if (!Bool(u"auto_convert_media"_q)) {
		return sourcePath;
	}
	const auto suffix = QFileInfo(sourcePath).suffix().toLower();
	QString outExt;
	QStringList codecArgs;
	if (suffix == u"mkv"_q || suffix == u"avi"_q || suffix == u"mov"_q) {
		outExt = u"mp4"_q;
		codecArgs = {
			u"-c:v"_q, u"libx264"_q,
			u"-preset"_q, u"veryfast"_q,
			u"-c:a"_q, u"aac"_q,
		};
	} else if (suffix == u"wav"_q) {
		outExt = u"ogg"_q;
		codecArgs = { u"-c:a"_q, u"libopus"_q };
	} else if (suffix == u"bmp"_q) {
		outExt = u"webp"_q;
	} else {
		return sourcePath;
	}

	const auto ffmpeg = QStandardPaths::findExecutable(u"ffmpeg"_q);
	if (ffmpeg.isEmpty()) {
		return sourcePath;
	}

	const auto outPath = QDir::tempPath()
		+ u"/caelestia_conv_"_q
		+ QUuid::createUuid().toString(QUuid::WithoutBraces)
		+ u"."_q
		+ outExt;

	QStringList args = { u"-y"_q, u"-i"_q, sourcePath };
	args.append(codecArgs);
	args.append(outPath);

	QProcess proc;
	proc.start(ffmpeg, args);
	if (!proc.waitForFinished(kFfmpegTimeoutMs)) {
		proc.kill();
		proc.waitForFinished(1000);
		return sourcePath;
	}
	if (proc.exitStatus() == QProcess::NormalExit
		&& proc.exitCode() == 0
		&& QFileInfo::exists(outPath)) {
		return outPath;
	}
	return sourcePath;
}

} // namespace Caelestia
