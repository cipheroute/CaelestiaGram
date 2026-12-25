/*
This file is part of CaelestiaGram.
*/
#pragma once

#include "base/basic_types.h"
#include "caelestia/caelestia_config.h"
#include "caelestia/caelestia_theme.h"
#include "core/ui_integration.h"
#include "data/data_chat_filters.h"
#include "data/data_session.h"
#include "main/main_session.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"
#include "ui/effects/animation_value.h"
#include "ui/effects/animations.h"
#include "ui/filter_icons.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/text/text.h"
#include "ui/text/text_entity.h"

#include <QtCore/QPointer>
#include <QtCore/QStringList>
#include <QtGui/QCursor>
#include <QtGui/QFontMetricsF>
#include <QtGui/QLinearGradient>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>
#include <QtGui/QWheelEvent>

#include <algorithm>
#include <cmath>
#include <vector>

namespace Caelestia {

class CaelestiaBarPreviewWidget final : public Ui::RpWidget {
public:
	CaelestiaBarPreviewWidget(
		QWidget *parent,
		not_null<Main::Session*> session,
		QStringList items,
		bool showFolderTitles,
		bool scrollMode,
		Fn<void(QStringList)> onOrderChanged)
	: Ui::RpWidget(parent)
	, _session(session)
	, _showFolderTitles(showFolderTitles)
	, _scrollMode(scrollMode)
	, _onOrderChanged(std::move(onOrderChanged)) {
		setMouseTracking(true);
		buildItems(items);
		_introStartMs = crl::now();

		auto &theme = Caelestia::ThemeManager::Instance();
		theme.schemeChanges(
		) | rpl::on_next([this](const Caelestia::SchemeInfo &) {
			update();
		}, lifetime());
		style::PaletteChanged(
		) | rpl::on_next([this] {
			update();
		}, lifetime());

		resize(width(), computeTotalHeight(style::ConvertScale(390)));
		ensureTicker();
	}

	void setItems(const QStringList &items) {
		buildItems(items);
		_dragIndex = -1;
		_gesture = Gesture::None;
		resize(width(), computeTotalHeight(std::max(width(), style::ConvertScale(320))));
		ensureTicker();
		update();
	}

protected:
	int resizeGetHeight(int newWidth) override {
		return computeTotalHeight(newWidth);
	}

