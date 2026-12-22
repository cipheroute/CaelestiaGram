#include "caelestia/caelestia_tools.h"

#include "base/call_delayed.h"
#include "base/timer.h"
#include "base/unixtime.h"
#include "caelestia/caelestia_ai.h"
#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_e2ee.h"
#include "caelestia/caelestia_feed.h"
#include "caelestia/caelestia_innovations.h"
#include "caelestia/caelestia_menu.h"
#include "caelestia/caelestia_streamer.h"
#include "core/application.h"
#include "core/version.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_document.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "settings/sections/settings_caelestia.h"
#include "settings/settings_common.h"
#include "storage/storage_domain.h"
#include "ui/layers/generic_box.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/fields/password_input.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/main_window.h"
#include "window/notifications_manager.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLocale>
#include <QtCore/QPointer>
#include <QtCore/QProcess>
#include <QtCore/QProcessEnvironment>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <QtCore/QUrl>
#include <QtCore/QUuid>
#include <QtGui/QClipboard>
#include <QtGui/QDesktopServices>
#include <QtGui/QGuiApplication>
#include <QtGui/QKeyEvent>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <optional>
#include <vector>

namespace Caelestia {
namespace {

constexpr auto kSnoozeCheckInterval = crl::time(15000);
constexpr auto kIpcDebounceDelay = crl::time(1000);
constexpr auto kSystemDndCheckInterval = crl::time(10000);
constexpr auto kCacheCleanupInitialDelay = crl::time(60000);
constexpr auto kCacheCleanupRepeatInterval = crl::time(6) * 60 * 60 * 1000;
constexpr auto kMaxVisitedPeers = size_t(12);

std::atomic<bool> gSystemDndActive{ false };
std::mutex gIpcWriteMutex;
std::atomic<uint64_t> gIpcWriteSeq{ 0 };
std::mutex gSnoozeWriteMutex;
std::atomic<uint64_t> gSnoozeWriteSeq{ 0 };
std::optional<QJsonArray> gSnoozesCache;
bool gAutoUpdateTouched = false;
bool gSyncingFromUpdater = false;

[[nodiscard]] QString UpdaterConfigPath() {
	auto cfgHome = qEnvironmentVariable("XDG_CONFIG_HOME");
	if (cfgHome.isEmpty()) {
		cfgHome = QDir::homePath() + u"/.config"_q;
	}
	return cfgHome + u"/caelestiagram/updater.json"_q;
}

[[nodiscard]] std::optional<bool> ReadUpdaterFileSetting() {
	QFile f(UpdaterConfigPath());
	if (!f.open(QIODevice::ReadOnly)) {
		return std::nullopt;
	}
	const auto doc = QJsonDocument::fromJson(f.readAll());
	if (!doc.isObject() || !doc.object().contains(u"auto_update"_q)) {
		return std::nullopt;
	}
	return doc.object().value(u"auto_update"_q).toBool(false);
}

void WriteUpdaterFileSetting(bool enabled) {
	const auto path = UpdaterConfigPath();
	QDir().mkpath(QFileInfo(path).absolutePath());
	auto file = QSaveFile(path);
	if (!file.open(QIODevice::WriteOnly)) {
		return;
	}
	const auto doc = QJsonDocument(QJsonObject{
		{ u"auto_update"_q, enabled },
	});
	file.write(doc.toJson(QJsonDocument::Indented));
	file.commit();
}

[[nodiscard]] std::vector<uint64> &VisitedPeers() {
	static auto peers = std::vector<uint64>();
	return peers;
}

[[nodiscard]] QString SystemDndStatePath() {
	auto stateHome = qEnvironmentVariable("XDG_STATE_HOME");
	if (stateHome.isEmpty()) {
		stateHome = QDir::homePath() + u"/.local/state"_q;
	}
	return stateHome + u"/caelestia/dnd"_q;
}

template <typename OnResult, typename OnFail>
void RunDndProbe(
		const QString &program,
		const QStringList &args,
		OnResult onResult,
		OnFail onFail) {
	const auto proc = new QProcess();
	const auto handled = std::make_shared<bool>(false);
	QObject::connect(
		proc,
		&QProcess::finished,
		[=](int exitCode, QProcess::ExitStatus status) {
			if (*handled) {
				return;
			}
			*handled = true;
			const auto out = QString::fromUtf8(
				proc->readAllStandardOutput()).trimmed();
			proc->deleteLater();
			if (status == QProcess::NormalExit && exitCode == 0) {
				onResult(out);
			} else {
				onFail();
			}
		});
	QObject::connect(
		proc,
		&QProcess::errorOccurred,
		[=](QProcess::ProcessError) {
			if (*handled) {
				return;
			}
			*handled = true;
			proc->deleteLater();
			onFail();
		});
	proc->start(program, args);
}

void UpdateSystemDndAsync() {
	if (Core::Quitting()
		|| !Core::IsAppLaunched()
		|| !Bool(u"sync_system_dnd"_q)) {
		gSystemDndActive.store(false);
		return;
	}
	auto file = QFile(SystemDndStatePath());
	if (file.exists() && file.open(QIODevice::ReadOnly)) {
		const auto val = QString::fromUtf8(file.readAll()).trimmed().toLower();
		const auto active = (val == u"1"_q
			|| val == u"true"_q
			|| val == u"on"_q
			|| val == u"yes"_q
			|| val == u"dnd"_q
			|| val == u"do-not-disturb"_q);
		gSystemDndActive.store(active);
		return;
	}
	RunDndProbe(
		u"makoctl"_q,
		{ u"mode"_q },
		[](const QString &out) {
			const auto active = out.contains(
				u"do-not-disturb"_q,
				Qt::CaseInsensitive)
				|| out.contains(u"dnd"_q, Qt::CaseInsensitive);
			gSystemDndActive.store(active);
		},
		[] {
			RunDndProbe(
				u"swaync-client"_q,
				{ u"-D"_q },
				[](const QString &out) {
					gSystemDndActive.store(
						out.compare(u"true"_q, Qt::CaseInsensitive) == 0);
				},
				[] {
					gSystemDndActive.store(false);
				});
		});
}

void CleanupOldCache() {
	if (Core::Quitting() || !Core::IsAppLaunched()) {
		return;
	}
	const auto days = Int(u"auto_clear_cache_days"_q, 0);
	if (days <= 0) {
		return;
	}
	const auto cacheDir = cWorkingDir() + u"tdata/user_data/cache"_q;
	crl::async([cacheDir, days] {
		if (!QDir(cacheDir).exists()) {
			return;
		}
		const auto cutoff = QDateTime::currentDateTimeUtc().addDays(-days);
		auto it = QDirIterator(
			cacheDir,
			QDir::Files,
			QDirIterator::Subdirectories);
		while (it.hasNext()) {
			it.next();
			const auto info = it.fileInfo();
			const auto modified = info.lastModified().toUTC();
			if (modified.isValid() && modified < cutoff) {
				QFile::remove(info.absoluteFilePath());
			}
		}
	});
}

[[nodiscard]] QString SnoozePath() {
	auto base = Config::Instance().workingDir();
	if (base.isEmpty()) {
		base = QStandardPaths::writableLocation(
			QStandardPaths::AppDataLocation);
	}
	return base + u"/tdata/caelestia_snooze.json"_q;
}

[[nodiscard]] QJsonArray LoadSnoozes() {
	if (gSnoozesCache.has_value()) {
		return *gSnoozesCache;
	}
	std::scoped_lock lock(gSnoozeWriteMutex);
	auto file = QFile(SnoozePath());
	auto result = QJsonArray();
	if (file.open(QIODevice::ReadOnly)) {
		const auto doc = QJsonDocument::fromJson(file.readAll());
		if (doc.isArray()) {
			result = doc.array();
		}
	}
	gSnoozesCache = result;
	return *gSnoozesCache;
}

void SaveSnoozes(const QJsonArray &array) {
	gSnoozesCache = array;
	const auto bytes = QJsonDocument(array).toJson(QJsonDocument::Compact);
	const auto seq = ++gSnoozeWriteSeq;
	const auto path = SnoozePath();
	crl::async([seq, path, bytes] {
		std::scoped_lock lock(gSnoozeWriteMutex);
		if (seq != gSnoozeWriteSeq.load()) {
			return;
		}
		QDir().mkpath(QFileInfo(path).absolutePath());
		auto file = QSaveFile(path);
		if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			file.write(bytes);
			file.commit();
		}
	});
}

[[nodiscard]] QString IpcStatusPath() {
	auto stateHome = qEnvironmentVariable("XDG_STATE_HOME");
	if (stateHome.isEmpty()) {
		stateHome = QDir::homePath() + u"/.local/state"_q;
	}
	return stateHome + u"/caelestia/caelestiagram.json"_q;
}

void WriteIpcStatus() {
	if (!Bool(u"ipc_status_export"_q, true)
		|| Core::Quitting()
		|| !Core::IsAppLaunched()) {
		return;
	}
	auto obj = QJsonObject{
		{ u"ghost"_q, GhostActive() },
		{ u"streamer"_q, Streamer::Active() },
		{ u"focus"_q, FocusMode() },
		{ u"preset"_q, Int(u"behavior_preset"_q) },
		{ u"unread"_q, Core::App().unreadBadge() },
		{ u"unread_muted"_q, Core::App().unreadBadgeMuted() },
	};
	const auto payload = QJsonDocument(obj).toJson(QJsonDocument::Compact);
	static QByteArray lastPayload;
	if (payload == lastPayload) {
		return;
	}
	lastPayload = payload;
	const auto seq = ++gIpcWriteSeq;
	const auto path = IpcStatusPath();
	crl::async([seq, path, payload] {
		std::scoped_lock lock(gIpcWriteMutex);
		if (seq != gIpcWriteSeq.load()) {
			return;
		}
		QDir().mkpath(QFileInfo(path).absolutePath());
		auto file = QSaveFile(path);
		if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			file.write(payload);
			file.commit();
		}
	});
}

