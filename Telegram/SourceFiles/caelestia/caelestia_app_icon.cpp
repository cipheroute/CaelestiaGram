#include "caelestia/caelestia_app_icon.h"

#include "caelestia/caelestia_config.h"
#include "core/application.h"
#include "main/main_domain.h"
#include "tray.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "window/main_window.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"
#include "styles/style_window.h"

#include <QtGui/QLinearGradient>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QRadialGradient>

namespace Caelestia::AppIcon {
namespace {

struct Palette {
	QColor from;
	QColor to;
	QColor glyphFrom;
	QColor glyphTo;
	QColor rim;
	bool classicPlane = false;
};

[[nodiscard]] QColor Lighter(QColor color, float64 amount) {
	return QColor(
		std::clamp(color.red() + int((255 - color.red()) * amount), 0, 255),
		std::clamp(color.green() + int((255 - color.green()) * amount), 0, 255),
		std::clamp(color.blue() + int((255 - color.blue()) * amount), 0, 255));
}

[[nodiscard]] QColor Darker(QColor color, float64 amount) {
	return QColor(
		std::clamp(int(color.red() * (1.0 - amount)), 0, 255),
		std::clamp(int(color.green() * (1.0 - amount)), 0, 255),
		std::clamp(int(color.blue() * (1.0 - amount)), 0, 255));
}

[[nodiscard]] QColor AccentColor() {
	const auto c = st::windowBgActive->c;
	return c.isValid() ? c : QColor(88, 108, 226);
}

[[nodiscard]] QString NormalizeId(const QString &id) {
	return (id == u"dark"_q) ? u"obsidian"_q : id;
}

[[nodiscard]] QString SubtitleFor(const QString &id) {
	const auto norm = NormalizeId(id);
	if (norm == u"accent"_q) {
		return u"Динамический цвет темы MD3"_q;
	} else if (norm == u"neon"_q) {
		return u"Глубокий космос и неоновое свечение"_q;
	} else if (norm == u"aurora"_q) {
		return u"Градиент северного сияния"_q;
	} else if (norm == u"obsidian"_q) {
		return u"Матовый графит с акцентом темы"_q;
	} else if (norm == u"light"_q) {
		return u"Светлая керамика и контрастный знак"_q;
	} else if (norm == u"sunset"_q) {
		return u"Тёплый кораллово-янтарный градиент"_q;
	} else if (norm == u"telegram"_q) {
		return u"Классический самолётик для маскировки"_q;
	}
	return u"Оригинальный космический логотип"_q;
}

[[nodiscard]] Palette PaletteFor(const QString &id) {
	const auto norm = NormalizeId(id);
	const auto accent = AccentColor();
	if (norm == u"accent"_q) {
		return {
			.from = Darker(accent, 0.12),
			.to = Lighter(accent, 0.28),
			.glyphFrom = Qt::white,
			.glyphTo = QColor(235, 240, 255),
		};
	} else if (norm == u"neon"_q) {
		return {
			.from = QColor(11, 14, 24),
			.to = QColor(24, 29, 52),
			.glyphFrom = QColor(56, 232, 255),
			.glyphTo = QColor(168, 118, 255),
			.rim = QColor(88, 210, 255, 130),
		};
	} else if (norm == u"aurora"_q) {
		return {
			.from = QColor(20, 140, 146),
			.to = QColor(102, 72, 216),
			.glyphFrom = QColor(236, 255, 252),
			.glyphTo = Qt::white,
		};
	} else if (norm == u"obsidian"_q) {
		return {
			.from = QColor(24, 26, 32),
			.to = QColor(44, 48, 60),
			.glyphFrom = Lighter(accent, 0.28),
			.glyphTo = accent,
			.rim = QColor(255, 255, 255, 28),
		};
	} else if (norm == u"light"_q) {
		return {
			.from = QColor(238, 241, 248),
			.to = QColor(255, 255, 255),
			.glyphFrom = accent,
			.glyphTo = Darker(accent, 0.22),
			.rim = QColor(0, 0, 0, 26),
		};
	} else if (norm == u"sunset"_q) {
		return {
			.from = QColor(240, 88, 118),
			.to = QColor(250, 166, 72),
			.glyphFrom = Qt::white,
			.glyphTo = QColor(255, 242, 224),
		};
	} else if (norm == u"telegram"_q) {
		return {
			.from = QColor(34, 135, 203),
			.to = QColor(85, 190, 240),
			.glyphFrom = Qt::white,
			.glyphTo = Qt::white,
			.classicPlane = true,
		};
	}
	return {
		.from = QColor(20, 27, 29),
		.to = QColor(34, 42, 54),
		.glyphFrom = Qt::white,
		.glyphTo = QColor(210, 225, 255),
	};
}

[[nodiscard]] const QImage &BaseGlyphMask256() {
	static const auto mask = [] {
		auto src = QImage(u":/gui/art/logo_256_no_margin.png"_q);
		if (src.isNull()) {
			return QImage();
		}
		src = src.convertToFormat(QImage::Format_ARGB32);
		auto out = QImage(src.size(), QImage::Format_ARGB32_Premultiplied);
		out.fill(Qt::transparent);
		for (int y = 0; y < src.height(); ++y) {
			const auto *inRow = reinterpret_cast<const QRgb*>(src.constScanLine(y));
			auto *outRow = reinterpret_cast<QRgb*>(out.scanLine(y));
			for (int x = 0; x < src.width(); ++x) {
				const auto px = inRow[x];
				const int a = qAlpha(px);
				if (a <= 0) {
					outRow[x] = 0;
					continue;
				}
				const int luma = (77 * qRed(px) + 150 * qGreen(px) + 29 * qBlue(px)) >> 8;
				const int norm = std::clamp((luma - 48) * 255 / (215 - 48), 0, 255);
				const int outA = (norm * a) / 255;
				outRow[x] = qRgba(outA, outA, outA, outA);
			}
		}
		return out;
	}();
	return mask;
}

[[nodiscard]] QImage TintGlyph(int size, const QColor &from, const QColor &to) {
	const auto &baseMask = BaseGlyphMask256();
	if (baseMask.isNull() || size <= 0) {
		return QImage();
	}
	const auto scaledMask = baseMask.scaled(
		size,
		size,
		Qt::KeepAspectRatio,
		Qt::SmoothTransformation);
	auto glyph = QImage(QSize(size, size), QImage::Format_ARGB32_Premultiplied);
	glyph.fill(Qt::transparent);

	QPainter p(&glyph);
	auto hq = PainterHighQualityEnabler(p);
	QLinearGradient grad(0, size, size, 0);
	grad.setColorAt(0., from);
	grad.setColorAt(1., to);
	p.fillRect(QRect(0, 0, size, size), grad);
	p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
	p.drawImage(0, 0, scaledMask);
	return glyph;
}

[[nodiscard]] QPainterPath PaperPlanePath(float64 size) {
	const auto s = [&](float64 x, float64 y) {
		return QPointF(x * size, y * size);
	};
	QPainterPath path;
	path.moveTo(s(0.79, 0.24));
	path.lineTo(s(0.16, 0.49));
	path.quadTo(s(0.125, 0.505), s(0.16, 0.55));
	path.lineTo(s(0.36, 0.62));
	path.lineTo(s(0.42, 0.78));
	path.quadTo(s(0.435, 0.805), s(0.47, 0.785));
	path.lineTo(s(0.56, 0.70));
	path.lineTo(s(0.68, 0.79));
	path.quadTo(s(0.715, 0.805), s(0.74, 0.76));
	path.lineTo(s(0.82, 0.28));
	path.quadTo(s(0.825, 0.235), s(0.79, 0.24));
	path.closeSubpath();
	return path;
}

[[nodiscard]] QPainterPath PaperPlaneCreasePath(float64 size) {
	const auto s = [&](float64 x, float64 y) {
		return QPointF(x * size, y * size);
	};
	QPainterPath path;
	path.moveTo(s(0.36, 0.62));
	path.lineTo(s(0.70, 0.34));
	path.lineTo(s(0.45, 0.65));
	path.lineTo(s(0.43, 0.78));
	path.closeSubpath();
	return path;
}

class ShowcaseHeader final : public Ui::RpWidget {
public:
	ShowcaseHeader(
		QWidget *parent,
		Fn<QString()> currentId,
		Fn<bool()> isSquare)
	: Ui::RpWidget(parent)
	, _currentId(std::move(currentId))
	, _isSquare(std::move(isSquare)) {
		resize(width(), 92);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		Painter p(this);
		auto hq = PainterHighQualityEnabler(p);

		const auto card = rect().marginsRemoved(QMargins(0, 2, 0, 4));
		p.setPen(QPen(st::windowBgRipple->c, 1));
		p.setBrush(st::windowBgOver);
		p.drawRoundedRect(card, 14, 14);

		const auto id = _currentId();
		const auto square = _isSquare();
		const auto iconSize = 58;
		const auto ratio = style::DevicePixelRatio();
		const auto preview = Render(id, iconSize * ratio, square);
		const auto iconRect = QRect(
			card.x() + 14,
			card.y() + (card.height() - iconSize) / 2,
			iconSize,
			iconSize);
		p.drawImage(iconRect, preview);

		QString title = u"CaelestiaGram (оригинал)"_q;
		const auto norm = NormalizeId(id);
		for (const auto &v : Variants()) {
			if (v.id == norm) {
				title = v.title;
				break;
			}
		}

		const auto textX = iconRect.right() + 14;
		const auto textW = std::max(40, card.right() - 14 - textX);
		p.setPen(st::windowFg);
		p.setFont(st::semiboldFont);
		p.drawText(
			QRect(textX, card.y() + 16, textW, 22),
			Qt::AlignLeft | Qt::AlignVCenter,
			st::semiboldFont->elided(title, textW));

		p.setPen(st::windowSubTextFg);
		p.setFont(st::normalFont);
		p.drawText(
			QRect(textX, card.y() + 38, textW, 20),
			Qt::AlignLeft | Qt::AlignVCenter,
			st::normalFont->elided(SubtitleFor(id), textW));

		p.setPen(st::windowActiveTextFg);
		p.drawText(
			QRect(textX, card.y() + 58, textW, 18),
			Qt::AlignLeft | Qt::AlignVCenter,
			square ? u"Форма: Квадратная"_q : u"Форма: Круглая"_q);
	}

private:
	Fn<QString()> _currentId;
	Fn<bool()> _isSquare;

};

class IconCard final : public Ui::AbstractButton {
public:
	IconCard(
		QWidget *parent,
		const Variant &variant,
		Fn<bool()> isSelected,
		Fn<bool()> isSquare)
	: Ui::AbstractButton(parent)
	, _variant(variant)
	, _isSelected(std::move(isSelected))
	, _isSquare(std::move(isSquare)) {
		resize(width(), 64);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		Painter p(this);
		auto hq = PainterHighQualityEnabler(p);

		const auto selected = _isSelected();
		const auto card = rect().marginsRemoved(QMargins(3, 3, 3, 3));
		p.setPen(QPen(
			selected ? st::windowBgActive->c : st::windowBgRipple->c,
			selected ? 2.0 : 1.0));
		p.setBrush((isOver() || isDown() || selected)
			? st::windowBgOver
			: st::windowBg);
		p.drawRoundedRect(card, 12, 12);

		const auto iconSize = 38;
		const auto ratio = style::DevicePixelRatio();
		const auto preview = Render(
			_variant.id,
			iconSize * ratio,
			_isSquare());
		const auto iconRect = QRect(
			card.x() + 10,
			card.y() + (card.height() - iconSize) / 2,
			iconSize,
			iconSize);
		p.drawImage(iconRect, preview);

		const auto textX = iconRect.right() + 10;
		const auto textW = std::max(10, card.right() - 8 - textX);
		p.setPen(selected ? st::windowActiveTextFg : st::windowFg);
		p.setFont(st::semiboldFont);
		p.drawText(
			QRect(textX, card.y(), textW, card.height()),
			Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap,
			_variant.title);
	}

private:
	Variant _variant;
	Fn<bool()> _isSelected;
	Fn<bool()> _isSquare;

};

} // namespace

const std::vector<Variant> &Variants() {
	static const std::vector<Variant> result = {
		{ QString(), u"Оригинал"_q },
		{ u"accent"_q, u"Акцент темы"_q },
		{ u"neon"_q, u"Неон"_q },
		{ u"aurora"_q, u"Аврора"_q },
		{ u"obsidian"_q, u"Графит"_q },
		{ u"light"_q, u"Светлая"_q },
		{ u"sunset"_q, u"Закат"_q },
		{ u"telegram"_q, u"Telegram"_q },
	};
	return result;
}

QImage Render(const QString &id, int size, bool square) {
	if (size <= 0) {
		return QImage();
	}
	const auto norm = NormalizeId(id);
	if (norm.isEmpty()) {
		const auto base = QImage(square
			? u":/gui/art/logo_256_no_margin.png"_q
			: u":/gui/art/logo_256.png"_q);
		if (!base.isNull()) {
			auto result = QImage(
				QSize(size, size),
				QImage::Format_ARGB32_Premultiplied);
			result.fill(Qt::transparent);
			QPainter p(&result);
			auto hq = PainterHighQualityEnabler(p);
			if (square) {
				QPainterPath clip;
				const auto radius = size * 0.23;
				clip.addRoundedRect(QRectF(0, 0, size, size), radius, radius);
				p.setClipPath(clip);
			}
			p.drawImage(
				QRectF(0, 0, size, size),
				base.scaled(
					size,
					size,
					Qt::KeepAspectRatio,
					Qt::SmoothTransformation));
			return result;
		}
	}

	const auto palette = PaletteFor(norm);
	auto result = QImage(
		QSize(size, size),
		QImage::Format_ARGB32_Premultiplied);
	result.fill(Qt::transparent);

	QPainter p(&result);
	auto hq = PainterHighQualityEnabler(p);

	QLinearGradient gradient(0, size, size, 0);
	gradient.setColorAt(0., palette.from);
	gradient.setColorAt(1., palette.to);

	p.setPen(palette.rim.isValid() ? QPen(palette.rim, std::max(1.0, size * 0.025)) : Qt::NoPen);
	p.setBrush(gradient);
	const auto inset = palette.rim.isValid() ? std::max(0.5, size * 0.015) : 0.0;
	const auto rect = QRectF(inset, inset, size - inset * 2, size - inset * 2);
	if (square) {
		const auto radius = size * 0.23;
		p.drawRoundedRect(rect, radius, radius);
	} else {
		p.drawEllipse(rect);
	}

	if (palette.classicPlane) {
		p.setPen(Qt::NoPen);
		p.setBrush(palette.glyphFrom);
		p.drawPath(PaperPlanePath(size));
		p.setBrush(QColor(0, 0, 0, 36));
		p.drawPath(PaperPlaneCreasePath(size));
	} else {
		const auto glyphPad = int(std::round(size * 0.08));
		const auto glyphSize = std::max(8, size - glyphPad * 2);
		const auto glyph = TintGlyph(glyphSize, palette.glyphFrom, palette.glyphTo);
		if (!glyph.isNull()) {
			p.drawImage(glyphPad, glyphPad, glyph);
		}
	}

	return result;
}

QImage Current(int size) {
	return Render(
		Caelestia::String(u"app_icon"_q),
		size,
		Caelestia::Bool(u"app_icon_square"_q));
}

void Apply() {
	const auto hasCustom = !Caelestia::String(u"app_icon"_q).isEmpty()
		|| Caelestia::Bool(u"app_icon_square"_q);
	Window::OverrideApplicationIcon(hasCustom ? Current(256) : QImage());
	Core::App().refreshApplicationIcon();
	Core::App().tray().updateIconCounters();
	Core::App().domain().notifyUnreadBadgeChanged();
}

void ShowAppIconBox(not_null<Window::SessionController*> controller) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Иконка приложения и трея"_q));
		box->setWidth(st::boxWideWidth);