	void paintEvent(QPaintEvent *) override {
		auto p = QPainter(this);
		auto hq = PainterHighQualityEnabler(p);

		const auto &theme = Caelestia::ThemeManager::Instance();
		const auto cardBg = theme.surfaceContainerColor().isValid()
			? theme.surfaceContainerColor()
			: st::windowBgOver->c;
		const auto dockBg = theme.surfaceContainerHighColor().isValid()
			? theme.surfaceContainerHighColor()
			: st::boxBg->c;
		const auto hoverBg = theme.surfaceContainerHighestColor().isValid()
			? theme.surfaceContainerHighestColor()
			: st::windowBgRipple->c;
		const auto primary = theme.primaryColor().isValid()
			? theme.primaryColor()
			: st::windowBgActive->c;
		const auto primaryCont = theme.primaryContainerColor().isValid()
			? theme.primaryContainerColor()
			: anim::with_alpha(primary, 0.24);
		const auto onPrimaryCont = theme.onPrimaryContainerColor().isValid()
			? theme.onPrimaryContainerColor()
			: st::windowFg->c;
		const auto borderCol = theme.outlineVariantColor().isValid()
			? anim::with_alpha(theme.outlineVariantColor(), 0.55)
			: anim::with_alpha(st::windowSubTextFg->c, 0.22);

		const auto padX = float64(style::ConvertScale(16));
		const auto stageTop = float64(style::ConvertScale(4));
		const auto stageH = float64(style::ConvertScale(116));
		const auto stageRect = QRectF(
			padX,
			stageTop,
			std::max(40.0, float64(width()) - 2.0 * padX),
			stageH);

		// Stage card
		const auto cardR = float64(style::ConvertScale(20));
		p.setPen(QPen(borderCol, 1.0));
		p.setBrush(cardBg);
		p.drawRoundedRect(stageRect.adjusted(0.5, 0.5, -0.5, -0.5), cardR, cardR);

		// Subtle header badges inside stage
		const auto badgeFont = [&] {
			auto f = st::semiboldFont->f;
			f.setPixelSize(std::max(9, style::ConvertScale(10)));
			return f;
		}();
		p.setFont(badgeFont);
		const auto badgeMetrics = QFontMetricsF(badgeFont);
		const auto liveText = Loc(u"ЖИВОЕ ПРЕВЬЮ"_q, u"LIVE PREVIEW"_q);
		const auto liveW = badgeMetrics.horizontalAdvance(liveText)
			+ float64(style::ConvertScale(16));
		const auto badgeH = float64(style::ConvertScale(20));
		const auto liveRect = QRectF(
			stageRect.left() + style::ConvertScale(12),
			stageRect.top() + style::ConvertScale(10),
			liveW,
			badgeH);
		p.setPen(Qt::NoPen);
		p.setBrush(anim::with_alpha(primary, 0.14));
		p.drawRoundedRect(liveRect, badgeH / 2.0, badgeH / 2.0);
		p.setPen(primary);
		p.drawText(liveRect, Qt::AlignCenter, liveText);

		const auto modeText = _scrollMode
			? Loc(u"Прокрутка"_q, u"Scrollable"_q)
			: Loc(u"Компактный"_q, u"Compact"_q);
		const auto modeW = badgeMetrics.horizontalAdvance(modeText)
			+ float64(style::ConvertScale(14));
		const auto modeRect = QRectF(
			stageRect.right() - style::ConvertScale(12) - modeW,
			stageRect.top() + style::ConvertScale(10),
			modeW,
			badgeH);
		p.setPen(Qt::NoPen);
		p.setBrush(anim::with_alpha(st::windowSubTextFg->c, 0.12));
		p.drawRoundedRect(modeRect, badgeH / 2.0, badgeH / 2.0);
		p.setPen(st::windowSubTextFg->c);
		p.drawText(modeRect, Qt::AlignCenter, modeText);

		// Compute bar geometry centered vertically in lower area of stage
		const auto bar = computeBarLayout(stageRect);

		// 1. Search pill (with jelly stretch / rubber-band)
		{
			const auto searchT = _searchExpand;
			const auto pullSquashX = 1.0 + std::clamp(std::abs(_searchPullX) / 140.0, 0.0, 0.14);
			const auto pullSquashY = 1.0 - std::clamp(std::abs(_searchPullX) / 260.0, 0.0, 0.08)
				+ std::clamp(std::abs(_searchPullY) / 160.0, 0.0, 0.10);
			const auto sr = bar.searchRect;
			p.save();
			p.translate(sr.center().x() + _searchPullX * 0.25, sr.center().y() + _searchPullY * 0.35);
			p.scale(pullSquashX, pullSquashY);
			p.translate(-sr.center());

			const auto srR = sr.height() / 2.0;
			const auto searchFill = anim::color(
				anim::color(dockBg, hoverBg, std::clamp(_searchHover, 0.0, 1.0)),
				primaryCont,
				std::clamp(searchT * 0.72, 0.0, 0.85));
			p.setPen(QPen(
				anim::color(
					anim::with_alpha(borderCol, 0.65),
					anim::with_alpha(primary, 0.65),
					std::clamp(std::max(searchT, _searchHover * 0.5), 0.0, 1.0)),
				1.0));
			p.setBrush(searchFill);
			p.drawRoundedRect(sr, srR, srR);

			const auto iconColor = anim::color(
				anim::color(st::windowSubTextFg->c, st::windowFg->c, std::clamp(_searchHover, 0.0, 1.0)),
				onPrimaryCont,
				std::clamp(searchT, 0.0, 1.0));
			const auto &sIcon = st::menuIconSearch;
			const auto iconW = float64(sIcon.width());
			const auto iconH = float64(sIcon.height());
			const auto compactX = sr.left() + (sr.height() - iconW) / 2.0;
			const auto expandedX = sr.left() + float64(style::ConvertScale(10));
			const auto iconX = compactX + (expandedX - compactX) * std::clamp(searchT, 0.0, 1.0);
			const auto iconY = sr.top() + (sr.height() - iconH) / 2.0;
			sIcon.paint(
				p,
				int(std::round(iconX)),
				int(std::round(iconY)),
				width(),
				iconColor);

			if (searchT > 0.08) {
				const auto textLeft = iconX + iconW + float64(style::ConvertScale(6));
				const auto textW = sr.right() - style::ConvertScale(10) - textLeft;
				if (textW > 6.0) {
					p.save();
					p.setOpacity(std::clamp(searchT, 0.0, 1.0));
					p.setFont(labelFont());
					p.setPen(anim::with_alpha(iconColor, 0.85));
					const auto ph = Loc(u"Поиск чатов..."_q, u"Search chats..."_q);
					p.drawText(
						QRectF(textLeft, sr.top(), textW, sr.height()),
						Qt::AlignLeft | Qt::AlignVCenter,
						QFontMetricsF(labelFont()).elidedText(ph, Qt::ElideRight, textW));
					p.restore();
				}
			}
			p.restore();
		}

		// 2. Action Dock Capsule
		if (_items.empty()) {
			const auto capR = bar.capsuleRect.height() / 2.0;
			p.setPen(QPen(borderCol, 1.0, Qt::DashLine));
			p.setBrush(anim::with_alpha(dockBg, 0.6));
			p.drawRoundedRect(bar.capsuleRect, capR, capR);
			p.setFont(labelFont());
			p.setPen(st::windowSubTextFg->c);
			p.drawText(
				bar.capsuleRect,
				Qt::AlignCenter,
				Loc(u"Добавьте элементы выше"_q, u"Enable items above"_q));
		} else {
			const auto capRect = bar.capsuleRect;
			const auto capR = capRect.height() / 2.0;
			QPainterPath capPath;
			capPath.addRoundedRect(capRect, capR, capR);
			p.setPen(QPen(anim::with_alpha(borderCol, 0.7), 1.0));
			p.setBrush(dockBg);
			p.drawPath(capPath);

			// Paint non-dragged items clipped inside capsule
			p.save();
			p.setClipPath(capPath, Qt::IntersectClip);

			const auto introT = introProgress();
			for (auto i = 0; i < int(_items.size()); ++i) {
				if (i == _dragIndex && _gesture == Gesture::Reorder) {
					continue;
				}
				paintItem(
					p,
					i,
					bar,
					introT,
					hoverBg,
					primary,
					primaryCont,
					onPrimaryCont,
					false);
			}

			// Soft edge fades when horizontally scrolled
			if (_maxScrollX > 1.0) {
				const auto fadeW = float64(style::ConvertScale(18));
				if (_scrollX > 1.0) {
					QLinearGradient lg(capRect.left(), 0, capRect.left() + fadeW, 0);
					lg.setColorAt(0.0, dockBg);
					lg.setColorAt(1.0, anim::with_alpha(dockBg, 0.0));
					p.setPen(Qt::NoPen);
					p.setBrush(lg);
					p.drawRect(QRectF(capRect.left(), capRect.top(), fadeW, capRect.height()));
				}
				if (_scrollX < _maxScrollX - 1.0) {
					QLinearGradient rg(capRect.right() - fadeW, 0, capRect.right(), 0);
					rg.setColorAt(0.0, anim::with_alpha(dockBg, 0.0));
					rg.setColorAt(1.0, dockBg);
					p.setPen(Qt::NoPen);
					p.setBrush(rg);
					p.drawRect(QRectF(capRect.right() - fadeW, capRect.top(), fadeW, capRect.height()));
				}
			}
			p.restore();

			// Paint actively dragged item on top (unclipped so lift & shadow pop cleanly!)
			if (_dragIndex >= 0
				&& _dragIndex < int(_items.size())
				&& _gesture == Gesture::Reorder) {
				paintItem(
					p,
					_dragIndex,
					bar,
					0.0,
					hoverBg,
					primary,
					primaryCont,
					onPrimaryCont,
					true);
			}
		}

		// 3. Compact numbered order chips readout below stage
		auto curY = stageRect.bottom() + float64(style::ConvertScale(12));
		if (!_items.empty()) {
			const auto chipFont = [&] {
				auto f = st::normalFont->f;
				f.setPixelSize(std::max(10, style::ConvertScale(11)));
				return f;
			}();
			p.setFont(chipFont);
			const auto fm = QFontMetricsF(chipFont);
			const auto chipH = float64(style::ConvertScale(24));
			const auto chipGap = float64(style::ConvertScale(6));
			const auto chipPadX = float64(style::ConvertScale(9));
			auto cx = padX;
			const auto maxRight = float64(width()) - padX;
			for (auto i = 0; i < int(_items.size()); ++i) {
				const auto text = u"%1. %2"_q.arg(i + 1).arg(_items[i].plainTitle);
				const auto chipW = std::min(
					maxRight - padX,
					fm.horizontalAdvance(text) + 2.0 * chipPadX);
				if (cx + chipW > maxRight + 0.5 && cx > padX + 0.5) {
					cx = padX;
					curY += chipH + chipGap;
				}
				const auto r = QRectF(cx, curY, chipW, chipH);
				const auto isActive = (i == _dragIndex) || (i == _hoveredItem) || _items[i].expanded;
				p.setPen(QPen(
					isActive ? anim::with_alpha(primary, 0.55) : anim::with_alpha(borderCol, 0.6),
					1.0));
				p.setBrush(isActive ? anim::with_alpha(primaryCont, 0.65) : cardBg);
				p.drawRoundedRect(r, chipH / 2.0, chipH / 2.0);
				p.setPen(isActive ? onPrimaryCont : st::windowSubTextFg->c);
				p.drawText(
					r.marginsRemoved(QMarginsF(chipPadX, 0., chipPadX, 0.)),
					Qt::AlignCenter,
					fm.elidedText(text, Qt::ElideRight, chipW - 2.0 * chipPadX));
				cx += chipW + chipGap;
			}
			curY += chipH + float64(style::ConvertScale(10));
		}

		// 4. Interactive gesture hint
		const auto hintFont = st::settingsExperimentalAbout.style.font->f;
		p.setFont(hintFont);
		p.setPen(st::windowSubTextFg->c);
		const auto hintRect = QRectF(
			padX,
			curY,
			std::max(40.0, float64(width()) - 2.0 * padX),
			float64(height()) - curY - style::ConvertScale(4));
		p.drawText(
			hintRect,
			Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
			hintText());
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto pos = e->position();
		const auto stageRect = currentStageRect();
		const auto bar = computeBarLayout(stageRect);

		if (_pressTarget == -2) {
			const auto dx = pos.x() - _pressPos.x();
			const auto dy = pos.y() - _pressPos.y();
			const auto dist = std::hypot(dx, dy);
			if (dist > 5.0) {
				_searchDragged = true;
			}
			if (_searchDragged) {
				const auto signX = (dx >= 0.0) ? 1.0 : -1.0;
				const auto signY = (dy >= 0.0) ? 1.0 : -1.0;
				_searchPullX = signX * 28.0 * (1.0 - std::exp(-std::abs(dx) / 48.0));
				_searchPullY = signY * 14.0 * (1.0 - std::exp(-std::abs(dy) / 42.0));
				update();
			}
			return;
		}

		if (_pressTarget >= 0 && _pressTarget < int(_items.size())) {
			const auto dx = pos.x() - _pressPos.x();
			const auto dy = pos.y() - _pressPos.y();
			const auto dist = std::hypot(dx, dy);

			if (_gesture == Gesture::None && dist > float64(style::ConvertScale(6))) {
				const auto verticalPull = (std::abs(dy) > std::abs(dx) * 1.15)
					&& (dy > 0.0 || _items[_pressTarget].expanded);
				if (verticalPull) {
					_gesture = Gesture::PullExpand;
				} else {
					_gesture = Gesture::Reorder;
					_dragIndex = _pressTarget;
					_dragStartItemX = _items[_dragIndex].x;
					_dragGrabOffset = pos.x() - (bar.contentOriginX + _items[_dragIndex].x - _scrollX);
					_orderChangedDuringDrag = false;
				}
				setCursor(Qt::ClosedHandCursor);
				ensureTicker();
			}

			if (_gesture == Gesture::Reorder
				&& _dragIndex >= 0
				&& _dragIndex < int(_items.size())) {
				const auto rawX = (pos.x() - _dragGrabOffset) - bar.contentOriginX + _scrollX;
				_items[_dragIndex].x = rawX;
				_items[_dragIndex].velX = 0.0;

				// Auto-scroll near capsule edges when scrollable
				if (_maxScrollX > 1.0) {
					const auto edgeZone = float64(style::ConvertScale(28));
					if (pos.x() < bar.capsuleRect.left() + edgeZone) {
						_scrollTargetX = std::clamp(_scrollTargetX - 8.0, 0.0, _maxScrollX);
					} else if (pos.x() > bar.capsuleRect.right() - edgeZone) {
						_scrollTargetX = std::clamp(_scrollTargetX + 8.0, 0.0, _maxScrollX);
					}
				}

				const auto dragCenter = _items[_dragIndex].x + _items[_dragIndex].w * 0.5;
				// Check left swap
				while (_dragIndex > 0) {
					const auto leftSlotX = slotTargetX(_dragIndex - 1);
					const auto leftMid = leftSlotX + itemTargetWidth(_dragIndex - 1) * 0.5;
					if (dragCenter < leftMid) {
						std::swap(_items[_dragIndex], _items[_dragIndex - 1]);
						--_dragIndex;
						_pressTarget = _dragIndex;
						_orderChangedDuringDrag = true;
					} else {
						break;
					}
				}
				// Check right swap
				while (_dragIndex + 1 < int(_items.size())) {
					const auto rightSlotX = slotTargetX(_dragIndex + 1);
					const auto rightMid = rightSlotX + itemTargetWidth(_dragIndex + 1) * 0.5;
					if (dragCenter > rightMid) {
						std::swap(_items[_dragIndex], _items[_dragIndex + 1]);
						++_dragIndex;
						_pressTarget = _dragIndex;
						_orderChangedDuringDrag = true;
					} else {
						break;
					}
				}
				ensureTicker();
				update();
				return;
			}

			if (_gesture == Gesture::PullExpand) {
				auto &item = _items[_pressTarget];
				const auto signY = (dy >= 0.0) ? 1.0 : -1.0;
				const auto signX = (dx >= 0.0) ? 1.0 : -1.0;
				item.pullY = signY * 22.0 * (1.0 - std::exp(-std::abs(dy) / 38.0));
				item.pullX = signX * 14.0 * (1.0 - std::exp(-std::abs(dx) / 48.0));
				_pullRawDeltaY = dy;
				ensureTicker();
				update();
				return;
			}
			return;
		}

		// Hover hit-testing
		const auto hit = hitTest(pos, bar);
		const auto hoverSearch = (hit == -2);
		const auto hoverItem = (hit >= 0) ? hit : -1;
		if (hoverSearch != _searchHovered || hoverItem != _hoveredItem) {
			_searchHovered = hoverSearch;
			_hoveredItem = hoverItem;
			if (hoverSearch) {
				setCursor(Qt::PointingHandCursor);
			} else if (hoverItem >= 0) {
				setCursor(Qt::OpenHandCursor);
			} else {
				setCursor(Qt::ArrowCursor);
			}
			ensureTicker();
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			Ui::RpWidget::mousePressEvent(e);
			return;
		}
		const auto pos = e->position();
		const auto bar = computeBarLayout(currentStageRect());
		const auto hit = hitTest(pos, bar);
		_pressPos = pos;
		_pressTarget = hit;
		_gesture = Gesture::None;
		_searchDragged = false;
		_pullRawDeltaY = 0.0;
		if (hit >= 0) {
			setCursor(Qt::ClosedHandCursor);
		}
	}