void ProcessDueSnoozes() {
	if (Core::Quitting() || !Core::IsAppLaunched()) {
		return;
	}
	const auto current = LoadSnoozes();
	if (current.isEmpty()) {
		return;
	}
	const auto now = qint64(base::unixtime::now());
	auto remaining = QJsonArray();
	auto changed = false;
	for (const auto &val : current) {
		const auto obj = val.toObject();
		const auto due = obj.value(u"due"_q).toInteger();
		if (due > now) {
			remaining.push_back(obj);
			continue;
		}
		changed = true;
		const auto sessionId = obj.value(u"session"_q).toInteger();
		const auto peerRaw = obj.value(u"peer"_q).toInteger();
		const auto msgRaw = obj.value(u"msg"_q).toInteger();
		const auto title = obj.value(u"title"_q).toString();
		const auto preview = obj.value(u"preview"_q).toString();

		const auto decoySuppressed = DecoyModeActive()
			&& (!peerRaw || IsDecoyHiddenPeer(uint64(peerRaw)));
		const auto muted = decoySuppressed || Streamer::NotificationsMuted();

		const auto session = Core::App().notifications().findSession(
			uint64(sessionId));
		const auto peer = (session && peerRaw)
			? session->data().peerLoaded(PeerId(uint64(peerRaw)))
			: nullptr;

		if (!muted && session) {
			const auto itemId = FullMsgId(
				PeerId(uint64(peerRaw)),
				MsgId(msgRaw));
			if (const auto item = session->data().message(itemId)) {
				Core::App().notifications().manager().showNotification({
					.item = item,
				});
			}
		}
		if (!muted) {
			if (const auto window = Core::App().activeWindow()) {
				auto safeTitle = title;
				auto safePreview = preview;
				if (Streamer::Active()) {
					const auto hideName = peer
						? Streamer::HideNameOf(peer)
						: Streamer::HideName();
					const auto hideText = peer
						? Streamer::HideTextOf(peer)
						: true;
					if (hideName && !safeTitle.isEmpty()) {
						safeTitle = Streamer::PlaceholderName();
					}
					if (hideText && !safePreview.isEmpty()) {
						safePreview = QString(12, QChar(0x2022));
					}
				}
				const auto text = safeTitle.isEmpty()
					? (safePreview.isEmpty()
						? Loc(
							u"Напоминание о сообщении"_q,
							u"Message reminder"_q)
						: Loc(u"Напоминание: %1"_q, u"Reminder: %1"_q)
							.arg(safePreview))
					: (safePreview.isEmpty()
						? Loc(u"Напоминание (%1)"_q, u"Reminder (%1)"_q)
							.arg(safeTitle)
						: Loc(u"Напоминание (%1): %2"_q, u"Reminder (%1): %2"_q)
							.arg(safeTitle, safePreview));
				window->showToast(text);
			}
		}
	}
	if (changed) {
		SaveSnoozes(remaining);
	}
}

void ShowDecoyAccessPrompt(not_null<Window::SessionController*> controller) {
	if (!DecoyModeActive()) {
		ShowDecoySettingsBox(controller);
		return;
	}
	if (!controller->session().domain().local().hasLocalPasscode()) {
		controller->showToast(Loc(
			u"Настройки Decoy Mode заблокированы в активном режиме приманки"_q,
			u"Decoy Mode settings are blocked while Decoy Mode is active"_q));
		return;
	}
	const auto weakController = base::make_weak(controller.get());
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(
			u"Подтверждение код-пароля"_q,
			u"Verify local passcode"_q)));
		const auto holder = box->addRow(
			object_ptr<Ui::RpWidget>(box),
			st::boxRowPadding);
		const auto field = Ui::CreateChild<Ui::PasswordInput>(
			holder,
			st::defaultInputField,
			rpl::single(Loc(
				u"Основной код-пароль Telegram..."_q,
				u"Main Telegram passcode..."_q)));
		holder->resize(holder->width(), field->height());
		holder->widthValue() | rpl::on_next([=](int w) {
			field->setGeometry(0, 0, w, field->height());
		}, holder->lifetime());
		field->show();
		const auto errorLabel = box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(QString()),
				st::boxDividerLabel),
			st::boxRowPadding + QMargins(0, 4, 0, 0));
		box->setFocusCallback([=] {
			field->setFocusFast();
		});
		const auto weakBox = base::make_weak(box.get());
		const auto weakField = QPointer<Ui::PasswordInput>(field);
		const auto weakError = QPointer<Ui::FlatLabel>(errorLabel);
		const auto submitting = std::make_shared<bool>(false);
		const auto submit = [=] {
			if (*submitting || !weakBox || !weakField) {
				return;
			}
			const auto strong = weakController.get();
			if (!strong) {
				return;
			}
			const auto code = weakField->text();
			if (code.isEmpty() || VerifyDecoyPasscode(code)) {
				weakField->showError();
				if (weakError) {
					weakError->setText(Loc(
						u"Неверный основной код-пароль"_q,
						u"Incorrect main passcode"_q));
				}
				return;
			}
			*submitting = true;
			const auto started = strong->session().domain().tryPasscode(
				code.toUtf8(),
				[=](bool correct) {
					*submitting = false;
					if (!weakBox || !weakField) {
						return;
					}
					if (!correct) {
						weakField->selectAll();
						weakField->showError();
						if (weakError) {
							weakError->setText(Loc(
								u"Неверный основной код-пароль"_q,
								u"Incorrect main passcode"_q));
						}
						return;
					}
					weakBox->closeBox();
					if (const auto c = weakController.get()) {
						ShowDecoySettingsBox(c);
					}
				});
			if (!started) {
				*submitting = false;
			}
		};
		QObject::connect(
			field,
			&Ui::MaskedInputField::submitted,
			box.get(),
			[=](Qt::KeyboardModifiers) { submit(); });
		box->addButton(
			rpl::single(Loc(u"Подтвердить"_q, u"Confirm"_q)),
			submit);
		box->addButton(
			rpl::single(Loc(u"Отмена"_q, u"Cancel"_q)),
			[=] { box->closeBox(); });
	}));
}

} // namespace

void ShowCommandPalette(not_null<Window::SessionController*> controller) {
	struct Command {
		QString title;
		QString subtitle;
		Fn<void()> action;
	};
	const auto rawHistory = controller->activeChatCurrent().history();
	const auto rawPeer = rawHistory ? rawHistory->peer.get() : nullptr;
	const auto hiddenActive = rawPeer
		&& DecoyModeActive()
		&& IsDecoyHiddenPeer(rawPeer->id.value);
	const auto activeHistory = hiddenActive ? nullptr : rawHistory;
	const auto activePeer = hiddenActive ? nullptr : rawPeer;
	const auto commands = std::make_shared<std::vector<Command>>();
	*commands = {
		{
			Loc(u"Умный поиск (раскладка / Regex)"_q, u"Smart search (layout / Regex)"_q),
			u"Ctrl+Shift+L"_q,
			[=] { ShowSmartSearchBox(controller); },
		},
		{
			Loc(u"Блокнот чата (Scratchpad)"_q, u"Chat scratchpad"_q),
			u"Ctrl+Shift+N"_q,
			[=] {
				if (activePeer) {
					ShowScratchpadBox(controller, activePeer);
				} else {
					controller->showToast(Loc(u"Нет открытого чата"_q, u"No active chat"_q));
				}
			},
		},
		{
			Loc(u"AI-дайджест непрочитанного"_q, u"AI unread digest"_q),
			u"Ctrl+Shift+D"_q,
			[=] {
				if (activeHistory) {
					AI::ShowChatDigestBox(controller, activeHistory);
				} else {
					controller->showToast(Loc(u"Нет открытого чата"_q, u"No active chat"_q));
				}
			},
		},
		{
			Loc(u"AI-переписывание текста ввода"_q, u"AI rewrite input"_q),
			u"Ctrl+Shift+A"_q,
			[=] {
				QCoreApplication::postEvent(
					controller->widget(),
					new QKeyEvent(
						QEvent::KeyPress,
						Qt::Key_A,
						Qt::ControlModifier | Qt::ShiftModifier));
			},
		},
		{
			Loc(u"Открыть чат рядом (Split View)"_q, u"Open chat side-by-side (Split View)"_q),
			u"Ctrl+Shift+V"_q,
			[=] { ShowSplitViewBox(controller); },
		},
		{
			Loc(u"Правила уведомлений и автоответ"_q, u"Notification rules & auto-reply"_q),
			Loc(u"Настройка правил для чатов"_q, u"Configure per-chat rules"_q),
			[=] { ShowRulesBox(controller); },
		},
		{
			Loc(u"Пароль-приманка (Decoy Mode)"_q, u"Decoy passcode (Decoy Mode)"_q),
			Loc(u"Настройка режима приманки"_q, u"Configure decoy mode"_q),
			[=] { ShowDecoyAccessPrompt(controller); },
		},
		{
			Loc(u"Ключ E2EE текущего чата"_q, u"Current chat E2EE key"_q),
			Loc(u"Шифрование и отпечаток ключа"_q, u"Encryption & key fingerprint"_q),
			[=] {
				if (activePeer) {
					E2EE::ShowKeyBox(controller, activePeer);
				} else {
					controller->showToast(Loc(u"Нет открытого чата"_q, u"No active chat"_q));
				}
			},
		},
		{
			Loc(u"Переключить Режим призрака"_q, u"Toggle Ghost mode"_q),
			GhostActive()
				? Loc(u"Сейчас включён"_q, u"Currently on"_q)
				: Loc(u"Сейчас выключен"_q, u"Currently off"_q),
			[=] { SetGhostAll(!GhostActive()); },
		},
		{
			Loc(u"Переключить Режим стримера"_q, u"Toggle Streamer mode"_q),
			Streamer::Active()
				? Loc(u"Сейчас включён"_q, u"Currently on"_q)
				: Loc(u"Сейчас выключен"_q, u"Currently off"_q),
			[=] { Streamer::Toggle(); },
		},
		{
			Loc(u"Пресет: Обычный"_q, u"Preset: Normal"_q),
			Loc(u"Стандартное поведение"_q, u"Standard behavior"_q),
			[=] { ApplyBehaviorPreset(0); },
		},
		{
			Loc(u"Пресет: Призрак"_q, u"Preset: Ghost"_q),
			Loc(u"Максимальная приватность"_q, u"Maximum privacy"_q),
			[=] { ApplyBehaviorPreset(1); },
		},
		{
			Loc(u"Пресет: Стример"_q, u"Preset: Streamer"_q),
			Loc(u"Скрытие чувствительных данных"_q, u"Hide sensitive data"_q),
			[=] { ApplyBehaviorPreset(2); },
		},
		{
			Loc(u"Пресет: Фокус"_q, u"Preset: Focus"_q),
			Loc(u"Без уведомлений и отвлечений"_q, u"Mute distractions & notifications"_q),
			[=] { ApplyBehaviorPreset(3); },
		},
		{
			Loc(u"Журнал удалённых"_q, u"Deleted messages log"_q),
			Loc(u"Просмотр сохранённых удалённых сообщений"_q, u"Browse saved deleted messages"_q),
			[=] { ShowDeletedLogBox(controller); },
		},
		{
			Loc(u"Шаблоны ответов"_q, u"Reply snippets"_q),
			Loc(u"Управление быстрыми командами /cmd"_q, u"Manage quick /cmd templates"_q),
			[=] { ShowSnippetsBox(controller); },
		},
		{
			Loc(u"Лента каналов (Feed)"_q, u"Channel feed"_q),
			Loc(u"Последние посты из загруженных каналов"_q, u"Latest posts from loaded channels"_q),
			[=] { ShowChannelFeedBox(controller); },
		},
		{
			Loc(u"Модели локального Whisper"_q, u"Local Whisper models"_q),
			Loc(u"Выбор и загрузка моделей (tiny / base / small)"_q, u"Choose & download models (tiny / base / small)"_q),
			[=] { ShowWhisperModelsBox(controller); },
		},
		{
			Loc(u"Открытые чаты (Вкладки)"_q, u"Open chats (Tabs)"_q),
			Loc(u"Быстрое переключение между недавними чатами"_q, u"Switch quickly between recent chats"_q),
			[=] { ShowOpenChatTabsBox(controller); },
		},
		{
			Loc(u"К первому сообщению текущего чата"_q, u"Jump to first message"_q),
			Loc(u"Перейти в начало активного диалога"_q, u"Go to the start of the active chat"_q),
			[=] {
				if (activePeer) {
					controller->showPeerHistory(
						activePeer,
						Window::SectionShow::Way::Forward,
						MsgId(1));
				} else {
					controller->showToast(Loc(u"Нет открытого чата"_q, u"No active chat"_q));
				}
			},
		},
		{
			Loc(u"Экспорт настроек"_q, u"Export settings"_q),
			Loc(u"Скопировать конфигурацию JSON в буфер"_q, u"Copy JSON configuration to clipboard"_q),
			[=] {
				QGuiApplication::clipboard()->setText(
					QString::fromUtf8(Config::Instance().exportJson()));
				controller->showToast(Loc(u"Настройки скопированы в буфер"_q, u"Settings copied to clipboard"_q));
			},
		},
		{
			Loc(u"Сброс настроек"_q, u"Reset settings"_q),
			Loc(u"Вернуть настройки CaelestiaGram по умолчанию"_q, u"Restore CaelestiaGram defaults"_q),
			[=] {
				Config::Instance().reset();
				controller->showToast(Loc(u"Настройки сброшены"_q, u"Settings reset"_q));
			},
		},
		{
			Loc(u"Открыть настройки CaelestiaGram"_q, u"Open CaelestiaGram settings"_q),
			Loc(u"Перейти к разделу настроек"_q, u"Go to settings section"_q),
			[=] { controller->showSettings(Settings::CaelestiaId()); },
		},
		{
			Loc(u"Проверить обновления"_q, u"Check for updates"_q),
			Loc(u"Проверить новые релизы CaelestiaGram на GitHub"_q, u"Check GitHub Releases for CaelestiaGram updates"_q),
			[=] { CheckForUpdates(controller, true); },
		},
		{
			Loc(u"Поиск по настройкам CaelestiaGram"_q, u"Search CaelestiaGram settings"_q),
			Loc(u"Найти любой параметр CaelestiaGram"_q, u"Find any CaelestiaGram option"_q),
			[=] { controller->showSettings(Settings::CaelestiaSearchId()); },
		},
	};

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(u"Палитра команд"_q, u"Command palette"_q)));
		box->setWidth(st::boxWideWidth);

		const auto search = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				rpl::single(Loc(u"Поиск команды..."_q, u"Search commands..."_q))),
			st::boxRowPadding + QMargins(0, 0, 0, 8));
		box->setFocusCallback([=] {
			search->setFocusFast();
		});

		const auto list = box->addRow(
			object_ptr<Ui::VerticalLayout>(box),
			QMargins());

		const auto rebuild = [=](const QString &query) {
			list->clear();
			const auto needle = query.trimmed();
			auto any = false;
			for (const auto &cmd : *commands) {
				if (!needle.isEmpty()
					&& !cmd.title.contains(needle, Qt::CaseInsensitive)
					&& !cmd.subtitle.contains(needle, Qt::CaseInsensitive)) {
					continue;
				}
				any = true;
				const auto button = list->add(
					object_ptr<Ui::SettingsButton>(
						list,
						rpl::single(cmd.title),
						st::settingsButtonNoIcon));
				Settings::CreateRightLabel(
					button,
					rpl::single(cmd.subtitle),
					st::settingsButtonNoIcon,
					rpl::single(cmd.title));
				button->setClickedCallback([=, action = cmd.action] {
					box->closeBox();
					action();
				});
			}
			if (!any) {
				list->add(
					object_ptr<Ui::FlatLabel>(
						list,
						rpl::single(Loc(u"Команды не найдены"_q, u"No commands found"_q)),
						st::boxLabel),
					st::boxRowPadding);
			}
			list->resizeToWidth(st::boxWideWidth);
		};

		search->changes() | rpl::on_next([=] {
			rebuild(search->getLastText());
		}, search->lifetime());
		rebuild(QString());

		box->addButton(rpl::single(Loc(u"Закрыть"_q, u"Close"_q)), [=] { box->closeBox(); });
	}));
}

