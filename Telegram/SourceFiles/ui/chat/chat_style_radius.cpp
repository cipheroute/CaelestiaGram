/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ui/chat/chat_style_radius.h"

#include "base/options.h"
#include "caelestia/caelestia_theme.h"
#include "ui/chat/message_bubble.h"
#include "ui/style/style_core.h"

#include "styles/style_chat.h"

namespace Ui {
namespace {

base::options::toggle UseSmallMsgBubbleRadius({
	.id = kOptionUseSmallMsgBubbleRadius,
	.name = "Use small message bubble radius",
	.description = "Makes most message bubbles square-ish.",
	.restartRequired = true,
});

} // namespace

const char kOptionUseSmallMsgBubbleRadius[] = "use-small-msg-bubble-radius";

int BubbleRadiusSmall() {
	return Caelestia::ThemeManager::Instance().expressiveBubbles()
		? style::ConvertScale(5)
		: st::bubbleRadiusSmall;
}

int BubbleRadiusLarge() {
	if (UseSmallMsgBubbleRadius.value()) {
		return st::bubbleRadiusSmall;
	}
	return Caelestia::ThemeManager::Instance().expressiveBubbles()
		? style::ConvertScale(22)
		: st::bubbleRadiusLarge;
}

int BubbleCornerRadius(BubbleCornerRounding corner) {
	switch (corner) {
	case BubbleCornerRounding::None: return 0;
	case BubbleCornerRounding::Tail:
		return Caelestia::ThemeManager::Instance().expressiveBubbles()
			? BubbleRadiusSmall()
			: 0;
	case BubbleCornerRounding::Small: return BubbleRadiusSmall();
	case BubbleCornerRounding::Large: return BubbleRadiusLarge();
	}
	Unexpected("Corner in BubbleCornerRadius.");
}

int MsgFileThumbRadiusSmall() {
	return st::msgFileThumbRadiusSmall;
}

int MsgFileThumbRadiusLarge() {
	if (UseSmallMsgBubbleRadius.value()) {
		return st::msgFileThumbRadiusSmall;
	}
	return Caelestia::ThemeManager::Instance().expressiveBubbles()
		? style::ConvertScale(20)
		: st::msgFileThumbRadiusLarge;
}

}