	void mouseReleaseEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			Ui::RpWidget::mouseReleaseEvent(e);
			return;
		}
		const auto pos = e->position();
		const auto dx = pos.x() - _pressPos.x();
		const auto dy = pos.y() - _pressPos.y();
		const auto dist = std::hypot(dx, dy);

		if (_pressTarget == -2) {
			const auto shouldToggle = (dist < float64(style::ConvertScale(8)))
				|| (!_searchExpanded && (dx > 18.0 || dy > 14.0))
				|| (_searchExpanded && (dx < -18.0 || dy < -14.0));
			if (shouldToggle) {
				_searchExpanded = !_searchExpanded;
				_searchExpandVel += _searchExpanded ? 4.4 : -3.8;
				if (_searchExpanded) {
					// Gently collapse expanded items so search has room
					for (auto &it : _items) {
						if (it.expanded) {
							it.expanded = false;
							it.velExpand -= 2.5;
						}
					}
				}
			}
			_searchPullX = 0.0;
			_searchPullY = 0.0;
			_searchDragged = false;
		} else if (_pressTarget >= 0 && _pressTarget < int(_items.size())) {
			if (_gesture == Gesture::Reorder) {
				if (_dragIndex >= 0 && _dragIndex < int(_items.size())) {
					_items[_dragIndex].velX = 0.0;
				}
				if (_orderChangedDuringDrag) {
					emitOrderChanged();
				}
			} else if (_gesture == Gesture::PullExpand) {
				auto &item = _items[_pressTarget];
				const auto shouldToggle = (!item.expanded && _pullRawDeltaY > 14.0)
					|| (item.expanded && std::abs(_pullRawDeltaY) > 14.0);
				if (shouldToggle) {
					toggleItemExpanded(_pressTarget);
				}
				item.pullX = 0.0;
				item.pullY = 0.0;
			} else if (dist < float64(style::ConvertScale(8))) {
				toggleItemExpanded(_pressTarget);
			}
		}