void ShowPeerNoteBox(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	const auto peerId = peer->id.value;
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(
			u"Заметка о чате"_q,
			u"Chat note"_q)));
		const auto field = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				Ui::InputField::Mode::MultiLine,
				rpl::single(Loc(
					u"Введите заметку..."_q,
					u"Enter a note..."_q)),
				PeerNote(peerId)),
			st::boxRowPadding);
		box->setFocusCallback([=] {
			field->setFocusFast();
		});
		box->addButton(rpl::single(Loc(u"Сохранить"_q, u"Save"_q)), [=] {
			SetPeerNote(peerId, field->getLastText().trimmed());
			box->closeBox();
		});
		box->addButton(
			rpl::single(Loc(u"Отмена"_q, u"Cancel"_q)),
			[=] { box->closeBox(); });
		box->addLeftButton(rpl::single(Loc(u"Очистить"_q, u"Clear"_q)), [=] {
			SetPeerNote(peerId, QString());
			box->closeBox();
		});
	}));
}

void ShowSnippetsBox(not_null<Window::SessionController*> controller) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(
			u"Шаблоны ответов"_q,
			u"Reply snippets"_q)));
		box->setWidth(st::boxWideWidth);

		const auto cmdField = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				rpl::single(Loc(
					u"Команда (например, /hi)"_q,
					u"Command (e.g. /hi)"_q))),
			st::boxRowPadding);
		const auto textField = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				Ui::InputField::Mode::MultiLine,
				rpl::single(Loc(
					u"Текст шаблона"_q,
					u"Snippet text"_q))),
			st::boxRowPadding + QMargins(0, 6, 0, 6));

		const auto list = box->addRow(
			object_ptr<Ui::VerticalLayout>(box),
			QMargins());

		const auto rebuild = box->lifetime().make_state<Fn<void()>>();
		*rebuild = [=] {
			list->clear();
			const auto map = SnippetsMap();
			if (map.isEmpty()) {
				list->add(
					object_ptr<Ui::FlatLabel>(
						list,
						rpl::single(Loc(
							u"Список шаблонов пуст"_q,
							u"Snippet list is empty"_q)),
						st::boxLabel),
					st::boxRowPadding);
			} else {
				for (auto i = map.begin(); i != map.end(); ++i) {
					const auto key = i.key();
					const auto val = i.value().toString();
					const auto button = list->add(
						object_ptr<Ui::SettingsButton>(
							list,
							rpl::single(key + u" -> "_q + val),
							st::settingsButtonNoIcon));
					Settings::CreateRightLabel(
						button,
						rpl::single(Loc(u"Удалить"_q, u"Delete"_q)),
						st::settingsButtonNoIcon,
						rpl::single(key));
					button->setClickedCallback([=] {
						auto updated = SnippetsMap();
						updated.remove(key);
						SetSnippetsMap(updated);
						crl::on_main(list, [=] { (*rebuild)(); });
					});
				}
			}
			list->resizeToWidth(st::boxWideWidth);
		};

		box->addLeftButton(rpl::single(Loc(u"Добавить"_q, u"Add"_q)), [=] {
			auto cmd = cmdField->getLastText().trimmed();
			const auto text = textField->getLastText().trimmed();
			if (cmd.isEmpty() || text.isEmpty()) {
				return;
			}
			if (!cmd.startsWith('/')) {
				cmd.prepend('/');
			}
			auto map = SnippetsMap();
			map.insert(cmd, text);
			SetSnippetsMap(map);
			cmdField->setText(QString());
			textField->setText(QString());
			(*rebuild)();
		});

		(*rebuild)();
		box->addButton(
			rpl::single(Loc(u"Закрыть"_q, u"Close"_q)),
			[=] { box->closeBox(); });
	}));
}

void ShowPeerFilterBox(
		not_null<Window::SessionController*> controller,
		const QString &title,
		const QString &modeKey,
		const QString &peersKey) {
	const auto session = &controller->session();
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(title));
		box->setWidth(st::boxWideWidth);

		const auto group = std::make_shared<Ui::RadiobuttonGroup>(
			Int(modeKey));
		const std::vector<std::pair<int, QString>> modes = {
			{ 0, Loc(u"Все чаты"_q, u"All chats"_q) },
			{ 1, Loc(u"Белый список"_q, u"Whitelist"_q) },
			{ 2, Loc(u"Чёрный список"_q, u"Blacklist"_q) },
		};
		for (const auto &[val, label] : modes) {
			box->addRow(
				object_ptr<Ui::Radiobutton>(
					box,
					group,
					val,
					label,
					st::defaultBoxCheckbox),
				st::boxRowPadding + QMargins(0, 4, 0, 4));
		}
		group->setChangedCallback([=](int value) {
			Config::Instance().setInt(modeKey, value);
		});

		Ui::AddDivider(box->verticalLayout());
		Ui::AddSkip(box->verticalLayout());

		auto peers = std::vector<not_null<PeerData*>>();
		const auto collect = [&](not_null<PeerData*> peer) {
			if (DecoyModeActive() && IsDecoyHiddenPeer(peer->id.value)) {
				return;
			}
			if (!peer->name().isEmpty()) {
				peers.push_back(peer);
			}
		};
		session->data().enumerateUsers(collect);
		session->data().enumerateGroups(collect);
		session->data().enumerateBroadcasts([&](
				not_null<ChannelData*> channel) {
			collect(channel);
		});
		std::sort(peers.begin(), peers.end(), [](
				not_null<PeerData*> a,
				not_null<PeerData*> b) {
			return a->name().compare(b->name(), Qt::CaseInsensitive) < 0;
		});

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

		box->addButton(
			rpl::single(Loc(u"Закрыть"_q, u"Close"_q)),
			[=] { box->closeBox(); });
	}));
}

std::optional<qint64> FindSnoozeDueAt(
		uint64 sessionId,
		FullMsgId itemId) {
	const auto now = qint64(base::unixtime::now());
	for (const auto &val : LoadSnoozes()) {
		const auto obj = val.toObject();
		if (obj.value(u"session"_q).toInteger() == qint64(sessionId)
			&& obj.value(u"peer"_q).toInteger() == qint64(itemId.peer.value)
			&& obj.value(u"msg"_q).toInteger() == qint64(itemId.msg.bare)) {
			const auto due = obj.value(u"due"_q).toInteger();
			if (due > now) {
				return due;
			}
		}
	}
	return std::nullopt;
}

