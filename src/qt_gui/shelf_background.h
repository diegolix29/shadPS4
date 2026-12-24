// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>
#include <QElapsedTimer>
#include <QImage>
#include <QPixmap>
#include <QVector>
#include <QWidget>

#include "shelf_shader.h"
#include "shelf_theme.h"

class QMediaPlayer;
class QTimer;
class QVideoSink;

class ShelfBackground : public QWidget {
    Q_OBJECT

public:
    explicit ShelfBackground(QWidget* parent = nullptr);
    ~ShelfBackground() override;

    void setTheme(const ShelfTheme& theme);
    void setLayerColors(const ShelfTheme& theme);
    void setGameArt(const QPixmap& art);
    void setAnimating(bool animating);
    void setSelection(int selection);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    struct Particle {
        QPointF pos;
        qreal size;
        qreal speed;
        qreal phase;
    };

    struct LayerState {
        ShelfLayer layer;
        QImage source;
        QPixmap image;
        QVector<Particle> particles;
        QMediaPlayer* player = nullptr;
        QVideoSink* sink = nullptr;
        QImage videoFrame;
        std::shared_ptr<ShelfShaderRenderer> shader;
        QImage shaderFrame;
    };

    void clearLayers();
    void seedParticles(LayerState& state);
    void advance();
    void renderShaders(qreal dt);
    void paintLayer(QPainter& p, LayerState& state);
    void paintGameArt(QPainter& p, const LayerState& state);
    QPixmap prepareArt(const QPixmap& art, qreal blur) const;

    QVector<LayerState> m_layers;
    QTimer* m_timer = nullptr;
    QElapsedTimer m_clock;
    int m_hueShift = 0;
    qreal m_time = 0.0;
    qreal m_lastTick = 0.0;
    bool m_animating = false;

    QPixmap m_artSource;
    QPixmap m_art;
    QPixmap m_previousArt;
    qreal m_artFade = 1.0;
};
