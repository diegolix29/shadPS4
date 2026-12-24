// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
#include <QFontMetricsF>
#include <QMenu>
#include <QPainter>

#include "shelf_common.h"
#include "shelf_theme.h"

namespace {

constexpr int LabelPixels = 18;
constexpr qreal LabelPadding = 18;
constexpr qreal BadgeWidth = 36;
constexpr qreal BadgeHeight = 24;
constexpr qreal BadgeSpace = BadgeWidth + 16;

QFont StripFont(QFont font) {
    font.setPixelSize(LabelPixels);
    font.setBold(true);
    return font;
}

QRectF LabelArea(const QRectF& area) {
    return area.adjusted(BadgeSpace, 0, -BadgeSpace, 0);
}

} // namespace

std::vector<QRectF> ShelfStripRects(const QStringList& labels, qreal position, const QRectF& area,
                                    const QFont& font) {
    std::vector<QRectF> rects;
    const QFontMetricsF metrics(StripFont(font));
    qreal total = 0;
    for (const QString& label : labels) {
        const qreal labelWidth = metrics.horizontalAdvance(label) + 2 * LabelPadding;
        rects.emplace_back(total, area.top(), labelWidth, area.height());
        total += labelWidth;
    }
    if (rects.empty()) {
        return rects;
    }

    qreal center = total / 2;
    if (total > LabelArea(area).width()) {
        const int last = static_cast<int>(rects.size()) - 1;
        const int left = std::clamp(static_cast<int>(std::floor(position)), 0, last);
        const int right = std::min(left + 1, last);
        const qreal fraction = std::clamp(position - left, 0.0, 1.0);
        center = rects[left].center().x() * (1 - fraction) + rects[right].center().x() * fraction;
    }
    for (QRectF& rect : rects) {
        rect.translate(area.center().x() - center, 0);
    }
    return rects;
}

int ShelfStripIndexAt(const QPointF& pos, const QStringList& labels, qreal position,
                      const QRectF& area, const QFont& font) {
    if (!LabelArea(area).contains(pos)) {
        return -1;
    }
    const std::vector<QRectF> rects = ShelfStripRects(labels, position, area, font);
    const auto it = std::find_if(rects.begin(), rects.end(),
                                 [&pos](const QRectF& rect) { return rect.contains(pos); });
    return it == rects.end() ? -1 : static_cast<int>(it - rects.begin());
}

void PaintShelfStrip(QPainter& p, const QStringList& labels, int current, qreal position,
                     const QRectF& area, const QFont& font, const ShelfTheme& theme) {
    const std::vector<QRectF> rects = ShelfStripRects(labels, position, area, font);
    if (rects.empty()) {
        return;
    }
    const QRectF labelArea = LabelArea(area);
    const bool sliding = rects.back().right() - rects.front().left() > labelArea.width();

    p.save();
    p.setClipRect(labelArea);
    p.setFont(StripFont(font));
    for (int i = 0; i < static_cast<int>(rects.size()); ++i) {
        if (!rects[i].intersects(labelArea)) {
            continue;
        }
        const qreal distance = std::abs(rects[i].center().x() - area.center().x());
        const qreal fade = sliding ? distance / (labelArea.width() / 2) : 0;
        p.setOpacity(i == current ? 1.0 : 0.75 * std::max(0.2, 1.0 - fade));
        p.setPen(i == current ? theme.text : theme.subtext);
        p.drawText(rects[i], Qt::AlignCenter, labels[i]);
        if (i == current) {
            const QRectF line(rects[i].left() + LabelPadding, area.bottom() - 7,
                              rects[i].width() - 2 * LabelPadding, 3);
            p.fillRect(line, theme.accent);
        }
    }
    p.restore();

    if (rects.size() < 2) {
        return;
    }
    const auto drawBadge = [&](qreal left, const QString& text) {
        const QRectF badge(left, area.center().y() - BadgeHeight / 2, BadgeWidth, BadgeHeight);
        p.setPen(QPen(theme.subtext, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(badge, 6, 6);
        p.drawText(badge, Qt::AlignCenter, text);
    };
    p.save();
    QFont badgeFont = font;
    badgeFont.setPixelSize(13);
    badgeFont.setBold(true);
    p.setFont(badgeFont);
    p.setOpacity(0.8);
    drawBadge(sliding ? area.left() : rects.front().left() - BadgeSpace, QStringLiteral("L1"));
    drawBadge((sliding ? area.right() : rects.back().right() + BadgeSpace) - BadgeWidth,
              QStringLiteral("R1"));
    p.restore();
}

QAction* ExecShelfMenu(QMenu& menu, const ShelfTheme& theme, const QPoint& globalCenter) {
    menu.setStyleSheet(QString(R"(
        QMenu {
            color: %1; background: #12141c; border: 2px solid %2; padding: 10px;
            font-size: 17px; menu-scrollable: 1;
        }
        QMenu::item { padding: 11px 48px; background: transparent; }
        QMenu::item:selected { background: %2; }
        QMenu::separator { height: 1px; margin: 6px 16px; background: #3a3f4d; }
    )")
                           .arg(theme.text.name(), theme.accent.name()));
    const QSize size = menu.sizeHint();
    return menu.exec(globalCenter - QPoint(size.width() / 2, size.height() / 2));
}