bool CancelSnooze(
		uint64 sessionId,
		FullMsgId itemId) {
	const auto current = LoadSnoozes();
	auto filtered = QJsonArray();
	auto removed = false;
	for (const auto &val : current) {
		const auto obj = val.toObject();
		if (obj.value(u"session"_q).toInteger() == qint64(sessionId)
			&& obj.value(u"peer"_q).toInteger() == qint64(itemId.peer.value)
			&& obj.value(u"msg"_q).toInteger() == qint64(itemId.msg.bare)) {
			removed = true;
			continue;
		}
		filtered.push_back(val);
	}
	if (removed) {
		SaveSnoozes(filtered);
		if (const auto window = Core::App().activeWindow()) {
			window->showToast(Loc(
				u"Напоминание снято"_q,
				u"Reminder cancelled"_q));
		}
	}
	return removed;
}

void ScheduleSnooze(
		not_null<Main::Session*> session,
		FullMsgId itemId,
		int delaySeconds) {
	const auto item = session->data().message(itemId);
	const auto title = item ? item->history()->peer->name() : QString();
	const auto preview = item
		? item->originalText().text.left(100)
		: QString();
	const auto due = qint64(base::unixtime::now()) + qint64(delaySeconds);

	auto array = QJsonArray();
	for (const auto &val : LoadSnoozes()) {
		const auto obj = val.toObject();
		if (obj.value(u"session"_q).toInteger() == qint64(session->uniqueId())
			&& obj.value(u"peer"_q).toInteger() == qint64(itemId.peer.value)
			&& obj.value(u"msg"_q).toInteger() == qint64(itemId.msg.bare)) {
			continue;
		}
		array.push_back(val);
	}
	array.push_back(QJsonObject{
		{ u"session"_q, qint64(session->uniqueId()) },
		{ u"peer"_q, qint64(itemId.peer.value) },
		{ u"msg"_q, qint64(itemId.msg.bare) },
		{ u"due"_q, due },
		{ u"title"_q, title },
		{ u"preview"_q, preview },
	});
	SaveSnoozes(array);

	if (const auto window = Core::App().activeWindow()) {
		const auto dt = QDateTime::fromSecsSinceEpoch(due);
		const auto today = QDateTime::currentDateTime().date();
		const auto fmt = (dt.date() == today)
			? dt.toString(u"HH:mm"_q)
			: dt.toString(u"dd.MM HH:mm"_q);
		window->showToast(Loc(
			u"Напоминание на %1"_q,
			u"Reminder set for %1"_q).arg(fmt));
	}
}

void StartBackgroundTools() {
	static auto started = false;
	if (started) {
		return;
	}
	started = true;

	const auto featuresPath = [] {
		auto base = Config::Instance().workingDir();
		if (base.isEmpty()) {
			base = cWorkingDir();
		}
		return base + u"tdata/caelestia_features.json"_q;
	}();
	const auto featuresInfoAtStart = QFileInfo(featuresPath);
	const auto featuresMtimeAtStart = featuresInfoAtStart.exists()
		? featuresInfoAtStart.lastModified()
		: QDateTime();

	static auto snoozeTimer = base::Timer([] {
		ProcessDueSnoozes();
	});
	snoozeTimer.callEach(kSnoozeCheckInterval);

	static auto ipcTimer = base::Timer([] {
		WriteIpcStatus();
	});
	const auto scheduleIpc = [] {
		if (!ipcTimer.isActive()) {
			ipcTimer.callOnce(kIpcDebounceDelay);
		}
	};

	Config::Instance().changes(
	) | rpl::on_next([=](const QString &key) {
		scheduleIpc();
		if (!gSyncingFromUpdater
			&& (key == u"auto_update"_q || key.isEmpty())) {
			gAutoUpdateTouched = true;
			WriteUpdaterFileSetting(AutoUpdateEnabled());
		}
	}, *(new rpl::lifetime()));

	Core::App().unreadBadgeChanges(
	) | rpl::on_next([=] {
		scheduleIpc();
	}, *(new rpl::lifetime()));

	static auto dndTimer = base::Timer([] {
		UpdateSystemDndAsync();
	});
	dndTimer.callEach(kSystemDndCheckInterval);

	static auto cacheCleanupRepeatTimer = base::Timer([] {
		CleanupOldCache();
	});
	static auto cacheCleanupInitTimer = base::Timer([] {
		CleanupOldCache();
		cacheCleanupRepeatTimer.callEach(kCacheCleanupRepeatInterval);
	});
	cacheCleanupInitTimer.callOnce(kCacheCleanupInitialDelay);

	base::call_delayed(1500, [featuresMtimeAtStart] {
		if (Core::Quitting() || !Core::IsAppLaunched()) {
			return;
		}
		WriteIpcStatus();
		UpdateSystemDndAsync();
		if (gAutoUpdateTouched) {
			return;
		}
		const auto updaterInfo = QFileInfo(UpdaterConfigPath());
		if (featuresMtimeAtStart.isValid()
			&& (!updaterInfo.exists()
				|| featuresMtimeAtStart > updaterInfo.lastModified())) {
			if (updaterInfo.exists()) {
				WriteUpdaterFileSetting(AutoUpdateEnabled());
			}
			return;
		}
		if (const auto fileAutoUpdate = ReadUpdaterFileSetting()) {
			gSyncingFromUpdater = true;
			Config::Instance().setBool(u"auto_update"_q, *fileAutoUpdate);
			gSyncingFromUpdater = false;
		}
	});

	static auto updateRepeatTimer = base::Timer([] {
		CheckForUpdates(nullptr, false);
	});
	static auto updateInitTimer = base::Timer([] {
		CheckForUpdates(nullptr, false);
		updateRepeatTimer.callEach(crl::time(6) * 60 * 60 * 1000);
	});
	updateInitTimer.callOnce(crl::time(15000));
}

void ShowChannelFeedBox(not_null<Window::SessionController*> controller) {
	controller->showSection(std::make_shared<Caelestia::FeedMemento>());
}

void RecordVisitedPeer(uint64 peerId) {
	if (!peerId) {
		return;
	}
	auto &peers = VisitedPeers();
	peers.erase(
		std::remove(peers.begin(), peers.end(), peerId),
		peers.end());
	peers.insert(peers.begin(), peerId);
	if (peers.size() > kMaxVisitedPeers) {
		peers.resize(kMaxVisitedPeers);
	}
}

void ShowOpenChatTabsBox(not_null<Window::SessionController*> controller) {
	const auto session = &controller->session();
	auto visiblePeers = std::vector<uint64>();
	for (const auto rawId : VisitedPeers()) {
		if (DecoyModeActive() && IsDecoyHiddenPeer(rawId)) {
			continue;
		}
		visiblePeers.push_back(rawId);
	}
	controller->show(Box([=, peers = std::move(visiblePeers)](
			not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(
			u"Открытые чаты (Вкладки)"_q,
			u"Open chats (Tabs)"_q)));
		box->setWidth(st::boxWideWidth);

		if (peers.empty()) {
			box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(Loc(
						u"История открытых чатов пуста"_q,
						u"Open chats history is empty"_q)),
					st::boxLabel),
				st::boxRowPadding);
		} else {
			for (const auto rawId : peers) {
				const auto peerId = PeerId(rawId);
				const auto peer = session->data().peerLoaded(peerId);
				const auto name = peer
					? peer->name()
					: Streamer::DemoMode()
					? Loc(u"Демо-чат"_q, u"Demo chat"_q)
					: (Streamer::Active() && Streamer::HideName())
					? Streamer::PlaceholderName()
					: (Loc(u"Чат #"_q, u"Chat #"_q)
						+ QString::number(rawId & PeerId::kChatTypeMask));
				const auto button = box->addRow(
					object_ptr<Ui::SettingsButton>(
						box,
						rpl::single(name),
						st::settingsButtonNoIcon),
					QMargins());
				button->setClickedCallback([=] {
					box->closeBox();
					if (DecoyModeActive() && IsDecoyHiddenPeer(rawId)) {
						return;
					}
					controller->showPeerHistory(
						peerId,
						Window::SectionShow::Way::ClearStack,
						ShowAtUnreadMsgId);
				});
			}
			box->addLeftButton(rpl::single(Loc(u"Очистить"_q, u"Clear"_q)), [=] {
				auto &visited = VisitedPeers();
				if (DecoyModeActive()) {
					visited.erase(
						std::remove_if(
							visited.begin(),
							visited.end(),
							[](uint64 id) {
								return !IsDecoyHiddenPeer(id);
							}),
						visited.end());
				} else {
					visited.clear();
				}
				box->closeBox();
			});
		}

		box->addButton(
			rpl::single(Loc(u"Закрыть"_q, u"Close"_q)),
			[=] { box->closeBox(); });
	}));
}

bool IsSystemDndActive() {
	return Bool(u"sync_system_dnd"_q) && gSystemDndActive.load();
}

namespace {

void ShowWhisperOutputBox(
		const base::weak_ptr<Window::SessionController> &weak,
		const QString &result) {
	const auto strong = weak.get();
	if (!strong) {
		return;
	}
	strong->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(
			u"Расшифровка (Whisper)"_q,
			u"Transcription (Whisper)"_q)));
		box->setWidth(st::boxWideWidth);
		const auto label = box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(result),
				st::boxLabel));
		label->setSelectable(true);
		box->addLeftButton(
			rpl::single(Loc(u"Копировать"_q, u"Copy"_q)),
			[=] {
				QGuiApplication::clipboard()->setText(result);
			});
		box->addButton(
			rpl::single(Loc(u"Закрыть"_q, u"Close"_q)),
			[=] { box->closeBox(); });
	}));
}

void StartWhisperCommand(
		not_null<Window::SessionController*> controller,
		const QString &program,
		const QStringList &args,
		const QString &tempFileToRemove = {}) {
	const auto process = new QProcess();
	const auto weak = base::make_weak(controller.get());
	const auto handled = std::make_shared<bool>(false);
	QObject::connect(
		process,
		&QProcess::finished,
		[=](int exitCode, QProcess::ExitStatus status) {
			if (*handled) {
				return;
			}
			*handled = true;
			const auto out = QString::fromUtf8(
				process->readAllStandardOutput()).trimmed();
			const auto err = QString::fromUtf8(
				process->readAllStandardError()).trimmed();
			process->deleteLater();
			if (!tempFileToRemove.isEmpty()) {
				QFile::remove(tempFileToRemove);
			}
			const auto result = (status == QProcess::NormalExit && exitCode == 0)
				? (out.isEmpty()
					? Loc(u"(Пустой результат)"_q, u"(Empty result)"_q)
					: out)
				: (Loc(u"Ошибка расшифровки:\n"_q, u"Transcription failed:\n"_q)
					+ (err.isEmpty() ? out : err));
			ShowWhisperOutputBox(weak, result);
		});
	QObject::connect(
		process,
		&QProcess::errorOccurred,
		[=](QProcess::ProcessError) {
			if (*handled) {
				return;
			}
			*handled = true;
			const auto errStr = process->errorString();
			process->deleteLater();
			if (!tempFileToRemove.isEmpty()) {
				QFile::remove(tempFileToRemove);
			}
			if (const auto strong = weak.get()) {
				strong->showToast(Loc(
					u"Не удалось запустить Whisper (%1): %2"_q,
					u"Failed to start Whisper (%1): %2"_q).arg(
						program,
						errStr));
			}
		});
	controller->showToast(Loc(
		u"Запуск расшифровки Whisper..."_q,
		u"Starting Whisper transcription..."_q));
	process->start(program, args);
}

} // namespace