		_pressTarget = -1;
		_dragIndex = -1;
		_gesture = Gesture::None;
		_orderChangedDuringDrag = false;
		const auto bar = computeBarLayout(currentStageRect());
		const auto hit = hitTest(pos, bar);
		setCursor(hit == -2
			? Qt::PointingHandCursor
			: (hit >= 0 ? Qt::OpenHandCursor : Qt::ArrowCursor));
		ensureTicker();
		update();
	}

	void leaveEventHook(QEvent *e) override {
		if (_pressTarget == -1) {
			_searchHovered = false;
			_hoveredItem = -1;
			setCursor(Qt::ArrowCursor);
			ensureTicker();
			update();
		}
		Ui::RpWidget::leaveEventHook(e);
	}

	void wheelEvent(QWheelEvent *e) override {
		if (_maxScrollX <= 1.0) {
			Ui::RpWidget::wheelEvent(e);
			return;
		}
		const auto delta = (std::abs(e->angleDelta().x()) > std::abs(e->angleDelta().y()))
			? e->angleDelta().x()
			: e->angleDelta().y();
		if (delta != 0) {
			_scrollTargetX = std::clamp(
				_scrollTargetX - float64(delta) * 0.45,
				0.0,
				_maxScrollX);
			ensureTicker();
			e->accept();
			return;
		}
		Ui::RpWidget::wheelEvent(e);
	}

