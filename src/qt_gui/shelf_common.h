// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <vector>
#include <QFont>
#include <QPoint>
#include <QRectF>
#include <QStringList>

class QAction;
class QMenu;
class QPainter;
struct ShelfTheme;

constexpr int ShelfStripHeight = 48;

struct ShelfAnimatedValue {
    qreal value = 0;
    qreal from = 0;
    qreal to = 0;

    void begin() {
        from = value;
    }
    void advance(qreal progress) {
        value = from + (to - from) * progress;
    }
};

// A strip of labels switched with L1/R1. It is centered as a whole when it fits in `area`,
// otherwise it slides so that the label at `position` is in the center.
std::vector<QRectF> ShelfStripRects(const QStringList& labels, qreal position, const QRectF& area,
                                    const QFont& font);
int ShelfStripIndexAt(const QPointF& pos, const QStringList& labels, qreal position,
                      const QRectF& area, const QFont& font);
void PaintShelfStrip(QPainter& p, const QStringList& labels, int current, qreal position,
                     const QRectF& area, const QFont& font, const ShelfTheme& theme);

QAction* ExecShelfMenu(QMenu& menu, const ShelfTheme& theme, const QPoint& globalCenter);