void ShowWhisperModelsBox(not_null<Window::SessionController*> controller) {
	const auto modelsDir = cWorkingDir() + u"tdata/caelestia_whisper/"_q;
	const auto models = std::vector<QString>{
		u"ggml-tiny.bin"_q,
		u"ggml-base.bin"_q,
		u"ggml-small.bin"_q,
	};

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(
			u"Модели локального Whisper"_q,
			u"Local Whisper models"_q)));
		box->setWidth(st::boxWideWidth);

		const auto manager = Ui::CreateChild<QNetworkAccessManager>(box.get());
		const auto activeReply = std::make_shared<QPointer<QNetworkReply>>();
		const auto refresh = std::make_shared<rpl::event_stream<>>();

		const auto statusLabel = box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(Loc(
					u"Папка моделей: "_q,
					u"Models folder: "_q) + modelsDir),
				st::boxLabel),
			st::boxRowPadding + QMargins(0, 4, 0, 8));
		statusLabel->setSelectable(true);

		const auto modelStatusText = [=](const QString &model) {
			const auto selected = String(u"whisper_model"_q, u"ggml-base.bin"_q);
			const auto exists = QFileInfo::exists(modelsDir + model);
			auto state = exists
				? Loc(u"Скачана"_q, u"Downloaded"_q)
				: Loc(u"Не скачана"_q, u"Not downloaded"_q);
			if (model == selected) {
				state += Loc(u" • Выбрана"_q, u" • Selected"_q);
			}
			return state;
		};

		const auto weakBox = QPointer<Ui::GenericBox>(box.get());
		const auto weakStatus = QPointer<Ui::FlatLabel>(statusLabel);

		for (const auto &model : models) {
			const auto button = box->addRow(
				object_ptr<Ui::SettingsButton>(
					box,
					rpl::single(model),
					st::settingsButtonNoIcon),
				QMargins());
			auto rightText = refresh->events_starting_with(
				rpl::empty_value()
			) | rpl::map([=] {
				return modelStatusText(model);
			});
			Settings::CreateRightLabel(
				button,
				std::move(rightText),
				st::settingsButtonNoIcon,
				rpl::single(model));

			button->setClickedCallback([=] {
				Set(u"whisper_model"_q, model);
				refresh->fire({});

				const auto destPath = modelsDir + model;
				if (QFileInfo::exists(destPath)) {
					if (weakStatus) {
						weakStatus->setText(
							Loc(u"Выбрана модель: "_q, u"Selected model: "_q)
							+ model);
					}
					return;
				}

				if (*activeReply) {
					(*activeReply)->abort();
					(*activeReply)->deleteLater();
				}

				QDir().mkpath(modelsDir);
				const auto saveFile = std::make_shared<QSaveFile>(destPath);
				if (!saveFile->open(QIODevice::WriteOnly)) {
					if (weakStatus) {
						weakStatus->setText(Loc(
							u"Ошибка записи файла: "_q,
							u"Failed to write file: "_q) + destPath);
					}
					return;
				}

				const auto url = QUrl(
					u"https://huggingface.co/ggerganov/whisper.cpp/resolve/main/"_q
					+ model);
				auto request = QNetworkRequest(url);
				request.setAttribute(
					QNetworkRequest::RedirectPolicyAttribute,
					QNetworkRequest::NoLessSafeRedirectPolicy);

				if (weakStatus) {
					weakStatus->setText(Loc(
						u"Загрузка %1: 0%"_q,
						u"Downloading %1: 0%"_q).arg(model));
				}

				const auto reply = manager->get(request);
				*activeReply = reply;

				QObject::connect(reply, &QNetworkReply::readyRead, [=] {
					saveFile->write(reply->readAll());
				});
				QObject::connect(
					reply,
					&QNetworkReply::downloadProgress,
					[=](qint64 received, qint64 total) {
						if (!weakStatus) {
							return;
						}
						if (total > 0) {
							const auto pct = int((received * 100) / total);
							weakStatus->setText(Loc(
								u"Загрузка %1: %2%"_q,
								u"Downloading %1: %2%"_q).arg(model).arg(pct));
						} else {
							weakStatus->setText(Loc(
								u"Загрузка %1: %2 МБ"_q,
								u"Downloading %1: %2 MB"_q)
									.arg(model)
									.arg(received / (1024 * 1024)));
						}
					});
				QObject::connect(reply, &QNetworkReply::finished, [=] {
					saveFile->write(reply->readAll());
					const auto ok = (reply->error() == QNetworkReply::NoError)
						&& saveFile->commit();
					if (!ok) {
						saveFile->cancelWriting();
					}
					if (weakBox && weakStatus) {
						if (ok) {
							weakStatus->setText(Loc(
								u"Модель %1 загружена и выбрана"_q,
								u"Model %1 downloaded and selected"_q).arg(model));
						} else {
							weakStatus->setText(Loc(
								u"Ошибка загрузки %1: %2"_q,
								u"Download failed for %1: %2"_q).arg(
									model,
									reply->errorString()));
						}
						refresh->fire({});
					}
					reply->deleteLater();
				});
			});
		}

		box->addButton(
			rpl::single(Loc(u"Закрыть"_q, u"Close"_q)),
			[=] { box->closeBox(); });
	}));
}

void RunLocalWhisperTranscribe(
		not_null<Window::SessionController*> controller,
		not_null<HistoryItem*> item) {
	const auto media = item->media();
	const auto document = media ? media->document() : nullptr;
	if (!document) {
		return;
	}
	const auto path = document->filepath(true);
	if (path.isEmpty()) {
		controller->showToast(Loc(
			u"Сначала загрузите аудиосообщение"_q,
			u"Download the audio message first"_q));
		return;
	}

	const auto cmdTemplate = String(u"whisper_command"_q).trimmed();
	if (!cmdTemplate.isEmpty()) {
		auto args = QProcess::splitCommand(cmdTemplate);
		if (args.isEmpty()) {
			return;
		}
		auto hasPlaceholder = false;
		for (auto &arg : args) {
			if (arg.contains(u"{file}"_q)) {
				arg.replace(u"{file}"_q, path);
				hasPlaceholder = true;
			}
		}
		if (!hasPlaceholder) {
			args.push_back(path);
		}
		const auto program = args.takeFirst();
		StartWhisperCommand(controller, program, args);
		return;
	}

	auto program = QString();
	auto isWhisperCli = false;
	for (const auto &candidate : {
			u"whisper-cli"_q,
			u"whisper"_q,
			u"faster-whisper"_q }) {
		const auto found = QStandardPaths::findExecutable(candidate);
		if (!found.isEmpty()) {
			program = found;
			isWhisperCli = (candidate == u"whisper-cli"_q);
			break;
		}
	}
	if (program.isEmpty()) {
		controller->showToast(Loc(
			u"Не найден whisper-cli / whisper / faster-whisper"_q,
			u"whisper-cli / whisper / faster-whisper not found"_q));
		return;
	}

	const auto modelSetting = String(u"whisper_model"_q, u"ggml-base.bin"_q);
	const auto modelName = modelSetting.isEmpty()
		? u"ggml-base.bin"_q
		: modelSetting;
	const auto modelPath = cWorkingDir()
		+ u"tdata/caelestia_whisper/"_q
		+ modelName;
	if (isWhisperCli && !QFileInfo::exists(modelPath)) {
		controller->showToast(Loc(
			u"Модель Whisper не найдена. Скачайте её в «Модели локального Whisper»."_q,
			u"Whisper model not found. Download it in “Local Whisper models”."_q));
		ShowWhisperModelsBox(controller);
		return;
	}

	const auto buildArgs = [=](const QString &audioPath) {
		return isWhisperCli
			? QStringList{ u"-m"_q, modelPath, u"-nt"_q, audioPath }
			: QStringList{ audioPath };
	};

	const auto suffix = QFileInfo(path).suffix().toLower();
	if (suffix == u"wav"_q) {
		StartWhisperCommand(controller, program, buildArgs(path));
		return;
	}

	const auto ffmpeg = QStandardPaths::findExecutable(u"ffmpeg"_q);
	if (ffmpeg.isEmpty()) {
		controller->showToast(Loc(
			u"Не найден ffmpeg для конвертации аудио"_q,
			u"ffmpeg not found for audio conversion"_q));
		return;
	}

	const auto tempWav = QDir::tempPath()
		+ u"/caelestia_whisper_%1.wav"_q.arg(
			QUuid::createUuid().toString(QUuid::Id128));
	const auto ffmpegProc = new QProcess();
	const auto weak = base::make_weak(controller.get());
	const auto handled = std::make_shared<bool>(false);
	QObject::connect(
		ffmpegProc,
		&QProcess::finished,
		[=](int exitCode, QProcess::ExitStatus status) {
			if (*handled) {
				return;
			}
			*handled = true;
			const auto err = QString::fromUtf8(
				ffmpegProc->readAllStandardError()).trimmed();
			ffmpegProc->deleteLater();
			const auto strong = weak.get();
			if (status != QProcess::NormalExit
				|| exitCode != 0
				|| !QFileInfo::exists(tempWav)) {
				QFile::remove(tempWav);
				if (strong) {
					ShowWhisperOutputBox(
						weak,
						Loc(
							u"Ошибка конвертации ffmpeg:\n"_q,
							u"ffmpeg conversion error:\n"_q) + err);
				}
				return;
			}
			if (!strong) {
				QFile::remove(tempWav);
				return;
			}
			StartWhisperCommand(strong, program, buildArgs(tempWav), tempWav);
		});
	QObject::connect(
		ffmpegProc,
		&QProcess::errorOccurred,
		[=](QProcess::ProcessError) {
			if (*handled) {
				return;
			}
			*handled = true;
			const auto errStr = ffmpegProc->errorString();
			ffmpegProc->deleteLater();
			QFile::remove(tempWav);
			if (const auto strong = weak.get()) {
				strong->showToast(Loc(
					u"Не удалось запустить ffmpeg: %1"_q,
					u"Failed to start ffmpeg: %1"_q).arg(errStr));
			}
		});
	controller->showToast(Loc(
		u"Конвертация аудио через ffmpeg..."_q,
		u"Converting audio with ffmpeg..."_q));
	ffmpegProc->start(ffmpeg, {
		u"-y"_q,
		u"-i"_q,
		path,
		u"-ar"_q,
		u"16000"_q,
		u"-ac"_q,
		u"1"_q,
		u"-c:a"_q,
		u"pcm_s16le"_q,
		tempWav,
	});
}