		struct State {
			QString currentId = NormalizeId(Caelestia::String(u"app_icon"_q));
			bool square = Caelestia::Bool(u"app_icon_square"_q);
			QPointer<ShowcaseHeader> header;
			std::vector<QPointer<IconCard>> cards;
		};
		const auto state = box->lifetime().make_state<State>();
		const auto repaintAll = [=] {
			if (state->header) {
				state->header->update();
			}
			for (const auto &card : state->cards) {
				if (card) {
					card->update();
				}
			}
		};

		state->header = box->addRow(
			object_ptr<ShowcaseHeader>(
				box,
				[=] { return state->currentId; },
				[=] { return state->square; }),
			st::boxRowPadding + QMargins(0, 4, 0, 10));

		const auto &variants = Variants();
		for (size_t i = 0; i < variants.size(); i += 2) {
			const auto row = box->addRow(
				object_ptr<Ui::RpWidget>(box),
				st::boxRowPadding + QMargins(0, 0, 0, 2));
			row->resize(row->width(), 64);

			const auto leftVariant = variants[i];
			const auto leftCard = Ui::CreateChild<IconCard>(
				row,
				leftVariant,
				[=] { return state->currentId == leftVariant.id; },
				[=] { return state->square; });
			leftCard->setClickedCallback([=] {
				if (state->currentId == leftVariant.id) {
					return;
				}
				state->currentId = leftVariant.id;
				Caelestia::Set(u"app_icon"_q, leftVariant.id);
				Apply();
				repaintAll();
			});
			state->cards.push_back(leftCard);

			QPointer<IconCard> rightCard;
			if (i + 1 < variants.size()) {
				const auto rightVariant = variants[i + 1];
				rightCard = Ui::CreateChild<IconCard>(
					row,
					rightVariant,
					[=] { return state->currentId == rightVariant.id; },
					[=] { return state->square; });
				rightCard->setClickedCallback([=] {
					if (state->currentId == rightVariant.id) {
						return;
					}
					state->currentId = rightVariant.id;
					Caelestia::Set(u"app_icon"_q, rightVariant.id);
					Apply();
					repaintAll();
				});
				state->cards.push_back(rightCard);
			}

			row->sizeValue(
			) | rpl::on_next([=](QSize size) {
				const auto gap = 6;
				const auto halfW = std::max(60, (size.width() - gap) / 2);
				leftCard->setGeometry(0, 0, halfW, size.height());
				if (rightCard) {
					rightCard->setGeometry(halfW + gap, 0, size.width() - halfW - gap, size.height());
				}
			}, row->lifetime());
		}

		Ui::AddSkip(box->verticalLayout());
		Ui::AddDivider(box->verticalLayout());
		Ui::AddSkip(box->verticalLayout());

		const auto squareCheck = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				u"Квадратная иконка"_q,
				state->square,
				st::defaultBoxCheckbox),
			st::boxRowPadding + QMargins(0, 4, 0, 8));
		squareCheck->checkedChanges(
		) | rpl::on_next([=](bool checked) {
			if (state->square == checked) {
				return;
			}
			state->square = checked;
			Caelestia::Set(u"app_icon_square"_q, checked);
			Apply();
			repaintAll();
		}, squareCheck->lifetime());

		box->addButton(rpl::single(u"Готово"_q), [=] {
			box->closeBox();
		});
	}));
}

} // namespace Caelestia::AppIcon