private:
	enum class Gesture {
		None,
		Reorder,
		PullExpand,
	};

	struct PreviewItem {
		QString id;
		QString plainTitle;
		Ui::Text::String richTitle;
		const style::icon *icon = nullptr;
		bool isFolder = false;
		bool isFilterIcon = false;
		float64 compactW = 36.0;
		float64 titleCompactW = 36.0;
		float64 expandedW = 110.0;

		bool expanded = false;
		bool initialized = false;
		float64 x = 0.0;
		float64 velX = 0.0;
		float64 w = 36.0;
		float64 velW = 0.0;
		float64 expand = 0.0;
		float64 velExpand = 0.0;
		float64 lift = 0.0;
		float64 velLift = 0.0;
		float64 hover = 0.0;
		float64 velHover = 0.0;
		float64 pullX = 0.0;
		float64 pullY = 0.0;
	};

	struct BarLayout {
		QRectF searchRect;
		QRectF capsuleRect;
		float64 innerH = 34.0;
		float64 capsulePad = 4.0;
		float64 contentOriginX = 0.0;
	};

	[[nodiscard]] static QString Loc(const QString &ru, const QString &en) {
		return Caelestia::IsRussianUi() ? ru : en;
	}

	[[nodiscard]] QString hintText() const {
		return Loc(
			u"Тяните элементы влево/вправо для смены порядка • Потяните элемент вниз или нажмите, чтобы раскрыть с пружинной анимацией"_q,
			u"Drag items left/right to reorder • Pull an item down or click to jelly-expand"_q);
	}

	[[nodiscard]] QFont labelFont() const {
		auto f = st::semiboldFont->f;
		f.setPixelSize(std::max(10, style::ConvertScale(12)));
		return f;
	}

	[[nodiscard]] QRectF currentStageRect() const {
		const auto padX = float64(style::ConvertScale(16));
		return QRectF(
			padX,
			float64(style::ConvertScale(4)),
			std::max(40.0, float64(width()) - 2.0 * padX),
			float64(style::ConvertScale(116)));
	}

	[[nodiscard]] int computeTotalHeight(int totalWidth) const {
		const auto safeW = std::max(totalWidth, style::ConvertScale(280));
		const auto padX = float64(style::ConvertScale(16));
		const auto contentW = std::max(40.0, float64(safeW) - 2.0 * padX);
		auto h = float64(style::ConvertScale(4 + 116 + 12));

		if (!_items.empty()) {
			auto f = st::normalFont->f;
			f.setPixelSize(std::max(10, style::ConvertScale(11)));
			const auto fm = QFontMetricsF(f);
			const auto chipH = float64(style::ConvertScale(24));
			const auto chipGap = float64(style::ConvertScale(6));
			const auto chipPadX = float64(style::ConvertScale(9));
			auto cx = 0.0;
			auto rows = 1;
			for (auto i = 0; i < int(_items.size()); ++i) {
				const auto text = u"%1. %2"_q.arg(i + 1).arg(_items[i].plainTitle);
				const auto chipW = std::min(contentW, fm.horizontalAdvance(text) + 2.0 * chipPadX);
				if (cx + chipW > contentW + 0.5 && cx > 0.5) {
					cx = 0.0;
					++rows;
				}
				cx += chipW + chipGap;
			}
			h += rows * chipH + std::max(0, rows - 1) * chipGap + float64(style::ConvertScale(10));
		}

		const auto hintFm = QFontMetricsF(st::settingsExperimentalAbout.style.font->f);
		const auto hintBounds = hintFm.boundingRect(
			QRectF(0., 0., contentW, 400.),
			Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
			hintText());
		h += std::ceil(hintBounds.height()) + float64(style::ConvertScale(8));
		return int(std::ceil(h));
	}

	void buildItems(const QStringList &ids) {
		_items.clear();
		_items.reserve(ids.size());
		const auto fm = QFontMetricsF(labelFont());
		const auto baseCompact = float64(style::ConvertScale(36));
		const auto iconSlot = float64(style::ConvertScale(20));

		for (const auto &rawId : ids) {
			const auto id = (rawId == u"new_chat"_q) ? u"contacts"_q : rawId;
			PreviewItem item;
			item.id = id;
			item.compactW = baseCompact;

			TextWithEntities rich;
			if (id == u"caelestia_settings"_q) {
				item.plainTitle = u"Caelestia"_q;
				rich.text = item.plainTitle;
				item.icon = &st::menuIconPalette;
			} else if (id == u"archive"_q) {
				item.plainTitle = Loc(u"Архив"_q, u"Archive"_q);
				rich.text = item.plainTitle;
				item.icon = &st::menuIconArchive;
			} else if (id == u"saved"_q) {
				item.plainTitle = Loc(u"Избранное"_q, u"Saved"_q);
				rich.text = item.plainTitle;
				item.icon = &st::menuIconSavedMessages;
			} else if (id == u"unread"_q) {
				item.plainTitle = Loc(u"Непрочит."_q, u"Unread"_q);
				rich.text = item.plainTitle;
				item.icon = &st::menuIconMarkUnread;
			} else if (id == u"contacts"_q) {
				item.plainTitle = Loc(u"Контакты"_q, u"Contacts"_q);
				rich.text = item.plainTitle;
				item.icon = &st::menuIconGroups;
			} else if (id == u"settings"_q) {
				item.plainTitle = Loc(u"Настройки"_q, u"Settings"_q);
				rich.text = item.plainTitle;
				item.icon = &st::menuIconSettings;
			} else if (id.startsWith(u"folder:"_q)) {
				item.isFolder = true;
				bool ok = false;
				const auto fid = FilterId(id.mid(7).toInt(&ok));
				const Data::ChatFilter *matched = nullptr;
				if (ok) {
					for (const auto &f : _session->data().chatsFilters().list()) {
						if (f.id() == fid) {
							matched = &f;
							break;
						}
					}
				}
				if (matched) {
					rich = matched->title().text;
					item.plainTitle = rich.text.trimmed();
					if (item.plainTitle.isEmpty()) {
						item.plainTitle = Loc(u"Папка "_q, u"Folder "_q) + QString::number(fid);
						rich = TextWithEntities{ item.plainTitle };
					}
					item.icon = Ui::LookupFilterIcon(Ui::ComputeFilterIcon(*matched)).normal;
					item.isFilterIcon = true;
				} else {
					item.plainTitle = Loc(u"Папка "_q, u"Folder "_q) + id.mid(7);
					rich.text = item.plainTitle;
					item.icon = &st::menuIconShowInFolder;
				}
			} else {
				continue;
			}

			const auto weak = QPointer<CaelestiaBarPreviewWidget>(this);
			item.richTitle.setMarkedText(
				st::defaultTextStyle,
				rich,
				kMarkupTextOptions,
				Core::TextContext({
					.session = _session,
					.repaint = [weak] {
						if (weak) {
							weak->update();
						}
					},
				}));

			const auto textW = std::max(
				fm.horizontalAdvance(item.plainTitle),
				float64(item.richTitle.maxWidth()));
			const auto clampedExpandedText = std::min(textW, float64(style::ConvertScale(96)));
			const auto clampedCompactText = std::min(textW, float64(style::ConvertScale(64)));
			item.expandedW = float64(style::ConvertScale(10))
				+ iconSlot
				+ float64(style::ConvertScale(6))
				+ clampedExpandedText
				+ float64(style::ConvertScale(12));
			item.titleCompactW = (item.isFolder && _showFolderTitles)
				? (float64(style::ConvertScale(8))
					+ iconSlot
					+ float64(style::ConvertScale(5))
					+ clampedCompactText
					+ float64(style::ConvertScale(10)))
				: baseCompact;
			item.w = item.titleCompactW;
			_items.push_back(std::move(item));
		}

		auto cursorX = 0.0;
		const auto gap = float64(style::ConvertScale(4));
		for (auto &it : _items) {
			it.x = cursorX;
			it.initialized = true;
			cursorX += it.w + gap;
		}
	}

	[[nodiscard]] float64 itemRestWidth(int idx) const {
		return _items[idx].titleCompactW;
	}

	[[nodiscard]] float64 itemTargetWidth(int idx) const {
		const auto &it = _items[idx];
		const auto t = std::clamp(it.expand, -0.1, 1.18);
		return std::max(
			it.compactW * 0.85,
			it.titleCompactW + (it.expandedW - it.titleCompactW) * t);
	}

	[[nodiscard]] float64 slotTargetX(int idx) const {
		const auto gap = float64(style::ConvertScale(4));
		auto x = 0.0;
		for (auto i = 0; i < idx && i < int(_items.size()); ++i) {
			x += itemTargetWidth(i) + gap;
		}
		return x;
	}

	[[nodiscard]] BarLayout computeBarLayout(const QRectF &stageRect) const {
		BarLayout out;
		const auto barH = float64(style::ConvertScale(44));
		const auto barTop = stageRect.top() + float64(style::ConvertScale(46));
		const auto sidePad = float64(style::ConvertScale(14));
		const auto gap = float64(style::ConvertScale(8));
		out.capsulePad = float64(style::ConvertScale(4));
		out.innerH = barH - 2.0 * out.capsulePad;

		const auto availW = std::max(120.0, stageRect.width() - 2.0 * sidePad);
		const auto searchClosedW = barH;
		const auto searchOpenW = std::min(
			float64(style::ConvertScale(164)),
			availW * 0.44);
		const auto searchT = std::clamp(_searchExpand, -0.08, 1.16);
		const auto searchW = std::max(
			barH * 0.9,
			searchClosedW + (searchOpenW - searchClosedW) * searchT
				+ std::max(0.0, _searchPullX * 0.65));

		const auto itemGap = float64(style::ConvertScale(4));
		auto contentW = 0.0;
		for (auto i = 0; i < int(_items.size()); ++i) {
			if (i > 0) {
				contentW += itemGap;
			}
			contentW += _items[i].w;
		}
		const auto desiredCapW = _items.empty()
			? float64(style::ConvertScale(180))
			: (contentW + 2.0 * out.capsulePad);
		const auto maxCapW = std::max(float64(style::ConvertScale(84)), availW - searchW - gap);
		const auto capW = std::min(maxCapW, desiredCapW);
		const auto totalBarW = searchW + gap + capW;
		const auto startX = stageRect.left() + (stageRect.width() - totalBarW) / 2.0;

		out.searchRect = QRectF(startX, barTop, searchW, barH);
		out.capsuleRect = QRectF(startX + searchW + gap, barTop, capW, barH);
		out.contentOriginX = out.capsuleRect.left() + out.capsulePad;
		_maxScrollX = std::max(0.0, desiredCapW - capW);
		return out;
	}

	[[nodiscard]] int hitTest(const QPointF &pos, const BarLayout &bar) const {
		if (bar.searchRect.contains(pos)) {
			return -2;
		}
		if (!bar.capsuleRect.contains(pos)) {
			return -1;
		}
		for (auto i = 0; i < int(_items.size()); ++i) {
			const auto r = QRectF(
				bar.contentOriginX + _items[i].x - _scrollX,
				bar.capsuleRect.top() + bar.capsulePad,
				_items[i].w,
				bar.innerH);
			if (r.contains(pos)) {
				return i;
			}
		}
		return -1;
	}

	void toggleItemExpanded(int idx) {
		const auto next = !_items[idx].expanded;
		if (next) {
			_searchExpanded = false;
			for (auto i = 0; i < int(_items.size()); ++i) {
				if (i != idx && _items[i].expanded) {
					_items[i].expanded = false;
					_items[i].velExpand -= 2.4;
				}
			}
		}
		_items[idx].expanded = next;
		_items[idx].velExpand += next ? 4.8 : -4.0;
	}

	void emitOrderChanged() {
		if (!_onOrderChanged) {
			return;
		}
		QStringList out;
		out.reserve(_items.size());
		for (const auto &it : _items) {
			out.push_back(it.id);
		}
		_onOrderChanged(std::move(out));
	}

	[[nodiscard]] float64 introProgress() const {
		if (anim::Disabled() || _introStartMs <= 0) {
			return 1.0;
		}
		const auto elapsed = float64(crl::now() - _introStartMs);
		return std::clamp(elapsed / 950.0, 0.0, 1.0);
	}

	void paintItem(
			QPainter &p,
			int idx,
			const BarLayout &bar,
			float64 introT,
			const QColor &hoverBg,
			const QColor &primary,
			const QColor &primaryCont,
			const QColor &onPrimaryCont,
			bool isDragged) {
		const auto &item = _items[idx];
		// Subtle initial horizontal nudge wave to visually communicate draggability
		auto nudgeX = 0.0;
		auto gripShimmer = 0.0;
		if (!anim::Disabled() && introT > 0.0 && introT < 1.0 && !isDragged) {
			const auto phase = std::clamp((introT * 1.45) - idx * 0.09, 0.0, 1.0);
			if (phase > 0.0 && phase < 1.0) {
				nudgeX = std::sin(phase * M_PI * 2.0) * std::sin(phase * M_PI)
					* float64(style::ConvertScale(3));
				gripShimmer = std::sin(phase * M_PI);
			}
		}

		const auto pillTop = bar.capsuleRect.top() + bar.capsulePad;
		const auto baseRect = QRectF(
			bar.contentOriginX + item.x - _scrollX + nudgeX + item.pullX * 0.35,
			pillTop + item.pullY * 0.45 - item.lift * float64(style::ConvertScale(4)),
			item.w + std::abs(item.pullX) * 0.4 + std::max(0.0, item.pullY) * 0.7,
			bar.innerH);
		const auto r = baseRect.height() / 2.0;

		p.save();
		const auto scaleLift = 1.0 + 0.08 * item.lift;
		const auto pullStretchX = 1.0 + std::clamp(std::abs(item.pullY) / 140.0, 0.0, 0.12);
		const auto pullSquashY = 1.0 - std::clamp(std::abs(item.pullY) / 240.0, 0.0, 0.08);
		p.translate(baseRect.center());
		p.scale(scaleLift * pullStretchX, scaleLift * pullSquashY);
		p.translate(-baseRect.center());

		// Soft drop shadow when lifted during drag
		if (item.lift > 0.02) {
			p.setPen(Qt::NoPen);
			for (auto s = 3; s >= 1; --s) {
				auto sh = QColor(0, 0, 0, int(std::round(24.0 * item.lift / s)));
				p.setBrush(sh);
				p.drawRoundedRect(
					baseRect.adjusted(-s * 1.2, s * 1.5, s * 1.2, s * 2.6),
					r + s,
					r + s);
			}
		}

		// Pill background
		const auto expandClamped = std::clamp(item.expand, 0.0, 1.0);
		const auto hoverClamped = std::clamp(item.hover, 0.0, 1.0);
		const auto activeMix = std::max(expandClamped, item.lift);
		if (hoverClamped > 0.01 || activeMix > 0.01) {
			auto bg = anim::color(
				anim::with_alpha(hoverBg, hoverClamped * 0.92),
				primaryCont,
				activeMix);
			p.setPen(activeMix > 0.05
				? QPen(anim::with_alpha(primary, 0.55 * activeMix), 1.2)
				: Qt::NoPen);
			p.setBrush(bg);
			p.drawRoundedRect(baseRect, r, r);
		}

		// Foreground color
		const auto restFg = anim::color(
			st::windowSubTextFg->c,
			st::windowFg->c,
			hoverClamped);
		const auto fg = anim::color(restFg, onPrimaryCont, activeMix);

		// Compute effective text reveal progress (always visible when folder + showFolderTitles)
		const auto labelReveal = (item.isFolder && _showFolderTitles)
			? 1.0
			: std::clamp(expandClamped, 0.0, 1.0);

		const auto iconTarget = float64(style::ConvertScale(19));
		const auto compactIconCenterX = baseRect.center().x();
		const auto expandedIconCenterX = baseRect.left() + float64(style::ConvertScale(18));
		const auto iconCenterX = compactIconCenterX
			+ (expandedIconCenterX - compactIconCenterX) * labelReveal;
		const auto iconCenterY = baseRect.center().y() - float64(style::ConvertScale(1));

		if (item.icon) {
			const auto rawW = float64(item.icon->width());
			const auto rawH = float64(item.icon->height());
			const auto inner = item.isFilterIcon
				? std::max(1.0, std::max(rawW, rawH) - float64(style::ConvertScale(8)))
				: std::max(1.0, std::max(rawW, rawH));
			const auto scale = std::min(1.0, iconTarget / inner);
			p.save();
			p.translate(iconCenterX, iconCenterY);
			p.scale(scale, scale);
			p.translate(-rawW / 2.0, -rawH / 2.0);
			item.icon->paint(p, 0, 0, width(), fg);
			p.restore();
		}

		// Paint title (including real/custom emoji!)
		if (labelReveal > 0.06) {
			const auto textLeft = iconCenterX + iconTarget * 0.5 + float64(style::ConvertScale(5));
			const auto textW = baseRect.right() - float64(style::ConvertScale(10)) - textLeft;
			if (textW > 6.0) {
				p.save();
				p.setOpacity(labelReveal);
				p.setPen(fg);
				const auto textH = st::defaultTextStyle.font->height;
				const auto textTop = int(std::round(baseRect.center().y() - textH / 2.0));
				item.richTitle.drawLeftElided(
					p,
					int(std::round(textLeft)),
					textTop,
					int(std::floor(textW)),
					width());
				p.restore();
			}
		}

		// Subtle 3-dot grip affordance at bottom edge of pill so draggability is unmistakable
		{
			const auto dotAlpha = std::clamp(
				0.26 + 0.34 * hoverClamped + 0.40 * item.lift + 0.35 * gripShimmer,
				0.0,
				0.95);
			const auto dotColor = anim::with_alpha(
				(item.lift > 0.2 || gripShimmer > 0.2) ? primary : fg,
				dotAlpha);
			p.setPen(Qt::NoPen);
			p.setBrush(dotColor);
			const auto dotR = float64(style::ConvertScale(1)) + 0.25;
			const auto dotGap = float64(style::ConvertScale(4));
			const auto dotY = baseRect.bottom() - float64(style::ConvertScale(3.5));
			const auto cx = baseRect.center().x();
			for (auto d = -1; d <= 1; ++d) {
				p.drawEllipse(QPointF(cx + d * dotGap, dotY), dotR, dotR);
			}
		}

		p.restore();
	}

	void stepPhysics(crl::time now) {
		const auto dtSec = (_lastTickMs == 0)
			? 0.008
			: std::clamp(float64(std::max<crl::time>(0, now - _lastTickMs)) / 1000.0, 0.0, 0.05);
		_lastTickMs = now;

		const auto stepSpring = [&](
				float64 &val,
				float64 &vel,
				float64 goal,
				float64 stiffness,
				float64 damping) -> bool {
			if (val == goal && vel == 0.0) {
				return false;
			}
			if (anim::Disabled()) {
				val = goal;
				vel = 0.0;
				return true;
			}
			const auto steps = std::max(1, int(std::ceil(dtSec / 0.008)));
			const auto h = dtSec / float64(steps);
			for (auto s = 0; s < steps; ++s) {
				const auto accel = stiffness * (goal - val) - damping * vel;
				vel += accel * h;
				val += vel * h;
			}
			if (std::abs(goal - val) < 0.002 && std::abs(vel) < 0.02) {
				val = goal;
				vel = 0.0;
			}
			return true;
		};

		// Search pill jelly spring (underdamped for juicy overshoot!)
		stepSpring(_searchExpand, _searchExpandVel, _searchExpanded ? 1.0 : 0.0, 290.0, 17.5);
		stepSpring(_searchHover, _searchHoverVel, _searchHovered ? 1.0 : 0.0, 380.0, 28.0);

		// Horizontal scroll spring
		_scrollTargetX = std::clamp(_scrollTargetX, 0.0, _maxScrollX);
		stepSpring(_scrollX, _scrollVelX, _scrollTargetX, 340.0, 28.0);

		// Item springs (underdamped jelly overshoot on expand + reorder)
		const auto gap = float64(style::ConvertScale(4));
		auto cursorX = 0.0;
		for (auto i = 0; i < int(_items.size()); ++i) {
			auto &it = _items[i];
			stepSpring(it.expand, it.velExpand, it.expanded ? 1.0 : 0.0, 290.0, 17.0);
			const auto targetW = itemTargetWidth(i);
			stepSpring(it.w, it.velW, targetW, 340.0, 22.0);

			const auto isDragged = (i == _dragIndex && _gesture == Gesture::Reorder);
			stepSpring(it.lift, it.velLift, isDragged ? 1.0 : 0.0, 420.0, 26.0);
			stepSpring(it.hover, it.velHover, (i == _hoveredItem && !isDragged) ? 1.0 : 0.0, 380.0, 28.0);

			if (!isDragged) {
				stepSpring(it.x, it.velX, cursorX, 360.0, 21.5);
			}
			cursorX += it.w + gap;
		}
	}

	[[nodiscard]] bool needsTick() const {
		if (anim::Disabled()) {
			return false;
		}
		if (introProgress() < 1.0) {
			return true;
		}
		if (_gesture != Gesture::None) {
			return true;
		}
		if (_searchExpand != (_searchExpanded ? 1.0 : 0.0)
			|| _searchExpandVel != 0.0
			|| _searchHover != (_searchHovered ? 1.0 : 0.0)
			|| _searchHoverVel != 0.0
			|| _scrollX != _scrollTargetX
			|| _scrollVelX != 0.0) {
			return true;
		}
		const auto gap = float64(style::ConvertScale(4));
		auto cursorX = 0.0;
		for (auto i = 0; i < int(_items.size()); ++i) {
			const auto &it = _items[i];
			if (it.expand != (it.expanded ? 1.0 : 0.0)
				|| it.velExpand != 0.0
				|| std::abs(it.w - itemTargetWidth(i)) > 0.05
				|| it.velW != 0.0
				|| std::abs(it.x - cursorX) > 0.05
				|| it.velX != 0.0
				|| it.lift != 0.0
				|| it.velLift != 0.0
				|| it.hover != (i == _hoveredItem ? 1.0 : 0.0)
				|| it.velHover != 0.0) {
				return true;
			}
			cursorX += it.w + gap;
		}
		return false;
	}

	void ensureTicker() {
		if (!needsTick() || _ticker.animating()) {
			return;
		}
		_lastTickMs = crl::now();
		const auto weak = QPointer<CaelestiaBarPreviewWidget>(this);
		_ticker.init([weak](crl::time now) {
			if (!weak) {
				return false;
			}
			weak->stepPhysics(now);
			weak->update();
			const auto keep = weak->needsTick();
			if (!keep) {
				weak->_lastTickMs = 0;
			}
			return keep;
		});
		_ticker.start();
	}

	const not_null<Main::Session*> _session;
	bool _showFolderTitles = false;
	bool _scrollMode = false;
	Fn<void(QStringList)> _onOrderChanged;
	std::vector<PreviewItem> _items;

	bool _searchExpanded = false;
	bool _searchHovered = false;
	bool _searchDragged = false;
	float64 _searchExpand = 0.0;
	float64 _searchExpandVel = 0.0;
	float64 _searchHover = 0.0;
	float64 _searchHoverVel = 0.0;
	float64 _searchPullX = 0.0;
	float64 _searchPullY = 0.0;

	mutable float64 _maxScrollX = 0.0;
	float64 _scrollX = 0.0;
	float64 _scrollTargetX = 0.0;
	float64 _scrollVelX = 0.0;

	int _hoveredItem = -1;
	int _pressTarget = -1;
	int _dragIndex = -1;
	Gesture _gesture = Gesture::None;
	QPointF _pressPos;
	float64 _dragStartItemX = 0.0;
	float64 _dragGrabOffset = 0.0;
	float64 _pullRawDeltaY = 0.0;
	bool _orderChangedDuringDrag = false;

	crl::time _introStartMs = 0;
	crl::time _lastTickMs = 0;
	Ui::Animations::Basic _ticker;

};

} // namespace Caelestia