namespace {

constexpr auto kReleaseApiUrl = "https://api.github.com/repos/cipheroute/CaelestiaGram/releases/latest";
constexpr auto kCaelestiaPatchRevision = 4;

[[nodiscard]] QString ParseExpectedSha256(
		const QString &sumsText,
		const QString &assetFileName) {
	if (assetFileName.isEmpty()) {
		return {};
	}
	const auto isHex64 = [](const QString &s) {
		if (s.size() != 64) {
			return false;
		}
		for (const auto ch : s) {
			const auto u = ch.unicode();
			if (!((u >= '0' && u <= '9')
				|| (u >= 'a' && u <= 'f')
				|| (u >= 'A' && u <= 'F'))) {
				return false;
			}
		}
		return true;
	};
	for (const auto &line : sumsText.split(u'\n', Qt::SkipEmptyParts)) {
		const auto trimmed = line.trimmed();
		if (trimmed.isEmpty() || trimmed.startsWith(u'#')) {
			continue;
		}
		auto sep = -1;
		for (auto i = 0; i < trimmed.size(); ++i) {
			if (trimmed[i] == u' ' || trimmed[i] == u'\t') {
				sep = i;
				break;
			}
		}
		if (sep <= 0) {
			continue;
		}
		const auto hash = trimmed.left(sep).trimmed().toLower();
		if (!isHex64(hash)) {
			continue;
		}
		auto filePart = trimmed.mid(sep + 1).trimmed();
		if (filePart.startsWith(u'*')) {
			filePart = filePart.mid(1).trimmed();
		}
		if (QFileInfo(filePart).fileName() == assetFileName) {
			return hash;
		}
	}
	return {};
}

[[nodiscard]] std::tuple<int, int, int, int> ParseSemVer(QString tag) {
	tag = tag.trimmed();
	if (tag.startsWith(u'v') || tag.startsWith(u'V')) {
		tag = tag.mid(1);
	}
	const auto dash = tag.indexOf(u'-');
	if (dash > 0) {
		tag = tag.left(dash);
	}
	const auto parts = tag.split(u'.');
	const auto at = [&](int idx) {
		return (idx < parts.size()) ? parts[idx].toInt() : 0;
	};
	return { at(0), at(1), at(2), at(3) };
}

[[nodiscard]] QString SelfInstallDir() {
	auto dataHome = qEnvironmentVariable("XDG_DATA_HOME");
	if (dataHome.isEmpty()) {
		dataHome = QDir::homePath() + u"/.local/share"_q;
	}
	return QDir(dataHome + u"/caelestiagram"_q).canonicalPath();
}

[[nodiscard]] QString RealBinaryPath() {
	const auto appPath = QCoreApplication::applicationFilePath();
	const auto canonical = QFileInfo(appPath).canonicalFilePath();
	return canonical.isEmpty() ? appPath : canonical;
}

[[nodiscard]] QString AppImagePath() {
	const auto raw = qEnvironmentVariable("APPIMAGE").trimmed();
	if (raw.isEmpty()) {
		return {};
	}
	const auto info = QFileInfo(raw);
	if (!info.exists() || !info.isFile()) {
		return {};
	}
	const auto canonical = info.canonicalFilePath();
	return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

[[nodiscard]] bool IsSelfUpdatable() {
	if (const auto appImage = AppImagePath(); !appImage.isEmpty()) {
		const auto info = QFileInfo(appImage);
		return QFileInfo(info.absolutePath()).isWritable()
			&& info.isWritable();
	}
	const auto binPath = RealBinaryPath();
	const auto installDir = SelfInstallDir();
	if (!installDir.isEmpty() && binPath.startsWith(installDir + u'/' )) {
		return QFileInfo(installDir).isWritable();
	}
	const auto binDir = QFileInfo(binPath).absolutePath();
	return !binPath.startsWith(u"/usr/"_q)
		&& !binPath.startsWith(u"/opt/"_q)
		&& QFileInfo(binDir).isWritable();
}

[[nodiscard]] QString FindExtractedFile(
		const QString &dir,
		const QString &name) {
	QDirIterator it(
		dir,
		QStringList{ name },
		QDir::Files | QDir::NoSymLinks,
		QDirIterator::Subdirectories);
	return it.hasNext() ? it.next() : QString();
}

[[nodiscard]] bool CopyFileAtomic(
		const QString &srcPath,
		const QString &dstPath,
		QFileDevice::Permissions permissions = QFileDevice::Permissions()) {
	const auto stagedPath = dstPath + u".new"_q;
	QFile::remove(stagedPath);
	if (!QFile::copy(srcPath, stagedPath)) {
		QFile::remove(stagedPath);
		return false;
	}
	if (permissions != QFileDevice::Permissions()) {
		QFile::setPermissions(stagedPath, permissions);
	}
	const auto backupPath = dstPath + u".bak"_q;
	QFile::remove(backupPath);
	auto hasBackup = false;
	if (QFile::exists(dstPath)) {
		if (!QFile::rename(dstPath, backupPath)) {
			QFile::remove(stagedPath);
			return false;
		}
		hasBackup = true;
	}
	if (!QFile::rename(stagedPath, dstPath)) {
		if (hasBackup) {
			QFile::rename(backupPath, dstPath);
		}
		QFile::remove(stagedPath);
		return false;
	}
	if (hasBackup) {
		QFile::remove(backupPath);
	}
	return true;
}

[[nodiscard]] bool CopyDirRecursive(const QString &srcDir, const QString &dstDir) {
	if (!QDir().mkpath(dstDir)) {
		return false;
	}
	QDir src(srcDir);
	for (const auto &entry : src.entryInfoList(
			QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
		const auto dstPath = dstDir + u'/' + entry.fileName();
		if (entry.isDir()) {
			if (!CopyDirRecursive(entry.absoluteFilePath(), dstPath)) {
				return false;
			}
			continue;
		}
		if (!CopyFileAtomic(
				entry.absoluteFilePath(),
				dstPath,
				entry.permissions())) {
			return false;
		}
	}
	return true;
}

void ShowUpdateAvailableBox(
		not_null<Window::SessionController*> controller,
		const QString &latestTag,
		const QString &htmlUrl,
		const QString &changelog,
		const QString &assetUrl,
		const QString &assetName,
		const QString &shaUrl) {
	const auto safeAssetName = QFileInfo(assetName).fileName();
	const auto weak = base::make_weak(controller.get());
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(
			Loc(
				u"Доступно обновление CaelestiaGram"_q,
				u"CaelestiaGram update available"_q)));
		box->setWidth(st::boxWideWidth);

		const auto summary = Loc(
			u"Текущая версия: v%1\nНовая версия: %2"_q,
			u"Current version: v%1\nNew version: %2"_q)
			.arg(ReleaseVersion(), latestTag);
		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(summary),
				st::boxLabel),
			st::boxRowPadding);

