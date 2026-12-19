#include "caelestia/caelestia_html_export.h"

#include "apiwrap.h"
#include "base/base_file_utilities.h"
#include "base/random.h"
#include "base/timer.h"
#include "base/unixtime.h"
#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_theme.h"
#include "core/application.h"
#include "core/file_utilities.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_download_manager.h"
#include "data/data_emoji_statuses.h"
#include "data/data_forum_topic.h"
#include "data/data_groups.h"
#include "data/data_photo.h"
#include "data/data_photo_media.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "export/data/export_data_types.h"
#include "export/output/export_output_file.h"
#include "export/output/export_output_result.h"
#include "export/output/export_output_stats.h"
#include "history/history.h"
#include "history/history_inner_widget.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "history/view/history_view_list_widget.h"
#include "lang/lang_keys.h"
#include "lottie/lottie_animation.h"
#include "main/main_session.h"
#include "mtproto/mtproto_config.h"
#include "mtproto/sender.h"
#include "settings/settings_common.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"
#include "ui/image/image_location.h"
#include "ui/layers/generic_box.h"
#include "ui/text/text_utilities.h"
#include "ui/toast/toast.h"
#include "ui/userpic_view.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include <QtCore/QBuffer>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QLocale>
#include <QtCore/QMimeDatabase>
#include <QtCore/QStandardPaths>
#include <QtCore/QTextBoundaryFinder>
#include <QtCore/QUrl>
#include <QtGui/QImage>

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace Caelestia {
namespace {

constexpr auto kGetMessagesBatch = 100;
constexpr auto kGetCustomEmojiBatch = 100;
constexpr auto kFileChunkSize = 128 * 1024;
constexpr auto kMinBytesForDownloadsEntry = int64(1024) * 1024;
constexpr auto kJoinWithinSeconds = 420;
constexpr auto kAvatarNativeWaitMs = crl::time(3200);
constexpr auto kStandaloneMaxSingleBytes = int64(20) * 1024 * 1024;
constexpr auto kStandaloneMaxTotalBytes = int64(96) * 1024 * 1024;
constexpr auto kWaveformBarsCount = 36;

struct HtmlExportOptions {
	QString parentDir;
	bool includeMedia = true;
	bool includeAvatars = true;
	bool standaloneSingleFile = false;
	bool autoOpen = true;
};

[[nodiscard]] QString DefaultExportParentDir() {
	const auto saved = String(u"html_export_dir"_q).trimmed();
	if (!saved.isEmpty() && QDir(saved).exists()) {
		return QDir::cleanPath(saved);
	}
	const auto dl = Core::App().settings().downloadPath();
	if (!dl.isEmpty() && dl != FileDialog::Tmp() && QDir(dl).exists()) {
		return QDir::cleanPath(dl);
	}
	const auto stdDl = QStandardPaths::writableLocation(
		QStandardPaths::DownloadLocation);
	if (!stdDl.isEmpty() && QDir(stdDl).exists()) {
		return QDir::cleanPath(stdDl);
	}
	return QDir::homePath();
}

[[nodiscard]] QString SanitizeFolderName(const QString &value) {
	auto clean = base::FileNameFromUserString(value).trimmed();
	clean.replace('/', '_');
	clean.replace('\\', '_');
	if (clean.size() > 48) {
		clean = clean.left(48).trimmed();
	}
	return clean.isEmpty() ? u"Chat"_q : clean;
}

struct PreparedPaths {
	QString workDir;
	QString finalHtmlPath;
	bool cleanupWorkDir = false;
};

[[nodiscard]] PreparedPaths PrepareExportPaths(
		const QString &chosenDir,
		const QString &title,
		bool standaloneSingleFile) {
	auto base = QDir::cleanPath(chosenDir);
	if (!base.endsWith('/')) {
		base += '/';
	}
	if (!QDir().mkpath(base)) {
		return {};
	}
	const auto stamp = QDateTime::currentDateTime().toString(
		u"yyyy-MM-dd_HH-mm-ss"_q);
	const auto safeTitle = SanitizeFolderName(title);
	const auto prefix = u"Export_%1_%2"_q.arg(safeTitle, stamp);

	if (standaloneSingleFile) {
		auto htmlPath = QString();
		for (auto i = 0; i < 100; ++i) {
			const auto name = i
				? u"%1 (%2).html"_q.arg(prefix).arg(i + 1)
				: (prefix + u".html"_q);
			const auto candidate = base + name;
			if (!QFileInfo::exists(candidate)) {
				htmlPath = candidate;
				break;
			}
		}
		if (htmlPath.isEmpty()) {
			return {};
		}
		const auto scratch = base
			+ u".cg_html_tmp_%1/"_q.arg(base::RandomValue<uint32>());
		if (!QDir().mkpath(scratch)) {
			return {};
		}
		return PreparedPaths{
			.workDir = scratch,
			.finalHtmlPath = htmlPath,
			.cleanupWorkDir = true,
		};
	}

	const auto dir = QDir(base);
	if (dir.exists()
		&& dir.entryList(QDir::NoDotAndDotDot | QDir::AllEntries).isEmpty()) {
		return PreparedPaths{
			.workDir = base,
			.finalHtmlPath = base + u"messages.html"_q,
			.cleanupWorkDir = false,
		};
	}
	for (auto i = 0; i < 100; ++i) {
		const auto name = i ? u"%1 (%2)"_q.arg(prefix).arg(i + 1) : prefix;
		const auto candidate = base + name + '/';
		if (!QFileInfo::exists(candidate) && QDir().mkpath(candidate)) {
			return PreparedPaths{
				.workDir = candidate,
				.finalHtmlPath = candidate + u"messages.html"_q,
				.cleanupWorkDir = false,
			};
		}
	}
	return {};
}

[[nodiscard]] QByteArray EscapeHtml(QStringView value) {
	const auto utf8 = value.toUtf8();
	auto out = QByteArray();
	out.reserve(utf8.size() + 16);
	for (const char ch : utf8) {
		switch (ch) {
		case '&': out.append("&amp;"); break;
		case '<': out.append("&lt;"); break;
		case '>': out.append("&gt;"); break;
		case '"': out.append("&quot;"); break;
		case '\'': out.append("&#39;"); break;
		default: out.append(ch); break;
		}
	}
	return out;
}

[[nodiscard]] QByteArray EscapeHtmlBytes(const QByteArray &utf8) {
	return EscapeHtml(QString::fromUtf8(utf8));
}

[[nodiscard]] QByteArray SafeHref(const QString &url) {
	const auto trimmed = url.trimmed();
	const auto lower = trimmed.toLower();
	if (lower.startsWith(u"http://"_q)
		|| lower.startsWith(u"https://"_q)
		|| lower.startsWith(u"tg://"_q)
		|| lower.startsWith(u"mailto:"_q)
		|| lower.startsWith(u"tel:"_q)) {
		return EscapeHtml(trimmed);
	}
	if (!trimmed.contains(':') && !trimmed.isEmpty()) {
		return EscapeHtml(u"https://"_q + trimmed);
	}
	return "#";
}

[[nodiscard]] QString FirstGraphemeUpper(const QString &word) {
	if (word.isEmpty()) {
		return {};
	}
	QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, word);
	const auto end = finder.toNextBoundary();
	return (end > 0 ? word.left(end) : word.left(1)).toUpper();
}

[[nodiscard]] QByteArray PeerInitials(const QString &name) {
	const auto parts = name.trimmed().split(' ', Qt::SkipEmptyParts);
	if (parts.isEmpty()) {
		return "?";
	}
	auto res = FirstGraphemeUpper(parts.front());
	if (parts.size() > 1) {
		res += FirstGraphemeUpper(parts.back());
	}
	return EscapeHtml(res);
}

[[nodiscard]] QString PeerDisplayName(
		PeerId peerId,
		const std::map<PeerId, Export::Data::Peer> &peers,
		Main::Session *session) {
	if (const auto it = peers.find(peerId); it != peers.end()) {
		const auto n = QString::fromUtf8(it->second.name()).trimmed();
		if (!n.isEmpty()) {
			return n;
		}
	}
	if (session && peerId) {
		if (const auto peer = session->data().peerLoaded(peerId)) {
			const auto n = peer->name().trimmed();
			if (!n.isEmpty()) {
				return n;
			}
		}
	}
	return Loc(u"Удалённый аккаунт"_q, u"Deleted Account"_q);
}

[[nodiscard]] QString PeerPublicUrl(
		PeerId peerId,
		const std::map<PeerId, Export::Data::Peer> &peers,
		Main::Session *session) {
	if (const auto it = peers.find(peerId); it != peers.end()) {
		if (const auto *u = it->second.user(); u && !u->username.isEmpty()) {
			return u"https://t.me/"_q + QString::fromUtf8(u->username);
		}
		if (const auto *c = it->second.chat(); c && !c->username.isEmpty()) {
			return u"https://t.me/"_q + QString::fromUtf8(c->username);
		}
	}
	if (session && peerId) {
		if (const auto peer = session->data().peerLoaded(peerId)) {
			if (const auto u = peer->asUser(); u && !u->username().isEmpty()) {
				return u"https://t.me/"_q + u->username();
			}
			if (const auto c = peer->asChannel(); c && c->hasUsername()) {
				return u"https://t.me/"_q + c->username();
			}
		}
	}
	return {};
}

[[nodiscard]] QString MessageDeepLink(
		not_null<PeerData*> dialogPeer,
		int32 msgId) {
	if (msgId <= 0) {
		return {};
	}
	if (const auto channel = dialogPeer->asChannel()) {
		if (channel->hasUsername()) {
			return u"https://t.me/%1/%2"_q
				.arg(channel->username())
				.arg(msgId);
		}
		const auto bare = peerToChannel(channel->id).bare;
		if (bare > 0) {
			return u"https://t.me/c/%1/%2"_q.arg(bare).arg(msgId);
		}
	}
	return {};
}

[[nodiscard]] int PeerColorClassIndex(PeerId peerId) {
	return int(Export::Data::PeerColorIndex(peerId) % 8);
}

[[nodiscard]] QByteArray FormatCompactCount(int32 count) {
	if (count <= 0) {
		return "0";
	}
	if (count < 1000) {
		return QByteArray::number(count);
	}
	if (count < 1'000'000) {
		const auto k = count / 1000.0;
		return QByteArray::number(k, 'f', (k < 10.0 ? 1 : 1))
			.replace(".0", "") + "K";
	}
	const auto m = count / 1'000'000.0;
	return QByteArray::number(m, 'f', 1).replace(".0", "") + "M";
}

[[nodiscard]] QByteArray CssColorHex(const QColor &c) {
	if (!c.isValid()) {
		return "#6ab3f3";
	}
	return c.name(QColor::HexRgb).toLatin1();
}

[[nodiscard]] QByteArray CssColorRgba(const QColor &c, double alpha) {
	if (!c.isValid()) {
		return "rgba(106,179,243,0.14)";
	}
	return "rgba("
		+ QByteArray::number(c.red()) + ","
		+ QByteArray::number(c.green()) + ","
		+ QByteArray::number(c.blue()) + ","
		+ QByteArray::number(alpha, 'f', 2) + ")";
}

[[nodiscard]] std::vector<int> NormalizeWaveformBars(
		const VoiceWaveform &wf) {
	auto bars = std::vector<int>(kWaveformBarsCount, 0);
	if (wf.isEmpty() || wf[0] < 0) {
		constexpr auto kFallback = std::array<int, kWaveformBarsCount>{
			28, 46, 72, 58, 84, 95, 50, 68, 88, 62, 78, 42,
			65, 92, 54, 76, 85, 48, 70, 96, 60, 44, 74, 82,
			52, 66, 90, 56, 72, 46, 64, 50, 38, 58, 42, 26,
		};
		return std::vector<int>(kFallback.begin(), kFallback.end());
	}
	auto maxVal = 1;
	for (const auto sample : wf) {
		maxVal = std::max(maxVal, int(sample));
	}
	const auto srcLen = int(wf.size());
	for (auto i = 0; i < kWaveformBarsCount; ++i) {
		const auto from = (i * srcLen) / kWaveformBarsCount;
		const auto to = std::max(
			from + 1,
			((i + 1) * srcLen) / kWaveformBarsCount);
		auto peak = 0;
		for (auto j = from; j < std::min(to, srcLen); ++j) {
			peak = std::max(peak, int(std::max<signed char>(0, wf[j])));
		}
		const auto pct = 16 + int(std::lround((84.0 * peak) / maxVal));
		bars[i] = std::clamp(pct, 16, 100);
	}
	return bars;
}

struct LocationKey {
	uint64 type = 0;
	uint64 id = 0;

	bool operator<(const LocationKey &other) const {
		return std::tie(type, id) < std::tie(other.type, other.id);
	}
};

[[nodiscard]] std::optional<LocationKey> ComputeLocationKey(
		const Export::Data::FileLocation &value) {
	if (!value) {
		return std::nullopt;
	}
	auto result = LocationKey();
	result.type = uint64(value.dcId);
	auto valid = true;
	value.data.match([&](const MTPDinputDocumentFileLocation &data) {
		const auto letter = data.vthumb_size().v.isEmpty()
			? char(0)
			: data.vthumb_size().v[0];
		result.type |= (2ULL << 24);
		result.type |= (uint64(uint32(letter)) << 16);
		result.id = data.vid().v;
	}, [&](const MTPDinputPhotoFileLocation &data) {
		const auto letter = data.vthumb_size().v.isEmpty()
			? char(0)
			: data.vthumb_size().v[0];
		result.type |= (6ULL << 24);
		result.type |= (uint64(uint32(letter)) << 16);
		result.id = data.vid().v;
	}, [&](const MTPDinputPeerPhotoFileLocation &data) {
		result.type |= (7ULL << 24);
		result.id = uint64(data.vphoto_id().v);
	}, [&](const auto &) {
		valid = false;
	});
	return valid ? std::make_optional(result) : std::nullopt;
}

struct WebPagePreview {
	QString url;
	QString displayUrl;
	QString siteName;
	QString title;
	QString description;
	std::optional<Export::Data::Photo> photo;
};

struct DiceInfo {
	QString emoticon;
	int value = 0;
};

struct ReplyPreview {
	PeerId senderId = 0;
	QString senderName;
	QString snippet;
	QString thumbRelPath;
};

struct RawMessageExtra {
	uint64 groupedId = 0;
	QString replyQuote;
	QString externalReplySender;
	PeerId externalReplyPeerId = 0;
	QString fromRank;
	int32 replyToTopId = 0;
	bool hideImplicitReply = false;
	int32 views = 0;
	int32 forwards = 0;
	VoiceWaveform waveform;
	std::optional<WebPagePreview> webPage;
	std::optional<DiceInfo> dice;
	std::set<int> completedTodoIds;
};

struct ExportItem {
	Export::Data::Message msg;
	uint64 groupedId = 0;
	QString replyQuote;
	QString externalReplySender;
	PeerId externalReplyPeerId = 0;
	QString fromRank;
	int32 replyToTopId = 0;
	int32 views = 0;
	int32 forwards = 0;
	VoiceWaveform waveform;
	std::optional<WebPagePreview> webPage;
	std::optional<DiceInfo> dice;
	std::set<int> completedTodoIds;
};

struct SenderBadgeInfo {
	QString text;
	bool isAdmin = false;
	bool isCreator = false;
};

[[nodiscard]] uint64 PeerEmojiStatusDocId(
		Main::Session *session,
		PeerId peerId) {
	if (!session || !peerId) {
		return 0;
	}
	const auto peer = session->data().peerLoaded(peerId);
	if (!peer) {
		return 0;
	}
	const auto status = peer->emojiStatusId();
	if (status.documentId) {
		return uint64(status.documentId);
	}
	if (status.collectible && status.collectible->documentId) {
		return uint64(status.collectible->documentId);
	}
	return 0;
}

[[nodiscard]] SenderBadgeInfo ResolveSenderBadge(
		Main::Session *session,
		PeerId dialogPeerId,
		PeerId senderPeerId,
		const QString &rawFromRank) {
	if (!session || !dialogPeerId || !senderPeerId) {
		return { .text = rawFromRank.trimmed() };
	}
	const auto dialog = session->data().peerLoaded(dialogPeerId);
	const auto sender = session->data().peerLoaded(senderPeerId);
	const auto user = sender ? sender->asUser() : nullptr;
	if (dialog && user) {
		const auto uid = peerToUser(user->id);
		if (const auto channel = dialog->asChannel()) {
			if (const auto info = channel->mgInfo.get()) {
				const auto isCreator = (info->creator == user);
				const auto isAdmin = info->admins.contains(uid);
				const auto r = info->memberRanks.find(uid);
				if (isCreator || isAdmin) {
					const auto custom = (r != info->memberRanks.end()
						&& !r->second.trimmed().isEmpty())
						? r->second.trimmed()
						: rawFromRank.trimmed();
					return SenderBadgeInfo{
						.text = !custom.isEmpty()
							? custom
							: (isCreator
								? Loc(u"владелец"_q, u"owner"_q)
								: Loc(u"админ"_q, u"admin"_q)),
						.isAdmin = !isCreator,
						.isCreator = isCreator,
					};
				}
				if (r != info->memberRanks.end()
					&& !r->second.trimmed().isEmpty()) {
					return { .text = r->second.trimmed() };
				}
			}
		} else if (const auto chat = dialog->asChat()) {
			const auto isCreator = (chat->creator == uid);
			const auto isAdmin = chat->admins.contains(user);
			const auto r = chat->memberRanks.find(uid);
			if (isCreator || isAdmin) {
				const auto custom = (r != chat->memberRanks.end()
					&& !r->second.trimmed().isEmpty())
					? r->second.trimmed()
					: rawFromRank.trimmed();
				return SenderBadgeInfo{
					.text = !custom.isEmpty()
						? custom
						: (isCreator
							? Loc(u"владелец"_q, u"owner"_q)
							: Loc(u"админ"_q, u"admin"_q)),
					.isAdmin = !isCreator,
					.isCreator = isCreator,
				};
			}
			if (r != chat->memberRanks.end()
				&& !r->second.trimmed().isEmpty()) {
				return { .text = r->second.trimmed() };
			}
		}
	}
	return { .text = rawFromRank.trimmed() };
}

[[nodiscard]] bool ShouldHideReplyInLiveUi(
		not_null<HistoryItem*> item,
		HistoryView::ListWidget *list = nullptr) {
	const auto replyId = item->replyToId();
	if (!replyId) {
		return false;
	}
	if (const auto mv = item->mainView()) {
		if (!mv->displayReply() || (list && list->elementHideReply(mv))) {
			return true;
		}
	}
	if (item->topicRootId() == replyId) {
		return true;
	}
	auto &owner = item->history()->owner();
	if (const auto target = owner.message(item->history()->peer->id, replyId)) {
		if (target->isService()) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] bool HasInterveningMessage(
		not_null<Main::Session*> session,
		PeerId peerId,
		int32 prevId,
		int32 nextId,
		PeerId sameEffectiveSender,
		int32 topicRootId) {
	if (nextId <= prevId + 1) {
		return false;
	}
	const auto limit = std::min<int32>(nextId - 1, prevId + 60);
	for (auto mid = prevId + 1; mid <= limit; ++mid) {
		const auto between = session->data().message(peerId, MsgId(mid));
		if (!between) {
			continue;
		}
		if (topicRootId != 0
			&& int32(between->topicRootId().bare) != topicRootId) {
			continue;
		}
		if (between->isService()) {
			return true;
		}
		const auto bFrom = between->from() ? between->from()->id : peerId;
		if (bFrom != sameEffectiveSender) {
			return true;
		}
	}
	return false;
}

struct ChatHeaderMeta {
	QString title;
	QString subtitle;
	QString username;
	QString publicUrl;
	PeerId peerId = 0;
	bool isChannel = false;
	bool isGroup = false;
	bool isForum = false;
	bool isSelf = false;
	bool isBot = false;
};

[[nodiscard]] ChatHeaderMeta BuildChatMeta(
		not_null<PeerData*> peer,
		const QString &topicTitle,
		int exportedCount,
		const QDate &firstDate,
		const QDate &lastDate) {
	auto meta = ChatHeaderMeta();
	meta.peerId = peer->id;
	meta.isForum = peer->isForum();
	meta.isSelf = peer->isSelf();
	meta.title = peer->isSelf()
		? Loc(u"Избранное"_q, u"Saved Messages"_q)
		: peer->name();
	if (!topicTitle.isEmpty()) {
		meta.title = u"%1 — %2"_q.arg(meta.title, topicTitle);
	}
	auto parts = QStringList();
	if (const auto channel = peer->asChannel()) {
		meta.isChannel = !channel->isMegagroup();
		meta.isGroup = channel->isMegagroup();
		if (channel->hasUsername()) {
			meta.username = '@' + channel->username();
			meta.publicUrl = u"https://t.me/"_q + channel->username();
			parts.push_back(meta.username);
		}
		if (channel->membersCountKnown()) {
			const auto cnt = QLocale().toString(channel->membersCount());
			parts.push_back(meta.isChannel
				? Loc(u"%1 подписчиков"_q, u"%1 subscribers"_q).arg(cnt)
				: Loc(u"%1 участников"_q, u"%1 members"_q).arg(cnt));
		}
	} else if (const auto chat = peer->asChat()) {
		meta.isGroup = true;
		if (chat->count > 0) {
			parts.push_back(Loc(
				u"%1 участников"_q,
				u"%1 members"_q).arg(QLocale().toString(chat->count)));
		}
	} else if (const auto user = peer->asUser()) {
		meta.isBot = user->isBot();
		if (!user->username().isEmpty()) {
			meta.username = '@' + user->username();
			meta.publicUrl = u"https://t.me/"_q + user->username();
			parts.push_back(meta.username);
		}
		if (user->isBot()) {
			parts.push_back(Loc(u"бот"_q, u"bot"_q));
		}
	}
	parts.push_back(Loc(
		u"%1 сообщ."_q,
		u"%1 msgs"_q).arg(exportedCount));
	if (firstDate.isValid() && lastDate.isValid()) {
		if (firstDate == lastDate) {
			parts.push_back(firstDate.toString(u"dd.MM.yyyy"_q));
		} else {
			parts.push_back(u"%1 – %2"_q.arg(
				firstDate.toString(u"dd.MM.yyyy"_q),
				lastDate.toString(u"dd.MM.yyyy"_q)));
		}
	}
	meta.subtitle = parts.join(u" · "_q);
	return meta;
}

[[nodiscard]] QString SummarizeExportMessage(
		const Export::Data::Message &m,
		const std::optional<DiceInfo> &dice = std::nullopt) {
	if (!m.text.empty()) {
		auto out = QString();
		for (const auto &part : m.text) {
			out += QString::fromUtf8(part.text);
			if (out.size() > 120) {
				break;
			}
		}
		out = out.simplified();
		if (out.size() > 105) {
			out = out.left(105) + u"…"_q;
		}
		if (!out.isEmpty()) {
			return out;
		}
	}
	if (dice) {
		return u"%1 (%2)"_q.arg(dice->emoticon).arg(dice->value);
	}
	return v::match(
		m.media.content,
		[](const Export::Data::Photo &) {
			return Loc(u"Фотография"_q, u"Photo"_q);
		},
		[](const Export::Data::Document &doc) {
			if (doc.isSticker) {
				return doc.stickerEmoji.isEmpty()
					? Loc(u"Стикер"_q, u"Sticker"_q)
					: (QString::fromUtf8(doc.stickerEmoji) + ' '
						+ Loc(u"Стикер"_q, u"Sticker"_q));
			} else if (doc.isVideoMessage) {
				return Loc(u"Видеосообщение"_q, u"Video message"_q);
			} else if (doc.isVoiceMessage) {
				return Loc(u"Голосовое сообщение"_q, u"Voice message"_q);
			} else if (doc.isAnimated) {
				return u"GIF"_q;
			} else if (doc.isVideoFile) {
				return Loc(u"Видео"_q, u"Video"_q);
			} else if (doc.isAudioFile) {
				return (!doc.songTitle.isEmpty())
					? QString::fromUtf8(doc.songTitle)
					: Loc(u"Аудиозапись"_q, u"Audio"_q);
			}
			return doc.name.isEmpty()
				? Loc(u"Файл"_q, u"File"_q)
				: QString::fromUtf8(doc.name);
		},
		[](const Export::Data::Poll &p) {
			auto q = QString();
			for (const auto &t : p.question) {
				q += QString::fromUtf8(t.text);
			}
			return q.isEmpty() ? Loc(u"Опрос"_q, u"Poll"_q) : q.simplified();
		},
		[](const Export::Data::TodoList &t) {
			auto q = QString();
			for (const auto &p : t.title) {
				q += QString::fromUtf8(p.text);
			}
			return q.isEmpty()
				? Loc(u"Список задач"_q, u"Checklist"_q)
				: q.simplified();
		},
		[](const Export::Data::SharedContact &c) {
			const auto n = QString::fromUtf8(c.info.name()).trimmed();
			return n.isEmpty() ? Loc(u"Контакт"_q, u"Contact"_q) : n;
		},
		[](const Export::Data::GeoPoint &) {
			return Loc(u"Геопозиция"_q, u"Location"_q);
		},
		[](const Export::Data::Venue &v) {
			return QString::fromUtf8(v.title);
		},
		[](const Export::Data::Game &g) {
			return QString::fromUtf8(g.title);
		},
		[](const Export::Data::Invoice &inv) {
			return QString::fromUtf8(inv.title);
		},
		[](const Export::Data::GiveawayStart &) {
			return Loc(u"Розыгрыш"_q, u"Giveaway"_q);
		},
		[](const Export::Data::GiveawayResults &) {
			return Loc(u"Итоги розыгрыша"_q, u"Giveaway results"_q);
		},
		[](const Export::Data::PaidMedia &) {
			return Loc(u"Платный контент"_q, u"Paid media"_q);
		},
		[](const auto &) {
			return Loc(u"Сообщение"_q, u"Message"_q);
		});
}

[[nodiscard]] QString SummarizeHistoryItem(not_null<HistoryItem*> item) {
	const auto txt = item->originalText().text.simplified();
	if (!txt.isEmpty()) {
		return (txt.size() > 105) ? (txt.left(105) + u"…"_q) : txt;
	}
	if (const auto media = item->media()) {
		if (media->photo()) {
			return Loc(u"Фотография"_q, u"Photo"_q);
		} else if (const auto doc = media->document()) {
			if (doc->sticker()) {
				return Loc(u"Стикер"_q, u"Sticker"_q);
			} else if (doc->isVideoMessage()) {
				return Loc(u"Видеосообщение"_q, u"Video message"_q);
			} else if (doc->isVoiceMessage()) {
				return Loc(u"Голосовое сообщение"_q, u"Voice message"_q);
			} else if (doc->isAnimation()) {
				return u"GIF"_q;
			} else if (doc->isVideoFile()) {
				return Loc(u"Видео"_q, u"Video"_q);
			}
			return doc->filename().isEmpty()
				? Loc(u"Файл"_q, u"File"_q)
				: doc->filename();
		} else if (media->poll()) {
			return Loc(u"Опрос"_q, u"Poll"_q);
		}
	}
	return Loc(u"Сообщение"_q, u"Message"_q);
}

[[nodiscard]] QString ExtractMediaThumbPath(const Export::Data::Media &media) {
	return v::match(
		media.content,
		[](const Export::Data::Photo &p) {
			return p.image.file.relativePath;
		},
		[](const Export::Data::Document &d) {
			if (!d.thumb.file.relativePath.isEmpty()) {
				return d.thumb.file.relativePath;
			}
			if (d.isSticker
				&& !d.file.relativePath.isEmpty()
				&& !d.file.relativePath.endsWith(u".webm"_q, Qt::CaseInsensitive)
				&& !d.file.relativePath.endsWith(u".tgs"_q, Qt::CaseInsensitive)) {
				return d.file.relativePath;
			}
			return QString();
		},
		[](const auto &) {
			return QString();
		});
}

template <typename TextCallback, typename PhotoCallback, typename DocCallback>
void VisitRichBlocks(
		Export::Data::RichMessage &message,
		std::vector<Export::Data::RichBlock> &blocks,
		TextCallback &onText,
		PhotoCallback &onPhoto,
		DocCallback &onDoc) {
	using Kind = Export::Data::RichBlock::Kind;
	for (auto &block : blocks) {
		onText(block.text);
		onText(block.quoteCaption);
		onText(block.caption.text);
		onText(block.caption.credit);
		for (auto &item : block.listItems) {
			if (item.text) {
				onText(*item.text);
			}
			VisitRichBlocks(message, item.blocks, onText, onPhoto, onDoc);
		}
		for (auto &row : block.tableRows) {
			for (auto &cell : row.cells) {
				if (cell.text) {
					onText(*cell.text);
				}
			}
		}
		for (auto &btn : block.buttons) {
			onText(btn);
		}
		if (block.photoId) {
			if (const auto it = message.photos.find(block.photoId)
				; it != message.photos.end()) {
				onPhoto(it->second);
			}
		}
		if (block.posterPhotoId) {
			if (const auto it = message.photos.find(*block.posterPhotoId)
				; it != message.photos.end()) {
				onPhoto(it->second);
			}
		}
		if (block.authorPhotoId) {
			if (const auto it = message.photos.find(block.authorPhotoId)
				; it != message.photos.end()) {
				onPhoto(it->second);
			}
		}
		if (block.documentId) {
			if (const auto it = message.documents.find(block.documentId)
				; it != message.documents.end()) {
				onDoc(it->second);
			}
		}
		for (const auto &article : block.relatedArticles) {
			if (article.photoId) {
				if (const auto it = message.photos.find(*article.photoId)
					; it != message.photos.end()) {
					onPhoto(it->second);
				}
			}
		}
		if (!block.blocks.empty()
			|| block.kind == Kind::Cover
			|| block.kind == Kind::Collage
			|| block.kind == Kind::Slideshow
			|| block.kind == Kind::Details
			|| block.kind == Kind::EmbedPost
			|| block.kind == Kind::Quote) {
			VisitRichBlocks(message, block.blocks, onText, onPhoto, onDoc);
		}
	}
}

void VisitRichTextTree(
		Export::Data::RichText &text,
		const Fn<void(Export::Data::RichText &)> &callback) {
	callback(text);
	for (auto &child : text.children) {
		VisitRichTextTree(child, callback);
	}
	for (auto &child : text.oldChildren) {
		VisitRichTextTree(child, callback);
	}
}

[[nodiscard]] QByteArray BuildCaelestiaThemeCss() {
	auto &tm = ThemeManager::Instance();
	const auto scheme = tm.currentScheme();
	const auto bg = tm.surfaceColor();
	const auto surfLow = tm.surfaceContainerLowColor();
	const auto surf = tm.surfaceContainerColor();
	const auto surfHigh = tm.surfaceContainerHighColor();
	const auto primary = tm.primaryColor();
	const auto primaryCont = tm.primaryContainerColor();
	const auto onPrimaryCont = tm.onPrimaryContainerColor();
	const auto outline = tm.outlineVariantColor();
	const auto textCol = scheme.dark ? QColor(242, 243, 248) : QColor(22, 24, 30);
	const auto mutedCol = scheme.dark ? QColor(148, 156, 174) : QColor(98, 106, 122);

	auto css = QByteArray("html[data-theme=\"caelestia\"] {\n");
	css.append("  --bg: ").append(CssColorHex(bg)).append(";\n");
	css.append("  --bg-grad: radial-gradient(circle at 15% 18%, ")
		.append(CssColorRgba(primary, scheme.dark ? 0.12 : 0.14))
		.append(", transparent 52%), radial-gradient(circle at 84% 80%, ")
		.append(CssColorRgba(primaryCont, scheme.dark ? 0.22 : 0.28))
		.append(", transparent 55%), ").append(CssColorHex(bg)).append(";\n");
	css.append("  --bg-pattern-opacity: ")
		.append(scheme.dark ? "0.055" : "0.075").append(";\n");
	css.append("  --header-bg: ").append(CssColorRgba(surfLow, 0.90)).append(";\n");
	css.append("  --header-border: ").append(CssColorRgba(outline, 0.32)).append(";\n");
	css.append("  --bubble-in: ").append(CssColorHex(surf)).append(";\n");
	css.append("  --bubble-out: ").append(CssColorHex(primaryCont)).append(";\n");
	css.append("  --bubble-out-text: ").append(CssColorHex(onPrimaryCont)).append(";\n");
	css.append("  --text: ").append(CssColorHex(textCol)).append(";\n");
	css.append("  --text-muted: ").append(CssColorHex(mutedCol)).append(";\n");
	css.append("  --accent: ").append(CssColorHex(primary)).append(";\n");
	css.append("  --accent-soft: ").append(CssColorRgba(primary, 0.16)).append(";\n");
	css.append("  --reply-bg: ").append(CssColorRgba(primary, 0.12)).append(";\n");
	css.append("  --reply-out-bg: ")
		.append(CssColorRgba(onPrimaryCont, 0.10)).append(";\n");
	css.append("  --code-bg: ")
		.append(scheme.dark ? "rgba(0,0,0,0.30)" : "rgba(0,0,0,0.06)").append(";\n");
	css.append("  --code-header: ")
		.append(scheme.dark ? "rgba(0,0,0,0.42)" : "rgba(0,0,0,0.10)").append(";\n");
	css.append("  --date-pill: ").append(CssColorRgba(surfHigh, 0.80)).append(";\n");
	css.append("  --date-pill-text: ").append(CssColorHex(textCol)).append(";\n");
	css.append("  --reaction-bg: ").append(CssColorRgba(primary, 0.15)).append(";\n");
	css.append("  --reaction-out-bg: ")
		.append(CssColorRgba(onPrimaryCont, 0.14)).append(";\n");
	css.append("  --btn-bg: ").append(CssColorRgba(surfHigh, 0.86)).append(";\n");
	css.append("  --card-bg: ").append(CssColorRgba(primary, 0.08)).append(";\n");
	css.append("  --input-bg: ").append(CssColorRgba(surfHigh, 0.72)).append(";\n");
	css.append("  --tick: ").append(CssColorHex(primary)).append(";\n");
	css.append("}\n");
	return css;
}

[[nodiscard]] QByteArray BuildCss() {
	auto css = QByteArrayLiteral(R"CSS(
:root, html[data-theme="dark"] {
  --bg: #0e1621;
  --bg-grad: radial-gradient(ellipse at 18% 15%, rgba(45, 92, 145, 0.22), transparent 55%),
    radial-gradient(ellipse at 82% 85%, rgba(33, 72, 114, 0.20), transparent 55%),
    #0e1621;
  --bg-pattern-opacity: 0.055;
  --header-bg: rgba(23, 33, 43, 0.90);
  --header-border: rgba(255, 255, 255, 0.07);
  --bubble-in: #182533;
  --bubble-out: #2b5278;
  --bubble-out-text: #f5f5f5;
  --text: #f5f5f5;
  --text-muted: #8696a8;
  --accent: #64b5ef;
  --accent-soft: rgba(100, 181, 239, 0.15);
  --reply-bg: rgba(100, 181, 239, 0.11);
  --reply-out-bg: rgba(255, 255, 255, 0.11);
  --code-bg: rgba(0, 0, 0, 0.28);
  --code-header: rgba(0, 0, 0, 0.38);
  --date-pill: rgba(17, 26, 36, 0.74);
  --date-pill-text: #ffffff;
  --reaction-bg: rgba(100, 181, 239, 0.14);
  --reaction-out-bg: rgba(255, 255, 255, 0.15);
  --btn-bg: rgba(24, 37, 51, 0.82);
  --card-bg: rgba(255, 255, 255, 0.055);
  --shadow: 0 1px 2.5px rgba(0, 0, 0, 0.34);
  --input-bg: rgba(255, 255, 255, 0.075);
  --scroll-thumb: rgba(255, 255, 255, 0.18);
  --tick: #69bdfa;
}
html[data-theme="light"] {
  --bg: #99ba92;
  --bg-grad: linear-gradient(135deg, #d4e4c3 0%, #99ba92 48%, #b9d3a8 100%);
  --bg-pattern-opacity: 0.11;
  --header-bg: rgba(255, 255, 255, 0.92);
  --header-border: rgba(0, 0, 0, 0.08);
  --bubble-in: #ffffff;
  --bubble-out: #eeffde;
  --bubble-out-text: #111b21;
  --text: #111b21;
  --text-muted: #6e7f8a;
  --accent: #168acd;
  --accent-soft: rgba(22, 138, 205, 0.12);
  --reply-bg: rgba(22, 138, 205, 0.09);
  --reply-out-bg: rgba(74, 169, 72, 0.13);
  --code-bg: rgba(0, 0, 0, 0.055);
  --code-header: rgba(0, 0, 0, 0.085);
  --date-pill: rgba(58, 88, 55, 0.54);
  --date-pill-text: #ffffff;
  --reaction-bg: rgba(22, 138, 205, 0.11);
  --reaction-out-bg: rgba(74, 169, 72, 0.16);
  --btn-bg: rgba(255, 255, 255, 0.88);
  --card-bg: rgba(0, 0, 0, 0.042);
  --shadow: 0 1px 2px rgba(26, 47, 23, 0.14);
  --input-bg: rgba(0, 0, 0, 0.06);
  --scroll-thumb: rgba(0, 0, 0, 0.22);
  --tick: #4fae4e;
}
html[data-theme="amoled"] {
  --bg: #000000;
  --bg-grad: #000000;
  --bg-pattern-opacity: 0.04;
  --header-bg: rgba(12, 14, 18, 0.92);
  --header-border: rgba(255, 255, 255, 0.08);
  --bubble-in: #14171d;
  --bubble-out: #1c3a5e;
  --bubble-out-text: #f5f5f5;
  --text: #f3f4f6;
  --text-muted: #7f8b99;
  --accent: #5eb5f7;
  --accent-soft: rgba(94, 181, 247, 0.15);
  --reply-bg: rgba(94, 181, 247, 0.11);
  --reply-out-bg: rgba(255, 255, 255, 0.10);
  --code-bg: rgba(255, 255, 255, 0.05);
  --code-header: rgba(255, 255, 255, 0.08);
  --date-pill: rgba(26, 30, 38, 0.85);
  --date-pill-text: #ffffff;
  --reaction-bg: rgba(94, 181, 247, 0.14);
  --reaction-out-bg: rgba(255, 255, 255, 0.14);
  --btn-bg: rgba(24, 28, 36, 0.90);
  --card-bg: rgba(255, 255, 255, 0.05);
  --shadow: 0 1px 2px rgba(0, 0, 0, 0.6);
  --input-bg: rgba(255, 255, 255, 0.08);
  --scroll-thumb: rgba(255, 255, 255, 0.20);
  --tick: #5eb5f7;
}
* { box-sizing: border-box; }
::-webkit-scrollbar { width: 7px; height: 7px; }
::-webkit-scrollbar-thumb { background: var(--scroll-thumb); border-radius: 6px; }
html, body {
  margin: 0;
  padding: 0;
  min-height: 100%;
  background: var(--bg);
  background-image: var(--bg-grad);
  background-attachment: fixed;
  color: var(--text);
  font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, "Inter", "Noto Sans", "Helvetica Neue", Arial, sans-serif;
  font-size: 14.5px;
  line-height: 1.38;
  -webkit-font-smoothing: antialiased;
}
body::before {
  content: "";
  position: fixed;
  inset: 0;
  pointer-events: none;
  z-index: 0;
  opacity: var(--bg-pattern-opacity);
  background-size: 180px 180px;
  background-image: url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='180' height='180' viewBox='0 0 180 180' fill='none' stroke='%23888' stroke-width='1.5' stroke-linecap='round' stroke-linejoin='round'%3E%3Cpath d='M24 30l18-7-6 19-4-6-8-6z'/%3E%3Ccircle cx='96' cy='28' r='9'/%3E%3Cpath d='M96 15v4M96 37v4M83 28h4M105 28h4'/%3E%3Crect x='138' y='20' width='22' height='16' rx='4'/%3E%3Ccircle cx='149' cy='28' r='3.5'/%3E%3Cpath d='M34 94c0-5 4-9 10-9h12c6 0 10 4 10 9s-4 9-10 9h-7l-7 5v-5c-5-1-8-4-8-9z'/%3E%3Cpath d='M108 86l4 8 9 1-6.5 6 1.5 9-8-4.5-8 4.5 1.5-9-6.5-6 9-1z'/%3E%3Cpath d='M150 96v14a4 4 0 1 1-3-3.8V93l12-3v13a4 4 0 1 1-3-3.8V94z'/%3E%3Cpath d='M28 152c-4-4-4-10 0-13 3-3 8-2 10 1 2-3 7-4 10-1 4 3 4 9 0 13l-10 9-10-9z'/%3E%3Cpath d='M92 146h22a4 4 0 0 1 4 4v12a4 4 0 0 1-4 4H92a4 4 0 0 1-4-4v-12a4 4 0 0 1 4-4zm4-5h14'/%3E%3C/svg%3E");
}
a { color: var(--accent); text-decoration: none; }
a:hover { text-decoration: underline; }
svg.ico { width: 17px; height: 17px; flex-shrink: 0; vertical-align: middle; }

.topbar {
  position: sticky;
  top: 0;
  z-index: 50;
  background: var(--header-bg);
  backdrop-filter: blur(18px);
  -webkit-backdrop-filter: blur(18px);
  border-bottom: 1px solid var(--header-border);
}
.topbar-main {
  max-width: 980px;
  margin: 0 auto;
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  padding: 8px 16px;
}
.topbar-left {
  display: flex;
  align-items: center;
  gap: 12px;
  min-width: 0;
  cursor: pointer;
  padding: 3px 8px 3px 3px;
  border-radius: 12px;
  transition: background 0.15s;
}
.topbar-left:hover { background: var(--input-bg); }
.topbar-meta { min-width: 0; }
.topbar-title {
  font-size: 15.5px;
  font-weight: 600;
  display: flex;
  align-items: center;
  gap: 6px;
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}
.chat-badge {
  font-size: 10.5px;
  font-weight: 600;
  text-transform: uppercase;
  letter-spacing: 0.3px;
  padding: 1px 6px;
  border-radius: 5px;
  background: var(--accent-soft);
  color: var(--accent);
  flex-shrink: 0;
}
.topbar-sub {
  font-size: 12.4px;
  color: var(--text-muted);
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}
.topbar-actions {
  display: flex;
  align-items: center;
  gap: 7px;
  flex-shrink: 0;
}
.search-box {
  display: flex;
  align-items: center;
  gap: 5px;
  background: var(--input-bg);
  border-radius: 20px;
  padding: 4px 10px;
  border: 1px solid transparent;
  transition: border-color 0.15s, background 0.15s;
}
.search-box:focus-within { border-color: var(--accent); }
.search-box input {
  background: transparent;
  border: none;
  outline: none;
  color: var(--text);
  font-size: 13.2px;
  width: 155px;
}
.search-box input::placeholder { color: var(--text-muted); }
.search-count { font-size: 11.5px; color: var(--text-muted); white-space: nowrap; }
.search-nav-btn {
  display: none;
  align-items: center;
  justify-content: center;
  width: 22px;
  height: 22px;
  border-radius: 50%;
  border: none;
  background: transparent;
  color: var(--text-muted);
  cursor: pointer;
  padding: 0;
}
.search-nav-btn:hover { background: var(--accent-soft); color: var(--text); }
.search-box.has-query .search-nav-btn { display: inline-flex; }

.icon-btn, .pill-btn {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  gap: 5px;
  height: 34px;
  border-radius: 17px;
  border: none;
  background: var(--input-bg);
  color: var(--text);
  cursor: pointer;
  font-size: 12.5px;
  font-weight: 500;
  padding: 0 11px;
  transition: background 0.15s, color 0.15s;
}
.icon-btn { width: 34px; padding: 0; border-radius: 50%; }
.icon-btn:hover, .pill-btn:hover, .pill-btn.active {
  background: var(--accent-soft);
  color: var(--accent);
}

.filter-bar {
  display: none;
  max-width: 980px;
  margin: 0 auto;
  padding: 0 16px 8px;
  gap: 6px;
  flex-wrap: wrap;
  align-items: center;
}
.filter-bar.open { display: flex; }
.filter-chip {
  border: none;
  background: var(--input-bg);
  color: var(--text-muted);
  font-size: 12.2px;
  font-weight: 500;
  padding: 4px 11px;
  border-radius: 999px;
  cursor: pointer;
  transition: background 0.15s, color 0.15s;
}
.filter-chip:hover { color: var(--text); }
.filter-chip.active { background: var(--accent); color: #fff; }
.sender-filter-tag {
  display: none;
  align-items: center;
  gap: 6px;
  background: var(--accent-soft);
  color: var(--accent);
  font-size: 12.2px;
  font-weight: 600;
  padding: 3px 10px;
  border-radius: 999px;
}
.sender-filter-tag.active { display: inline-flex; }
.sender-filter-tag button {
  border: none;
  background: transparent;
  color: inherit;
  cursor: pointer;
  padding: 0;
  font-size: 14px;
  line-height: 1;
}

.avatar {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  border-radius: 50%;
  overflow: hidden;
  flex-shrink: 0;
  color: #fff;
  font-weight: 600;
  user-select: none;
  object-fit: cover;
  letter-spacing: 0.3px;
}
.avatar.forum { border-radius: 13px; }
.avatar-72 { width: 72px; height: 72px; font-size: 26px; }
.avatar-42 { width: 42px; height: 42px; font-size: 15.5px; }
.avatar-38 { width: 38px; height: 38px; font-size: 14px; cursor: pointer; transition: transform 0.12s; }
.avatar-38:hover { transform: scale(1.05); }
.avatar-32 { width: 32px; height: 32px; font-size: 12.5px; }
.avatar-18 { width: 18px; height: 18px; font-size: 9px; vertical-align: middle; }
.av-saved { background: linear-gradient(135deg, #54b7f8, #2787e3); }
.av-c0 { background: linear-gradient(135deg, #ff8469, #e14b42); }
.av-c1 { background: linear-gradient(135deg, #74dc6e, #3ba345); }
.av-c2 { background: linear-gradient(135deg, #ffc14d, #e5811b); }
.av-c3 { background: linear-gradient(135deg, #63baf9, #2b83d6); }
.av-c4 { background: linear-gradient(135deg, #b88cf9, #774fd4); }
.av-c5 { background: linear-gradient(135deg, #f57eb7, #cb4282); }
.av-c6 { background: linear-gradient(135deg, #58d5df, #239ab1); }
.av-c7 { background: linear-gradient(135deg, #ffa45e, #de6828); }

.peer-c0 { color: #ff7267; }
.peer-c1 { color: #59cd5c; }
.peer-c2 { color: #f6a438; }
.peer-c3 { color: #5fb4f9; }
.peer-c4 { color: #b48aff; }
.peer-c5 { color: #f177af; }
.peer-c6 { color: #4fc9d9; }
.peer-c7 { color: #ff9752; }
html[data-theme="light"] .peer-c0 { color: #c9392f; }
html[data-theme="light"] .peer-c1 { color: #2b8c32; }
html[data-theme="light"] .peer-c2 { color: #c46e08; }
html[data-theme="light"] .peer-c3 { color: #1674c2; }
html[data-theme="light"] .peer-c4 { color: #6a3fc4; }
html[data-theme="light"] .peer-c5 { color: #b53474; }
html[data-theme="light"] .peer-c6 { color: #138798; }
html[data-theme="light"] .peer-c7 { color: #c95817; }

.chat-stream {
  position: relative;
  z-index: 1;
  max-width: 780px;
  margin: 0 auto;
  padding: 14px 14px 56px;
  display: flex;
  flex-direction: column;
  gap: 2px;
}
.chat-stream.channel-stream { max-width: 660px; }

.date-divider {
  position: sticky;
  top: 62px;
  z-index: 15;
  display: flex;
  justify-content: center;
  margin: 12px 0 6px;
  pointer-events: none;
}
.date-pill {
  background: var(--date-pill);
  color: var(--date-pill-text);
  font-size: 12.4px;
  font-weight: 600;
  padding: 3px 12px;
  border-radius: 999px;
  backdrop-filter: blur(10px);
  -webkit-backdrop-filter: blur(10px);
  box-shadow: 0 1px 3px rgba(0, 0, 0, 0.16);
}
.service-row {
  display: flex;
  justify-content: center;
  margin: 7px 0;
}
.service-pill {
  background: var(--date-pill);
  color: var(--date-pill-text);
  font-size: 12.5px;
  padding: 5px 14px;
  border-radius: 14px;
  text-align: center;
  max-width: 86%;
  backdrop-filter: blur(8px);
}
.service-pill img.service-photo {
  display: block;
  width: 72px;
  height: 72px;
  border-radius: 50%;
  object-fit: cover;
  margin: 8px auto 2px;
}

.msg-row {
  position: relative;
  display: flex;
  align-items: flex-end;
  gap: 8px;
  margin-top: 1px;
}
.msg-row.group-start { margin-top: 8px; }
.msg-row.out { justify-content: flex-end; }
.msg-row.in { justify-content: flex-start; }
.msg-row.flash .bubble {
  box-shadow: 0 0 0 2.5px var(--accent), 0 4px 18px rgba(0, 0, 0, 0.35);
  transition: box-shadow 0.35s;
}
.msg-avatar-slot {
  width: 38px;
  flex-shrink: 0;
  display: flex;
  align-items: flex-end;
}
.msg-col {
  position: relative;
  display: flex;
  flex-direction: column;
  max-width: min(540px, calc(100% - 52px));
  min-width: 0;
}
.channel-stream .msg-col { max-width: min(590px, 100%); }
.msg-row.out .msg-col {
  align-items: flex-end;
  max-width: min(540px, 85%);
}

.bubble {
  position: relative;
  background: var(--bubble-in);
  border-radius: 15px;
  padding: 6px 10px 6px;
  box-shadow: var(--shadow);
  min-width: 76px;
  max-width: 100%;
  word-wrap: break-word;
  overflow-wrap: anywhere;
}
.msg-row.out .bubble {
  background: var(--bubble-out);
  color: var(--bubble-out-text);
}
.msg-row.in:not(.group-start) .bubble { border-top-left-radius: 6px; }
.msg-row.in:not(.group-end) .bubble { border-bottom-left-radius: 6px; }
.msg-row.in.group-end .bubble { border-bottom-left-radius: 3px; }
.msg-row.out:not(.group-start) .bubble { border-top-right-radius: 6px; }
.msg-row.out:not(.group-end) .bubble { border-bottom-right-radius: 6px; }
.msg-row.out.group-end .bubble { border-bottom-right-radius: 3px; }

.bubble.sticker-only, .bubble.round-only {
  background: transparent !important;
  box-shadow: none !important;
  padding: 2px 4px;
}
.bubble.media-bleed {
  padding: 3px;
  overflow: hidden;
}
.bubble.media-bleed .media-wrap,
.bubble.media-bleed .album-grid { margin: 0; }
.bubble.media-bleed .msg-footer.overlay-footer {
  position: absolute;
  right: 9px;
  bottom: 8px;
  margin: 0;
  background: rgba(0, 0, 0, 0.52);
  backdrop-filter: blur(6px);
  padding: 2px 7px;
  border-radius: 999px;
  z-index: 4;
}
.bubble.media-bleed .msg-footer.overlay-footer .msg-meta,
.bubble.media-bleed .msg-footer.overlay-footer .ticks {
  color: #ffffff;
}

.bubble-tail {
  position: absolute;
  bottom: 0;
  width: 11px;
  height: 18px;
  pointer-events: none;
}
.msg-row.in .bubble-tail { left: -8px; color: var(--bubble-in); }
.msg-row.out .bubble-tail { right: -8px; color: var(--bubble-out); transform: scaleX(-1); }

.hover-actions {
  position: absolute;
  top: 4px;
  right: -62px;
  display: flex;
  gap: 3px;
  opacity: 0;
  pointer-events: none;
  transition: opacity 0.14s;
  z-index: 6;
}
.msg-row.out .hover-actions { right: auto; left: -62px; }
.msg-col:hover .hover-actions { opacity: 1; pointer-events: auto; }
.mini-act-btn {
  width: 27px;
  height: 27px;
  border-radius: 50%;
  border: none;
  background: var(--header-bg);
  color: var(--text-muted);
  box-shadow: var(--shadow);
  cursor: pointer;
  display: inline-flex;
  align-items: center;
  justify-content: center;
  padding: 0;
}
.mini-act-btn:hover { color: var(--accent); }
@media (max-width: 680px) { .hover-actions { display: none; } }

.sender-name {
  font-size: 13.4px;
  font-weight: 600;
  margin-bottom: 2px;
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 10px;
}
.sender-main {
  display: inline-flex;
  align-items: center;
  gap: 5px;
  min-width: 0;
}
.sender-link {
  color: inherit;
  cursor: pointer;
  text-decoration: none !important;
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}
.sender-link:hover { opacity: 0.85; }
.status-emoji {
  width: 17px;
  height: 17px;
  vertical-align: -3px;
  flex-shrink: 0;
}
.sender-rank {
  font-size: 11.8px;
  font-weight: 400;
  color: var(--text-muted);
  white-space: nowrap;
  flex-shrink: 0;
  margin-left: auto;
}
.sender-rank.admin, .sender-rank.owner {
  font-size: 10.8px;
  font-weight: 600;
  padding: 1px 6px;
  border-radius: 999px;
  background: var(--accent-soft);
  color: var(--accent);
}
.via-bot { font-weight: 400; font-size: 12.2px; color: var(--text-muted); }

.fwd-box {
  font-size: 12.8px;
  color: var(--accent);
  margin-bottom: 4px;
  display: flex;
  align-items: center;
  gap: 5px;
  flex-wrap: wrap;
}
.fwd-box a { font-weight: 600; }
.fwd-date { color: var(--text-muted); font-size: 11.4px; }

.reply-box {
  display: flex;
  align-items: center;
  gap: 8px;
  border-left: 3px solid var(--accent);
  background: var(--reply-bg);
  border-radius: 6px;
  padding: 4px 8px;
  margin: 2px 0 6px;
  text-decoration: none !important;
  cursor: pointer;
  min-width: 0;
  transition: background 0.15s;
}
.reply-box:hover { filter: brightness(1.06); }
.msg-row.out .reply-box { background: var(--reply-out-bg); }
.reply-thumb {
  width: 34px;
  height: 34px;
  border-radius: 5px;
  object-fit: cover;
  flex-shrink: 0;
}
.reply-content { min-width: 0; flex: 1; }
.reply-author {
  font-size: 12.4px;
  font-weight: 600;
  display: flex;
  align-items: center;
  gap: 4px;
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}
.reply-quote-badge {
  font-size: 11px;
  opacity: 0.78;
}
.reply-text {
  font-size: 12.7px;
  color: var(--text);
  opacity: 0.88;
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}

.msg-text {
  white-space: pre-wrap;
  word-break: break-word;
}
.msg-text code {
  font-family: "JetBrains Mono", "Fira Code", Menlo, Consolas, monospace;
  font-size: 12.9px;
  background: var(--code-bg);
  padding: 1px 5px;
  border-radius: 4px;
  cursor: pointer;
}
.pre-wrap {
  margin: 6px 0;
  border-radius: 8px;
  overflow: hidden;
  background: var(--code-bg);
  border: 1px solid var(--header-border);
}
.pre-head {
  display: flex;
  justify-content: space-between;
  align-items: center;
  padding: 4px 10px;
  background: var(--code-header);
  font-size: 11.5px;
  font-weight: 600;
  color: var(--text-muted);
}
.pre-copy {
  background: transparent;
  border: none;
  color: var(--accent);
  font-size: 11.5px;
  font-weight: 600;
  cursor: pointer;
  padding: 0;
}
.pre-wrap pre {
  margin: 0;
  padding: 8px 10px;
  overflow-x: auto;
  font-family: "JetBrains Mono", "Fira Code", Menlo, Consolas, monospace;
  font-size: 12.7px;
  line-height: 1.45;
  white-space: pre;
}
blockquote.tg-quote {
  position: relative;
  margin: 5px 0;
  padding: 5px 10px;
  border-left: 3px solid var(--accent);
  background: var(--reply-bg);
  border-radius: 6px;
}
.msg-row.out blockquote.tg-quote { background: var(--reply-out-bg); }
.spoiler {
  background: rgba(135, 150, 170, 0.36);
  color: transparent;
  border-radius: 4px;
  padding: 0 3px;
  cursor: pointer;
  transition: color 0.2s, background 0.2s;
  user-select: none;
}
.spoiler.revealed {
  background: transparent;
  color: inherit;
  user-select: text;
}
.tag-chip {
  color: var(--accent);
  cursor: pointer;
}
.tag-chip:hover { text-decoration: underline; }
.custom-emoji {
  width: 20px;
  height: 20px;
  vertical-align: -4px;
  object-fit: contain;
  display: inline-block;
}

.media-wrap { margin: 3px 0 5px; }
.media-item {
  position: relative;
  display: block;
  width: 100%;
  padding: 0;
  border: none;
  background: rgba(0, 0, 0, 0.14);
  cursor: zoom-in;
  border-radius: 11px;
  overflow: hidden;
}
.media-item img, .media-item video {
  display: block;
  width: 100%;
  max-height: 450px;
  height: auto;
  object-fit: cover;
}
.media-item.spoilered img,
.media-item.spoilered video {
  filter: blur(24px) brightness(0.75);
  transform: scale(1.06);
  transition: filter 0.25s, transform 0.25s;
}
.media-item.spoilered.revealed img,
.media-item.spoilered.revealed video {
  filter: none;
  transform: none;
}
.spoiler-badge {
  position: absolute;
  inset: 0;
  display: flex;
  align-items: center;
  justify-content: center;
  gap: 6px;
  color: #fff;
  font-size: 13px;
  font-weight: 600;
  background: rgba(0, 0, 0, 0.24);
  text-shadow: 0 1px 4px rgba(0, 0, 0, 0.6);
}
.media-item.spoilered.revealed .spoiler-badge { display: none; }
.video-badge {
  position: absolute;
  top: 8px;
  left: 8px;
  background: rgba(0, 0, 0, 0.56);
  color: #fff;
  font-size: 11.2px;
  font-weight: 600;
  padding: 2px 7px;
  border-radius: 999px;
  display: inline-flex;
  align-items: center;
  gap: 4px;
  pointer-events: none;
}
.video-play-center {
  position: absolute;
  left: 50%;
  top: 50%;
  transform: translate(-50%, -50%);
  width: 48px;
  height: 48px;
  border-radius: 50%;
  background: rgba(0, 0, 0, 0.54);
  backdrop-filter: blur(6px);
  color: #fff;
  display: flex;
  align-items: center;
  justify-content: center;
  pointer-events: none;
}

.album-grid {
  display: grid;
  gap: 2.5px;
  border-radius: 12px;
  overflow: hidden;
  margin: 3px 0 5px;
  width: min(440px, 100%);
}
.album-grid .media-item { border-radius: 2px; height: 100%; }
.album-grid .media-item img,
.album-grid .media-item video {
  width: 100%;
  height: 100%;
  max-height: none;
  object-fit: cover;
}
.album-grid.album-2 { grid-template-columns: 1fr 1fr; }
.album-grid.album-2 .media-item { height: 230px; }
.album-grid.album-3 {
  grid-template-columns: 1.35fr 1fr;
  grid-template-rows: 158px 158px;
}
.album-grid.album-3 .media-item:first-child { grid-row: span 2; }
.album-grid.album-4 {
  grid-template-columns: 1fr 1fr;
  grid-auto-rows: 185px;
}
.album-grid.album-many {
  grid-template-columns: repeat(6, 1fr);
  grid-auto-rows: 145px;
}
.album-grid.album-many .media-item { grid-column: span 2; }
.album-grid.album-many .media-item:nth-child(1),
.album-grid.album-many .media-item:nth-child(2) {
  grid-column: span 3;
  height: 190px;
}

.round-video-wrap {
  position: relative;
  width: 236px;
  height: 236px;
  border-radius: 50%;
  cursor: pointer;
  margin: 2px 0;
  user-select: none;
}
.round-video-wrap video {
  width: 100%;
  height: 100%;
  border-radius: 50%;
  object-fit: cover;
  display: block;
  background: #000;
}
.round-ring {
  position: absolute;
  inset: -3px;
  width: calc(100% + 6px);
  height: calc(100% + 6px);
  pointer-events: none;
  transform: rotate(-90deg);
}
.round-ring circle {
  fill: none;
  stroke: var(--accent);
  stroke-width: 3;
  stroke-linecap: round;
}
.round-pill {
  position: absolute;
  left: 10px;
  bottom: 10px;
  background: rgba(0, 0, 0, 0.54);
  color: #fff;
  font-size: 11.2px;
  font-weight: 600;
  padding: 2px 8px;
  border-radius: 999px;
  display: inline-flex;
  align-items: center;
  gap: 4px;
}
.round-video-wrap.playing .video-play-center { opacity: 0; transition: opacity 0.2s; }

.sticker-img {
  display: block;
  max-width: 196px;
  max-height: 196px;
  object-fit: contain;
}
.dice-card {
  display: inline-flex;
  align-items: center;
  gap: 10px;
  padding: 6px 10px;
  border-radius: 12px;
  background: var(--card-bg);
}
.dice-emoji { font-size: 40px; line-height: 1; }
.dice-val { font-weight: 700; font-size: 16px; color: var(--accent); }

.voice-card, .audio-card, .doc-card, .call-card {
  display: flex;
  align-items: center;
  gap: 10px;
  padding: 6px 8px;
  border-radius: 11px;
  background: var(--card-bg);
  min-width: 235px;
  max-width: 100%;
  text-decoration: none !important;
  color: inherit;
}
.play-circle {
  width: 40px;
  height: 40px;
  border-radius: 50%;
  border: none;
  background: var(--accent);
  color: #fff;
  cursor: pointer;
  flex-shrink: 0;
  display: inline-flex;
  align-items: center;
  justify-content: center;
  padding: 0;
}
.voice-body, .doc-body { min-width: 0; flex: 1; }
.voice-bars {
  display: flex;
  align-items: center;
  gap: 2px;
  height: 23px;
  cursor: pointer;
  padding: 2px 0;
}
.voice-bar {
  flex: 1;
  min-width: 2px;
  background: var(--text-muted);
  opacity: 0.42;
  border-radius: 2px;
  transition: background 0.08s, opacity 0.08s;
}
.voice-bar.active { background: var(--accent); opacity: 1; }
.voice-meta-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  margin-top: 2px;
}
.speed-btn {
  border: none;
  background: var(--accent-soft);
  color: var(--accent);
  font-size: 10.8px;
  font-weight: 700;
  padding: 1px 6px;
  border-radius: 6px;
  cursor: pointer;
}
.doc-title {
  font-weight: 600;
  font-size: 13.4px;
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}
.doc-sub { font-size: 11.8px; color: var(--text-muted); }

.webpage-card {
  margin-top: 6px;
  border-left: 3px solid var(--accent);
  background: var(--reply-bg);
  border-radius: 7px;
  padding: 6px 10px;
}
.msg-row.out .webpage-card { background: var(--reply-out-bg); }
.wp-site { font-size: 12px; font-weight: 600; color: var(--accent); }
.wp-title { font-size: 13.5px; font-weight: 600; margin-top: 1px; }
.wp-desc { font-size: 12.8px; opacity: 0.9; margin-top: 2px; }
.wp-photo {
  margin-top: 6px;
  max-width: 100%;
  max-height: 240px;
  border-radius: 8px;
  display: block;
  object-fit: cover;
  cursor: zoom-in;
}

.rich-article {
  margin-top: 6px;
  padding: 8px 10px;
  border-radius: 10px;
  background: var(--card-bg);
  display: flex;
  flex-direction: column;
  gap: 7px;
}
.rich-article h2, .rich-article h3, .rich-article h4 { margin: 4px 0 2px; line-height: 1.28; }
.rich-article p { margin: 0; }
.rich-article ul, .rich-article ol { margin: 2px 0; padding-left: 20px; }
.rich-article hr { border: none; border-top: 1px solid var(--header-border); margin: 4px 0; }
.rich-article table { width: 100%; border-collapse: collapse; font-size: 13px; }
.rich-article th, .rich-article td { border: 1px solid var(--header-border); padding: 5px 8px; }
.rich-article details { background: var(--reply-bg); border-radius: 7px; padding: 5px 9px; }
.rich-article summary { cursor: pointer; font-weight: 600; }

.poll-card {
  background: var(--card-bg);
  border-radius: 10px;
  padding: 8px 10px;
  min-width: 245px;
}
.poll-badge { font-size: 11px; color: var(--text-muted); text-transform: uppercase; font-weight: 600; margin-bottom: 2px; }
.poll-q { font-weight: 600; margin-bottom: 6px; }
.poll-opt { margin: 6px 0; }
.poll-opt-top { display: flex; justify-content: space-between; font-size: 13px; gap: 8px; }
.poll-bar-bg {
  height: 5px;
  border-radius: 3px;
  background: rgba(128, 128, 128, 0.24);
  overflow: hidden;
  margin-top: 3px;
}
.poll-bar-fill { height: 100%; background: var(--accent); border-radius: 3px; }
.poll-total { font-size: 11.5px; color: var(--text-muted); margin-top: 6px; }
.todo-row { display: flex; align-items: flex-start; gap: 7px; margin: 4px 0; font-size: 13.4px; }
.todo-row.done span.todo-txt { text-decoration: line-through; opacity: 0.7; }

.bot-buttons {
  display: flex;
  flex-direction: column;
  gap: 4px;
  margin-top: 5px;
}
.bot-row { display: flex; gap: 4px; }
.bot-btn {
  flex: 1;
  text-align: center;
  padding: 7px 10px;
  border-radius: 9px;
  background: var(--btn-bg);
  color: var(--text);
  font-size: 13px;
  font-weight: 500;
  text-decoration: none !important;
  box-shadow: var(--shadow);
  backdrop-filter: blur(8px);
}
.bot-btn:hover { background: var(--accent-soft); color: var(--accent); }

.msg-footer {
  display: flex;
  align-items: center;
  justify-content: flex-end;
  gap: 6px;
  margin-top: 3px;
  flex-wrap: wrap;
}
.time-inner {
  float: right;
  display: inline-flex;
  align-items: center;
  gap: 4px;
  margin: 4px -2px -2px 10px;
  font-size: 11.2px;
  line-height: 1;
  color: var(--text-muted);
  white-space: nowrap;
  user-select: none;
}
.msg-row.out .time-inner { opacity: 0.86; }
.reactions {
  display: flex;
  flex-wrap: wrap;
  gap: 4px;
  margin-right: auto;
}
.reaction-pill {
  display: inline-flex;
  align-items: center;
  gap: 4px;
  padding: 2px 7px;
  border-radius: 999px;
  background: var(--reaction-bg);
  font-size: 12px;
  font-weight: 600;
}
.msg-row.out .reaction-pill { background: var(--reaction-out-bg); }
.msg-meta {
  font-size: 11.2px;
  color: var(--text-muted);
  display: inline-flex;
  align-items: center;
  gap: 4px;
  margin-left: auto;
  white-space: nowrap;
}
.bubble.sticker-only .msg-meta,
.bubble.round-only .msg-meta {
  background: var(--date-pill);
  color: var(--date-pill-text);
  padding: 2px 8px;
  border-radius: 999px;
}
.meta-stat { display: inline-flex; align-items: center; gap: 2.5px; }
.meta-stat svg { width: 13px; height: 13px; opacity: 0.85; }
.ticks { color: var(--tick); display: inline-flex; align-items: center; }
.ticks svg { width: 15px; height: 15px; }

.scroll-bottom-fab {
  position: fixed;
  right: 22px;
  bottom: 22px;
  z-index: 45;
  width: 42px;
  height: 42px;
  border-radius: 50%;
  border: 1px solid var(--header-border);
  background: var(--header-bg);
  color: var(--text);
  box-shadow: 0 4px 14px rgba(0, 0, 0, 0.3);
  cursor: pointer;
  display: none;
  align-items: center;
  justify-content: center;
  backdrop-filter: blur(12px);
}
.scroll-bottom-fab.visible { display: inline-flex; }
.scroll-bottom-fab:hover { color: var(--accent); }

.mini-toast {
  position: fixed;
  left: 50%;
  bottom: 24px;
  transform: translateX(-50%) translateY(16px);
  background: rgba(15, 22, 30, 0.92);
  color: #fff;
  font-size: 13px;
  font-weight: 500;
  padding: 8px 16px;
  border-radius: 999px;
  box-shadow: 0 6px 20px rgba(0, 0, 0, 0.35);
  opacity: 0;
  pointer-events: none;
  transition: opacity 0.18s, transform 0.18s;
  z-index: 120;
}
.mini-toast.show { opacity: 1; transform: translateX(-50%) translateY(0); }

.modal-backdrop {
  position: fixed;
  inset: 0;
  z-index: 95;
  background: rgba(0, 0, 0, 0.62);
  backdrop-filter: blur(6px);
  display: none;
  align-items: center;
  justify-content: center;
  padding: 16px;
}
.modal-backdrop.open { display: flex; }
.info-card {
  width: min(440px, 100%);
  max-height: 86vh;
  overflow-y: auto;
  background: var(--bubble-in);
  color: var(--text);
  border-radius: 18px;
  border: 1px solid var(--header-border);
  box-shadow: 0 18px 48px rgba(0, 0, 0, 0.45);
  padding: 18px;
}
.info-top {
  display: flex;
  align-items: center;
  gap: 14px;
  padding-bottom: 14px;
  border-bottom: 1px solid var(--header-border);
}
.info-title { font-size: 17px; font-weight: 700; }
.info-sub { font-size: 12.8px; color: var(--text-muted); margin-top: 2px; }
.stats-grid {
  display: grid;
  grid-template-columns: repeat(3, 1fr);
  gap: 8px;
  margin: 14px 0;
}
.stat-box {
  background: var(--card-bg);
  border-radius: 11px;
  padding: 8px 10px;
  text-align: center;
}
.stat-num { font-size: 17px; font-weight: 700; color: var(--accent); }
.stat-lbl { font-size: 11.4px; color: var(--text-muted); }
.member-list { display: flex; flex-direction: column; gap: 4px; margin-top: 8px; }
.member-row {
  display: flex;
  align-items: center;
  gap: 10px;
  padding: 6px 8px;
  border-radius: 10px;
  cursor: pointer;
  transition: background 0.14s;
}
.member-row:hover { background: var(--card-bg); }
.member-name { flex: 1; font-weight: 600; font-size: 13.5px; min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.member-cnt { font-size: 12px; color: var(--text-muted); }

.lightbox {
  position: fixed;
  inset: 0;
  z-index: 110;
  background: rgba(5, 8, 12, 0.93);
  backdrop-filter: blur(8px);
  display: none;
  flex-direction: column;
  justify-content: space-between;
}
.lightbox.open { display: flex; }
.lb-topbar {
  display: flex;
  align-items: center;
  justify-content: space-between;
  padding: 12px 18px;
  color: #fff;
  z-index: 2;
}
.lb-counter { font-size: 13.5px; font-weight: 600; opacity: 0.9; }
.lb-actions { display: flex; align-items: center; gap: 8px; }
.lb-stage {
  position: relative;
  flex: 1;
  display: flex;
  align-items: center;
  justify-content: center;
  overflow: hidden;
  padding: 8px 56px;
}
.lb-stage img, .lb-stage video {
  max-width: 92vw;
  max-height: 78vh;
  border-radius: 6px;
  object-fit: contain;
  transition: transform 0.12s ease-out;
  user-select: none;
}
.lb-footer {
  padding: 10px 20px 16px;
  text-align: center;
  color: rgba(255, 255, 255, 0.9);
  font-size: 13.5px;
  max-width: 740px;
  margin: 0 auto;
}
.lb-btn {
  background: rgba(255, 255, 255, 0.13);
  color: #fff;
  border: none;
  border-radius: 50%;
  width: 40px;
  height: 40px;
  font-size: 18px;
  cursor: pointer;
  display: inline-flex;
  align-items: center;
  justify-content: center;
  text-decoration: none !important;
}
.lb-btn:hover { background: rgba(255, 255, 255, 0.26); }
.lb-nav { position: absolute; top: 50%; transform: translateY(-50%); width: 44px; height: 44px; }
.lb-prev { left: 14px; }
.lb-next { right: 14px; }

.filter-hidden { display: none !important; }
mark.hl {
  background: rgba(255, 212, 59, 0.42);
  color: inherit;
  border-radius: 3px;
  padding: 0 1px;
}
mark.hl.active-hl {
  background: #ff9f1c;
  color: #111;
  box-shadow: 0 0 0 2px rgba(255, 159, 28, 0.4);
}
)CSS");
	css.append(BuildCaelestiaThemeCss());
	return css;
}

[[nodiscard]] QByteArray BuildJs() {
	return QByteArrayLiteral(R"JS(
(function () {
  const root = document.documentElement;
  const themes = ['dark', 'light', 'caelestia', 'amoled'];
  const themeNames = { dark: 'Night', light: 'Day', caelestia: 'Caelestia', amoled: 'AMOLED' };
  const savedTheme = localStorage.getItem('cg_export_theme');
  if (savedTheme && themes.includes(savedTheme)) {
    root.setAttribute('data-theme', savedTheme);
  }
  const themeBtn = document.getElementById('theme-toggle');
  const themeLbl = document.getElementById('theme-label');
  function syncThemeLabel() {
    const cur = root.getAttribute('data-theme') || 'dark';
    if (themeLbl) themeLbl.textContent = themeNames[cur] || 'Theme';
  }
  syncThemeLabel();
  themeBtn?.addEventListener('click', () => {
    const cur = root.getAttribute('data-theme') || 'dark';
    const next = themes[(themes.indexOf(cur) + 1) % themes.length];
    root.setAttribute('data-theme', next);
    try { localStorage.setItem('cg_export_theme', next); } catch (_) {}
    syncThemeLabel();
  });

  const toastEl = document.getElementById('mini-toast');
  let toastTimer = null;
  function notify(msg) {
    if (!toastEl) return;
    toastEl.textContent = msg;
    toastEl.classList.add('show');
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => toastEl.classList.remove('show'), 1800);
  }

  function flashRow(row) {
    if (!row) return;
    row.scrollIntoView({ behavior: 'smooth', block: 'center' });
    row.classList.remove('flash');
    void row.offsetWidth;
    row.classList.add('flash');
    setTimeout(() => row.classList.remove('flash'), 1700);
  }

  if (location.hash && location.hash.startsWith('#message')) {
    const initTarget = document.getElementById(location.hash.slice(1));
    if (initTarget) setTimeout(() => flashRow(initTarget), 120);
  }

  // Filters (media category + sender)
  const filterBar = document.getElementById('filter-bar');
  const filterToggle = document.getElementById('filter-toggle');
  const senderTag = document.getElementById('sender-filter-tag');
  const senderTagName = document.getElementById('sender-filter-name');
  const senderTagClear = document.getElementById('sender-filter-clear');
  const allRows = Array.from(document.querySelectorAll('.msg-row, .service-row'));
  const dateDividers = Array.from(document.querySelectorAll('.date-divider'));
  let activeKind = 'all';
  let activeSender = '';

  function applyFilters() {
    allRows.forEach((r) => {
      const kindOk = activeKind === 'all' || (r.getAttribute('data-kinds') || '').split(' ').includes(activeKind);
      const senderOk = !activeSender || r.getAttribute('data-sender') === activeSender;
      r.classList.toggle('filter-hidden', !(kindOk && senderOk));
    });
    dateDividers.forEach((div) => {
      const d = div.getAttribute('data-date');
      const anyVisible = allRows.some((r) => r.getAttribute('data-date') === d && !r.classList.contains('filter-hidden'));
      div.classList.toggle('filter-hidden', !anyVisible);
    });
  }

  filterToggle?.addEventListener('click', () => {
    filterBar?.classList.toggle('open');
    filterToggle.classList.toggle('active', filterBar?.classList.contains('open'));
  });
  document.querySelectorAll('.filter-chip[data-filter]').forEach((chip) => {
    chip.addEventListener('click', () => {
      document.querySelectorAll('.filter-chip[data-filter]').forEach((c) => c.classList.remove('active'));
      chip.classList.add('active');
      activeKind = chip.getAttribute('data-filter') || 'all';
      applyFilters();
    });
  });
  function filterBySender(peerId, name) {
    activeSender = peerId;
    if (senderTag && senderTagName) {
      senderTagName.textContent = name;
      senderTag.classList.toggle('active', !!peerId);
    }
    if (peerId && filterBar) {
      filterBar.classList.add('open');
      filterToggle?.classList.add('active');
    }
    applyFilters();
  }
  senderTagClear?.addEventListener('click', () => filterBySender('', ''));

  // Chat info modal
  const infoModal = document.getElementById('info-modal');
  document.getElementById('open-chat-info')?.addEventListener('click', () => infoModal?.classList.add('open'));
  document.getElementById('close-chat-info')?.addEventListener('click', () => infoModal?.classList.remove('open'));
  infoModal?.addEventListener('click', (e) => { if (e.target === infoModal) infoModal.classList.remove('open'); });
  document.querySelectorAll('.member-row[data-peer]').forEach((row) => {
    row.addEventListener('click', () => {
      infoModal?.classList.remove('open');
      filterBySender(row.getAttribute('data-peer') || '', row.getAttribute('data-name') || '');
    });
  });

  // Delegated clicks
  document.addEventListener('click', (e) => {
    const sp = e.target.closest('.spoiler');
    if (sp) { sp.classList.toggle('revealed'); return; }
    const ms = e.target.closest('.media-item.spoilered:not(.revealed)');
    if (ms) { e.preventDefault(); e.stopPropagation(); ms.classList.add('revealed'); return; }
    const copyPre = e.target.closest('.pre-copy');
    if (copyPre) {
      const pre = copyPre.closest('.pre-wrap')?.querySelector('pre');
      if (pre && navigator.clipboard) {
        navigator.clipboard.writeText(pre.textContent || '');
        notify(copyPre.getAttribute('data-copied') || 'Copied');
      }
      return;
    }
    const inlineCode = e.target.closest('.msg-text code');
    if (inlineCode && navigator.clipboard) {
      navigator.clipboard.writeText(inlineCode.textContent || '');
      notify('Copied');
      return;
    }
    const copyMsgBtn = e.target.closest('.act-copy-text');
    if (copyMsgBtn) {
      const bubble = copyMsgBtn.closest('.msg-col')?.querySelector('.msg-text');
      const txt = bubble ? bubble.innerText : '';
      if (txt && navigator.clipboard) {
        navigator.clipboard.writeText(txt);
        notify(copyMsgBtn.getAttribute('data-copied') || 'Copied');
      }
      return;
    }
    const copyLinkBtn = e.target.closest('.act-copy-link');
    if (copyLinkBtn) {
      const link = copyLinkBtn.getAttribute('data-link') || '';
      const full = link.startsWith('#') ? (location.href.split('#')[0] + link) : link;
      if (navigator.clipboard) {
        navigator.clipboard.writeText(full);
        notify(copyLinkBtn.getAttribute('data-copied') || 'Link copied');
      }
      return;
    }
    const tagChip = e.target.closest('.tag-chip[data-tag]');
    if (tagChip) {
      const inp = document.getElementById('search-input');
      if (inp) {
        inp.value = tagChip.getAttribute('data-tag') || '';
        inp.dispatchEvent(new Event('input'));
        inp.focus();
      }
      return;
    }
    const senderFilterEl = e.target.closest('[data-filter-sender]');
    if (senderFilterEl && !e.ctrlKey && !e.metaKey) {
      e.preventDefault();
      filterBySender(
        senderFilterEl.getAttribute('data-filter-sender') || '',
        senderFilterEl.getAttribute('data-sender-name') || '');
      return;
    }
    const reply = e.target.closest('a.reply-box[data-jump]');
    if (reply) {
      const target = document.getElementById('message' + reply.getAttribute('data-jump'));
      if (target) {
        e.preventDefault();
        if (target.classList.contains('filter-hidden')) {
          activeKind = 'all';
          filterBySender('', '');
        }
        flashRow(target);
      }
    }
  });

  // Voice & audio players with drag-seek and playback speed
  let activeMedia = null;
  const speeds = [1, 1.5, 2];
  document.querySelectorAll('.voice-card, .audio-card').forEach((card) => {
    const audio = card.querySelector('audio');
    const btn = card.querySelector('.play-circle');
    const bars = Array.from(card.querySelectorAll('.voice-bar'));
    const durEl = card.querySelector('.voice-dur');
    const speedBtn = card.querySelector('.speed-btn');
    if (!audio || !btn) return;
    const origDur = durEl ? durEl.textContent : '';
    const fmt = (s) => {
      if (!isFinite(s) || s < 0) return '0:00';
      const m = Math.floor(s / 60);
      const sec = Math.floor(s % 60);
      return m + ':' + (sec < 10 ? '0' : '') + sec;
    };
    const playSvg = '<svg class="ico" viewBox="0 0 24 24" fill="currentColor"><path d="M8 5v14l11-7z"/></svg>';
    const pauseSvg = '<svg class="ico" viewBox="0 0 24 24" fill="currentColor"><path d="M6 5h4v14H6zm8 0h4v14h-4z"/></svg>';
    btn.addEventListener('click', () => {
      if (activeMedia && activeMedia !== audio) activeMedia.pause();
      if (audio.paused) { audio.play(); activeMedia = audio; }
      else { audio.pause(); }
    });
    speedBtn?.addEventListener('click', () => {
      const cur = audio.playbackRate || 1;
      const next = speeds[(speeds.indexOf(cur) + 1) % speeds.length];
      audio.playbackRate = next;
      speedBtn.textContent = next + 'x';
    });
    audio.addEventListener('play', () => { btn.innerHTML = pauseSvg; });
    audio.addEventListener('pause', () => { btn.innerHTML = playSvg; });
    audio.addEventListener('ended', () => {
      btn.innerHTML = playSvg;
      bars.forEach((b) => b.classList.remove('active'));
      if (durEl && origDur) durEl.textContent = origDur;
    });
    audio.addEventListener('timeupdate', () => {
      if (audio.duration > 0) {
        const ratio = audio.currentTime / audio.duration;
        const cut = Math.floor(ratio * bars.length);
        bars.forEach((b, i) => b.classList.toggle('active', i <= cut));
        if (durEl) durEl.textContent = fmt(audio.currentTime) + (origDur ? ' / ' + origDur : '');
      }
    });
    const barWrap = card.querySelector('.voice-bars');
    if (barWrap) {
      const seekAt = (clientX) => {
        if (!audio.duration) return;
        const r = barWrap.getBoundingClientRect();
        const pct = Math.max(0, Math.min(1, (clientX - r.left) / r.width));
        audio.currentTime = pct * audio.duration;
      };
      let dragging = false;
      barWrap.addEventListener('pointerdown', (ev) => { dragging = true; barWrap.setPointerCapture(ev.pointerId); seekAt(ev.clientX); });
      barWrap.addEventListener('pointermove', (ev) => { if (dragging) seekAt(ev.clientX); });
      barWrap.addEventListener('pointerup', () => { dragging = false; });
    }
  });

  // Circular video notes ("кружочки")
  document.querySelectorAll('.round-video-wrap').forEach((wrap) => {
    const vid = wrap.querySelector('video');
    const prog = wrap.querySelector('circle.ring-prog');
    const durSpan = wrap.querySelector('.round-dur');
    if (!vid) return;
    const origDur = durSpan ? durSpan.textContent : '';
    const circum = 2 * Math.PI * 118;
    if (prog) {
      prog.style.strokeDasharray = String(circum);
      prog.style.strokeDashoffset = String(circum);
    }
    const fmt = (s) => {
      const m = Math.floor(s / 60);
      const sec = Math.floor(s % 60);
      return m + ':' + (sec < 10 ? '0' : '') + sec;
    };
    wrap.addEventListener('click', () => {
      if (activeMedia && activeMedia !== vid) activeMedia.pause();
      if (vid.paused || vid.muted) {
        vid.muted = false;
        vid.play();
        activeMedia = vid;
        wrap.classList.add('playing');
      } else {
        vid.pause();
        wrap.classList.remove('playing');
      }
    });
    vid.addEventListener('timeupdate', () => {
      if (vid.duration > 0) {
        const frac = vid.currentTime / vid.duration;
        if (prog) prog.style.strokeDashoffset = String(circum * (1 - frac));
        if (durSpan) durSpan.textContent = fmt(vid.currentTime);
      }
    });
    vid.addEventListener('ended', () => {
      wrap.classList.remove('playing');
      if (prog) prog.style.strokeDashoffset = String(circum);
      if (durSpan && origDur) durSpan.textContent = origDur;
    });
  });

  // Full media lightbox (photos + videos + zoom)
  const lb = document.getElementById('lightbox');
  const lbStage = document.getElementById('lb-stage');
  const lbCounter = document.getElementById('lb-counter');
  const lbCaption = document.getElementById('lb-caption');
  const lbDownload = document.getElementById('lb-download');
  const gallery = Array.from(document.querySelectorAll('[data-lb-src]'));
  let lbIdx = -1;
  let lbZoom = 1;

  function applyZoom() {
    const el = lbStage?.querySelector('img, video');
    if (el) el.style.transform = 'scale(' + lbZoom + ')';
  }
  function openLb(idx) {
    if (!lb || !lbStage || idx < 0 || idx >= gallery.length) return;
    lbIdx = idx;
    lbZoom = 1;
    const item = gallery[idx];
    const src = item.getAttribute('data-lb-src') || '';
    const type = item.getAttribute('data-lb-type') || 'image';
    const cap = item.getAttribute('data-lb-caption') || '';
    lbStage.querySelectorAll('img, video').forEach((n) => n.remove());
    if (type === 'video') {
      const v = document.createElement('video');
      v.src = src;
      v.controls = true;
      v.autoplay = true;
      v.playsInline = true;
      lbStage.appendChild(v);
    } else {
      const img = document.createElement('img');
      img.src = src;
      img.addEventListener('dblclick', () => { lbZoom = lbZoom > 1 ? 1 : 2.2; applyZoom(); });
      lbStage.appendChild(img);
    }
    if (lbCounter) lbCounter.textContent = (idx + 1) + ' / ' + gallery.length;
    if (lbCaption) lbCaption.textContent = cap;
    if (lbDownload) lbDownload.setAttribute('href', src);
    lb.classList.add('open');
  }
  function closeLb() {
    if (!lb || !lbStage) return;
    lbStage.querySelectorAll('video').forEach((v) => v.pause());
    lbStage.querySelectorAll('img, video').forEach((n) => n.remove());
    lb.classList.remove('open');
    lbIdx = -1;
  }
  gallery.forEach((el, idx) => {
    el.addEventListener('click', (e) => {
      if (el.classList.contains('spoilered') && !el.classList.contains('revealed')) return;
      e.preventDefault();
      openLb(idx);
    });
  });
  document.getElementById('lb-close')?.addEventListener('click', closeLb);
  document.getElementById('lb-zoom-in')?.addEventListener('click', () => { lbZoom = Math.min(4, lbZoom + 0.5); applyZoom(); });
  document.getElementById('lb-zoom-out')?.addEventListener('click', () => { lbZoom = Math.max(0.5, lbZoom - 0.5); applyZoom(); });
  document.getElementById('lb-prev')?.addEventListener('click', (e) => {
    e.stopPropagation();
    if (gallery.length) openLb((lbIdx - 1 + gallery.length) % gallery.length);
  });
  document.getElementById('lb-next')?.addEventListener('click', (e) => {
    e.stopPropagation();
    if (gallery.length) openLb((lbIdx + 1) % gallery.length);
  });
  lbStage?.addEventListener('click', (e) => { if (e.target === lbStage) closeLb(); });
  lbStage?.addEventListener('wheel', (e) => {
    if (!lb?.classList.contains('open')) return;
    e.preventDefault();
    lbZoom = Math.max(0.5, Math.min(4, lbZoom + (e.deltaY < 0 ? 0.22 : -0.22)));
    applyZoom();
  }, { passive: false });

  // Contextual Search with real <mark class="hl"> highlighting + ↑/↓ navigation
  const searchBox = document.getElementById('search-box');
  const searchInput = document.getElementById('search-input');
  const searchCount = document.getElementById('search-count');
  const searchPrev = document.getElementById('search-prev');
  const searchNext = document.getElementById('search-next');
  const searchClear = document.getElementById('search-clear');
  let marks = [];
  let markIdx = -1;

  function clearMarks() {
    document.querySelectorAll('mark.hl').forEach((m) => {
      const parent = m.parentNode;
      if (parent) {
        parent.replaceChild(document.createTextNode(m.textContent || ''), m);
        parent.normalize();
      }
    });
    marks = [];
    markIdx = -1;
  }
  function highlightInElement(rootEl, needleLower) {
    const walker = document.createTreeWalker(rootEl, NodeFilter.SHOW_TEXT);
    const nodes = [];
    let n;
    while ((n = walker.nextNode())) {
      if (n.nodeValue && n.nodeValue.toLowerCase().includes(needleLower)) nodes.push(n);
    }
    nodes.forEach((textNode) => {
      const val = textNode.nodeValue || '';
      const lower = val.toLowerCase();
      const frag = document.createDocumentFragment();
      let pos = 0;
      let idx;
      while ((idx = lower.indexOf(needleLower, pos)) !== -1) {
        if (idx > pos) frag.appendChild(document.createTextNode(val.slice(pos, idx)));
        const mk = document.createElement('mark');
        mk.className = 'hl';
        mk.textContent = val.slice(idx, idx + needleLower.length);
        frag.appendChild(mk);
        marks.push(mk);
        pos = idx + needleLower.length;
      }
      if (pos < val.length) frag.appendChild(document.createTextNode(val.slice(pos)));
      textNode.parentNode?.replaceChild(frag, textNode);
    });
  }
  function focusMark(idx) {
    if (!marks.length) return;
    marks.forEach((m) => m.classList.remove('active-hl'));
    markIdx = (idx + marks.length) % marks.length;
    const cur = marks[markIdx];
    cur.classList.add('active-hl');
    cur.scrollIntoView({ behavior: 'smooth', block: 'center' });
    if (searchCount) searchCount.textContent = (markIdx + 1) + ' / ' + marks.length;
  }
  function runSearch() {
    clearMarks();
    const q = (searchInput?.value || '').trim().toLowerCase();
    searchBox?.classList.toggle('has-query', q.length > 0);
    if (!q) {
      if (searchCount) searchCount.textContent = '';
      return;
    }
    document.querySelectorAll('.msg-row:not(.filter-hidden) .msg-text, .msg-row:not(.filter-hidden) .poll-card, .msg-row:not(.filter-hidden) .webpage-card, .msg-row:not(.filter-hidden) .doc-title').forEach((el) => {
      highlightInElement(el, q);
    });
    if (marks.length > 0) focusMark(marks.length - 1);
    else if (searchCount) searchCount.textContent = '0';
  }
  searchInput?.addEventListener('input', runSearch);
  searchInput?.addEventListener('keydown', (e) => {
    if (e.key === 'Enter') {
      e.preventDefault();
      focusMark(e.shiftKey ? markIdx - 1 : markIdx + 1);
    } else if (e.key === 'Escape') {
      searchInput.value = '';
      runSearch();
      searchInput.blur();
    }
  });
  searchPrev?.addEventListener('click', () => focusMark(markIdx - 1));
  searchNext?.addEventListener('click', () => focusMark(markIdx + 1));
  searchClear?.addEventListener('click', () => {
    if (searchInput) { searchInput.value = ''; runSearch(); searchInput.focus(); }
  });

  document.addEventListener('keydown', (e) => {
    if (lb?.classList.contains('open')) {
      if (e.key === 'Escape') closeLb();
      else if (e.key === 'ArrowLeft' && gallery.length) openLb((lbIdx - 1 + gallery.length) % gallery.length);
      else if (e.key === 'ArrowRight' && gallery.length) openLb((lbIdx + 1) % gallery.length);
      else if (e.key === '+' || e.key === '=') { lbZoom = Math.min(4, lbZoom + 0.4); applyZoom(); }
      else if (e.key === '-') { lbZoom = Math.max(0.5, lbZoom - 0.4); applyZoom(); }
      return;
    }
    if (e.key === 'Escape' && infoModal?.classList.contains('open')) {
      infoModal.classList.remove('open');
      return;
    }
    if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'f') {
      e.preventDefault();
      searchInput?.focus();
      searchInput?.select();
    }
  });

  // Scroll-to-bottom FAB
  const fab = document.getElementById('scroll-bottom-fab');
  window.addEventListener('scroll', () => {
    const dist = document.documentElement.scrollHeight - (window.scrollY + window.innerHeight);
    fab?.classList.toggle('visible', dist > 420);
  }, { passive: true });
  fab?.addEventListener('click', () => {
    window.scrollTo({ top: document.documentElement.scrollHeight, behavior: 'smooth' });
  });
})();
)JS");
}

class SelectedHtmlExporter final
	: public std::enable_shared_from_this<SelectedHtmlExporter>
	, public base::has_weak_ptr {
public:
	SelectedHtmlExporter(
		not_null<Main::Session*> session,
		base::weak_ptr<Window::SessionController> controller,
		not_null<PeerData*> dialogPeer,
		const QString &topicTitle,
		int32 topicRootMsgId,
		std::set<int32> hiddenReplyMsgIds,
		PreparedPaths paths,
		HtmlExportOptions options,
		std::vector<FullMsgId> itemIds);
	~SelectedHtmlExporter();

	void start();

private:
	struct PeerBatch {
		PeerId peerId = 0;
		std::vector<MsgId> ids;
	};
	struct FileJob {
		Export::Data::File *file = nullptr;
		uint64 photoId = 0;
		uint64 documentId = 0;
		bool isThumb = false;
		bool isEmoji = false;
		bool isSticker = false;
	};
	struct AvatarJob {
		PeerId peerId = 0;
		QString relativePath;
		Export::Data::FileLocation location;
	};

	void fetchNextBatch();
	void fetchMissingReplies();
	void hydrateNextRichMessage();
	void resolveNextCustomEmoji();
	void prepareMediaJobs();
	void flushReadyNativeAvatars();
	void finishNativeAvatarWait();
	void processNextAvatarJob();
	void processNextFileJob();
	void postProcessCompletedFile(
		const FileJob &job,
		const QString &relativePath);
	void startFileDownload(
		const QString &relativePath,
		const Export::Data::FileLocation &location,
		int64 size,
		bool useExportDcShift,
		Fn<void(const QString &)> onDone);
	void requestNextFilePart();
	void handleFilePart(const MTPupload_File &result);
	void writeOutputHtml();

	[[nodiscard]] bool saveAvatarImage(PeerId peerId, const QImage &image);
	[[nodiscard]] QByteArray resolveAssetSrc(const QString &relativePath) const;
	[[nodiscard]] QString rasterizedOrOriginalPath(
		const QString &relativePath) const;

	[[nodiscard]] QByteArray renderAvatar(
		PeerId peerId,
		const QString &name,
		const QByteArray &extraClass,
		bool isForum = false,
		bool isSavedSelf = false) const;
	[[nodiscard]] QByteArray renderTextParts(
		const std::vector<Export::Data::TextPart> &parts) const;
	[[nodiscard]] QByteArray renderRichText(
		const Export::Data::RichText &node) const;
	[[nodiscard]] QByteArray renderRichBlocks(
		const Export::Data::RichMessage &rich,
		const std::vector<Export::Data::RichBlock> &blocks) const;
	[[nodiscard]] QByteArray renderSingleMedia(
		const ExportItem &ownerItem,
		const Export::Data::Media &media,
		bool inAlbum,
		bool &stickerOnly,
		bool &roundOnly,
		bool &bleedCapable) const;
	[[nodiscard]] QByteArray renderCustomEmojiBadge(
		uint64 docId,
		const QByteArray &cls) const;
	[[nodiscard]] QByteArray renderItemBody(
		const ExportItem &item,
		const QByteArray &inlineTimeHtml,
		bool &stickerOnly,
		bool &roundOnly,
		bool &bleedCapable,
		bool &usedInlineTime) const;
	[[nodiscard]] QByteArray renderServiceAction(
		const Export::Data::Message &m) const;

	void registerDownloadsEntry();
	void updateDownloadsEntry();
	void cancel();
	void showToast(const TextWithEntities &text, const QString &openPath = {});
	void showErrorToast(const QString &text);
	void cleanupTempWorkDir();
	void finishAndRelease();

	void collectMediaFromVariant(Export::Data::Media &media);
	void collectMessageFiles(ExportItem &item);

	const not_null<Main::Session*> _session;
	const base::weak_ptr<Window::SessionController> _controller;
	MTP::Sender _api;
	const PeerId _dialogPeerId = 0;
	const QString _topicTitle;
	const int32 _topicRootMsgId = 0;
	const std::set<int32> _hiddenReplyMsgIds;
	const PreparedPaths _paths;
	const HtmlExportOptions _options;

	Export::Data::ParseMediaContext _parseContext;
	std::deque<PeerBatch> _batches;
	std::vector<ExportItem> _items;
	std::map<PeerId, Export::Data::Peer> _peers;
	std::map<int32, ReplyPreview> _replyPreviews;
	std::set<int32> _exportedIds;
	std::deque<PeerBatch> _replyBatches;

	std::vector<int> _richToHydrate;
	std::set<uint64> _unresolvedEmoji;
	std::map<uint64, Export::Data::Document> _resolvedEmoji;

	std::map<PeerId, QString> _avatarPaths;
	std::map<PeerId, Ui::PeerUserpicView> _pendingAvatarViews;
	rpl::lifetime _avatarWaitLifetime;
	base::Timer _avatarWaitTimer;
	bool _avatarWaitActive = false;

	std::deque<AvatarJob> _avatarJobs;
	std::deque<FileJob> _fileJobs;
	std::map<LocationKey, QString> _downloadedByLocation;
	std::map<QString, QString> _tgsPngByRelPath;

	std::unique_ptr<Export::Output::File> _activeFile;
	QString _activeRelativePath;
	Export::Data::FileLocation _activeLocation;
	int64 _activeOffset = 0;
	int64 _activeSize = 0;
	bool _activeUseExportDc = true;
	Fn<void(const QString &)> _activeDone;
	int64 _totalKnownBytes = 0;
	int64 _doneBytes = 0;
	mutable int64 _embeddedBytesUsed = 0;
	mutable bool _allAssetsEmbedded = true;

	Export::Output::Stats _stats;

	DocumentData *_fakeDocument = nullptr;
	HistoryItem *_fakeItem = nullptr;
	bool _registeredDownload = false;
	bool _cancelled = false;
	std::shared_ptr<SelectedHtmlExporter> _selfHold;

};

SelectedHtmlExporter::SelectedHtmlExporter(
	not_null<Main::Session*> session,
	base::weak_ptr<Window::SessionController> controller,
	not_null<PeerData*> dialogPeer,
	const QString &topicTitle,
	int32 topicRootMsgId,
	std::set<int32> hiddenReplyMsgIds,
	PreparedPaths paths,
	HtmlExportOptions options,
	std::vector<FullMsgId> itemIds)
: _session(session)
, _controller(std::move(controller))
, _api(&session->mtp())
, _dialogPeerId(dialogPeer->id)
, _topicTitle(topicTitle)
, _topicRootMsgId(topicRootMsgId)
, _hiddenReplyMsgIds(std::move(hiddenReplyMsgIds))
, _paths(std::move(paths))
, _options(std::move(options))
, _avatarWaitTimer([=] { finishNativeAvatarWait(); }) {
	_parseContext.selfPeerId = session->userPeerId();

	auto byPeer = std::map<PeerId, std::vector<MsgId>>();
	for (const auto &id : itemIds) {
		if (IsServerMsgId(id.msg)) {
			byPeer[id.peer].push_back(id.msg);
		}
	}
	for (auto &[peerId, ids] : byPeer) {
		ranges::sort(ids);
		ids.erase(ranges::unique(ids), end(ids));
		for (auto i = 0; i < int(ids.size()); i += kGetMessagesBatch) {
			const auto count = std::min(kGetMessagesBatch, int(ids.size()) - i);
			_batches.push_back(PeerBatch{
				.peerId = peerId,
				.ids = std::vector<MsgId>(
					ids.begin() + i,
					ids.begin() + i + count),
			});
		}
	}
}

SelectedHtmlExporter::~SelectedHtmlExporter() {
	_avatarWaitLifetime.destroy();
	_avatarWaitTimer.cancel();
	if (_registeredDownload && _fakeItem) {
		Core::App().downloadManager().removeLoadingExternal(_fakeItem);
		_registeredDownload = false;
	}
	if (_cancelled) {
		cleanupTempWorkDir();
	}
}

void SelectedHtmlExporter::cleanupTempWorkDir() {
	if (_paths.cleanupWorkDir && !_paths.workDir.isEmpty()) {
		QDir(_paths.workDir).removeRecursively();
	}
}

void SelectedHtmlExporter::start() {
	_selfHold = shared_from_this();
	_session->lifetime().add([weak = weak_from_this()] {
		if (const auto strong = weak.lock()) {
			strong->_cancelled = true;
			strong->_avatarWaitLifetime.destroy();
			strong->_avatarWaitTimer.cancel();
			strong->_selfHold.reset();
		}
	});
	if (_batches.empty()) {
		showErrorToast(Loc(
			u"Нет подходящих сообщений для экспорта"_q,
			u"No exportable messages selected"_q));
		cleanupTempWorkDir();
		finishAndRelease();
		return;
	}
	showToast(TextWithEntities{ Loc(
		u"Подготовка HTML-экспорта..."_q,
		u"Preparing HTML export..."_q) });
	fetchNextBatch();
}

void SelectedHtmlExporter::fetchNextBatch() {
	if (_cancelled) {
		return;
	}
	if (_batches.empty()) {
		if (_items.empty()) {
			showErrorToast(Loc(
				u"Не удалось загрузить выбранные сообщения"_q,
				u"Failed to fetch selected messages"_q));
			cleanupTempWorkDir();
			finishAndRelease();
			return;
		}
		std::sort(
			_items.begin(),
			_items.end(),
			[](const ExportItem &a, const ExportItem &b) {
				return std::tie(a.msg.date, a.msg.id)
					< std::tie(b.msg.date, b.msg.id);
			});

		for (const auto &item : _items) {
			_exportedIds.insert(item.msg.id);
			const auto senderId = item.msg.showForwardedAsOriginal
				? (item.msg.forwardedFromId
					? item.msg.forwardedFromId
					: item.msg.fromId)
				: (item.msg.fromId ? item.msg.fromId : item.msg.peerId);
			const auto senderName = item.msg.showForwardedAsOriginal
				&& !item.msg.forwardedFromId
				&& !item.msg.forwardedFromName.isEmpty()
				? QString::fromUtf8(item.msg.forwardedFromName)
				: PeerDisplayName(senderId, _peers, _session);
			_replyPreviews.emplace(item.msg.id, ReplyPreview{
				.senderId = senderId,
				.senderName = senderName,
				.snippet = SummarizeExportMessage(item.msg, item.dice),
			});
		}

		auto missingReplies = std::map<PeerId, std::vector<MsgId>>();
		auto serviceReplyIds = std::set<int32>();
		for (const auto &item : _items) {
			const auto rid = item.msg.replyToMsgId;
			if (!rid || item.msg.replyToPeerId) {
				continue;
			}
			if (_replyPreviews.contains(rid)) {
				continue;
			}
			if (const auto local = _session->data().message(
					item.msg.peerId,
					MsgId(rid))) {
				if (local->isService()) {
					serviceReplyIds.insert(rid);
					continue;
				}
				const auto from = local->from();
				_replyPreviews.emplace(rid, ReplyPreview{
					.senderId = from ? from->id : item.msg.peerId,
					.senderName = from
						? from->name()
						: PeerDisplayName(item.msg.peerId, _peers, _session),
					.snippet = SummarizeHistoryItem(local),
				});
			} else if (IsServerMsgId(MsgId(rid))) {
				missingReplies[item.msg.peerId].push_back(MsgId(rid));
			}
		}
		if (!serviceReplyIds.empty()) {
			for (auto &item : _items) {
				if (serviceReplyIds.contains(item.msg.replyToMsgId)
					&& item.replyQuote.isEmpty()) {
					item.msg.replyToMsgId = 0;
				}
			}
		}
		for (auto &[peerId, ids] : missingReplies) {
			ranges::sort(ids);
			ids.erase(ranges::unique(ids), end(ids));
			for (auto i = 0; i < int(ids.size()); i += kGetMessagesBatch) {
				const auto count = std::min(
					kGetMessagesBatch,
					int(ids.size()) - i);
				_replyBatches.push_back(PeerBatch{
					.peerId = peerId,
					.ids = std::vector<MsgId>(
						ids.begin() + i,
						ids.begin() + i + count),
				});
			}
		}

		fetchMissingReplies();
		return;
	}

	const auto batch = std::move(_batches.front());
	_batches.pop_front();

	auto mtpIds = QVector<MTPInputMessage>();
	mtpIds.reserve(int(batch.ids.size()));
	for (const auto &msgId : batch.ids) {
		mtpIds.push_back(MTP_inputMessageID(MTP_int(msgId.bare)));
	}

	const auto peer = _session->data().peerLoaded(batch.peerId);
	const auto isMigratedFromBasic = (batch.peerId != _dialogPeerId)
		&& !peerIsChannel(batch.peerId)
		&& peerIsChannel(_dialogPeerId);

	const auto handleResult = [=](const MTPmessages_Messages &result) {
		if (_cancelled) {
			return;
		}
		result.match([](const MTPDmessages_messagesNotModified &) {
		}, [&](const auto &data) {
			_session->data().processUsers(data.vusers());
			_session->data().processChats(data.vchats());

			auto extraById = std::map<int32, RawMessageExtra>();
			for (const auto &rawMsg : data.vmessages().v) {
				rawMsg.match([&](const MTPDmessage &m) {
					auto extra = RawMessageExtra();
					extra.groupedId = m.vgrouped_id()
						? uint64(m.vgrouped_id()->v)
						: 0ULL;
					extra.views = m.vviews().value_or_empty();
					extra.forwards = m.vforwards().value_or_empty();
					extra.fromRank = qs(m.vfrom_rank().value_or_empty());

					if (const auto rto = m.vreply_to()) {
						rto->match([&](const MTPDmessageReplyHeader &rh) {
							extra.replyQuote = qs(
								rh.vquote_text().value_or_empty());
							const auto rMsgId = rh.vreply_to_msg_id()
								? rh.vreply_to_msg_id()->v
								: 0;
							const auto rTopId = rh.vreply_to_top_id()
								? rh.vreply_to_top_id()->v
								: 0;
							extra.replyToTopId = rTopId ? rTopId : rMsgId;
							const auto dialogIsForum = peer && peer->isForum();
							if (extra.replyQuote.isEmpty() && rMsgId != 0) {
								if ((rh.is_forum_topic() || dialogIsForum)
									&& (rTopId == 0 || rTopId == rMsgId)) {
									extra.hideImplicitReply = true;
								} else if (_topicRootMsgId != 0
									&& rMsgId == _topicRootMsgId) {
									extra.hideImplicitReply = true;
								}
							}
							if (const auto rf = rh.vreply_from()) {
								rf->match([&](const MTPDmessageFwdHeader &fh) {
									if (const auto fid = fh.vfrom_id()) {
										extra.externalReplyPeerId
											= peerFromMTP(*fid);
									}
									if (const auto fn = fh.vfrom_name()) {
										extra.externalReplySender = qs(*fn);
									}
								});
							}
						}, [](const auto &) {});
					}

					if (const auto media = m.vmedia()) {
						media->match([&](const MTPDmessageMediaWebPage &wpm) {
							wpm.vwebpage().match([&](const MTPDwebPage &page) {
								auto parsed = WebPagePreview{
									.url = qs(page.vurl()),
									.displayUrl = qs(page.vdisplay_url()),
									.siteName = qs(
										page.vsite_name().value_or_empty()),
									.title = qs(page.vtitle().value_or_empty()),
									.description = qs(
										page.vdescription().value_or_empty()),
								};
								if (const auto photo = page.vphoto()) {
									auto pm = Export::Data::ParseMedia(
										_parseContext,
										MTP_messageMediaPhoto(
											MTP_flags(0),
											*photo,
											MTPint(),
											MTPDocument()),
										QString(),
										m.vdate().v);
									if (v::is<Export::Data::Photo>(pm.content)) {
										parsed.photo = v::get<
											Export::Data::Photo>(
												std::move(pm.content));
									}
								}
								if (!parsed.title.isEmpty()
									|| !parsed.description.isEmpty()
									|| parsed.photo.has_value()) {
									extra.webPage = std::move(parsed);
								}
							}, [](const auto &) {});
						}, [&](const MTPDmessageMediaDocument &dm) {
							if (const auto doc = dm.vdocument()) {
								doc->match([&](const MTPDdocument &d) {
									for (const auto &attr : d.vattributes().v) {
										attr.match([&](const MTPDdocumentAttributeAudio &a) {
											if (a.is_voice()) {
												extra.waveform
													= documentWaveformDecode(
														a.vwaveform().value_or_empty());
											}
										}, [](const auto &) {});
									}
								}, [](const auto &) {});
							}
						}, [&](const MTPDmessageMediaDice &dice) {
							extra.dice = DiceInfo{
								.emoticon = qs(dice.vemoticon()),
								.value = dice.vvalue().v,
							};
						}, [&](const MTPDmessageMediaToDo &todo) {
							if (const auto comps = todo.vcompletions()) {
								for (const auto &c : comps->v) {
									extra.completedTodoIds.insert(
										c.data().vid().v);
								}
							}
						}, [](const auto &) {});
					}
					extraById.emplace(m.vid().v, std::move(extra));
				}, [](const auto &) {});
			}

			auto slice = Export::Data::ParseMessagesSlice(
				_parseContext,
				data.vmessages(),
				data.vusers(),
				data.vchats(),
				QString());
			if (isMigratedFromBasic) {
				slice = Export::Data::AdjustMigrateMessageIds(std::move(slice));
			}
			for (auto &msg : slice.list) {
				if (msg.id == 0 || msg.date == 0 || msg.peerId == 0) {
					continue;
				}
				const auto rawId = isMigratedFromBasic
					? (msg.id + 1'000'000'000)
					: msg.id;
				auto item = ExportItem{ .msg = std::move(msg) };
				if (const auto it = extraById.find(rawId)
					; it != extraById.end()) {
					item.groupedId = it->second.groupedId;
					item.replyQuote = it->second.replyQuote;
					item.externalReplySender = it->second.externalReplySender;
					item.externalReplyPeerId = it->second.externalReplyPeerId;
					item.fromRank = it->second.fromRank;
					item.replyToTopId = it->second.replyToTopId;
					item.views = it->second.views;
					item.forwards = it->second.forwards;
					item.waveform = it->second.waveform;
					item.webPage = std::move(it->second.webPage);
					item.dice = std::move(it->second.dice);
					item.completedTodoIds = std::move(
						it->second.completedTodoIds);
					if (it->second.hideImplicitReply
						|| (_hiddenReplyMsgIds.contains(item.msg.id)
							&& item.replyQuote.isEmpty())) {
						item.msg.replyToMsgId = 0;
						item.msg.replyToPeerId = 0;
						item.externalReplySender.clear();
						item.externalReplyPeerId = 0;
					}
				} else if (_hiddenReplyMsgIds.contains(item.msg.id)) {
					item.msg.replyToMsgId = 0;
					item.msg.replyToPeerId = 0;
				}
				_items.push_back(std::move(item));
			}
			for (auto &[peerId, parsedPeer] : slice.peers) {
				_peers.emplace(peerId, std::move(parsedPeer));
			}
		});
		fetchNextBatch();
	};
	const auto handleFail = [=](const MTP::Error &) {
		if (!_cancelled) {
			fetchNextBatch();
		}
	};

	if (peer && peer->isChannel()) {
		_api.request(MTPchannels_GetMessages(
			peer->asChannel()->inputChannel(),
			MTP_vector<MTPInputMessage>(std::move(mtpIds))
		)).done(handleResult).fail(handleFail).send();
	} else {
		_api.request(MTPmessages_GetMessages(
			MTP_vector<MTPInputMessage>(std::move(mtpIds))
		)).done(handleResult).fail(handleFail).send();
	}
}

void SelectedHtmlExporter::fetchMissingReplies() {
	if (_cancelled) {
		return;
	}
	if (_replyBatches.empty()) {
		for (auto i = 0; i != int(_items.size()); ++i) {
			const auto &msg = _items[i].msg;
			if (msg.richMessage && msg.richMessage->part) {
				_richToHydrate.push_back(i);
			}
		}
		hydrateNextRichMessage();
		return;
	}

	const auto batch = std::move(_replyBatches.front());
	_replyBatches.pop_front();
	auto mtpIds = QVector<MTPInputMessage>();
	mtpIds.reserve(int(batch.ids.size()));
	for (const auto &id : batch.ids) {
		mtpIds.push_back(MTP_inputMessageID(MTP_int(id.bare)));
	}
	const auto peer = _session->data().peerLoaded(batch.peerId);
	const auto handleResult = [=](const MTPmessages_Messages &result) {
		if (_cancelled) {
			return;
		}
		result.match([](const MTPDmessages_messagesNotModified &) {
		}, [&](const auto &data) {
			_session->data().processUsers(data.vusers());
			_session->data().processChats(data.vchats());
			auto slice = Export::Data::ParseMessagesSlice(
				_parseContext,
				data.vmessages(),
				data.vusers(),
				data.vchats(),
				QString());
			for (auto &[pid, p] : slice.peers) {
				_peers.emplace(pid, std::move(p));
			}
			auto serviceReplyIds = std::set<int32>();
			for (const auto &msg : slice.list) {
				if (msg.id && msg.date && msg.peerId) {
					if (!v::is<v::null_t>(msg.action.content)) {
						serviceReplyIds.insert(msg.id);
						continue;
					}
					const auto sid = msg.fromId ? msg.fromId : msg.peerId;
					_replyPreviews.emplace(msg.id, ReplyPreview{
						.senderId = sid,
						.senderName = PeerDisplayName(sid, _peers, _session),
						.snippet = SummarizeExportMessage(msg),
					});
				}
			}
			if (!serviceReplyIds.empty()) {
				for (auto &it : _items) {
					if (serviceReplyIds.contains(it.msg.replyToMsgId)
						&& it.replyQuote.isEmpty()) {
						it.msg.replyToMsgId = 0;
					}
				}
			}
		});
		fetchMissingReplies();
	};
	const auto handleFail = [=](const MTP::Error &) {
		if (!_cancelled) {
			fetchMissingReplies();
		}
	};
	if (peer && peer->isChannel()) {
		_api.request(MTPchannels_GetMessages(
			peer->asChannel()->inputChannel(),
			MTP_vector<MTPInputMessage>(std::move(mtpIds))
		)).done(handleResult).fail(handleFail).send();
	} else {
		_api.request(MTPmessages_GetMessages(
			MTP_vector<MTPInputMessage>(std::move(mtpIds))
		)).done(handleResult).fail(handleFail).send();
	}
}

void SelectedHtmlExporter::hydrateNextRichMessage() {
	if (_cancelled) {
		return;
	}
	if (_richToHydrate.empty()) {
		const auto collectEmoji = [&](uint64 id) {
			if (id && !_resolvedEmoji.contains(id)) {
				_unresolvedEmoji.emplace(id);
			}
		};
		for (auto &item : _items) {
			auto &msg = item.msg;
			const auto effSender = msg.showForwardedAsOriginal
				? (msg.forwardedFromId ? msg.forwardedFromId : msg.fromId)
				: (msg.fromId ? msg.fromId : msg.peerId);
			collectEmoji(PeerEmojiStatusDocId(_session, effSender));
			for (const auto &part : msg.text) {
				if (part.type == Export::Data::TextPart::Type::CustomEmoji) {
					collectEmoji(part.additional.toULongLong());
				}
			}
			for (const auto &reaction : msg.reactions) {
				if (reaction.type
					== Export::Data::Reaction::Type::CustomEmoji) {
					collectEmoji(reaction.documentId.toULongLong());
				}
			}
			if (msg.richMessage) {
				auto onText = [&](Export::Data::RichText &rt) {
					VisitRichTextTree(rt, [&](Export::Data::RichText &node) {
						if (node.type
							== Export::Data::RichText::Type::CustomEmoji) {
							collectEmoji(node.id);
						}
					});
				};
				auto noopPhoto = [](Export::Data::Photo &) {};
				auto noopDoc = [](Export::Data::Document &) {};
				VisitRichBlocks(
					*msg.richMessage,
					msg.richMessage->blocks,
					onText,
					noopPhoto,
					noopDoc);
			}
		}
		resolveNextCustomEmoji();
		return;
	}

	const auto index = _richToHydrate.back();
	_richToHydrate.pop_back();
	const auto &msg = _items[index].msg;
	const auto peer = _session->data().peerLoaded(msg.peerId);
	if (!peer) {
		hydrateNextRichMessage();
		return;
	}
	_api.request(MTPmessages_GetRichMessage(
		peer->input(),
		MTP_int(msg.id)
	)).done([=](const MTPmessages_Messages &result) {
		if (_cancelled) {
			return;
		}
		result.match([](const MTPDmessages_messagesNotModified &) {
		}, [&](const auto &data) {
			const auto &list = data.vmessages().v;
			if (list.isEmpty()) {
				return;
			}
			list[0].match([&](const MTPDmessage &m) {
				if (const auto rich = m.vrich_message()) {
					auto parsed = Export::Data::ParseRichMessage(
						_parseContext,
						*rich,
						QString(),
						_items[index].msg.date);
					if (!parsed.part) {
						_items[index].msg.richMessage = std::move(parsed);
					}
				}
			}, [](const auto &) {});
		});
		hydrateNextRichMessage();
	}).fail([=](const MTP::Error &) {
		if (!_cancelled) {
			hydrateNextRichMessage();
		}
	}).send();
}

void SelectedHtmlExporter::resolveNextCustomEmoji() {
	if (_cancelled) {
		return;
	}
	if (!_options.includeMedia || _unresolvedEmoji.empty()) {
		_unresolvedEmoji.clear();
		prepareMediaJobs();
		return;
	}
	auto ids = QVector<MTPlong>();
	auto requested = std::vector<uint64>();
	const auto count = std::min(
		kGetCustomEmojiBatch,
		int(_unresolvedEmoji.size()));
	ids.reserve(count);
	requested.reserve(count);
	for (auto i = 0; i < count; ++i) {
		const auto it = _unresolvedEmoji.begin();
		ids.push_back(MTP_long(*it));
		requested.push_back(*it);
		_unresolvedEmoji.erase(it);
	}
	_api.request(MTPmessages_GetCustomEmojiDocuments(
		MTP_vector<MTPlong>(std::move(ids))
	)).done([=](const MTPVector<MTPDocument> &result) {
		if (_cancelled) {
			return;
		}
		for (const auto &entry : result.v) {
			auto doc = Export::Data::ParseDocument(
				_parseContext,
				entry,
				QString(),
				TimeId());
			_resolvedEmoji.emplace(doc.id, std::move(doc));
		}
		for (const auto id : requested) {
			if (!_resolvedEmoji.contains(id)) {
				_resolvedEmoji.emplace(id, Export::Data::Document{
					.file = {
						.skipReason = Export::Data::File::SkipReason::Unavailable,
					},
				});
			}
		}
		resolveNextCustomEmoji();
	}).fail([=](const MTP::Error &) {
		if (_cancelled) {
			return;
		}
		for (const auto id : requested) {
			_resolvedEmoji.emplace(id, Export::Data::Document{
				.file = {
					.skipReason = Export::Data::File::SkipReason::Unavailable,
				},
			});
		}
		resolveNextCustomEmoji();
	}).send();
}

void SelectedHtmlExporter::collectMediaFromVariant(Export::Data::Media &media) {
	v::match(
		media.content,
		[&](Export::Data::Photo &photo) {
			if (!photo.image.file.suggestedPath.isEmpty()
				|| !photo.image.file.content.isEmpty()
				|| photo.image.file.location) {
				_fileJobs.push_back(FileJob{
					.file = &photo.image.file,
					.photoId = photo.id,
				});
			}
		},
		[&](Export::Data::Document &doc) {
			if (!doc.file.suggestedPath.isEmpty()
				|| !doc.file.content.isEmpty()
				|| doc.file.location) {
				_fileJobs.push_back(FileJob{
					.file = &doc.file,
					.documentId = doc.id,
					.isSticker = doc.isSticker,
				});
			}
			if (doc.thumb.width > 0
				&& (!doc.thumb.file.suggestedPath.isEmpty()
					|| !doc.thumb.file.content.isEmpty()
					|| doc.thumb.file.location)) {
				_fileJobs.push_back(FileJob{
					.file = &doc.thumb.file,
					.documentId = doc.id,
					.isThumb = true,
				});
			}
		},
		[&](Export::Data::SharedContact &contact) {
			if (!contact.vcard.content.isEmpty() || contact.vcard.location) {
				_fileJobs.push_back(FileJob{ .file = &contact.vcard });
			}
		},
		[&](Export::Data::PaidMedia &paid) {
			for (const auto &ext : paid.extended) {
				if (ext) {
					collectMediaFromVariant(*ext);
				}
			}
		},
		[](auto &) {});
}

void SelectedHtmlExporter::collectMessageFiles(ExportItem &item) {
	auto &message = item.msg;
	v::match(
		message.action.content,
		[&](Export::Data::ActionChatEditPhoto &action) {
			_fileJobs.push_back(FileJob{
				.file = &action.photo.image.file,
				.photoId = action.photo.id,
			});
		},
		[&](Export::Data::ActionSuggestProfilePhoto &action) {
			_fileJobs.push_back(FileJob{
				.file = &action.photo.image.file,
				.photoId = action.photo.id,
			});
		},
		[](auto &) {});

	collectMediaFromVariant(message.media);

	if (item.webPage && item.webPage->photo) {
		auto &photo = *item.webPage->photo;
		if (!photo.image.file.suggestedPath.isEmpty()
			|| !photo.image.file.content.isEmpty()
			|| photo.image.file.location) {
			_fileJobs.push_back(FileJob{
				.file = &photo.image.file,
				.photoId = photo.id,
			});
		}
	}

	if (message.richMessage) {
		auto seen = std::set<Export::Data::File*>();
		auto onText = [](Export::Data::RichText &) {};
		auto onPhoto = [&](Export::Data::Photo &photo) {
			if (seen.emplace(&photo.image.file).second) {
				_fileJobs.push_back(FileJob{
					.file = &photo.image.file,
					.photoId = photo.id,
				});
			}
		};
		auto onDoc = [&](Export::Data::Document &doc) {
			if (seen.emplace(&doc.file).second) {
				_fileJobs.push_back(FileJob{
					.file = &doc.file,
					.documentId = doc.id,
					.isSticker = doc.isSticker,
				});
			}
			if (doc.thumb.width > 0 && seen.emplace(&doc.thumb.file).second) {
				_fileJobs.push_back(FileJob{
					.file = &doc.thumb.file,
					.documentId = doc.id,
					.isThumb = true,
				});
			}
		};
		VisitRichBlocks(
			*message.richMessage,
			message.richMessage->blocks,
			onText,
			onPhoto,
			onDoc);
	}
}

bool SelectedHtmlExporter::saveAvatarImage(
		PeerId peerId,
		const QImage &image) {
	if (image.isNull()) {
		return false;
	}
	const auto relPath = u"avatars/peer_%1.jpg"_q.arg(peerId.value);
	auto scaled = image.scaled(
		{ 160, 160 },
		Qt::KeepAspectRatioByExpanding,
		Qt::SmoothTransformation);
	if (scaled.width() > 160 || scaled.height() > 160) {
		scaled = scaled.copy(
			(scaled.width() - 160) / 2,
			(scaled.height() - 160) / 2,
			160,
			160);
	}
	auto bytes = QByteArray();
	QBuffer buf(&bytes);
	buf.open(QIODevice::WriteOnly);
	if (!scaled.save(&buf, "JPG", 92) || bytes.isEmpty()) {
		return false;
	}
	if (!Export::Output::File(
			_paths.workDir + relPath,
			&_stats).writeBlock(bytes)) {
		return false;
	}
	_avatarPaths.emplace(peerId, relPath);
	return true;
}

void SelectedHtmlExporter::prepareMediaJobs() {
	if (_options.includeMedia) {
		for (auto &[id, doc] : _resolvedEmoji) {
			if (doc.file.skipReason == Export::Data::File::SkipReason::None
				&& (!doc.file.content.isEmpty() || doc.file.location)) {
				_fileJobs.push_back(FileJob{
					.file = &doc.file,
					.documentId = doc.id,
					.isEmoji = true,
				});
			}
			if (doc.thumb.width > 0
				&& doc.thumb.file.skipReason
					== Export::Data::File::SkipReason::None
				&& (!doc.thumb.file.content.isEmpty()
					|| doc.thumb.file.location)) {
				_fileJobs.push_back(FileJob{
					.file = &doc.thumb.file,
					.documentId = doc.id,
					.isThumb = true,
				});
			}
		}
		for (auto &item : _items) {
			collectMessageFiles(item);
		}
	}

	_totalKnownBytes = 0;
	for (const auto &job : _fileJobs) {
		if (job.file && job.file->size > 0) {
			_totalKnownBytes += job.file->size;
		}
	}
	registerDownloadsEntry();

	if (!_options.includeAvatars) {
		processNextFileJob();
		return;
	}

	auto avatarPeerIds = std::set<PeerId>();
	avatarPeerIds.insert(_dialogPeerId);
	for (const auto &item : _items) {
		if (item.msg.fromId) {
			avatarPeerIds.insert(item.msg.fromId);
		}
		if (item.msg.forwardedFromId) {
			avatarPeerIds.insert(item.msg.forwardedFromId);
		}
		if (item.msg.peerId) {
			avatarPeerIds.insert(item.msg.peerId);
		}
		if (item.externalReplyPeerId) {
			avatarPeerIds.insert(item.externalReplyPeerId);
		}
	}
	for (const auto &[rid, rp] : _replyPreviews) {
		if (rp.senderId) {
			avatarPeerIds.insert(rp.senderId);
		}
	}

	for (const auto pid : avatarPeerIds) {
		const auto peer = _session->data().peerLoaded(pid);
		if (!peer || !peer->hasUserpic()) {
			continue;
		}
		peer->loadUserpic();
		auto view = peer->createUserpicView();
		if (const auto img = peer->userpicCloudImage(view)) {
			if (saveAvatarImage(pid, *img)) {
				continue;
			}
		}
		_pendingAvatarViews.emplace(pid, std::move(view));
	}

	if (_pendingAvatarViews.empty()) {
		processNextAvatarJob();
		return;
	}

	_avatarWaitActive = true;
	_session->downloaderTaskFinished(
	) | rpl::on_next([=] {
		flushReadyNativeAvatars();
	}, _avatarWaitLifetime);
	_avatarWaitTimer.callOnce(kAvatarNativeWaitMs);
}

void SelectedHtmlExporter::flushReadyNativeAvatars() {
	if (_cancelled || !_avatarWaitActive) {
		return;
	}
	for (auto it = _pendingAvatarViews.begin()
		; it != _pendingAvatarViews.end();) {
		const auto peer = _session->data().peerLoaded(it->first);
		const auto img = peer ? peer->userpicCloudImage(it->second) : nullptr;
		if (img && !img->isNull()) {
			(void)saveAvatarImage(it->first, *img);
			it = _pendingAvatarViews.erase(it);
		} else {
			++it;
		}
	}
	if (_pendingAvatarViews.empty()) {
		finishNativeAvatarWait();
	}
}

void SelectedHtmlExporter::finishNativeAvatarWait() {
	if (_cancelled || !_avatarWaitActive) {
		return;
	}
	_avatarWaitActive = false;
	_avatarWaitLifetime.destroy();
	_avatarWaitTimer.cancel();

	for (auto &[pid, view] : _pendingAvatarViews) {
		const auto peer = _session->data().peerLoaded(pid);
		if (!peer) {
			continue;
		}
		if (const auto img = peer->userpicCloudImage(view)) {
			if (saveAvatarImage(pid, *img)) {
				continue;
			}
		}
		const auto loc = peer->userpicLocation();
		if (loc.valid() && v::is<StorageFileLocation>(loc.file().data)) {
			const auto &storage = v::get<StorageFileLocation>(loc.file().data);
			if (storage.valid() && storage.dcId() != 0) {
				_avatarJobs.push_back(AvatarJob{
					.peerId = pid,
					.relativePath = u"avatars/peer_%1.jpg"_q.arg(pid.value),
					.location = Export::Data::FileLocation{
						.dcId = storage.dcId(),
						.data = storage.tl(_session->userId()),
					},
				});
			}
		}
	}
	_pendingAvatarViews.clear();
	processNextAvatarJob();
}

void SelectedHtmlExporter::registerDownloadsEntry() {
	if (_totalKnownBytes < kMinBytesForDownloadsEntry) {
		return;
	}
	_fakeDocument = _session->data().document(
		base::RandomValue<DocumentId>(),
		0,
		QByteArray(),
		base::unixtime::now(),
		QVector<MTPDocumentAttribute>(
			1,
			MTP_documentAttributeFilename(
				MTP_string(QFileInfo(_paths.finalHtmlPath).fileName()))),
		u"text/html"_q,
		InlineImageLocation(),
		ImageWithLocation(),
		ImageWithLocation(),
		false,
		0,
		_totalKnownBytes);
	auto &manager = Core::App().downloadManager();
	_fakeItem = manager.generateExternalItem(_fakeDocument);
	manager.addLoadingExternal(
		{ .item = _fakeItem, .document = _fakeDocument },
		QFileInfo(_paths.finalHtmlPath).absolutePath(),
		_totalKnownBytes,
		crl::guard(this, [=] { cancel(); }));
	_registeredDownload = true;
}

void SelectedHtmlExporter::updateDownloadsEntry() {
	if (_registeredDownload && _fakeItem) {
		Core::App().downloadManager().updateLoadingExternal(
			_fakeItem,
			std::min(_doneBytes + _activeOffset, _totalKnownBytes),
			_totalKnownBytes);
	}
}

void SelectedHtmlExporter::cancel() {
	_cancelled = true;
	_avatarWaitLifetime.destroy();
	_avatarWaitTimer.cancel();
	_activeFile.reset();
	cleanupTempWorkDir();
	finishAndRelease();
}

void SelectedHtmlExporter::processNextAvatarJob() {
	if (_cancelled) {
		return;
	}
	if (_avatarJobs.empty()) {
		processNextFileJob();
		return;
	}
	const auto job = std::move(_avatarJobs.front());
	_avatarJobs.pop_front();
	startFileDownload(
		job.relativePath,
		job.location,
		0,
		false,
		[=, pid = job.peerId](const QString &path) {
			if (!path.isEmpty()) {
				_avatarPaths.emplace(pid, path);
			}
			processNextAvatarJob();
		});
}

void SelectedHtmlExporter::postProcessCompletedFile(
		const FileJob &job,
		const QString &relativePath) {
	if (relativePath.isEmpty()
		|| !relativePath.endsWith(u".tgs"_q, Qt::CaseInsensitive)
		|| (!job.isSticker && !job.isEmoji)) {
		return;
	}
	if (_tgsPngByRelPath.contains(relativePath)) {
		return;
	}
	QFile f(_paths.workDir + relativePath);
	if (!f.open(QIODevice::ReadOnly)) {
		return;
	}
	const auto raw = f.readAll();
	f.close();
	if (raw.isEmpty()) {
		return;
	}
	auto rendered = Lottie::ReadThumbnail(raw);
	if (rendered.isNull()) {
		return;
	}
	const auto targetBox = job.isEmoji ? 64 : 256;
	if (rendered.width() > targetBox || rendered.height() > targetBox) {
		rendered = rendered.scaled(
			{ targetBox, targetBox },
			Qt::KeepAspectRatio,
			Qt::SmoothTransformation);
	}
	auto pngBytes = QByteArray();
	QBuffer buf(&pngBytes);
	buf.open(QIODevice::WriteOnly);
	if (!rendered.save(&buf, "PNG") || pngBytes.isEmpty()) {
		return;
	}
	const auto pngRel = relativePath + u".png"_q;
	if (Export::Output::File(
			_paths.workDir + pngRel,
			&_stats).writeBlock(pngBytes)) {
		_tgsPngByRelPath.emplace(relativePath, pngRel);
	}
}

void SelectedHtmlExporter::processNextFileJob() {
	while (!_fileJobs.empty()) {
		if (_cancelled) {
			return;
		}
		auto job = _fileJobs.front();
		auto *file = job.file;
		if (!file
			|| !file->relativePath.isEmpty()
			|| file->skipReason != Export::Data::File::SkipReason::None) {
			_fileJobs.pop_front();
			continue;
		}
		if (!file->location && file->content.isEmpty()) {
			file->skipReason = Export::Data::File::SkipReason::Unavailable;
			_fileJobs.pop_front();
			continue;
		}
		const auto key = ComputeLocationKey(file->location);
		if (key) {
			if (const auto it = _downloadedByLocation.find(*key)
				; it != _downloadedByLocation.end()) {
				file->relativePath = it->second;
				postProcessCompletedFile(job, file->relativePath);
				if (file->size > 0) {
					_doneBytes += file->size;
					updateDownloadsEntry();
				}
				_fileJobs.pop_front();
				continue;
			}
		}

		const auto suggested = file->suggestedPath.isEmpty()
			? u"files/file.bin"_q
			: file->suggestedPath;
		const auto relativePath = Export::Output::File::PrepareRelativePath(
			_paths.workDir,
			suggested);

		if (!file->content.isEmpty()) {
			const auto res = Export::Output::File(
				_paths.workDir + relativePath,
				&_stats).writeBlock(file->content);
			if (res) {
				file->relativePath = relativePath;
				postProcessCompletedFile(job, relativePath);
				if (key) {
					_downloadedByLocation.emplace(*key, relativePath);
				}
			} else {
				file->skipReason = Export::Data::File::SkipReason::Unavailable;
			}
			_fileJobs.pop_front();
			continue;
		}

		if (job.photoId && !job.isThumb) {
			if (const auto photo = _session->data().photo(job.photoId)) {
				if (const auto media = photo->activeMediaView()) {
					if (media->loaded()) {
						const auto bytes = media->imageBytes(
							::Data::PhotoSize::Large);
						if (!bytes.isEmpty()
							&& Export::Output::File(
								_paths.workDir + relativePath,
								&_stats).writeBlock(bytes)) {
							file->relativePath = relativePath;
							if (key) {
								_downloadedByLocation.emplace(
									*key,
									relativePath);
							}
							if (file->size > 0) {
								_doneBytes += file->size;
								updateDownloadsEntry();
							}
							_fileJobs.pop_front();
							continue;
						}
					}
				}
			}
		}

		if (job.documentId && !job.isThumb) {
			if (const auto doc = _session->data().document(job.documentId)) {
				const auto existing = doc->filepath(true);
				if (!existing.isEmpty() && QFileInfo::exists(existing)) {
					if (Export::Output::File::Copy(
							existing,
							_paths.workDir + relativePath,
							&_stats)) {
						file->relativePath = relativePath;
						postProcessCompletedFile(job, relativePath);
						if (key) {
							_downloadedByLocation.emplace(*key, relativePath);
						}
						if (file->size > 0) {
							_doneBytes += file->size;
							updateDownloadsEntry();
						}
						_fileJobs.pop_front();
						continue;
					}
				}
				if (const auto media = doc->activeMediaView()) {
					const auto memBytes = media->bytes();
					if (!memBytes.isEmpty()
						&& Export::Output::File(
							_paths.workDir + relativePath,
							&_stats).writeBlock(memBytes)) {
						file->relativePath = relativePath;
						postProcessCompletedFile(job, relativePath);
						if (key) {
							_downloadedByLocation.emplace(*key, relativePath);
						}
						if (file->size > 0) {
							_doneBytes += file->size;
							updateDownloadsEntry();
						}
						_fileJobs.pop_front();
						continue;
					}
				}
			}
		}

		if (file->location.dcId == 0) {
			file->skipReason = Export::Data::File::SkipReason::Unavailable;
			_fileJobs.pop_front();
			continue;
		}

		const auto loc = file->location;
		const auto fileSize = file->size;
		startFileDownload(
			relativePath,
			loc,
			fileSize,
			true,
			[=](const QString &path) {
				if (!_fileJobs.empty()) {
					const auto frontJob = _fileJobs.front();
					if (auto *f = frontJob.file) {
						f->relativePath = path;
						if (path.isEmpty()) {
							f->skipReason
								= Export::Data::File::SkipReason::Unavailable;
						} else {
							postProcessCompletedFile(frontJob, path);
						}
						if (f->size > 0) {
							_doneBytes += f->size;
							updateDownloadsEntry();
						}
					}
					_fileJobs.pop_front();
				}
				processNextFileJob();
			});
		return;
	}
	writeOutputHtml();
}

void SelectedHtmlExporter::startFileDownload(
		const QString &relativePath,
		const Export::Data::FileLocation &location,
		int64 size,
		bool useExportDcShift,
		Fn<void(const QString &)> onDone) {
	_activeRelativePath = relativePath;
	_activeLocation = location;
	_activeOffset = 0;
	_activeSize = size;
	_activeUseExportDc = useExportDcShift;
	_activeDone = std::move(onDone);
	_activeFile = std::make_unique<Export::Output::File>(
		_paths.workDir + relativePath,
		&_stats);
	requestNextFilePart();
}

void SelectedHtmlExporter::requestNextFilePart() {
	if (_cancelled || !_activeFile) {
		return;
	}
	const auto offset = _activeOffset;
	const auto targetDc = _activeUseExportDc
		? MTP::ShiftDcId(_activeLocation.dcId, MTP::kExportMediaDcShift)
		: _activeLocation.dcId;
	_api.request(MTPupload_GetFile(
		MTP_flags(0),
		_activeLocation.data,
		MTP_long(offset),
		MTP_int(kFileChunkSize)
	)).done([=](const MTPupload_File &result) {
		handleFilePart(result);
	}).fail([=](const MTP::Error &) {
		if (_cancelled) {
			return;
		}
		if (_activeUseExportDc && _activeOffset == 0) {
			_activeUseExportDc = false;
			requestNextFilePart();
			return;
		}
		_activeFile.reset();
		QFile::remove(_paths.workDir + _activeRelativePath);
		if (const auto done = base::take(_activeDone)) {
			done(QString());
		}
	}).toDC(targetDc).send();
}

void SelectedHtmlExporter::handleFilePart(const MTPupload_File &result) {
	if (_cancelled || !_activeFile) {
		return;
	}
	if (result.type() == mtpc_upload_fileCdnRedirect) {
		_activeFile.reset();
		QFile::remove(_paths.workDir + _activeRelativePath);
		if (const auto done = base::take(_activeDone)) {
			done(QString());
		}
		return;
	}
	const auto &bytes = result.c_upload_file().vbytes().v;
	if (!bytes.isEmpty()) {
		if (!_activeFile->writeBlock(bytes)) {
			_activeFile.reset();
			QFile::remove(_paths.workDir + _activeRelativePath);
			if (const auto done = base::take(_activeDone)) {
				done(QString());
			}
			return;
		}
		_activeOffset += bytes.size();
		updateDownloadsEntry();
	}
	const auto finished = bytes.isEmpty()
		|| (_activeSize > 0 && _activeOffset >= _activeSize)
		|| (_activeSize == 0 && bytes.size() < kFileChunkSize);
	if (!finished) {
		requestNextFilePart();
		return;
	}
	const auto path = _activeRelativePath;
	_activeFile.reset();
	if (const auto key = ComputeLocationKey(_activeLocation)) {
		_downloadedByLocation.emplace(*key, path);
	}
	if (const auto done = base::take(_activeDone)) {
		done(path);
	}
}

QString SelectedHtmlExporter::rasterizedOrOriginalPath(
		const QString &relativePath) const {
	if (const auto it = _tgsPngByRelPath.find(relativePath)
		; it != _tgsPngByRelPath.end()) {
		return it->second;
	}
	return relativePath;
}

QByteArray SelectedHtmlExporter::resolveAssetSrc(
		const QString &relativePath) const {
	if (relativePath.isEmpty()) {
		return {};
	}
	if (!_options.standaloneSingleFile) {
		return EscapeHtml(relativePath);
	}
	const auto full = _paths.workDir + relativePath;
	QFile f(full);
	const auto sz = f.size();
	if (sz > 0
		&& sz <= kStandaloneMaxSingleBytes
		&& (_embeddedBytesUsed + sz) <= kStandaloneMaxTotalBytes
		&& f.open(QIODevice::ReadOnly)) {
		const auto raw = f.readAll();
		f.close();
		if (!raw.isEmpty()) {
			_embeddedBytesUsed += raw.size();
			static const auto mimeDb = QMimeDatabase();
			const auto mime = mimeDb.mimeTypeForFileNameAndData(full, raw)
				.name().toLatin1();
			return "data:"
				+ (mime.isEmpty()
					? QByteArray("application/octet-stream")
					: mime)
				+ ";base64,"
				+ raw.toBase64();
		}
	}
	_allAssetsEmbedded = false;
	return EscapeHtml(relativePath);
}

QByteArray SelectedHtmlExporter::renderAvatar(
		PeerId peerId,
		const QString &name,
		const QByteArray &sizeClass,
		bool isForum,
		bool isSavedSelf) const {
	const auto forumCls = isForum ? QByteArray(" forum") : QByteArray();
	if (isSavedSelf) {
		return "<div class=\"avatar " + sizeClass + " av-saved\">"
			"<svg class=\"ico\" viewBox=\"0 0 24 24\" fill=\"currentColor\">"
			"<path d=\"M6 3h12a2 2 0 0 1 2 2v16l-8-4-8 4V5a2 2 0 0 1 2-2z\"/>"
			"</svg></div>";
	}
	if (const auto it = _avatarPaths.find(peerId); it != _avatarPaths.end()) {
		const auto src = resolveAssetSrc(it->second);
		if (!src.isEmpty()) {
			return "<img class=\"avatar " + sizeClass + forumCls
				+ "\" src=\"" + src
				+ "\" alt=\"" + EscapeHtml(name) + "\" loading=\"lazy\">";
		}
	}
	return "<div class=\"avatar " + sizeClass + forumCls + " av-c"
		+ QByteArray::number(PeerColorClassIndex(peerId))
		+ "\">" + PeerInitials(name) + "</div>";
}

QByteArray SelectedHtmlExporter::renderTextParts(
		const std::vector<Export::Data::TextPart> &parts) const {
	using Type = Export::Data::TextPart::Type;
	auto out = QByteArray();
	for (const auto &part : parts) {
		const auto text = EscapeHtmlBytes(part.text);
		switch (part.type) {
		case Type::Text:
		case Type::Unknown:
			out.append(text);
			break;
		case Type::Bold:
			out.append("<strong>").append(text).append("</strong>");
			break;
		case Type::Italic:
			out.append("<em>").append(text).append("</em>");
			break;
		case Type::Underline:
			out.append("<u>").append(text).append("</u>");
			break;
		case Type::Strike:
			out.append("<s>").append(text).append("</s>");
			break;
		case Type::Code:
			out.append("<code title=\"Copy\">").append(text).append("</code>");
			break;
		case Type::Pre: {
			const auto lang = part.additional.trimmed();
			const auto copiedTxt = EscapeHtml(
				Loc(u"Код скопирован"_q, u"Code copied"_q));
			out.append("<div class=\"pre-wrap\"><div class=\"pre-head\"><span>");
			out.append(lang.isEmpty() ? QByteArray("Code") : EscapeHtmlBytes(lang));
			out.append("</span><button class=\"pre-copy\" type=\"button\" data-copied=\"")
				.append(copiedTxt).append("\">")
				.append(EscapeHtml(Loc(u"Копировать"_q, u"Copy"_q)))
				.append("</button></div><pre><code>")
				.append(text)
				.append("</code></pre></div>");
			break;
		}
		case Type::Blockquote:
			out.append("<blockquote class=\"tg-quote\">")
				.append(text).append("</blockquote>");
			break;
		case Type::Spoiler:
			out.append("<span class=\"spoiler\">").append(text).append("</span>");
			break;
		case Type::Url:
			out.append("<a href=\"").append(SafeHref(QString::fromUtf8(part.text)))
				.append("\" target=\"_blank\" rel=\"noopener\">")
				.append(text).append("</a>");
			break;
		case Type::TextUrl:
			out.append("<a href=\"")
				.append(SafeHref(QString::fromUtf8(part.additional)))
				.append("\" target=\"_blank\" rel=\"noopener\">")
				.append(text).append("</a>");
			break;
		case Type::Email:
			out.append("<a href=\"mailto:").append(text).append("\">")
				.append(text).append("</a>");
			break;
		case Type::Phone:
			out.append("<a href=\"tel:").append(text).append("\">")
				.append(text).append("</a>");
			break;
		case Type::Mention: {
			const auto uname = QString::fromUtf8(part.text).mid(1);
			out.append("<a href=\"https://t.me/").append(EscapeHtml(uname))
				.append("\" target=\"_blank\" rel=\"noopener\">")
				.append(text).append("</a>");
			break;
		}
		case Type::Hashtag:
		case Type::Cashtag:
			out.append("<span class=\"tag-chip\" data-tag=\"").append(text)
				.append("\">").append(text).append("</span>");
			break;
		case Type::MentionName: {
			const auto uid = part.additional.trimmed();
			if (!uid.isEmpty()) {
				out.append("<a href=\"tg://user?id=")
					.append(EscapeHtmlBytes(uid)).append("\">")
					.append(text).append("</a>");
			} else {
				out.append("<span class=\"tag-chip\">")
					.append(text).append("</span>");
			}
			break;
		}
		case Type::BotCommand:
		case Type::BankCard:
		case Type::TonAddress:
			out.append("<span style=\"color:var(--accent)\">")
				.append(text).append("</span>");
			break;
		case Type::CustomEmoji: {
			const auto id = part.additional.toULongLong();
			const auto it = id ? _resolvedEmoji.find(id) : _resolvedEmoji.end();
			if (it != _resolvedEmoji.end()) {
				const auto &doc = it->second;
				const auto mapped = rasterizedOrOriginalPath(doc.file.relativePath);
				if (!mapped.isEmpty()
					&& mapped.endsWith(u".webm"_q, Qt::CaseInsensitive)) {
					out.append("<video class=\"custom-emoji\" src=\"")
						.append(resolveAssetSrc(mapped))
						.append("\" autoplay loop muted playsinline title=\"")
						.append(text).append("\"></video>");
					break;
				} else if (!mapped.isEmpty()
					&& !mapped.endsWith(u".tgs"_q, Qt::CaseInsensitive)) {
					out.append("<img class=\"custom-emoji\" src=\"")
						.append(resolveAssetSrc(mapped))
						.append("\" alt=\"").append(text).append("\">");
					break;
				} else if (!doc.thumb.file.relativePath.isEmpty()) {
					out.append("<img class=\"custom-emoji\" src=\"")
						.append(resolveAssetSrc(doc.thumb.file.relativePath))
						.append("\" alt=\"").append(text).append("\">");
					break;
				}
			}
			out.append(text);
			break;
		}
		}
	}
	return out;
}

QByteArray SelectedHtmlExporter::renderRichText(
		const Export::Data::RichText &node) const {
	using Type = Export::Data::RichText::Type;
	auto inner = EscapeHtmlBytes(node.text);
	for (const auto &ch : node.children) {
		inner.append(renderRichText(ch));
	}
	switch (node.type) {
	case Type::Empty:
		return {};
	case Type::Plain:
	case Type::Concat:
	default:
		return inner;
	case Type::Bold:
		return "<strong>" + inner + "</strong>";
	case Type::Italic:
		return "<em>" + inner + "</em>";
	case Type::Underline:
		return "<u>" + inner + "</u>";
	case Type::Strike:
		return "<s>" + inner + "</s>";
	case Type::Fixed:
		return "<code>" + inner + "</code>";
	case Type::Subscript:
		return "<sub>" + inner + "</sub>";
	case Type::Superscript:
		return "<sup>" + inner + "</sup>";
	case Type::Marked:
		return "<mark class=\"hl\">" + inner + "</mark>";
	case Type::Spoiler:
		return "<span class=\"spoiler\">" + inner + "</span>";
	case Type::Url:
	case Type::AutoUrl:
		return "<a href=\""
			+ SafeHref(QString::fromUtf8(
				node.data.isEmpty() ? node.text : node.data))
			+ "\" target=\"_blank\" rel=\"noopener\">" + inner + "</a>";
	case Type::Email:
	case Type::AutoEmail:
		return "<a href=\"mailto:" + EscapeHtmlBytes(node.text) + "\">"
			+ inner + "</a>";
	case Type::Phone:
	case Type::AutoPhone:
		return "<a href=\"tel:" + EscapeHtmlBytes(node.text) + "\">"
			+ inner + "</a>";
	case Type::CustomEmoji: {
		const auto it = node.id
			? _resolvedEmoji.find(node.id)
			: _resolvedEmoji.end();
		if (it != _resolvedEmoji.end()) {
			const auto mapped = rasterizedOrOriginalPath(
				it->second.file.relativePath);
			if (!mapped.isEmpty()
				&& !mapped.endsWith(u".tgs"_q, Qt::CaseInsensitive)) {
				return "<img class=\"custom-emoji\" src=\""
					+ resolveAssetSrc(mapped) + "\" alt=\"" + inner + "\">";
			}
		}
		return inner;
	}
	}
}

QByteArray SelectedHtmlExporter::renderRichBlocks(
		const Export::Data::RichMessage &rich,
		const std::vector<Export::Data::RichBlock> &blocks) const {
	using Kind = Export::Data::RichBlock::Kind;
	auto out = QByteArray();
	for (const auto &b : blocks) {
		switch (b.kind) {
		case Kind::Heading: {
			const auto lvl = std::clamp(b.headingLevel, 2, 4);
			const auto tag = "h" + QByteArray::number(lvl);
			out.append("<").append(tag).append(">")
				.append(renderRichText(b.text))
				.append("</").append(tag).append(">");
			break;
		}
		case Kind::Paragraph:
		case Kind::Footer:
		case Kind::AuthorDate:
			out.append("<p>").append(renderRichText(b.text)).append("</p>");
			break;
		case Kind::Code:
			out.append("<div class=\"pre-wrap\"><pre><code>")
				.append(renderRichText(b.text))
				.append("</code></pre></div>");
			break;
		case Kind::Divider:
			out.append("<hr>");
			break;
		case Kind::Quote:
			out.append("<blockquote class=\"tg-quote\">")
				.append(renderRichText(b.text))
				.append(renderRichBlocks(rich, b.blocks))
				.append("</blockquote>");
			break;
		case Kind::List: {
			const auto tag = (b.listKind == Export::Data::RichListKind::Ordered)
				? QByteArray("ol")
				: QByteArray("ul");
			out.append("<").append(tag).append(">");
			for (const auto &li : b.listItems) {
				out.append("<li>");
				if (li.text) {
					out.append(renderRichText(*li.text));
				}
				out.append(renderRichBlocks(rich, li.blocks));
				out.append("</li>");
			}
			out.append("</").append(tag).append(">");
			break;
		}
		case Kind::Photo: {
			const auto it = rich.photos.find(b.photoId);
			if (it != rich.photos.end()
				&& !it->second.image.file.relativePath.isEmpty()) {
				const auto src = resolveAssetSrc(
					it->second.image.file.relativePath);
				out.append("<button type=\"button\" class=\"media-item\" data-lb-src=\"")
					.append(src).append("\" data-lb-type=\"image\"><img src=\"")
					.append(src).append("\" loading=\"lazy\" alt=\"\"></button>");
			}
			break;
		}
		case Kind::Video: {
			const auto it = rich.documents.find(b.documentId);
			if (it != rich.documents.end()
				&& !it->second.file.relativePath.isEmpty()) {
				const auto src = resolveAssetSrc(it->second.file.relativePath);
				out.append("<video style=\"max-width:100%;border-radius:8px\" src=\"")
					.append(src).append("\" controls playsinline></video>");
			}
			break;
		}
		case Kind::Table:
			out.append("<table>");
			for (const auto &row : b.tableRows) {
				out.append("<tr>");
				for (const auto &cell : row.cells) {
					const auto ctag = cell.header
						? QByteArray("th")
						: QByteArray("td");
					out.append("<").append(ctag).append(">");
					if (cell.text) {
						out.append(renderRichText(*cell.text));
					}
					out.append("</").append(ctag).append(">");
				}
				out.append("</tr>");
			}
			out.append("</table>");
			break;
		case Kind::Details:
			out.append("<details").append(b.open ? " open" : "").append("><summary>")
				.append(renderRichText(b.text)).append("</summary>")
				.append(renderRichBlocks(rich, b.blocks))
				.append("</details>");
			break;
		default:
			if (!b.blocks.empty()) {
				out.append(renderRichBlocks(rich, b.blocks));
			}
			break;
		}
	}
	return out;
}

QByteArray SelectedHtmlExporter::renderSingleMedia(
		const ExportItem &ownerItem,
		const Export::Data::Media &media,
		bool inAlbum,
		bool &stickerOnly,
		bool &roundOnly,
		bool &bleedCapable) const {
	auto out = QByteArray();
	const auto captionPlain = SummarizeExportMessage(ownerItem.msg, ownerItem.dice);

	v::match(
		media.content,
		[&](const Export::Data::Photo &photo) {
			const auto &rel = photo.image.file.relativePath;
			if (rel.isEmpty()) {
				return;
			}
			bleedCapable = true;
			const auto src = resolveAssetSrc(rel);
			const auto cls = photo.spoilered
				? QByteArray("media-item spoilered")
				: QByteArray("media-item");
			out.append("<button type=\"button\" class=\"").append(cls)
				.append("\" data-lb-src=\"").append(src)
				.append("\" data-lb-type=\"image\" data-lb-caption=\"")
				.append(EscapeHtml(captionPlain)).append("\">")
				.append("<img src=\"").append(src)
				.append("\" loading=\"lazy\" alt=\"Photo\">");
			if (photo.spoilered) {
				out.append("<span class=\"spoiler-badge\">")
					.append(EscapeHtml(Loc(u"Спойлер"_q, u"Spoiler"_q)))
					.append("</span>");
			}
			out.append("</button>");
		},
		[&](const Export::Data::Document &doc) {
			const auto mapped = rasterizedOrOriginalPath(doc.file.relativePath);
			const auto &thumbRel = doc.thumb.file.relativePath;

			if (doc.isSticker) {
				if (!inAlbum) {
					stickerOnly = true;
				}
				if (!mapped.isEmpty()
					&& mapped.endsWith(u".webm"_q, Qt::CaseInsensitive)) {
					out.append("<video class=\"sticker-img\" src=\"")
						.append(resolveAssetSrc(mapped))
						.append("\" autoplay loop muted playsinline></video>");
				} else if (!mapped.isEmpty()
					&& !mapped.endsWith(u".tgs"_q, Qt::CaseInsensitive)) {
					out.append("<img class=\"sticker-img\" src=\"")
						.append(resolveAssetSrc(mapped))
						.append("\" alt=\"").append(EscapeHtmlBytes(doc.stickerEmoji))
						.append("\" loading=\"lazy\">");
				} else if (!thumbRel.isEmpty()) {
					out.append("<img class=\"sticker-img\" src=\"")
						.append(resolveAssetSrc(thumbRel))
						.append("\" alt=\"").append(EscapeHtmlBytes(doc.stickerEmoji))
						.append("\" loading=\"lazy\">");
				} else {
					out.append("<div style=\"font-size:56px;line-height:1.1\">")
						.append(doc.stickerEmoji.isEmpty()
							? QByteArray("[Sticker]")
							: EscapeHtmlBytes(doc.stickerEmoji))
						.append("</div>");
				}
				return;
			}
			if (doc.isVideoMessage && !mapped.isEmpty()) {
				if (!inAlbum) {
					roundOnly = true;
				}
				const auto src = resolveAssetSrc(mapped);
				const auto dur = Export::Data::FormatDuration(doc.duration);
				out.append("<div class=\"round-video-wrap\">")
					.append("<video src=\"").append(src)
					.append("\" loop muted autoplay playsinline preload=\"metadata\"");
				if (!thumbRel.isEmpty()) {
					out.append(" poster=\"").append(resolveAssetSrc(thumbRel)).append("\"");
				}
				out.append("></video>")
					.append("<svg class=\"round-ring\" viewBox=\"0 0 242 242\">"
						"<circle class=\"ring-prog\" cx=\"121\" cy=\"121\" r=\"118\"/></svg>")
					.append("<div class=\"video-play-center\">"
						"<svg class=\"ico\" viewBox=\"0 0 24 24\" fill=\"currentColor\">"
						"<path d=\"M8 5v14l11-7z\"/></svg></div>")
					.append("<div class=\"round-pill\"><span class=\"round-dur\">")
					.append(EscapeHtmlBytes(dur)).append("</span></div></div>");
				return;
			}
			if (doc.isAnimated && !mapped.isEmpty()) {
				bleedCapable = true;
				const auto src = resolveAssetSrc(mapped);
				out.append("<div class=\"media-item\" data-lb-src=\"")
					.append(src).append("\" data-lb-type=\"video\">")
					.append("<video src=\"").append(src)
					.append("\" autoplay loop muted playsinline></video>")
					.append("<span class=\"video-badge\">GIF</span></div>");
				return;
			}
			if (doc.isVideoFile && !mapped.isEmpty()) {
				bleedCapable = true;
				const auto src = resolveAssetSrc(mapped);
				const auto dur = Export::Data::FormatDuration(doc.duration);
				const auto cls = doc.spoilered
					? QByteArray("media-item spoilered")
					: QByteArray("media-item");
				out.append("<div class=\"").append(cls)
					.append("\" data-lb-src=\"").append(src)
					.append("\" data-lb-type=\"video\" data-lb-caption=\"")
					.append(EscapeHtml(captionPlain)).append("\"><video src=\"")
					.append(src).append("\" preload=\"metadata\" playsinline");
				if (!thumbRel.isEmpty()) {
					out.append(" poster=\"").append(resolveAssetSrc(thumbRel)).append("\"");
				}
				out.append("></video><span class=\"video-badge\">")
					.append(EscapeHtmlBytes(dur)).append("</span>")
					.append("<div class=\"video-play-center\">"
						"<svg class=\"ico\" viewBox=\"0 0 24 24\" fill=\"currentColor\">"
						"<path d=\"M8 5v14l11-7z\"/></svg></div>");
				if (doc.spoilered) {
					out.append("<span class=\"spoiler-badge\">")
						.append(EscapeHtml(Loc(u"Спойлер"_q, u"Spoiler"_q)))
						.append("</span>");
				}
				out.append("</div>");
				return;
			}
			if (doc.isVoiceMessage && !mapped.isEmpty()) {
				const auto dur = Export::Data::FormatDuration(doc.duration);
				const auto bars = NormalizeWaveformBars(ownerItem.waveform);
				out.append("<div class=\"voice-card\">")
					.append("<button type=\"button\" class=\"play-circle\">"
						"<svg class=\"ico\" viewBox=\"0 0 24 24\" fill=\"currentColor\">"
						"<path d=\"M8 5v14l11-7z\"/></svg></button>")
					.append("<div class=\"voice-body\"><div class=\"voice-bars\">");
				for (const int h : bars) {
					out.append("<div class=\"voice-bar\" style=\"height:")
						.append(QByteArray::number(h)).append("%\"></div>");
				}
				out.append("</div><div class=\"voice-meta-row\">"
					"<span class=\"doc-sub voice-dur\">")
					.append(EscapeHtmlBytes(dur))
					.append("</span><button type=\"button\" class=\"speed-btn\">1x</button>"
						"</div></div><audio preload=\"metadata\" src=\"")
					.append(resolveAssetSrc(mapped)).append("\"></audio></div>");
				return;
			}
			if (doc.isAudioFile && !mapped.isEmpty()) {
				const auto title = (!doc.songPerformer.isEmpty()
					&& !doc.songTitle.isEmpty())
					? (doc.songPerformer + " — " + doc.songTitle)
					: !doc.name.isEmpty()
					? doc.name
					: QByteArray("Audio");
				out.append("<div class=\"audio-card\">")
					.append("<button type=\"button\" class=\"play-circle\">"
						"<svg class=\"ico\" viewBox=\"0 0 24 24\" fill=\"currentColor\">"
						"<path d=\"M8 5v14l11-7z\"/></svg></button>")
					.append("<div class=\"doc-body\"><div class=\"doc-title\">")
					.append(EscapeHtmlBytes(title))
					.append("</div><div class=\"voice-meta-row\"><span class=\"doc-sub voice-dur\">")
					.append(EscapeHtmlBytes(Export::Data::FormatDuration(doc.duration)))
					.append("</span><button type=\"button\" class=\"speed-btn\">1x</button>"
						"</div></div><audio preload=\"metadata\" src=\"")
					.append(resolveAssetSrc(mapped)).append("\"></audio></div>");
				return;
			}
			const auto title = doc.name.isEmpty() ? QByteArray("File") : doc.name;
			const auto sizeStr = Export::Data::FormatFileSize(doc.file.size);
			const auto href = mapped.isEmpty()
				? QByteArray("#")
				: resolveAssetSrc(mapped);
			out.append("<a class=\"doc-card\" href=\"").append(href)
				.append("\" target=\"_blank\" download=\"")
				.append(EscapeHtmlBytes(title)).append("\">")
				.append("<div class=\"play-circle\">"
					"<svg class=\"ico\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\">"
					"<path d=\"M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z\"/>"
					"<polyline points=\"14 2 14 8 20 8\"/></svg></div>")
				.append("<div class=\"doc-body\"><div class=\"doc-title\">")
				.append(EscapeHtmlBytes(title))
				.append("</div><div class=\"doc-sub\">")
				.append(EscapeHtmlBytes(sizeStr))
				.append("</div></div></a>");
		},
		[&](const Export::Data::Poll &poll) {
			out.append("<div class=\"poll-card\"><div class=\"poll-badge\">")
				.append(EscapeHtml(poll.closed
					? Loc(u"Опрос завершён"_q, u"Final results"_q)
					: Loc(u"Опрос"_q, u"Poll"_q)))
				.append("</div><div class=\"poll-q\">")
				.append(renderTextParts(poll.question)).append("</div>");
			const auto total = std::max(poll.totalVotes, 1);
			for (const auto &ans : poll.answers) {
				const auto pct = poll.totalVotes > 0
					? int(std::lround(100.0 * ans.votes / total))
					: 0;
				out.append("<div class=\"poll-opt\"><div class=\"poll-opt-top\"><span>")
					.append(ans.my ? QByteArray("✓ ") : QByteArray())
					.append(renderTextParts(ans.text))
					.append("</span><span>").append(QByteArray::number(pct))
					.append("%</span></div><div class=\"poll-bar-bg\"><div class=\"poll-bar-fill\" style=\"width:")
					.append(QByteArray::number(pct)).append("%\"></div></div></div>");
			}
			out.append("<div class=\"poll-total\">")
				.append(EscapeHtml(Loc(u"Голосов: %1"_q, u"Votes: %1"_q)
					.arg(poll.totalVotes)))
				.append("</div></div>");
		},
		[&](const Export::Data::TodoList &todo) {
			out.append("<div class=\"poll-card\"><div class=\"poll-badge\">")
				.append(EscapeHtml(Loc(u"Список задач"_q, u"Checklist"_q)))
				.append("</div><div class=\"poll-q\">")
				.append(renderTextParts(todo.title)).append("</div>");
			for (const auto &it : todo.items) {
				const auto done = ownerItem.completedTodoIds.contains(it.id);
				out.append("<div class=\"todo-row")
					.append(done ? " done" : "").append("\"><span>")
					.append(done ? "☑" : "☐")
					.append("</span><span class=\"todo-txt\">")
					.append(renderTextParts(it.text)).append("</span></div>");
			}
			out.append("</div>");
		},
		[&](const Export::Data::SharedContact &c) {
			const auto name = QString::fromUtf8(c.info.name());
			const auto uid = c.info.userId
				? peerFromUser(c.info.userId)
				: PeerId(0);
			out.append("<div class=\"doc-card\">")
				.append(renderAvatar(uid, name, "avatar-42"))
				.append("<div class=\"doc-body\"><div class=\"doc-title\">")
				.append(EscapeHtml(name))
				.append("</div><div class=\"doc-sub\">")
				.append(EscapeHtmlBytes(c.info.phoneNumber))
				.append("</div></div></div>");
		},
		[&](const Export::Data::GeoPoint &g) {
			const auto lat = QByteArray::number(g.latitude, 'f', 6);
			const auto lon = QByteArray::number(g.longitude, 'f', 6);
			out.append("<a class=\"doc-card\" href=\"https://maps.google.com/?q=")
				.append(lat).append(",").append(lon)
				.append("\" target=\"_blank\" rel=\"noopener\"><div class=\"play-circle\">"
					"<svg class=\"ico\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\">"
					"<path d=\"M21 10c0 7-9 13-9 13s-9-6-9-13a9 9 0 0 1 18 0z\"/><circle cx=\"12\" cy=\"10\" r=\"3\"/></svg></div>")
				.append("<div class=\"doc-body\"><div class=\"doc-title\">")
				.append(EscapeHtml(Loc(u"Геопозиция"_q, u"Location"_q)))
				.append("</div><div class=\"doc-sub\">").append(lat).append(", ")
				.append(lon).append("</div></div></a>");
		},
		[&](const Export::Data::Venue &v) {
			const auto lat = QByteArray::number(v.point.latitude, 'f', 6);
			const auto lon = QByteArray::number(v.point.longitude, 'f', 6);
			out.append("<a class=\"doc-card\" href=\"https://maps.google.com/?q=")
				.append(lat).append(",").append(lon)
				.append("\" target=\"_blank\" rel=\"noopener\"><div class=\"play-circle\">"
					"<svg class=\"ico\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\">"
					"<path d=\"M21 10c0 7-9 13-9 13s-9-6-9-13a9 9 0 0 1 18 0z\"/><circle cx=\"12\" cy=\"10\" r=\"3\"/></svg></div>")
				.append("<div class=\"doc-body\"><div class=\"doc-title\">")
				.append(EscapeHtmlBytes(v.title))
				.append("</div><div class=\"doc-sub\">")
				.append(EscapeHtmlBytes(v.address)).append("</div></div></a>");
		},
		[&](const Export::Data::Game &g) {
			out.append("<div class=\"webpage-card\"><div class=\"wp-site\">")
				.append(EscapeHtml(Loc(u"Игра"_q, u"Game"_q)))
				.append("</div><div class=\"wp-title\">")
				.append(EscapeHtmlBytes(g.title))
				.append("</div><div class=\"wp-desc\">")
				.append(EscapeHtmlBytes(g.description))
				.append("</div></div>");
		},
		[&](const Export::Data::Invoice &inv) {
			out.append("<div class=\"webpage-card\"><div class=\"wp-site\">")
				.append(EscapeHtmlBytes(inv.currency))
				.append("</div><div class=\"wp-title\">")
				.append(EscapeHtmlBytes(inv.title))
				.append("</div><div class=\"wp-desc\">")
				.append(EscapeHtmlBytes(inv.description))
				.append("</div></div>");
		},
		[&](const Export::Data::GiveawayStart &gw) {
			out.append("<div class=\"poll-card\"><div class=\"poll-badge\">")
				.append(EscapeHtml(Loc(u"Розыгрыш"_q, u"Giveaway"_q)))
				.append("</div><div class=\"poll-q\">")
				.append(EscapeHtml(Loc(
					u"Призов: %1"_q,
					u"Prizes: %1"_q).arg(gw.quantity)))
				.append("</div></div>");
		},
		[&](const Export::Data::GiveawayResults &gr) {
			out.append("<div class=\"poll-card\"><div class=\"poll-badge\">")
				.append(EscapeHtml(Loc(u"Итоги розыгрыша"_q, u"Giveaway results"_q)))
				.append("</div><div class=\"poll-q\">")
				.append(EscapeHtml(Loc(
					u"Победителей: %1"_q,
					u"Winners: %1"_q).arg(gr.winnersCount)))
				.append("</div></div>");
		},
		[&](const Export::Data::PaidMedia &paid) {
			for (const auto &ext : paid.extended) {
				if (ext) {
					auto ds = false, dr = false, db = false;
					out.append(renderSingleMedia(ownerItem, *ext, true, ds, dr, db));
				}
			}
		},
		[](const auto &) {});
	return out;
}

QByteArray SelectedHtmlExporter::renderCustomEmojiBadge(
		uint64 docId,
		const QByteArray &cls) const {
	if (!docId) {
		return {};
	}
	const auto it = _resolvedEmoji.find(docId);
	if (it == _resolvedEmoji.end()) {
		return {};
	}
	const auto &doc = it->second;
	const auto mapped = rasterizedOrOriginalPath(doc.file.relativePath);
	if (!mapped.isEmpty()
		&& mapped.endsWith(u".webm"_q, Qt::CaseInsensitive)) {
		return "<video class=\"custom-emoji " + cls + "\" src=\""
			+ resolveAssetSrc(mapped)
			+ "\" autoplay loop muted playsinline></video>";
	}
	if (!mapped.isEmpty()
		&& !mapped.endsWith(u".tgs"_q, Qt::CaseInsensitive)) {
		return "<img class=\"custom-emoji " + cls + "\" src=\""
			+ resolveAssetSrc(mapped) + "\" alt=\"\">";
	}
	if (!doc.thumb.file.relativePath.isEmpty()) {
		return "<img class=\"custom-emoji " + cls + "\" src=\""
			+ resolveAssetSrc(doc.thumb.file.relativePath) + "\" alt=\"\">";
	}
	return {};
}

QByteArray SelectedHtmlExporter::renderItemBody(
		const ExportItem &item,
		const QByteArray &inlineTimeHtml,
		bool &stickerOnly,
		bool &roundOnly,
		bool &bleedCapable,
		bool &usedInlineTime) const {
	auto out = QByteArray();
	const auto &m = item.msg;
	if (!v::is<v::null_t>(m.media.content)) {
		const auto mediaHtml = renderSingleMedia(
			item,
			m.media,
			false,
			stickerOnly,
			roundOnly,
			bleedCapable);
		if (!mediaHtml.isEmpty()) {
			out.append("<div class=\"media-wrap\">").append(mediaHtml).append("</div>");
		}
	}
	if (item.dice) {
		bleedCapable = false;
		out.append("<div class=\"media-wrap\"><div class=\"dice-card\">"
			"<span class=\"dice-emoji\">")
			.append(EscapeHtml(item.dice->emoticon))
			.append("</span><span class=\"dice-val\">")
			.append(QByteArray::number(item.dice->value))
			.append("</span></div></div>");
	}
	const auto txtHtml = renderTextParts(m.text);
	const auto hasRich = (m.richMessage && !m.richMessage->blocks.empty());
	const auto canInlineMeta = !inlineTimeHtml.isEmpty()
		&& !txtHtml.isEmpty()
		&& !hasRich
		&& !item.webPage.has_value()
		&& m.inlineButtonRows.empty()
		&& m.reactions.empty();
	if (!txtHtml.isEmpty()) {
		stickerOnly = false;
		roundOnly = false;
		bleedCapable = false;
		out.append("<div class=\"msg-text\">").append(txtHtml);
		if (canInlineMeta) {
			usedInlineTime = true;
			out.append(inlineTimeHtml);
		}
		out.append("</div>");
	}
	if (m.richMessage && !m.richMessage->blocks.empty()) {
		stickerOnly = false;
		roundOnly = false;
		bleedCapable = false;
		out.append("<div class=\"rich-article\">")
			.append(renderRichBlocks(*m.richMessage, m.richMessage->blocks))
			.append("</div>");
	}
	if (item.webPage) {
		bleedCapable = false;
		const auto &wp = *item.webPage;
		out.append("<div class=\"webpage-card\">");
		if (!wp.siteName.isEmpty()) {
			out.append("<div class=\"wp-site\">")
				.append(EscapeHtml(wp.siteName)).append("</div>");
		}
		if (!wp.title.isEmpty()) {
			out.append("<div class=\"wp-title\">");
			if (!wp.url.isEmpty()) {
				out.append("<a href=\"").append(SafeHref(wp.url))
					.append("\" target=\"_blank\" rel=\"noopener\">")
					.append(EscapeHtml(wp.title)).append("</a>");
			} else {
				out.append(EscapeHtml(wp.title));
			}
			out.append("</div>");
		}
		if (!wp.description.isEmpty()) {
			out.append("<div class=\"wp-desc\">")
				.append(EscapeHtml(wp.description)).append("</div>");
		}
		if (wp.photo && !wp.photo->image.file.relativePath.isEmpty()) {
			const auto src = resolveAssetSrc(wp.photo->image.file.relativePath);
			out.append("<img class=\"wp-photo\" src=\"").append(src)
				.append("\" data-lb-src=\"").append(src)
				.append("\" data-lb-type=\"image\" loading=\"lazy\" alt=\"Preview\">");
		}
		out.append("</div>");
	}
	if (!m.inlineButtonRows.empty()) {
		bleedCapable = false;
		out.append("<div class=\"bot-buttons\">");
		for (const auto &row : m.inlineButtonRows) {
			out.append("<div class=\"bot-row\">");
			for (const auto &btn : row) {
				if (btn.type == Export::Data::HistoryMessageMarkupButton::Type::Url) {
					out.append("<a class=\"bot-btn\" href=\"")
						.append(SafeHref(QString::fromUtf8(btn.data)))
						.append("\" target=\"_blank\" rel=\"noopener\">")
						.append(EscapeHtml(btn.text)).append("</a>");
				} else {
					out.append("<span class=\"bot-btn\">")
						.append(EscapeHtml(btn.text)).append("</span>");
				}
			}
			out.append("</div>");
		}
		out.append("</div>");
	}
	return out;
}

QByteArray SelectedHtmlExporter::renderServiceAction(
		const Export::Data::Message &m) const {
	const auto actor = PeerDisplayName(
		m.fromId ? m.fromId : m.peerId,
		_peers,
		_session);
	auto svcText = QByteArray();
	v::match(
		m.action.content,
		[&](const Export::Data::ActionChatCreate &a) {
			svcText = EscapeHtml(Loc(
				u"%1 создал(а) группу «%2»"_q,
				u"%1 created group «%2»"_q)
				.arg(actor, QString::fromUtf8(a.title)));
		},
		[&](const Export::Data::ActionChannelCreate &a) {
			svcText = EscapeHtml(Loc(
				u"Канал «%1» создан"_q,
				u"Channel «%1» created"_q).arg(QString::fromUtf8(a.title)));
		},
		[&](const Export::Data::ActionChatEditTitle &a) {
			svcText = EscapeHtml(Loc(
				u"%1 изменил(а) название на «%2»"_q,
				u"%1 changed title to «%2»"_q)
				.arg(actor, QString::fromUtf8(a.title)));
		},
		[&](const Export::Data::ActionChatEditPhoto &a) {
			svcText = EscapeHtml(Loc(
				u"%1 обновил(а) фото чата"_q,
				u"%1 updated chat photo"_q).arg(actor));
			if (!a.photo.image.file.relativePath.isEmpty()) {
				svcText.append("<img class=\"service-photo\" src=\"")
					.append(resolveAssetSrc(a.photo.image.file.relativePath))
					.append("\">");
			}
		},
		[&](const Export::Data::ActionChatDeletePhoto &) {
			svcText = EscapeHtml(Loc(
				u"%1 удалил(а) фото чата"_q,
				u"%1 removed chat photo"_q).arg(actor));
		},
		[&](const Export::Data::ActionChatAddUser &a) {
			auto names = QStringList();
			for (const auto uid : a.userIds) {
				names.push_back(
					PeerDisplayName(peerFromUser(uid), _peers, _session));
			}
			svcText = EscapeHtml(Loc(
				u"%1 пригласил(а) %2"_q,
				u"%1 invited %2"_q).arg(actor, names.join(u", "_q)));
		},
		[&](const Export::Data::ActionChatDeleteUser &a) {
			const auto target = PeerDisplayName(
				peerFromUser(a.userId),
				_peers,
				_session);
			svcText = EscapeHtml((peerFromUser(a.userId) == m.fromId)
				? Loc(u"%1 покинул(а) чат"_q, u"%1 left the group"_q).arg(actor)
				: Loc(u"%1 исключил(а) %2"_q, u"%1 removed %2"_q)
					.arg(actor, target));
		},
		[&](const Export::Data::ActionChatJoinedByLink &) {
			svcText = EscapeHtml(Loc(
				u"%1 вступил(а) в чат по ссылке"_q,
				u"%1 joined via invite link"_q).arg(actor));
		},
		[&](const Export::Data::ActionChatJoinedByRequest &) {
			svcText = EscapeHtml(Loc(
				u"%1 принят(а) в чат"_q,
				u"%1 was accepted into the group"_q).arg(actor));
		},
		[&](const Export::Data::ActionPinMessage &) {
			svcText = EscapeHtml(Loc(
				u"%1 закрепил(а) сообщение"_q,
				u"%1 pinned a message"_q).arg(actor));
		},
		[&](const Export::Data::ActionHistoryClear &) {
			svcText = EscapeHtml(Loc(
				u"История чата очищена"_q,
				u"History cleared"_q));
		},
		[&](const Export::Data::ActionPhoneCall &c) {
			const auto dur = c.duration > 0
				? u" (%1)"_q.arg(QString::fromUtf8(
					Export::Data::FormatDuration(c.duration)))
				: QString();
			const auto missed = (c.state
					== Export::Data::ActionPhoneCall::State::Missed)
				|| (c.state == Export::Data::ActionPhoneCall::State::Busy);
			svcText = EscapeHtml((missed
				? Loc(u"Пропущенный звонок"_q, u"Missed call"_q)
				: Loc(u"Звонок"_q, u"Phone call"_q)) + dur);
		},
		[&](const Export::Data::ActionGroupCall &gc) {
			const auto dur = gc.duration > 0
				? u" (%1)"_q.arg(QString::fromUtf8(
					Export::Data::FormatDuration(gc.duration)))
				: QString();
			svcText = EscapeHtml(
				Loc(u"Видеочат"_q, u"Video chat"_q) + dur);
		},
		[&](const Export::Data::ActionScreenshotTaken &) {
			svcText = EscapeHtml(Loc(
				u"%1 сделал(а) скриншот"_q,
				u"%1 took a screenshot"_q).arg(actor));
		},
		[&](const Export::Data::ActionTopicCreate &tc) {
			svcText = EscapeHtml(Loc(
				u"Создана тема «%1»"_q,
				u"Topic «%1» created"_q).arg(QString::fromUtf8(tc.title)));
		},
		[&](const Export::Data::ActionTopicEdit &te) {
			svcText = EscapeHtml(Loc(
				u"Тема переименована в «%1»"_q,
				u"Topic renamed to «%1»"_q).arg(QString::fromUtf8(te.title)));
		},
		[&](const Export::Data::ActionBoostApply &ba) {
			svcText = EscapeHtml(Loc(
				u"%1 забустил(а) чат (×%2)"_q,
				u"%1 boosted the chat (×%2)"_q).arg(actor).arg(ba.boosts));
		},
		[&](const Export::Data::ActionGiftPremium &gp) {
			svcText = EscapeHtml(Loc(
				u"%1 подарил(а) Telegram Premium (%2 дн.)"_q,
				u"%1 gifted Telegram Premium (%2 days)"_q)
				.arg(actor).arg(gp.days));
		},
		[&](const Export::Data::ActionStarGift &sg) {
			svcText = EscapeHtml(Loc(
				u"%1 отправил(а) подарок (%2 ★)"_q,
				u"%1 sent a Star Gift (%2 ★)"_q).arg(actor).arg(sg.stars));
		},
		[&](const Export::Data::ActionCustomAction &ca) {
			svcText = EscapeHtmlBytes(ca.message);
		},
		[&](const auto &) {
			svcText = EscapeHtml(Loc(
				u"Системное сообщение"_q,
				u"Service message"_q));
		});
	return svcText;
}

void SelectedHtmlExporter::writeOutputHtml() {
	if (_cancelled) {
		return;
	}
	const auto dialogPeer = _session->data().peerLoaded(_dialogPeerId);
	if (!dialogPeer) {
		showErrorToast(Loc(
			u"Чат больше не доступен"_q,
			u"Chat is no longer available"_q));
		cleanupTempWorkDir();
		finishAndRelease();
		return;
	}

	// Populate reply media thumbnails from exported items
	for (const auto &item : _items) {
		if (auto it = _replyPreviews.find(item.msg.id)
			; it != _replyPreviews.end()) {
			it->second.thumbRelPath = ExtractMediaThumbPath(item.msg.media);
		}
	}

	const auto firstDate = _items.empty()
		? QDate()
		: QDateTime::fromSecsSinceEpoch(_items.front().msg.date).date();
	const auto lastDateVal = _items.empty()
		? QDate()
		: QDateTime::fromSecsSinceEpoch(_items.back().msg.date).date();
	const auto meta = BuildChatMeta(
		dialogPeer,
		_topicTitle,
		int(_items.size()),
		firstDate,
		lastDateVal);
	const auto defaultDark = ThemeManager::Instance().currentScheme().dark;
	const auto locale = IsRussianUi()
		? QLocale(QLocale::Russian)
		: QLocale(QLocale::English);

	// Compute export statistics and participant counts for Info Modal
	auto countMedia = 0;
	auto countFiles = 0;
	auto countVoice = 0;
	auto countLinks = 0;
	auto senderCounts = std::map<PeerId, int>();
	for (const auto &it : _items) {
		const auto &m = it.msg;
		if (!v::is<v::null_t>(m.action.content)) {
			continue;
		}
		const auto sid = m.showForwardedAsOriginal && m.forwardedFromId
			? m.forwardedFromId
			: (m.fromId ? m.fromId : m.peerId);
		if (sid) {
			senderCounts[sid]++;
		}
		auto hasLink = it.webPage.has_value();
		for (const auto &p : m.text) {
			if (p.type == Export::Data::TextPart::Type::Url
				|| p.type == Export::Data::TextPart::Type::TextUrl) {
				hasLink = true;
			}
		}
		if (hasLink) {
			countLinks++;
		}
		v::match(
			m.media.content,
			[&](const Export::Data::Photo &) { countMedia++; },
			[&](const Export::Data::Document &d) {
				if (d.isVideoFile || d.isAnimated || d.isVideoMessage) {
					countMedia++;
				} else if (d.isVoiceMessage || d.isAudioFile) {
					countVoice++;
				} else if (!d.isSticker) {
					countFiles++;
				}
			},
			[](const auto &) {});
	}

	auto html = QByteArray();
	html.reserve(128 * 1024);
	html.append("<!DOCTYPE html>\n<html lang=\"")
		.append(IsRussianUi() ? "ru" : "en")
		.append("\" data-theme=\"")
		.append(defaultDark ? "dark" : "light")
		.append("\">\n<head>\n<meta charset=\"utf-8\">\n"
			"<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n"
			"<title>")
		.append(EscapeHtml(meta.title))
		.append("</title>\n<style>\n")
		.append(BuildCss())
		.append("\n</style>\n</head>\n<body>\n");

	// Sticky Telegram Topbar
	html.append("<header class=\"topbar\">\n<div class=\"topbar-main\">\n"
		"<div id=\"open-chat-info\" class=\"topbar-left\" title=\"")
		.append(EscapeHtml(Loc(u"Информация о чате"_q, u"Chat info"_q)))
		.append("\">")
		.append(renderAvatar(
			meta.peerId,
			meta.title,
			"avatar-42",
			meta.isForum,
			meta.isSelf))
		.append("<div class=\"topbar-meta\"><div class=\"topbar-title\"><span>")
		.append(EscapeHtml(meta.title))
		.append("</span>");
	if (meta.isChannel) {
		html.append("<span class=\"chat-badge\">")
			.append(EscapeHtml(Loc(u"Канал"_q, u"Channel"_q))).append("</span>");
	} else if (meta.isForum) {
		html.append("<span class=\"chat-badge\">")
			.append(EscapeHtml(Loc(u"Форум"_q, u"Forum"_q))).append("</span>");
	} else if (meta.isGroup) {
		html.append("<span class=\"chat-badge\">")
			.append(EscapeHtml(Loc(u"Группа"_q, u"Group"_q))).append("</span>");
	} else if (meta.isBot) {
		html.append("<span class=\"chat-badge\">Bot</span>");
	}
	html.append("</div><div class=\"topbar-sub\">")
		.append(EscapeHtml(meta.subtitle))
		.append("</div></div></div>\n<div class=\"topbar-actions\">"
			"<div id=\"search-box\" class=\"search-box\">"
			"<svg class=\"ico\" style=\"opacity:.65\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\">"
			"<circle cx=\"11\" cy=\"11\" r=\"7\"/><line x1=\"20\" y1=\"20\" x2=\"16.2\" y2=\"16.2\"/></svg>"
			"<input id=\"search-input\" type=\"text\" placeholder=\"")
		.append(EscapeHtml(Loc(u"Поиск (Ctrl+F)..."_q, u"Search (Ctrl+F)..."_q)))
		.append("\"><span id=\"search-count\" class=\"search-count\"></span>"
			"<button id=\"search-prev\" class=\"search-nav-btn\" type=\"button\" title=\"Prev\">▲</button>"
			"<button id=\"search-next\" class=\"search-nav-btn\" type=\"button\" title=\"Next\">▼</button>"
			"<button id=\"search-clear\" class=\"search-nav-btn\" type=\"button\" title=\"Clear\">✕</button>"
			"</div>"
			"<button id=\"filter-toggle\" class=\"pill-btn\" type=\"button\">"
			"<svg class=\"ico\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\">"
			"<polygon points=\"22 3 2 3 10 12.46 10 19 14 21 14 12.46 22 3\"/></svg>"
			"<span>")
		.append(EscapeHtml(Loc(u"Фильтр"_q, u"Filter"_q)))
		.append("</span></button>"
			"<button id=\"theme-toggle\" class=\"pill-btn\" type=\"button\" title=\"")
		.append(EscapeHtml(Loc(u"Сменить тему"_q, u"Switch theme"_q)))
		.append("\"><svg class=\"ico\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\">"
			"<circle cx=\"12\" cy=\"12\" r=\"4\"/><path d=\"M12 2v2m0 16v2M4.93 4.93l1.41 1.41m11.32 11.32l1.41 1.41M2 12h2m16 0h2M4.93 19.07l1.41-1.41m11.32-11.32l1.41-1.41\"/></svg>"
			"<span id=\"theme-label\">Theme</span></button>"
			"</div>\n</div>\n");

	// Collapsible Filter Bar
	html.append("<div id=\"filter-bar\" class=\"filter-bar\">"
		"<button type=\"button\" class=\"filter-chip active\" data-filter=\"all\">")
		.append(EscapeHtml(Loc(u"Все"_q, u"All"_q))).append(" (")
		.append(QByteArray::number(int(_items.size()))).append(")</button>");
	if (countMedia > 0) {
		html.append("<button type=\"button\" class=\"filter-chip\" data-filter=\"media\">")
			.append(EscapeHtml(Loc(u"Фото и видео"_q, u"Media"_q))).append(" (")
			.append(QByteArray::number(countMedia)).append(")</button>");
	}
	if (countVoice > 0) {
		html.append("<button type=\"button\" class=\"filter-chip\" data-filter=\"voice\">")
			.append(EscapeHtml(Loc(u"Голосовые и аудио"_q, u"Voice & Audio"_q)))
			.append(" (").append(QByteArray::number(countVoice)).append(")</button>");
	}
	if (countFiles > 0) {
		html.append("<button type=\"button\" class=\"filter-chip\" data-filter=\"files\">")
			.append(EscapeHtml(Loc(u"Файлы"_q, u"Files"_q))).append(" (")
			.append(QByteArray::number(countFiles)).append(")</button>");
	}
	if (countLinks > 0) {
		html.append("<button type=\"button\" class=\"filter-chip\" data-filter=\"links\">")
			.append(EscapeHtml(Loc(u"Ссылки"_q, u"Links"_q))).append(" (")
			.append(QByteArray::number(countLinks)).append(")</button>");
	}
	html.append("<span id=\"sender-filter-tag\" class=\"sender-filter-tag\">"
		"<span id=\"sender-filter-name\"></span>"
		"<button id=\"sender-filter-clear\" type=\"button\">✕</button></span>"
		"</div>\n</header>\n");

	html.append("<main class=\"chat-stream")
		.append(meta.isChannel ? " channel-stream" : "")
		.append("\">\n");

	// Group consecutive album items sharing groupedId
	struct VisualGroup {
		std::vector<int> indices;
	};
	auto groups = std::vector<VisualGroup>();
	for (auto i = 0; i != int(_items.size()); ++i) {
		const auto gid = _items[i].groupedId;
		if (gid && !groups.empty()) {
			const auto prevIdx = groups.back().indices.back();
			if (_items[prevIdx].groupedId == gid
				&& _items[prevIdx].msg.fromId == _items[i].msg.fromId) {
				groups.back().indices.push_back(i);
				continue;
			}
		}
		groups.push_back(VisualGroup{ .indices = { i } });
	}

	const auto copiedLabel = EscapeHtml(Loc(u"Скопировано"_q, u"Copied"_q));
	const auto linkCopiedLabel = EscapeHtml(
		Loc(u"Ссылка скопирована"_q, u"Link copied"_q));

	auto lastDate = QDate();
	for (auto gi = 0; gi != int(groups.size()); ++gi) {
		const auto &firstItem = _items[groups[gi].indices.front()];
		const auto &m = firstItem.msg;
		const auto dt = QDateTime::fromSecsSinceEpoch(m.date);
		const auto d = dt.date();
		const auto dateKey = EscapeHtml(d.toString(Qt::ISODate));
		if (d != lastDate) {
			lastDate = d;
			html.append("<div class=\"date-divider\" data-date=\"")
				.append(dateKey)
				.append("\"><span class=\"date-pill\">")
				.append(EscapeHtml(locale.toString(d, u"d MMMM yyyy"_q)))
				.append("</span></div>\n");
		}

		if (!v::is<v::null_t>(m.action.content)) {
			html.append("<div class=\"service-row\" id=\"message")
				.append(QByteArray::number(m.id))
				.append("\" data-date=\"").append(dateKey)
				.append("\"><div class=\"service-pill\">")
				.append(renderServiceAction(m))
				.append("</div></div>\n");
			continue;
		}

		const auto effectiveFromId = m.showForwardedAsOriginal
			? (m.forwardedFromId ? m.forwardedFromId : m.fromId)
			: (m.fromId ? m.fromId : m.peerId);
		const auto isOut = meta.isSelf
			? (!m.showForwardedAsOriginal
				|| effectiveFromId == _parseContext.selfPeerId)
			: (m.out && !meta.isChannel);

		const auto effectiveTopicRoot = _topicRootMsgId
			? _topicRootMsgId
			: firstItem.replyToTopId;
		const auto sameSenderPrev = (gi > 0) && [&] {
			const auto &prevEntry = _items[groups[gi - 1].indices.back()];
			const auto &pm = prevEntry.msg;
			const auto pEff = pm.showForwardedAsOriginal
				? (pm.forwardedFromId ? pm.forwardedFromId : pm.fromId)
				: (pm.fromId ? pm.fromId : pm.peerId);
			const auto pOut = meta.isSelf
				? (!pm.showForwardedAsOriginal
					|| pEff == _parseContext.selfPeerId)
				: (pm.out && !meta.isChannel);
			const auto pTop = _topicRootMsgId
				? _topicRootMsgId
				: prevEntry.replyToTopId;
			return v::is<v::null_t>(pm.action.content)
				&& (pEff == effectiveFromId)
				&& (pOut == isOut)
				&& (pTop == effectiveTopicRoot)
				&& (QDateTime::fromSecsSinceEpoch(pm.date).date() == d)
				&& (std::abs(m.date - pm.date) <= kJoinWithinSeconds)
				&& !HasInterveningMessage(
					_session,
					m.peerId,
					pm.id,
					m.id,
					effectiveFromId,
					effectiveTopicRoot);
		}();
		const auto sameSenderNext = (gi + 1 < int(groups.size())) && [&] {
			const auto &curLast = _items[groups[gi].indices.back()].msg;
			const auto &nextEntry = _items[groups[gi + 1].indices.front()];
			const auto &nm = nextEntry.msg;
			const auto nEff = nm.showForwardedAsOriginal
				? (nm.forwardedFromId ? nm.forwardedFromId : nm.fromId)
				: (nm.fromId ? nm.fromId : nm.peerId);
			const auto nOut = meta.isSelf
				? (!nm.showForwardedAsOriginal
					|| nEff == _parseContext.selfPeerId)
				: (nm.out && !meta.isChannel);
			const auto nTop = _topicRootMsgId
				? _topicRootMsgId
				: nextEntry.replyToTopId;
			return v::is<v::null_t>(nm.action.content)
				&& (nEff == effectiveFromId)
				&& (nOut == isOut)
				&& (nTop == effectiveTopicRoot)
				&& (QDateTime::fromSecsSinceEpoch(nm.date).date() == d)
				&& (std::abs(nm.date - curLast.date) <= kJoinWithinSeconds)
				&& !HasInterveningMessage(
					_session,
					m.peerId,
					curLast.id,
					nm.id,
					effectiveFromId,
					effectiveTopicRoot);
		}();

		const auto senderName = (m.showForwardedAsOriginal
			&& !m.forwardedFromId
			&& !m.forwardedFromName.isEmpty())
			? QString::fromUtf8(m.forwardedFromName)
			: PeerDisplayName(effectiveFromId, _peers, _session);

		// Compute data-kinds for filtering
		auto kinds = QByteArray("all");
		for (const auto idx : groups[gi].indices) {
			const auto &im = _items[idx];
			if (im.webPage) {
				kinds.append(" links");
			}
			for (const auto &tp : im.msg.text) {
				if (tp.type == Export::Data::TextPart::Type::Url
					|| tp.type == Export::Data::TextPart::Type::TextUrl) {
					kinds.append(" links");
					break;
				}
			}
			v::match(
				im.msg.media.content,
				[&](const Export::Data::Photo &) { kinds.append(" media"); },
				[&](const Export::Data::Document &d) {
					if (d.isVideoFile || d.isAnimated || d.isVideoMessage) {
						kinds.append(" media");
					} else if (d.isVoiceMessage || d.isAudioFile) {
						kinds.append(" voice");
					} else if (!d.isSticker) {
						kinds.append(" files");
					}
				},
				[](const auto &) {});
		}

		auto rowCls = QByteArray("msg-row ");
		rowCls.append(isOut ? "out" : "in");
		if (!sameSenderPrev) {
			rowCls.append(" group-start");
		}
		if (!sameSenderNext) {
			rowCls.append(" group-end");
		}

		html.append("<div class=\"").append(rowCls).append("\" id=\"message")
			.append(QByteArray::number(m.id))
			.append("\" data-date=\"").append(dateKey)
			.append("\" data-kinds=\"").append(kinds)
			.append("\" data-sender=\"").append(QByteArray::number(effectiveFromId.value))
			.append("\">\n");

		if (!isOut && !meta.isChannel) {
			html.append("<div class=\"msg-avatar-slot\">");
			if (!sameSenderNext) {
				html.append("<span data-filter-sender=\"")
					.append(QByteArray::number(effectiveFromId.value))
					.append("\" data-sender-name=\"")
					.append(EscapeHtml(senderName)).append("\">")
					.append(renderAvatar(
						effectiveFromId,
						senderName,
						"avatar-38"))
					.append("</span>");
			}
			html.append("</div>");
		}

		auto metaInnerHtml = QByteArray();
		if (firstItem.views > 0) {
			metaInnerHtml.append("<span class=\"meta-stat\">"
				"<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\">"
				"<path d=\"M1 12s4-7 11-7 11 7 11 7-4 7-11 7S1 12 1 12z\"/><circle cx=\"12\" cy=\"12\" r=\"3\"/></svg>")
				.append(FormatCompactCount(firstItem.views))
				.append("</span>");
		}
		if (firstItem.forwards > 0) {
			metaInnerHtml.append("<span class=\"meta-stat\">"
				"<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\">"
				"<polyline points=\"15 17 20 12 15 7\"/><path d=\"M4 18v-2a4 4 0 0 1 4-4h12\"/></svg>")
				.append(FormatCompactCount(firstItem.forwards))
				.append("</span>");
		}
		if (!m.signature.isEmpty()) {
			metaInnerHtml.append("<span>").append(EscapeHtmlBytes(m.signature))
				.append(" ·</span>");
		}
		if (m.edited > 0) {
			metaInnerHtml.append("<span>")
				.append(EscapeHtml(Loc(u"изм."_q, u"edited"_q)))
				.append("</span>");
		}
		metaInnerHtml.append("<span>")
			.append(EscapeHtml(dt.toString(u"HH:mm"_q)))
			.append("</span>");
		if (isOut) {
			metaInnerHtml.append("<span class=\"ticks\">"
				"<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2.3\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
				"<path d=\"M2 12.5l4.2 4.2L15 8\"/><path d=\"M8.5 12.5l4.2 4.2L21.5 8\"/></svg></span>");
		}
		const auto fullTimestampTitle = EscapeHtml(
			dt.toString(u"dd.MM.yyyy HH:mm:ss"_q));
		const auto inlineTimeSpan = "<span class=\"time-inner\" title=\""
			+ fullTimestampTitle + "\">" + metaInnerHtml + "</span>";

		auto stickerOnly = false;
		auto roundOnly = false;
		auto bleedCapable = false;
		auto usedInlineTime = false;
		auto bodyHtml = QByteArray();
		if (groups[gi].indices.size() > 1) {
			const auto cnt = int(groups[gi].indices.size());
			const auto gridCls = (cnt == 2)
				? "album-2"
				: (cnt == 3)
				? "album-3"
				: (cnt == 4)
				? "album-4"
				: "album-many";
			bodyHtml.append("<div class=\"album-grid ").append(gridCls).append("\">");
			for (const auto idx : groups[gi].indices) {
				auto ds = false, dr = false, db = false;
				bodyHtml.append(renderSingleMedia(
					_items[idx],
					_items[idx].msg.media,
					true,
					ds,
					dr,
					db));
			}
			bodyHtml.append("</div>");
			bleedCapable = true;
			auto captionChunks = std::vector<QByteArray>();
			for (const auto idx : groups[gi].indices) {
				const auto t = renderTextParts(_items[idx].msg.text);
				if (!t.isEmpty()) {
					captionChunks.push_back(t);
				}
			}
			for (auto ci = 0; ci != int(captionChunks.size()); ++ci) {
				bleedCapable = false;
				bodyHtml.append("<div class=\"msg-text\">")
					.append(captionChunks[ci]);
				if (ci + 1 == int(captionChunks.size())
					&& m.reactions.empty()) {
					usedInlineTime = true;
					bodyHtml.append(inlineTimeSpan);
				}
				bodyHtml.append("</div>");
			}
		} else {
			bodyHtml = renderItemBody(
				firstItem,
				inlineTimeSpan,
				stickerOnly,
				roundOnly,
				bleedCapable,
				usedInlineTime);
		}

		const auto showHeader = !sameSenderPrev
			&& (!isOut || (meta.isSelf && m.showForwardedAsOriginal));
		const auto showFwd = m.forwarded && !m.showForwardedAsOriginal;
		const auto hasReply = (m.replyToMsgId != 0)
			|| !firstItem.replyQuote.isEmpty()
			|| !firstItem.externalReplySender.isEmpty();

		if (showHeader || showFwd || hasReply || !m.reactions.empty()) {
			stickerOnly = false;
			roundOnly = false;
			bleedCapable = false;
		}

		html.append("<div class=\"msg-col\">");

		// Hover Quick Actions (Copy text + Copy deep/anchor link)
		const auto deepLink = MessageDeepLink(dialogPeer, m.id);
		const auto copyHref = deepLink.isEmpty()
			? ("#message" + QByteArray::number(m.id))
			: EscapeHtml(deepLink);
		html.append("<div class=\"hover-actions\">"
			"<button type=\"button\" class=\"mini-act-btn act-copy-text\" title=\"")
			.append(EscapeHtml(Loc(u"Копировать текст"_q, u"Copy text"_q)))
			.append("\" data-copied=\"").append(copiedLabel).append("\">"
				"<svg class=\"ico\" style=\"width:14px;height:14px\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\">"
				"<rect x=\"9\" y=\"9\" width=\"13\" height=\"13\" rx=\"2\"/><path d=\"M5 15H4a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2h9a2 2 0 0 1 2 2v1\"/></svg></button>"
			"<button type=\"button\" class=\"mini-act-btn act-copy-link\" title=\"")
			.append(EscapeHtml(Loc(u"Копировать ссылку"_q, u"Copy link"_q)))
			.append("\" data-link=\"").append(copyHref)
			.append("\" data-copied=\"").append(linkCopiedLabel).append("\">"
				"<svg class=\"ico\" style=\"width:14px;height:14px\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\">"
				"<path d=\"M10 13a5 5 0 0 0 7.54.54l3-3a5 5 0 0 0-7.07-7.07l-1.72 1.71\"/>"
				"<path d=\"M14 11a5 5 0 0 0-7.54-.54l-3 3a5 5 0 0 0 7.07 7.07l1.71-1.71\"/></svg></button>"
			"</div>");

		html.append("<div class=\"bubble");
		if (stickerOnly) {
			html.append(" sticker-only");
		} else if (roundOnly) {
			html.append(" round-only");
		} else if (bleedCapable) {
			html.append(" media-bleed");
		}
		html.append("\">");

		if (!sameSenderNext && !stickerOnly && !roundOnly && !bleedCapable) {
			html.append("<svg class=\"bubble-tail\" viewBox=\"0 0 11 18\" fill=\"currentColor\">"
				"<path d=\"M11 0v18H0c4.5 0 8.5-3.4 9.6-8.2C10.4 6.5 11 3.2 11 0z\"/></svg>");
		}

		if (showHeader) {
			const auto statusDocId = PeerEmojiStatusDocId(
				_session,
				effectiveFromId);
			const auto badge = ResolveSenderBadge(
				_session,
				_dialogPeerId,
				effectiveFromId,
				firstItem.fromRank);
			html.append("<div class=\"sender-name peer-c")
				.append(QByteArray::number(PeerColorClassIndex(effectiveFromId)))
				.append("\"><span class=\"sender-main\">"
					"<a class=\"sender-link\" href=\"#\" data-filter-sender=\"")
				.append(QByteArray::number(effectiveFromId.value))
				.append("\" data-sender-name=\"").append(EscapeHtml(senderName))
				.append("\">").append(EscapeHtml(senderName)).append("</a>")
				.append(renderCustomEmojiBadge(statusDocId, "status-emoji"));
			if (m.viaBotId) {
				const auto botPeerId = peerFromUser(m.viaBotId);
				if (const auto bit = _peers.find(botPeerId); bit != _peers.end()) {
					if (const auto *u = bit->second.user(); u && !u->username.isEmpty()) {
						html.append("<span class=\"via-bot\">via @")
							.append(EscapeHtmlBytes(u->username)).append("</span>");
					}
				}
			}
			html.append("</span>");
			if (!badge.text.isEmpty()) {
				html.append("<span class=\"sender-rank")
					.append(badge.isCreator
						? " owner"
						: (badge.isAdmin ? " admin" : ""))
					.append("\">")
					.append(EscapeHtml(badge.text))
					.append("</span>");
			}
			html.append("</div>");
		}

		if (showFwd) {
			const auto fwdName = m.forwardedFromId
				? PeerDisplayName(m.forwardedFromId, _peers, _session)
				: QString::fromUtf8(m.forwardedFromName);
			const auto fwdUrl = m.forwardedFromId
				? PeerPublicUrl(m.forwardedFromId, _peers, _session)
				: QString();
			html.append("<div class=\"fwd-box\"><span>")
				.append(EscapeHtml(Loc(u"Переслано от"_q, u"Forwarded from"_q)))
				.append("</span>");
			if (m.forwardedFromId) {
				html.append(renderAvatar(m.forwardedFromId, fwdName, "avatar-18"));
			}
			if (!fwdUrl.isEmpty()) {
				html.append("<a href=\"").append(SafeHref(fwdUrl))
					.append("\" target=\"_blank\" rel=\"noopener\">")
					.append(EscapeHtml(fwdName)).append("</a>");
			} else {
				html.append("<strong>").append(EscapeHtml(fwdName)).append("</strong>");
			}
			if (m.forwardedDate > 0) {
				html.append("<span class=\"fwd-date\">")
					.append(EscapeHtml(QDateTime::fromSecsSinceEpoch(m.forwardedDate)
						.toString(u"dd.MM.yyyy HH:mm"_q)))
					.append("</span>");
			}
			html.append("</div>");
		}

		if (hasReply) {
			if (m.replyToPeerId || !firstItem.externalReplySender.isEmpty()) {
				const auto extAuthor = !firstItem.externalReplySender.isEmpty()
					? firstItem.externalReplySender
					: PeerDisplayName(
						m.replyToPeerId
							? m.replyToPeerId
							: firstItem.externalReplyPeerId,
						_peers,
						_session);
				const auto extText = !firstItem.replyQuote.isEmpty()
					? firstItem.replyQuote
					: Loc(
						u"Сообщение из другого чата"_q,
						u"Message from another chat"_q);
				html.append("<div class=\"reply-box\"><div class=\"reply-content\">"
					"<div class=\"reply-author\">")
					.append(EscapeHtml(extAuthor))
					.append(" <span class=\"reply-quote-badge\">↗</span></div>"
						"<div class=\"reply-text\">")
					.append(EscapeHtml(extText))
					.append("</div></div></div>");
			} else {
				const auto rit = _replyPreviews.find(m.replyToMsgId);
				const auto rAuthor = (rit != _replyPreviews.end())
					? rit->second.senderName
					: Loc(u"Сообщение"_q, u"Message"_q);
				const auto rColor = (rit != _replyPreviews.end())
					? PeerColorClassIndex(rit->second.senderId)
					: 3;
				const auto rText = !firstItem.replyQuote.isEmpty()
					? firstItem.replyQuote
					: (rit != _replyPreviews.end())
					? rit->second.snippet
					: Loc(u"Перейти к сообщению"_q, u"Jump to message"_q);
				const auto inSlice = _exportedIds.contains(m.replyToMsgId);
				const auto extLink = inSlice
					? QString()
					: MessageDeepLink(dialogPeer, m.replyToMsgId);

				if (inSlice) {
					html.append("<a class=\"reply-box\" href=\"#message")
						.append(QByteArray::number(m.replyToMsgId))
						.append("\" data-jump=\"")
						.append(QByteArray::number(m.replyToMsgId)).append("\">");
				} else if (!extLink.isEmpty()) {
					html.append("<a class=\"reply-box\" href=\"")
						.append(SafeHref(extLink))
						.append("\" target=\"_blank\" rel=\"noopener\">");
				} else {
					html.append("<div class=\"reply-box\" style=\"cursor:default\">");
				}

				if (rit != _replyPreviews.end()
					&& !rit->second.thumbRelPath.isEmpty()) {
					html.append("<img class=\"reply-thumb\" src=\"")
						.append(resolveAssetSrc(rit->second.thumbRelPath))
						.append("\" alt=\"\" loading=\"lazy\">");
				}
				html.append("<div class=\"reply-content\"><div class=\"reply-author peer-c")
					.append(QByteArray::number(rColor)).append("\"><span>")
					.append(EscapeHtml(rAuthor)).append("</span>");
				if (!firstItem.replyQuote.isEmpty()) {
					html.append("<span class=\"reply-quote-badge\">”</span>");
				}
				if (!inSlice && !extLink.isEmpty()) {
					html.append("<span class=\"reply-quote-badge\">↗</span>");
				}
				html.append("</div><div class=\"reply-text\">")
					.append(EscapeHtml(rText)).append("</div></div>");
				html.append((inSlice || !extLink.isEmpty()) ? "</a>" : "</div>");
			}
		}

		html.append(bodyHtml);

		// Footer: reactions + views + forwards + signature + edited + time + ticks
		if (!usedInlineTime) {
			html.append("<div class=\"msg-footer")
				.append(bleedCapable ? " overlay-footer" : "")
				.append("\">");
			if (!m.reactions.empty()) {
				html.append("<div class=\"reactions\">");
				for (const auto &r : m.reactions) {
					html.append("<span class=\"reaction-pill\">");
					if (r.type == Export::Data::Reaction::Type::CustomEmoji) {
						const auto cid = r.documentId.toULongLong();
						const auto badgeHtml = renderCustomEmojiBadge(cid, "");
						html.append(badgeHtml.isEmpty() ? QByteArray("★") : badgeHtml);
					} else if (r.type == Export::Data::Reaction::Type::Paid) {
						html.append("★");
					} else {
						html.append(EscapeHtml(r.emoji));
					}
					html.append(" ").append(QByteArray::number(r.count))
						.append("</span>");
				}
				html.append("</div>");
			}
			html.append("<span class=\"msg-meta\" title=\"")
				.append(fullTimestampTitle).append("\">")
				.append(metaInnerHtml)
				.append("</span></div>");
		}

		html.append("</div></div></div>\n");
	}

	html.append("</main>\n");

	// Floating Scroll-to-Bottom Button & Mini Toast
	html.append("<button id=\"scroll-bottom-fab\" class=\"scroll-bottom-fab\" type=\"button\" title=\"Down\">"
		"<svg class=\"ico\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2.2\">"
		"<polyline points=\"6 9 12 15 18 9\"/></svg></button>\n"
		"<div id=\"mini-toast\" class=\"mini-toast\"></div>\n");

	// Chat Info Modal (Participants + Media Stats)
	html.append("<div id=\"info-modal\" class=\"modal-backdrop\">"
		"<div class=\"info-card\"><div class=\"info-top\">")
		.append(renderAvatar(
			meta.peerId,
			meta.title,
			"avatar-72",
			meta.isForum,
			meta.isSelf))
		.append("<div style=\"flex:1;min-width:0\"><div class=\"info-title\">")
		.append(EscapeHtml(meta.title))
		.append("</div><div class=\"info-sub\">")
		.append(EscapeHtml(meta.subtitle)).append("</div>");
	if (!meta.publicUrl.isEmpty()) {
		html.append("<div style=\"margin-top:4px;font-size:12.5px\"><a href=\"")
			.append(SafeHref(meta.publicUrl))
			.append("\" target=\"_blank\" rel=\"noopener\">")
			.append(EscapeHtml(meta.publicUrl)).append("</a></div>");
	}
	html.append("</div><button id=\"close-chat-info\" class=\"icon-btn\" type=\"button\">✕</button></div>"
		"<div class=\"stats-grid\">"
		"<div class=\"stat-box\"><div class=\"stat-num\">")
		.append(QByteArray::number(int(_items.size())))
		.append("</div><div class=\"stat-lbl\">")
		.append(EscapeHtml(Loc(u"Сообщений"_q, u"Messages"_q)))
		.append("</div></div><div class=\"stat-box\"><div class=\"stat-num\">")
		.append(QByteArray::number(countMedia))
		.append("</div><div class=\"stat-lbl\">")
		.append(EscapeHtml(Loc(u"Медиа"_q, u"Media"_q)))
		.append("</div></div><div class=\"stat-box\"><div class=\"stat-num\">")
		.append(QByteArray::number(countFiles + countVoice))
		.append("</div><div class=\"stat-lbl\">")
		.append(EscapeHtml(Loc(u"Файлы / аудио"_q, u"Files / Audio"_q)))
		.append("</div></div></div>");

	if (!senderCounts.empty()) {
		auto sortedSenders = std::vector<std::pair<PeerId, int>>(
			senderCounts.begin(),
			senderCounts.end());
		std::sort(
			sortedSenders.begin(),
			sortedSenders.end(),
			[](const auto &a, const auto &b) { return a.second > b.second; });
		html.append("<div style=\"font-size:12px;font-weight:700;color:var(--text-muted);text-transform:uppercase\">")
			.append(EscapeHtml(Loc(
				u"Участники в выгрузке (клик — фильтр)"_q,
				u"Participants in export (click to filter)"_q)))
			.append("</div><div class=\"member-list\">");
		for (const auto &[pid, cnt] : sortedSenders) {
			const auto pName = PeerDisplayName(pid, _peers, _session);
			html.append("<div class=\"member-row\" data-peer=\"")
				.append(QByteArray::number(pid.value))
				.append("\" data-name=\"").append(EscapeHtml(pName))
				.append("\">")
				.append(renderAvatar(pid, pName, "avatar-32"))
				.append("<div class=\"member-name\">").append(EscapeHtml(pName))
				.append("</div><div class=\"member-cnt\">")
				.append(QByteArray::number(cnt)).append("</div></div>");
		}
		html.append("</div>");
	}
	html.append("</div></div>\n");

	// Full Media Lightbox
	html.append("<div id=\"lightbox\" class=\"lightbox\">"
		"<div class=\"lb-topbar\"><span id=\"lb-counter\" class=\"lb-counter\"></span>"
		"<div class=\"lb-actions\">"
		"<button id=\"lb-zoom-out\" class=\"lb-btn\" type=\"button\" title=\"Zoom out\">−</button>"
		"<button id=\"lb-zoom-in\" class=\"lb-btn\" type=\"button\" title=\"Zoom in\">+</button>"
		"<a id=\"lb-download\" class=\"lb-btn\" href=\"#\" download title=\"Download\">↓</a>"
		"<button id=\"lb-close\" class=\"lb-btn\" type=\"button\" title=\"Close\">✕</button>"
		"</div></div>"
		"<div id=\"lb-stage\" class=\"lb-stage\">"
		"<button id=\"lb-prev\" class=\"lb-btn lb-nav lb-prev\" type=\"button\">‹</button>"
		"<button id=\"lb-next\" class=\"lb-btn lb-nav lb-next\" type=\"button\">›</button>"
		"</div><div id=\"lb-caption\" class=\"lb-footer\"></div></div>\n"
		"<script>\n")
		.append(BuildJs())
		.append("\n</script>\n</body>\n</html>\n");

	const auto ok = Export::Output::File(
		_paths.finalHtmlPath,
		&_stats).writeBlock(html);

	if (_paths.cleanupWorkDir && _allAssetsEmbedded) {
		cleanupTempWorkDir();
	}

	if (!ok || !QFileInfo::exists(_paths.finalHtmlPath)) {
		showErrorToast(Loc(
			u"Ошибка записи HTML-экспорта"_q,
			u"Failed to write HTML export"_q));
		cleanupTempWorkDir();
		finishAndRelease();
		return;
	}

	if (_registeredDownload && _fakeItem) {
		const auto info = QFileInfo(_paths.finalHtmlPath);
		_fakeDocument->size = info.size();
		_fakeDocument->setLocation(Core::FileLocation(info));
		Core::App().downloadManager().finishLoadingExternal(
			_fakeItem,
			_paths.finalHtmlPath);
		_registeredDownload = false;
	}

	if (_options.autoOpen) {
		File::Launch(_paths.finalHtmlPath);
	}

	auto toastText = TextWithEntities();
	toastText.append(Loc(
		u"HTML-экспорт сохранён (%1): "_q,
		u"HTML export saved (%1): "_q)
			.arg(QFileInfo(_paths.finalHtmlPath).fileName()));
	toastText.append(tr::link(
		Loc(u"Открыть"_q, u"Open"_q),
		u"internal:open_html"_q));
	toastText.append(u" · "_q);
	toastText.append(tr::link(
		Loc(u"Показать в папке"_q, u"Show in folder"_q),
		u"internal:show_folder"_q));
	showToast(std::move(toastText), _paths.finalHtmlPath);
	finishAndRelease();
}

void SelectedHtmlExporter::showToast(
		const TextWithEntities &text,
		const QString &openPath) {
	const auto strong = _controller.get();
	const auto controller = strong
		? strong
		: _session->tryResolveWindow();
	if (!controller) {
		return;
	}
	if (openPath.isEmpty()) {
		controller->showToast(TextWithEntities(text));
		return;
	}
	const auto filter = [openPath](
			const ClickHandlerPtr &handler,
			Qt::MouseButton) {
		if (handler && handler->url() == u"internal:open_html"_q) {
			File::Launch(openPath);
		} else {
			File::ShowInFolder(openPath);
		}
		return false;
	};
	controller->showToast({
		.text = text,
		.filter = filter,
		.st = &st::defaultMultilineToast,
		.duration = 10000,
	});
}

void SelectedHtmlExporter::showErrorToast(const QString &text) {
	showToast(TextWithEntities{ text });
}

void SelectedHtmlExporter::finishAndRelease() {
	_selfHold.reset();
}

void ShowExportOptionsBox(
		not_null<Window::SessionController*> controller,
		std::vector<FullMsgId> itemIds,
		PeerId dialogPeerId,
		QString topicTitle,
		int32 topicRootMsgId,
		std::set<int32> hiddenReplyMsgIds,
		Fn<void()> clearSelection) {
	const auto weak = base::make_weak(controller);
	const auto session = &controller->session();
	const auto peer = session->data().peerLoaded(dialogPeerId);
	if (!peer) {
		return;
	}
	const auto chatTitle = peer->isSelf()
		? Loc(u"Избранное"_q, u"Saved Messages"_q)
		: (topicTitle.isEmpty()
			? peer->name()
			: u"%1 — %2"_q.arg(peer->name(), topicTitle));

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Loc(
			u"Экспорт сообщений в HTML"_q,
			u"Export messages to HTML"_q)));
		box->setWidth(st::boxWideWidth);

		const auto chosenDir = std::make_shared<QString>(
			DefaultExportParentDir());

		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(Loc(
					u"Выбрано сообщений: %1 · Чат: «%2»"_q,
					u"Selected messages: %1 · Chat: «%2»"_q)
					.arg(itemIds.size())
					.arg(chatTitle)),
				st::boxLabel),
			st::boxRowPadding + QMargins(0, 0, 0, 8));

		const auto dirLabel = box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(Loc(u"Папка: "_q, u"Folder: "_q) + *chosenDir),
				st::boxDividerLabel),
			st::boxRowPadding + QMargins(0, 2, 0, 4));

		const auto pickFolderBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(Loc(
					u"Изменить папку сохранения..."_q,
					u"Change destination folder..."_q)),
				st::settingsButtonNoIcon),
			QMargins());

		pickFolderBtn->setClickedCallback([=] {
			const auto strong = weak.get();
			if (!strong) {
				return;
			}
			FileDialog::GetFolder(
				strong->window().widget().get(),
				Loc(
					u"Выберите папку для экспорта HTML"_q,
					u"Choose folder for HTML export"_q),
				*chosenDir,
				crl::guard(box, [=](QString &&picked) {
					if (picked.isEmpty()) {
						return;
					}
					*chosenDir = QDir::cleanPath(picked);
					Set(u"html_export_dir"_q, *chosenDir);
					dirLabel->setText(
						Loc(u"Папка: "_q, u"Folder: "_q) + *chosenDir);
				}));
		});

		Ui::AddSkip(box->verticalLayout());
		Ui::AddDivider(box->verticalLayout());
		Ui::AddSkip(box->verticalLayout());

		const auto mediaCheck = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				Loc(
					u"Загружать медиафайлы (фото, видео, голосовые, стикеры)"_q,
					u"Download media (photos, videos, voice, stickers)"_q),
				Bool(u"html_export_media"_q, true),
				st::defaultBoxCheckbox),
			st::boxRowPadding + QMargins(0, 2, 0, 4));

		const auto avatarsCheck = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				Loc(
					u"Загружать аватарки участников и чата"_q,
					u"Include user and chat avatars"_q),
				Bool(u"html_export_avatars"_q, true),
				st::defaultBoxCheckbox),
			st::boxRowPadding + QMargins(0, 2, 0, 4));

		const auto standaloneCheck = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				Loc(
					u"Один автономный .html файл (встроить картинки и аудио внутрь)"_q,
					u"Single standalone .html file (embed images & audio)"_q),
				Bool(u"html_export_standalone"_q, false),
				st::defaultBoxCheckbox),
			st::boxRowPadding + QMargins(0, 2, 0, 4));

		const auto autoOpenCheck = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				Loc(
					u"Открыть в браузере сразу после завершения"_q,
					u"Open in browser when finished"_q),
				Bool(u"html_export_auto_open"_q, true),
				st::defaultBoxCheckbox),
			st::boxRowPadding + QMargins(0, 2, 0, 6));

		box->addButton(
			rpl::single(Loc(u"Экспортировать"_q, u"Export"_q)),
			[=] {
				auto opts = HtmlExportOptions{
					.parentDir = *chosenDir,
					.includeMedia = mediaCheck->checked(),
					.includeAvatars = avatarsCheck->checked(),
					.standaloneSingleFile = standaloneCheck->checked(),
					.autoOpen = autoOpenCheck->checked(),
				};
				Set(u"html_export_dir"_q, opts.parentDir);
				Set(u"html_export_media"_q, opts.includeMedia);
				Set(u"html_export_avatars"_q, opts.includeAvatars);
				Set(u"html_export_standalone"_q, opts.standaloneSingleFile);
				Set(u"html_export_auto_open"_q, opts.autoOpen);
				Config::Instance().saveNow();

				const auto curPeer = session->data().peerLoaded(dialogPeerId);
				if (!curPeer) {
					box->closeBox();
					return;
				}
				const auto folderTitle = topicTitle.isEmpty()
					? curPeer->name()
					: u"%1 - %2"_q.arg(curPeer->name(), topicTitle);
				auto prepared = PrepareExportPaths(
					opts.parentDir,
					folderTitle,
					opts.standaloneSingleFile);
				if (prepared.finalHtmlPath.isEmpty()) {
					if (const auto s = weak.get()) {
						s->showToast(Loc(
							u"Не удалось создать путь для экспорта"_q,
							u"Could not create export destination"_q));
					}
					return;
				}
				if (clearSelection) {
					clearSelection();
				}
				box->closeBox();
				std::make_shared<SelectedHtmlExporter>(
					session,
					weak,
					curPeer,
					topicTitle,
					topicRootMsgId,
					hiddenReplyMsgIds,
					std::move(prepared),
					std::move(opts),
					itemIds)->start();
			});
		box->addButton(
			rpl::single(Loc(u"Отмена"_q, u"Cancel"_q)),
			[=] {
				box->closeBox();
			});
	}));
}

void AddExportActionCommon(
		not_null<Ui::PopupMenu*> menu,
		not_null<Window::SessionController*> controller,
		std::vector<FullMsgId> itemIds,
		PeerData *dialogPeer,
		QString topicTitle,
		int32 topicRootMsgId,
		std::set<int32> hiddenReplyMsgIds,
		Fn<void()> clearSelection,
		bool showCountInLabel = true) {
	if (!dialogPeer || itemIds.empty()) {
		return;
	}
	const auto hasServer = ranges::any_of(itemIds, [](const FullMsgId &id) {
		return IsServerMsgId(id.msg);
	});
	if (!hasServer) {
		return;
	}
	const auto weak = base::make_weak(controller);
	const auto dialogPeerId = dialogPeer->id;
	const auto label = showCountInLabel
		? Loc(
			u"Экспорт в HTML (%1)"_q,
			u"Export to HTML (%1)"_q).arg(itemIds.size())
		: Loc(u"Экспорт в HTML"_q, u"Export to HTML"_q);
	menu->addAction(label, [=] {
		if (const auto strong = weak.get()) {
			ShowExportOptionsBox(
				strong,
				itemIds,
				dialogPeerId,
				topicTitle,
				topicRootMsgId,
				hiddenReplyMsgIds,
				clearSelection);
		}
	}, &st::menuIconExport);
}

} // namespace

void AddExportSelectedHtmlAction(
		not_null<Ui::PopupMenu*> menu,
		not_null<Window::SessionController*> controller,
		const std::vector<HistoryView::SelectedItem> &selectedItems,
		not_null<HistoryView::ListWidget*> list) {
	if (selectedItems.empty()) {
		return;
	}
	auto ids = std::vector<FullMsgId>();
	ids.reserve(selectedItems.size());
	auto hiddenReplies = std::set<int32>();
	PeerData *dialogPeer = nullptr;
	Data::ForumTopic *commonTopic = nullptr;
	auto sameTopic = true;
	for (const auto &selected : selectedItems) {
		ids.push_back(selected.msgId);
		if (const auto item = controller->session().data().message(selected.msgId)) {
			if (!dialogPeer) {
				dialogPeer = item->history()->peer;
			}
			if (ShouldHideReplyInLiveUi(item, list)) {
				hiddenReplies.insert(int32(item->id.bare));
			}
			const auto topic = item->topic();
			if (!commonTopic && topic) {
				commonTopic = topic;
			} else if (topic != commonTopic) {
				sameTopic = false;
			}
		}
	}
	const auto topicTitle = (sameTopic && commonTopic)
		? commonTopic->title()
		: QString();
	const auto topicRootId = (sameTopic && commonTopic)
		? int32(commonTopic->rootId().bare)
		: 0;
	AddExportActionCommon(
		menu,
		controller,
		std::move(ids),
		dialogPeer,
		topicTitle,
		topicRootId,
		std::move(hiddenReplies),
		[weak = base::make_weak(list)] {
			if (const auto strong = weak.get()) {
				strong->cancelSelection();
			}
		},
		true);
}

void AddExportSelectedHtmlAction(
		not_null<Ui::PopupMenu*> menu,
		not_null<Window::SessionController*> controller,
		const std::vector<not_null<HistoryItem*>> &items,
		not_null<HistoryInner*> list) {
	if (items.empty()) {
		return;
	}
	auto ids = std::vector<FullMsgId>();
	ids.reserve(items.size());
	auto hiddenReplies = std::set<int32>();
	PeerData *dialogPeer = items.front()->history()->peer;
	Data::ForumTopic *commonTopic = items.front()->topic();
	auto sameTopic = true;
	for (const auto &item : items) {
		ids.push_back(item->fullId());
		if (ShouldHideReplyInLiveUi(item)) {
			hiddenReplies.insert(int32(item->id.bare));
		}
		if (item->topic() != commonTopic) {
			sameTopic = false;
		}
	}
	const auto topicTitle = (sameTopic && commonTopic)
		? commonTopic->title()
		: QString();
	const auto topicRootId = (sameTopic && commonTopic)
		? int32(commonTopic->rootId().bare)
		: 0;
	AddExportActionCommon(
		menu,
		controller,
		std::move(ids),
		dialogPeer,
		topicTitle,
		topicRootId,
		std::move(hiddenReplies),
		[weak = base::make_weak(list)] {
			if (const auto strong = weak.get()) {
				strong->clearSelected();
			}
		},
		true);
}

void AddExportSingleHtmlAction(
		not_null<Ui::PopupMenu*> menu,
		not_null<Window::SessionController*> controller,
		not_null<HistoryItem*> item) {
	if (!item->isRegular() || item->forbidsSaving()) {
		return;
	}
	auto &owner = item->history()->owner();
	auto ids = std::vector<FullMsgId>();
	auto hiddenReplies = std::set<int32>();
	if (const auto group = owner.groups().find(item)) {
		ids.reserve(group->items.size());
		for (const auto &gItem : group->items) {
			if (!gItem->forbidsSaving()) {
				ids.push_back(gItem->fullId());
				if (ShouldHideReplyInLiveUi(gItem)) {
					hiddenReplies.insert(int32(gItem->id.bare));
				}
			}
		}
	} else {
		ids.push_back(item->fullId());
		if (ShouldHideReplyInLiveUi(item)) {
			hiddenReplies.insert(int32(item->id.bare));
		}
	}
	if (ids.empty()) {
		return;
	}
	const auto topic = item->topic();
	const auto topicTitle = topic ? topic->title() : QString();
	const auto topicRootId = topic ? int32(topic->rootId().bare) : 0;
	AddExportActionCommon(
		menu,
		controller,
		std::move(ids),
		item->history()->peer,
		topicTitle,
		topicRootId,
		std::move(hiddenReplies),
		nullptr,
		ids.size() > 1);
}

} // namespace Caelestia