		if (!changelog.trimmed().isEmpty()) {
			auto notes = changelog.trimmed();
			if (notes.size() > 800) {
				notes = notes.left(800) + u"..."_q;
			}
			box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(notes),
					st::boxDividerLabel),
				st::boxRowPadding + QMargins(0, 8, 0, 0));
		}

		const auto canSelfUpdate = IsSelfUpdatable()
			&& !assetUrl.isEmpty()
			&& !safeAssetName.isEmpty()
			&& (safeAssetName != u"."_q)
			&& (safeAssetName != u".."_q);
		const auto statusText = canSelfUpdate
			? Loc(
				u"Нажмите «Скачать и установить», чтобы обновить клиент и перезапустить его."_q,
				u"Click “Download & install” to update and restart the client."_q)
			: Loc(
				u"Установлено системно или из исходников — обновите через AUR/пакетный менеджер или GitHub."_q,
				u"Installed system-wide or from source — update via AUR/package manager or GitHub."_q);
		const auto statusLabel = box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(statusText),
				st::boxDividerLabel),
			st::boxRowPadding + QMargins(0, 10, 0, 0));

		const auto manager = Ui::CreateChild<QNetworkAccessManager>(box.get());
		const auto downloading = std::make_shared<bool>(false);
		const auto cancelled = std::make_shared<bool>(false);
		const auto activeReply = std::make_shared<QPointer<QNetworkReply>>();
		const auto activeTar = std::make_shared<QPointer<QProcess>>();
		const auto weakBox = base::make_weak(box.get());
		const auto weakStatus = QPointer<Ui::FlatLabel>(statusLabel);

		box->lifetime().add([=] {
			*cancelled = true;
			if (*activeReply) {
				(*activeReply)->abort();
				*activeReply = nullptr;
			}
			if (*activeTar) {
				(*activeTar)->kill();
			}
		});

		if (canSelfUpdate) {
			box->addButton(
				rpl::single(Loc(
					u"Скачать и установить"_q,
					u"Download & install"_q)),
				[=] {
					if (*downloading || *cancelled) {
						return;
					}
					*downloading = true;

					const auto startArchiveDownload = [=](const QString &expectedSha) {
						if (*cancelled || !weakBox) {
							*downloading = false;
							return;
						}
						if (expectedSha.isEmpty()) {
							*downloading = false;
							if (weakStatus) {
								weakStatus->setText(Loc(
									u"Контрольная сумма SHA-256 отсутствует. Установка отменена."_q,
									u"SHA-256 checksum missing. Update aborted."_q));
							}
							return;
						}

						const auto appImagePath = AppImagePath();
						const auto isAppImage = !appImagePath.isEmpty();
						const auto installDir = isAppImage
							? QFileInfo(appImagePath).absolutePath()
							: QFileInfo(RealBinaryPath()).absolutePath();
						const auto updateDir = isAppImage
							? (installDir + u"/.caelestia-update"_q)
							: (installDir + u"/.update"_q);
						QDir().mkpath(updateDir);
						const auto archivePath = updateDir + u'/' + safeAssetName;
						const auto saveFile = std::make_shared<QSaveFile>(archivePath);
						if (!saveFile->open(QIODevice::WriteOnly)) {
							*downloading = false;
							if (weakStatus) {
								weakStatus->setText(Loc(
									u"Не удалось создать файл обновления"_q,
									u"Failed to create update file"_q));
							}
							return;
						}

						if (weakStatus) {
							weakStatus->setText(Loc(
								u"Скачивание обновления..."_q,
								u"Downloading update..."_q));
						}

						auto req = QNetworkRequest(QUrl(assetUrl));
						req.setAttribute(
							QNetworkRequest::RedirectPolicyAttribute,
							QNetworkRequest::NoLessSafeRedirectPolicy);
						req.setHeader(
							QNetworkRequest::UserAgentHeader,
							u"CaelestiaGram-Updater/"_q + ReleaseVersion());

						const auto reply = manager->get(req);
						*activeReply = reply;
						QObject::connect(
							reply,
							&QNetworkReply::downloadProgress,
							[=](qint64 got, qint64 total) {
								if (*cancelled || !weakStatus) {
									return;
								}
								if (total > 0) {
									const auto pct = int((got * 100) / total);
									weakStatus->setText(Loc(
										u"Скачивание: %1%"_q,
										u"Downloading: %1%"_q).arg(pct));
								} else {
									weakStatus->setText(Loc(
										u"Скачивание: %1 МБ"_q,
										u"Downloading: %1 MB"_q).arg(got / (1024 * 1024)));
								}
							});
						QObject::connect(reply, &QNetworkReply::finished, [=] {
							*activeReply = nullptr;
							if (*cancelled || !weakBox) {
								saveFile->cancelWriting();
								reply->deleteLater();
								QDir(updateDir).removeRecursively();
								*downloading = false;
								return;
							}
							saveFile->write(reply->readAll());
							const auto ok = (reply->error() == QNetworkReply::NoError)
								&& saveFile->commit();
							const auto err = reply->errorString();
							reply->deleteLater();
							if (!ok) {
								saveFile->cancelWriting();
								QDir(updateDir).removeRecursively();
								*downloading = false;
								if (weakStatus) {
									weakStatus->setText(Loc(
										u"Ошибка загрузки: %1"_q,
										u"Download failed: %1"_q).arg(err));
								}
								return;
							}

							{
								QFile checkFile(archivePath);
								if (!checkFile.open(QIODevice::ReadOnly)) {
									QDir(updateDir).removeRecursively();
									*downloading = false;
									if (weakStatus) {
										weakStatus->setText(Loc(
											u"Не удалось прочитать скачанный архив для проверки SHA-256"_q,
											u"Failed to read downloaded archive for SHA-256 check"_q));
									}
									return;
								}
								QCryptographicHash hash(QCryptographicHash::Sha256);
								hash.addData(&checkFile);
								const auto actualSha = QString::fromLatin1(
									hash.result().toHex()).toLower();
								if (actualSha != expectedSha.toLower()) {
									QDir(updateDir).removeRecursively();
									*downloading = false;
									if (weakStatus) {
										weakStatus->setText(Loc(
											u"Ошибка проверки SHA-256! Установка отменена."_q,
											u"SHA-256 verification failed! Update aborted."_q));
									}
									return;
								}
							}

							if (isAppImage) {
								if (weakStatus) {
									weakStatus->setText(Loc(
										u"Установка обновления..."_q,
										u"Installing update..."_q));
								}
								const auto execPerms = QFileDevice::ReadOwner
									| QFileDevice::WriteOwner
									| QFileDevice::ExeOwner
									| QFileDevice::ReadGroup
									| QFileDevice::ExeGroup
									| QFileDevice::ReadOther
									| QFileDevice::ExeOther;
								if (!QFile::setPermissions(archivePath, execPerms)) {
									QDir(updateDir).removeRecursively();
									*downloading = false;
									if (weakStatus) {
										weakStatus->setText(Loc(
											u"Не удалось задать права на запуск нового AppImage"_q,
											u"Failed to set executable permissions on updated AppImage"_q));
									}
									return;
								}
								const auto stagedPath = appImagePath + u".new"_q;
								const auto backupPath = appImagePath + u".bak"_q;
								QFile::remove(stagedPath);
								QFile::remove(backupPath);
								auto stagedOk = QFile::rename(archivePath, stagedPath);
								if (!stagedOk) {
									stagedOk = QFile::copy(archivePath, stagedPath)
										&& QFile::setPermissions(stagedPath, execPerms);
								}
								if (!stagedOk) {
									QFile::remove(stagedPath);
									QDir(updateDir).removeRecursively();
									*downloading = false;
									if (weakStatus) {
										weakStatus->setText(Loc(
											u"Не удалось подготовить новый AppImage"_q,
											u"Failed to stage updated AppImage"_q));
									}
									return;
								}
								auto hasBackup = false;
								if (QFile::exists(appImagePath)) {
									if (!QFile::rename(appImagePath, backupPath)) {
										QFile::remove(stagedPath);
										QDir(updateDir).removeRecursively();
										*downloading = false;
										if (weakStatus) {
											weakStatus->setText(Loc(
												u"Не удалось создать резервную копию AppImage"_q,
												u"Failed to back up current AppImage"_q));
										}
										return;
									}
									hasBackup = true;
								}
								if (!QFile::rename(stagedPath, appImagePath)) {
									if (hasBackup) {
										QFile::rename(backupPath, appImagePath);
									}
									QFile::remove(stagedPath);
									QDir(updateDir).removeRecursively();
									*downloading = false;
									if (weakStatus) {
										weakStatus->setText(Loc(
											u"Не удалось заменить AppImage"_q,
											u"Failed to replace AppImage"_q));
									}
									return;
								}
								if (hasBackup) {
									QFile::remove(backupPath);
								}
								QDir(updateDir).removeRecursively();

								auto env = QProcessEnvironment::systemEnvironment();
								env.remove(u"APPIMAGE"_q);
								env.remove(u"APPDIR"_q);
								env.remove(u"ARGV0"_q);
								env.remove(u"OWD"_q);
								if (env.contains(u"CAELESTIA_ORIG_LD_LIBRARY_PATH"_q)) {
									const auto origLd = env.value(u"CAELESTIA_ORIG_LD_LIBRARY_PATH"_q);
									if (origLd.isEmpty()) {
										env.remove(u"LD_LIBRARY_PATH"_q);
									} else {
										env.insert(u"LD_LIBRARY_PATH"_q, origLd);
									}
									env.remove(u"CAELESTIA_ORIG_LD_LIBRARY_PATH"_q);
								} else if (env.value(u"LD_LIBRARY_PATH"_q).contains(u"/tmp/.mount_"_q)) {
									env.remove(u"LD_LIBRARY_PATH"_q);
								}
								if (env.contains(u"CAELESTIA_ORIG_QT_PLUGIN_PATH"_q)) {
									const auto origQt = env.value(u"CAELESTIA_ORIG_QT_PLUGIN_PATH"_q);
									if (origQt.isEmpty()) {
										env.remove(u"QT_PLUGIN_PATH"_q);
									} else {
										env.insert(u"QT_PLUGIN_PATH"_q, origQt);
									}
									env.remove(u"CAELESTIA_ORIG_QT_PLUGIN_PATH"_q);
								} else if (env.value(u"QT_PLUGIN_PATH"_q).contains(u"/tmp/.mount_"_q)) {
									env.remove(u"QT_PLUGIN_PATH"_q);
								}

								QProcess restartProc;
								restartProc.setProgram(appImagePath);
								restartProc.setArguments({});
								restartProc.setWorkingDirectory(installDir);
								restartProc.setProcessEnvironment(env);
								if (restartProc.startDetached()) {
									Core::Quit();
								} else {
									*downloading = false;
									if (weakStatus) {
										weakStatus->setText(Loc(
											u"Обновление установлено. Перезапустите приложение вручную."_q,
											u"Update installed. Please restart the application manually."_q));
									}
								}
								return;
							}

							if (weakStatus) {
								weakStatus->setText(Loc(
									u"Распаковка и установка..."_q,
									u"Extracting and installing..."_q));
							}

							const auto stageDir = updateDir + u"/stage"_q;
							QDir(stageDir).removeRecursively();
							QDir().mkpath(stageDir);

							const auto tar = new QProcess();
							*activeTar = tar;
							const auto tarHandled = std::make_shared<bool>(false);
							QObject::connect(
								tar,
								&QProcess::errorOccurred,
								[=](QProcess::ProcessError) {
									if (*tarHandled) {
										return;
									}
									*tarHandled = true;
									*activeTar = nullptr;
									tar->deleteLater();
									QDir(updateDir).removeRecursively();
									*downloading = false;
									if (!*cancelled && weakStatus) {
										weakStatus->setText(Loc(
											u"Не удалось запустить tar для распаковки архива"_q,
											u"Failed to start tar to extract archive"_q));
									}
								});
							QObject::connect(
								tar,
								&QProcess::finished,
								[=](int code, QProcess::ExitStatus st) {
									if (*tarHandled) {
										return;
									}
									*tarHandled = true;
									*activeTar = nullptr;
									tar->deleteLater();
									if (*cancelled || !weakBox || Core::Quitting()) {
										QDir(updateDir).removeRecursively();
										*downloading = false;
										return;
									}
									if (st != QProcess::NormalExit || code != 0) {
										QDir(updateDir).removeRecursively();
										*downloading = false;
										if (weakStatus) {
											weakStatus->setText(Loc(
												u"Ошибка распаковки архива"_q,
												u"Failed to extract archive"_q));
										}
										return;
									}
									const auto newBin = FindExtractedFile(
										stageDir,
										u"caelestia-gram"_q);
									if (newBin.isEmpty()) {
										QDir(updateDir).removeRecursively();
										*downloading = false;
										if (weakStatus) {
											weakStatus->setText(Loc(
												u"В архиве не найден бинарник caelestia-gram"_q,
												u"caelestia-gram binary not found in archive"_q));
										}
										return;
									}
									const auto newRoot = QFileInfo(newBin).absolutePath();
									const auto newLibDir = newRoot + u"/lib"_q;
									if (QDir(newLibDir).exists()) {
										if (!CopyDirRecursive(newLibDir, installDir + u"/lib"_q)) {
											QDir(updateDir).removeRecursively();
											*downloading = false;
											if (weakStatus) {
												weakStatus->setText(Loc(
													u"Не удалось обновить библиотеки"_q,
													u"Failed to update bundled libraries"_q));
											}
											return;
										}
									} else {
										QDir(installDir + u"/lib"_q).removeRecursively();
									}
									const auto newPluginsDir = newRoot + u"/plugins"_q;
									if (QDir(newPluginsDir).exists()) {
										if (!CopyDirRecursive(newPluginsDir, installDir + u"/plugins"_q)) {
											QDir(updateDir).removeRecursively();
											*downloading = false;
											if (weakStatus) {
												weakStatus->setText(Loc(
													u"Не удалось обновить плагины Qt"_q,
													u"Failed to update Qt plugins"_q));
											}
											return;
										}
									} else {
										QDir(installDir + u"/plugins"_q).removeRecursively();
									}
									const auto newQtConf = newRoot + u"/qt.conf"_q;
									const auto dstQtConf = installDir + u"/qt.conf"_q;
									if (QFile::exists(newQtConf)) {
										if (!CopyFileAtomic(newQtConf, dstQtConf)) {
											QDir(updateDir).removeRecursively();
											*downloading = false;
											if (weakStatus) {
												weakStatus->setText(Loc(
													u"Не удалось обновить qt.conf"_q,
													u"Failed to update qt.conf"_q));
											}
											return;
										}
									} else {
										QFile::remove(dstQtConf);
									}
									const auto targetBin = RealBinaryPath();
									const auto stagedBin = targetBin + u".new"_q;
									const auto backupBin = targetBin + u".bak"_q;
									QFile::remove(stagedBin);
									if (!QFile::copy(newBin, stagedBin)) {
										QDir(updateDir).removeRecursively();
										*downloading = false;
										if (weakStatus) {
											weakStatus->setText(Loc(
												u"Не удалось записать новый бинарник"_q,
												u"Failed to write updated binary"_q));
										}
										return;
									}
									if (!QFile::setPermissions(
											stagedBin,
											QFileDevice::ReadOwner
												| QFileDevice::WriteOwner
												| QFileDevice::ExeOwner
												| QFileDevice::ReadGroup
												| QFileDevice::ExeGroup
												| QFileDevice::ReadOther
												| QFileDevice::ExeOther)) {
										QFile::remove(stagedBin);
										QDir(updateDir).removeRecursively();
										*downloading = false;
										if (weakStatus) {
											weakStatus->setText(Loc(
												u"Не удалось задать права на запуск нового бинарника"_q,
												u"Failed to set executable permissions on updated binary"_q));
										}
										return;
									}
									QFile::remove(backupBin);
									auto hasBackup = false;
									if (QFile::exists(targetBin)) {
										if (!QFile::rename(targetBin, backupBin)) {
											QFile::remove(stagedBin);
											QDir(updateDir).removeRecursively();
											*downloading = false;
											if (weakStatus) {
												weakStatus->setText(Loc(
													u"Не удалось создать резервную копию бинарника"_q,
													u"Failed to back up current binary"_q));
											}
											return;
										}
										hasBackup = true;
									}
									if (!QFile::rename(stagedBin, targetBin)) {
										if (hasBackup) {
											QFile::rename(backupBin, targetBin);
										}
										QFile::remove(stagedBin);
										QDir(updateDir).removeRecursively();
										*downloading = false;
										if (weakStatus) {
											weakStatus->setText(Loc(
												u"Не удалось заменить бинарник"_q,
												u"Failed to replace binary"_q));
										}
										return;
									}
									if (hasBackup) {
										QFile::remove(backupBin);
									}
									QDir(updateDir).removeRecursively();

									const auto libDir = installDir + u"/lib"_q;
									const auto pluginsDir = installDir + u"/plugins"_q;
									auto env = QProcessEnvironment::systemEnvironment();
									if (QDir(libDir).exists()) {
										const auto existingLd = env.value(u"LD_LIBRARY_PATH"_q);
										env.insert(
											u"LD_LIBRARY_PATH"_q,
											existingLd.isEmpty()
												? libDir
												: (libDir + u':' + existingLd));
									}
									if (QDir(pluginsDir).exists()) {
										env.insert(u"QT_PLUGIN_PATH"_q, pluginsDir);
									}
									QProcess restartProc;
									restartProc.setProgram(targetBin);
									restartProc.setArguments({});
									restartProc.setWorkingDirectory(installDir);
									restartProc.setProcessEnvironment(env);
									if (restartProc.startDetached()) {
										Core::Quit();
									} else {
										*downloading = false;
										if (weakStatus) {
											weakStatus->setText(Loc(
												u"Обновление установлено. Перезапустите приложение вручную."_q,
												u"Update installed. Please restart the application manually."_q));
										}
									}
								});
							const auto tarArgs = safeAssetName.endsWith(u".tar.xz"_q)
								? QStringList{
									u"-xJf"_q,
									archivePath,
									u"-C"_q,
									stageDir,
								}
								: safeAssetName.endsWith(u".tar.zst"_q)
								? QStringList{
									u"--zstd"_q,
									u"-xf"_q,
									archivePath,
									u"-C"_q,
									stageDir,
								}
								: QStringList{
									u"-xf"_q,
									archivePath,
									u"-C"_q,
									stageDir,
								};
							tar->start(u"tar"_q, tarArgs);
						});
					};

					if (shaUrl.isEmpty()) {
						*downloading = false;
						if (weakStatus) {
							weakStatus->setText(Loc(
								u"Не найдена контрольная сумма (SHA256SUMS). Установка отменена."_q,
								u"Missing SHA256SUMS checksum file. Update aborted."_q));
						}
						return;
					}
					if (weakStatus) {
						weakStatus->setText(Loc(
							u"Проверка контрольной суммы..."_q,
							u"Fetching checksums..."_q));
					}
					auto shaReq = QNetworkRequest(QUrl(shaUrl));
					shaReq.setAttribute(
						QNetworkRequest::RedirectPolicyAttribute,
						QNetworkRequest::NoLessSafeRedirectPolicy);
					shaReq.setHeader(
						QNetworkRequest::UserAgentHeader,
						u"CaelestiaGram-Updater/"_q + ReleaseVersion());
					const auto shaReply = manager->get(shaReq);
					*activeReply = shaReply;
					QObject::connect(shaReply, &QNetworkReply::finished, [=] {
						*activeReply = nullptr;
						const auto err = shaReply->error();
						const auto errStr = shaReply->errorString();
						const auto data = QString::fromUtf8(shaReply->readAll());
						shaReply->deleteLater();
						if (*cancelled || !weakBox) {
							*downloading = false;
							return;
						}
						if (err != QNetworkReply::NoError) {
							*downloading = false;
							if (weakStatus) {
								weakStatus->setText(Loc(
									u"Ошибка загрузки контрольной суммы: %1"_q,
									u"Failed to fetch checksums: %1"_q).arg(errStr));
							}
							return;
						}
						const auto expected = ParseExpectedSha256(
							data,
							safeAssetName);
						if (expected.isEmpty()) {
							*downloading = false;
							if (weakStatus) {
								weakStatus->setText(Loc(
									u"Контрольная сумма для %1 не найдена в SHA256SUMS. Установка отменена."_q,
									u"Checksum for %1 not found in SHA256SUMS. Update aborted."_q).arg(safeAssetName));
							}
							return;
						}
						startArchiveDownload(expected);
					});
				});
		}

		box->addLeftButton(
			rpl::single(Loc(u"Открыть на GitHub"_q, u"Open on GitHub"_q)),
			[=] {
				QDesktopServices::openUrl(QUrl(htmlUrl));
			});
		box->addButton(
			rpl::single(Loc(u"Позже"_q, u"Later"_q)),
			[=] {
				if (weakBox) {
					weakBox->closeBox();
				}
			});
	}));
}

} // namespace

QString ReleaseVersion() {
	const auto base = QString::fromLatin1(AppVersionStr);
	return (kCaelestiaPatchRevision > 0)
		? (base + u'.' + QString::number(kCaelestiaPatchRevision))
		: base;
}

bool AutoUpdateEnabled() {
	return Bool(u"auto_update"_q, false);
}

void SetAutoUpdateEnabled(bool enabled) {
	gAutoUpdateTouched = true;
	Config::Instance().setBool(u"auto_update"_q, enabled);
	WriteUpdaterFileSetting(enabled);
}

void CheckForUpdates(
		Window::SessionController *controller,
		bool manual) {
	if (!manual && (!AutoUpdateEnabled() || Streamer::DemoMode())) {
		return;
	}
	static auto inFlight = false;
	if (inFlight) {
		return;
	}
	inFlight = true;

	const auto weakController = base::make_weak(controller);
	const auto manager = new QNetworkAccessManager();
	auto req = QNetworkRequest(QUrl(QString::fromLatin1(kReleaseApiUrl)));
	req.setAttribute(
		QNetworkRequest::RedirectPolicyAttribute,
		QNetworkRequest::NoLessSafeRedirectPolicy);
	req.setHeader(
		QNetworkRequest::UserAgentHeader,
		u"CaelestiaGram-Updater/"_q + ReleaseVersion());
	req.setRawHeader("Accept", "application/vnd.github+json");

	const auto reply = manager->get(req);
	QObject::connect(reply, &QNetworkReply::finished, [=] {
		inFlight = false;
		const auto error = reply->error();
		const auto errorStr = reply->errorString();
		const auto payload = reply->readAll();
		reply->deleteLater();
		manager->deleteLater();

		const auto resolveController = [&]() -> Window::SessionController* {
			if (const auto s = weakController.get()) {
				return s;
			}
			if (const auto w = Core::App().activeWindow()) {
				return w->sessionController();
			}
			return nullptr;
		};

		if (error != QNetworkReply::NoError) {
			if (manual) {
				if (const auto c = resolveController()) {
					c->showToast(Loc(
						u"Не удалось проверить обновления: %1"_q,
						u"Update check failed: %1"_q).arg(errorStr));
				}
			}
			return;
		}

		const auto doc = QJsonDocument::fromJson(payload);
		if (!doc.isObject()) {
			return;
		}
		const auto obj = doc.object();
		const auto tag = obj.value(u"tag_name"_q).toString().trimmed();
		if (tag.isEmpty()
			|| ParseSemVer(tag) <= ParseSemVer(ReleaseVersion())) {
			if (manual) {
				if (const auto c = resolveController()) {
					c->showToast(Loc(
						u"У вас актуальная версия CaelestiaGram v%1"_q,
						u"CaelestiaGram v%1 is up to date"_q).arg(ReleaseVersion()));
				}
			}
			return;
		}

		const auto htmlUrl = obj.value(u"html_url"_q).toString(
			u"https://github.com/cipheroute/CaelestiaGram/releases/latest"_q);
		const auto changelog = obj.value(u"body"_q).toString();

		QString appImageUrl;
		QString appImageName;
		QString tarXzUrl;
		QString tarXzName;
		QString tarZstUrl;
		QString tarZstName;
		QString shaUrl;
		for (const auto &val : obj.value(u"assets"_q).toArray()) {
			const auto asset = val.toObject();
			const auto name = asset.value(u"name"_q).toString();
			const auto url = asset.value(u"browser_download_url"_q).toString();
			if (name.endsWith(u".AppImage"_q) && name.contains(u"linux-x86_64"_q)) {
				appImageName = name;
				appImageUrl = url;
			} else if (name.endsWith(u".tar.xz"_q) && name.contains(u"linux-x86_64"_q)) {
				tarXzName = name;
				tarXzUrl = url;
			} else if (name.endsWith(u".tar.zst"_q) && name.contains(u"linux-x86_64"_q)) {
				tarZstName = name;
				tarZstUrl = url;
			} else if (name == u"SHA256SUMS"_q) {
				shaUrl = url;
			}
		}

		QString assetUrl;
		QString assetName;
		if (!AppImagePath().isEmpty()) {
			assetName = appImageName;
			assetUrl = appImageUrl;
		} else if (!tarXzUrl.isEmpty()) {
			assetName = tarXzName;
			assetUrl = tarXzUrl;
		} else {
			assetName = tarZstName;
			assetUrl = tarZstUrl;
		}

		if (const auto c = resolveController()) {
			ShowUpdateAvailableBox(
				c,
				tag,
				htmlUrl,
				changelog,
				assetUrl,
				assetName,
				shaUrl);
		}
	});
}

} // namespace Caelestia
