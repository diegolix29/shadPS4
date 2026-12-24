// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cmath>
#include <numbers>
#include <numeric>
#include <QCursor>
#include <QDebug>
#include <QFile>
#include <QLinearGradient>
#include <QMediaPlayer>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QRandomGenerator>
#include <QScreen>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QVideoFrame>
#include <QVideoSink>
#include <QtConcurrent>

#include "shelf_background.h"

namespace {

constexpr int TargetFps = 60;
constexpr int MaxRenderThreads = 4;
constexpr qreal SwaySpeed = 9.0;
constexpr qreal ArtFadeSeconds = 0.45;
constexpr int ShiftedVideoWidth = 960;

qreal RandomBetween(qreal min, qreal max) {
    return min + QRandomGenerator::global()->generateDouble() * (max - min);
}

// Uses every nth refresh of the display, so frames stay evenly spaced on high refresh rates.
int FrameIntervalMs(const QScreen* screen) {
    const qreal refresh = std::max<qreal>(screen ? screen->refreshRate() : TargetFps, 1.0);
    const int divisor = std::max(1, static_cast<int>((refresh + 1.0) / TargetFps));
    return std::max(1, qRound(1000.0 * divisor / refresh));
}

} // namespace

ShelfBackground::ShelfBackground(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    m_timer = new QTimer(this);
    // A coarse timer is rounded to the 15.6 ms system tick on Windows.
    m_timer->setTimerType(Qt::PreciseTimer);
    connect(m_timer, &QTimer::timeout, this, &ShelfBackground::advance);
    m_clock.start();
    m_renderPool.setMaxThreadCount(
        std::clamp(QThread::idealThreadCount() / 2, 1, MaxRenderThreads));
}

ShelfBackground::~ShelfBackground() {
    clearLayers();
}

void ShelfBackground::clearLayers() {
    for (LayerState& state : m_layers) {
        if (state.player) {
            state.player->stop();
            state.player->deleteLater();
        }
    }
    m_layers.clear();
}

void ShelfBackground::setTheme(const ShelfTheme& theme) {
    clearLayers();
    m_hueShift = theme.hueShift;
    for (const ShelfLayer& layer : theme.layers) {
        LayerState state;
        state.layer = layer;
        switch (layer.type) {
        case ShelfLayer::Type::Image:
            state.source = QImage(layer.source);
            state.image = QPixmap::fromImage(ShelfThemes::ShiftImageHue(state.source, m_hueShift));
            if (state.image.isNull()) {
                continue;
            }
            break;
        case ShelfLayer::Type::Video: {
            state.player = new QMediaPlayer(this);
            state.sink = new QVideoSink(state.player);
            state.player->setVideoSink(state.sink);
            state.player->setSource(QUrl::fromLocalFile(layer.source));
            state.player->setLoops(layer.loop ? QMediaPlayer::Infinite : 1);
            const int index = m_layers.size();
            connect(state.sink, &QVideoSink::videoFrameChanged, this,
                    [this, index](const QVideoFrame& frame) {
                        if (index >= m_layers.size()) {
                            return;
                        }
                        QImage image = frame.toImage();
                        if (m_hueShift != 0 && image.width() > ShiftedVideoWidth) {
                            image = image.scaledToWidth(ShiftedVideoWidth);
                        }
                        m_layers[index].videoFrame = ShelfThemes::ShiftImageHue(image, m_hueShift);
                    });
            break;
        }
        case ShelfLayer::Type::Shader: {
            const auto readText = [](const QString& path, QString& out) {
                QFile file(path);
                if (!file.open(QIODevice::ReadOnly)) {
                    return false;
                }
                out = QString::fromUtf8(file.readAll());
                return true;
            };
            ShelfShaderProgramSource source;
            source.image.channels = layer.channels;
            if (!readText(layer.source, source.image.code) ||
                (!layer.common.isEmpty() && !readText(layer.common, source.common))) {
                continue;
            }
            bool buffersRead = true;
            for (const ShelfShaderPass& pass : layer.buffers) {
                ShelfShaderProgramSource::Pass buffer{pass.id, {}, pass.channels};
                buffersRead = buffersRead && readText(pass.source, buffer.code);
                source.buffers.push_back(buffer);
            }
            if (!buffersRead) {
                continue;
            }
            state.shader = std::make_shared<ShelfShaderRenderer>();
            QString error;
            if (!state.shader->init(source, &error)) {
                qWarning() << "Shelf shader" << layer.source << "failed:" << error;
                continue;
            }
            state.shader->setAccent(theme.shaderAccent);
            state.shader->setHueShift(theme.hueShift);
            state.shader->setChannel0(m_artSource.toImage());
            break;
        }
        default:
            break;
        }
        m_layers.push_back(state);
    }
    for (LayerState& state : m_layers) {
        seedParticles(state);
    }
    m_art = prepareArt(m_artSource, 0);
    for (const LayerState& state : m_layers) {
        if (state.layer.type == ShelfLayer::Type::GameArt) {
            m_art = prepareArt(m_artSource, state.layer.blur);
            break;
        }
    }
    setAnimating(m_animating);
    invalidateStaticLayers();
}

void ShelfBackground::setLayerColors(const ShelfTheme& theme) {
    const bool shiftChanged = m_hueShift != theme.hueShift;
    m_hueShift = theme.hueShift;
    int next = 0;
    for (LayerState& state : m_layers) {
        while (next < theme.layers.size() && theme.layers[next].type != state.layer.type) {
            ++next;
        }
        if (next == theme.layers.size()) {
            break;
        }
        state.layer.color = theme.layers[next].color;
        state.layer.color2 = theme.layers[next].color2;
        if (state.shader) {
            state.shader->setAccent(theme.shaderAccent);
            state.shader->setHueShift(theme.hueShift);
        }
        if (shiftChanged && !state.source.isNull()) {
            state.image = QPixmap::fromImage(ShelfThemes::ShiftImageHue(state.source, m_hueShift));
        }
        ++next;
    }
    invalidateStaticLayers();
}

void ShelfBackground::setGameArt(const QPixmap& art) {
    if (art.cacheKey() == m_artSource.cacheKey() && !art.isNull()) {
        return;
    }
    qreal blur = 0;
    for (const LayerState& state : m_layers) {
        if (state.layer.type == ShelfLayer::Type::GameArt) {
            blur = state.layer.blur;
            break;
        }
    }
    m_previousArt = m_art;
    m_artSource = art;
    m_art = prepareArt(art, blur);
    m_artFade = 0.0;
    const QImage image = art.toImage();
    for (LayerState& state : m_layers) {
        if (state.shader) {
            state.shader->setChannel0(image);
        }
    }
    invalidateStaticLayers();
}

void ShelfBackground::setSelection(int selection) {
    for (LayerState& state : m_layers) {
        if (state.shader) {
            state.shader->setSelection(selection);
        }
    }
}

void ShelfBackground::renderShaders(qreal dt) {
    for (LayerState& state : m_layers) {
        if (!state.shader) {
            continue;
        }
        const qreal scale = state.layer.scale;
        const QSize size = (QSizeF(this->size()) * scale).toSize().expandedTo(QSize(1, 1));
        const QPointF mouse = QPointF(mapFromGlobal(QCursor::pos())) * scale;
        state.shaderFrame = state.shader->render(size, pixelSize(), static_cast<float>(m_time),
                                                 static_cast<float>(dt), mouse);
        state.shaderFrame.setDevicePixelRatio(devicePixelRatioF());
    }
}

void ShelfBackground::setAnimating(bool animating) {
    m_animating = animating;
    for (LayerState& state : m_layers) {
        if (state.player) {
            animating ? state.player->play() : state.player->pause();
        }
    }
    if (animating) {
        m_lastTick = m_clock.nsecsElapsed() / 1e9;
        m_timer->start(FrameIntervalMs(screen()));
    } else {
        m_timer->stop();
    }
}

QPixmap ShelfBackground::prepareArt(const QPixmap& art, qreal blur) const {
    if (art.isNull() || blur <= 0.5) {
        return art;
    }
    const qreal factor = 1.0 / std::max<qreal>(2.0, blur);
    const QSize small = (QSizeF(art.size()) * factor).toSize().expandedTo(QSize(8, 8));
    return art.scaled(small, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
        .scaled(art.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

void ShelfBackground::seedParticles(LayerState& state) {
    state.particles.clear();
    if (state.layer.type != ShelfLayer::Type::Particles || width() <= 0 || height() <= 0) {
        return;
    }
    state.particles.reserve(state.layer.count);
    for (int i = 0; i < state.layer.count; ++i) {
        state.particles.push_back({QPointF(RandomBetween(0, width()), RandomBetween(0, height())),
                                   RandomBetween(state.layer.minSize, state.layer.maxSize),
                                   RandomBetween(state.layer.minSpeed, state.layer.maxSpeed),
                                   RandomBetween(0, 2 * std::numbers::pi)});
    }
}

void ShelfBackground::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    for (LayerState& state : m_layers) {
        seedParticles(state);
    }
}

void ShelfBackground::advance() {
    const qreal now = m_clock.nsecsElapsed() / 1e9;
    const qreal dt = std::min<qreal>(now - m_lastTick, 0.1);
    m_lastTick = now;
    m_time += dt;

    if (m_artFade < 1.0) {
        m_artFade = std::min<qreal>(1.0, m_artFade + dt / ArtFadeSeconds);
        if (m_artFade >= 1.0) {
            m_previousArt = {};
        }
    }

    const qreal w = width();
    const qreal h = height();
    for (LayerState& state : m_layers) {
        if (state.layer.type != ShelfLayer::Type::Particles) {
            continue;
        }
        const QString& dir = state.layer.direction;
        for (Particle& particle : state.particles) {
            const qreal step = particle.speed * dt;
            const qreal sway = std::sin(m_time * 0.8 + particle.phase) * SwaySpeed * dt;
            if (dir == "down") {
                particle.pos += QPointF(sway, step);
            } else if (dir == "left") {
                particle.pos += QPointF(-step, sway);
            } else if (dir == "right") {
                particle.pos += QPointF(step, sway);
            } else if (dir == "float") {
                particle.pos += QPointF(std::cos(m_time * 0.3 + particle.phase) * step,
                                        std::sin(m_time * 0.4 + particle.phase) * step);
            } else {
                particle.pos += QPointF(sway, -step);
            }

            const qreal margin = particle.size * 2;
            if (particle.pos.y() < -margin) {
                particle.pos.setY(h + margin);
                particle.pos.setX(RandomBetween(0, w));
            } else if (particle.pos.y() > h + margin) {
                particle.pos.setY(-margin);
                particle.pos.setX(RandomBetween(0, w));
            }
            if (particle.pos.x() < -margin) {
                particle.pos.setX(w + margin);
            } else if (particle.pos.x() > w + margin) {
                particle.pos.setX(-margin);
            }
        }
    }
    renderShaders(dt);
    invalidateFrame();
}

QSize ShelfBackground::pixelSize() const {
    return (QSizeF(size()) * devicePixelRatioF()).toSize();
}

bool ShelfBackground::isStatic(const LayerState& state) const {
    switch (state.layer.type) {
    case ShelfLayer::Type::Gradient:
    case ShelfLayer::Type::Vignette:
        return true;
    case ShelfLayer::Type::Image:
        return !state.layer.tile || state.layer.scroll.isNull();
    case ShelfLayer::Type::GameArt:
        return m_artFade >= 1.0;
    default:
        return false;
    }
}

void ShelfBackground::invalidateFrame() {
    m_frameDirty = true;
    update();
}

void ShelfBackground::invalidateStaticLayers() {
    m_staticRuns.clear();
    invalidateFrame();
}

void ShelfBackground::renderBands(QImage& target, const std::function<void(QPainter&)>& paint) {
    const qreal ratio = target.devicePixelRatio();
    const int width = target.width();
    const int height = target.height();
    const qsizetype stride = target.bytesPerLine();
    const QImage::Format format = target.format();
    uchar* bits = target.bits();

    const int count = std::min(m_renderPool.maxThreadCount(), height);
    QVector<int> bands(count);
    std::iota(bands.begin(), bands.end(), 0);
    QtConcurrent::blockingMap(&m_renderPool, bands, [&](const int& band) {
        const int top = height * band / count;
        const int bottom = height * (band + 1) / count;
        QImage slice(bits + top * stride, width, bottom - top, stride, format);
        slice.setDevicePixelRatio(ratio);
        QPainter p(&slice);
        p.translate(0, -top / ratio);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        paint(p);
    });
}

void ShelfBackground::paintLayers(QPainter& p, int begin, int end) const {
    for (int i = begin; i < end; ++i) {
        p.save();
        p.setOpacity(m_layers[i].layer.opacity);
        paintLayer(p, m_layers[i]);
        p.restore();
    }
}

void ShelfBackground::renderFrame() {
    const QSize pixels = pixelSize();
    const qreal ratio = devicePixelRatioF();
    if (m_frame.size() != pixels || m_frame.devicePixelRatio() != ratio) {
        m_frame = QImage(pixels, QImage::Format_RGB32);
        m_frame.setDevicePixelRatio(ratio);
        m_staticRuns.clear();
    }

    const int count = m_layers.size();
    for (int begin = 0; begin < count; ++begin) {
        int end = begin;
        while (end < count && isStatic(m_layers[end])) {
            ++end;
        }
        if (end == begin) {
            continue;
        }
        StaticRun& run = m_staticRuns[begin];
        if (run.end != end) {
            run.end = end;
            run.image = QImage(pixels, begin == 0 ? QImage::Format_RGB32
                                                  : QImage::Format_ARGB32_Premultiplied);
            run.image.setDevicePixelRatio(ratio);
            run.image.fill(begin == 0 ? Qt::black : Qt::transparent);
            renderBands(run.image, [&](QPainter& p) { paintLayers(p, begin, end); });
        }
        begin = end;
    }

    renderBands(m_frame, [&](QPainter& p) {
        if (count == 0 || !isStatic(m_layers.front())) {
            p.fillRect(rect(), Qt::black);
        }
        for (int i = 0; i < count;) {
            if (isStatic(m_layers[i])) {
                const auto run = m_staticRuns.constFind(i);
                p.drawImage(QPoint(0, 0), run->image);
                i = run->end;
            } else {
                paintLayers(p, i, i + 1);
                ++i;
            }
        }
    });
    m_frameDirty = false;
}

void ShelfBackground::paintEvent(QPaintEvent*) {
    if (m_frameDirty || m_frame.size() != pixelSize()) {
        renderFrame();
    }
    QPainter(this).drawImage(QPoint(0, 0), m_frame);
}

static void DrawCovering(QPainter& p, const QRect& target, const QImage& image) {
    if (image.isNull()) {
        return;
    }
    const QSizeF scaled =
        QSizeF(image.size()).scaled(target.size(), Qt::KeepAspectRatioByExpanding);
    const QRectF dest(target.center().x() - scaled.width() / 2,
                      target.center().y() - scaled.height() / 2, scaled.width(), scaled.height());
    p.drawImage(dest, image);
}

static void DrawCovering(QPainter& p, const QRect& target, const QPixmap& pixmap) {
    if (pixmap.isNull()) {
        return;
    }
    const QSizeF scaled =
        QSizeF(pixmap.size()).scaled(target.size(), Qt::KeepAspectRatioByExpanding);
    const QRectF dest(target.center().x() - scaled.width() / 2,
                      target.center().y() - scaled.height() / 2, scaled.width(), scaled.height());
    p.drawPixmap(dest, pixmap, pixmap.rect());
}

void ShelfBackground::paintGameArt(QPainter& p, const LayerState&) const {
    const qreal base = p.opacity();
    if (!m_previousArt.isNull() && m_artFade < 1.0) {
        p.setOpacity(base * (1.0 - m_artFade));
        DrawCovering(p, rect(), m_previousArt);
    }
    p.setOpacity(base * m_artFade);
    DrawCovering(p, rect(), m_art);
    p.setOpacity(base);
}

void ShelfBackground::paintLayer(QPainter& p, const LayerState& state) const {
    const ShelfLayer& layer = state.layer;
    switch (layer.type) {
    case ShelfLayer::Type::Gradient: {
        const qreal radians = layer.angle * std::numbers::pi / 180.0;
        const QPointF center = rect().center();
        const qreal reach = std::hypot(width(), height()) / 2;
        const QPointF offset(std::cos(radians) * reach, std::sin(radians) * reach);
        QLinearGradient gradient(center - offset, center + offset);
        gradient.setColorAt(0, layer.color);
        gradient.setColorAt(1, layer.color2);
        p.fillRect(rect(), gradient);
        break;
    }
    case ShelfLayer::Type::Image: {
        if (layer.tile) {
            const QSize size = state.image.size();
            const QPointF shift(std::fmod(layer.scroll.x() * m_time, size.width()),
                                std::fmod(layer.scroll.y() * m_time, size.height()));
            p.drawTiledPixmap(rect(), state.image,
                              QPoint(static_cast<int>(-shift.x()), static_cast<int>(-shift.y())));
        } else {
            DrawCovering(p, rect(), state.image);
        }
        break;
    }
    case ShelfLayer::Type::Video:
        DrawCovering(p, rect(), state.videoFrame);
        break;
    case ShelfLayer::Type::Shader:
        if (state.shaderFrame.size() == pixelSize()) {
            p.drawImage(QPoint(0, 0), state.shaderFrame);
        } else {
            DrawCovering(p, rect(), state.shaderFrame);
        }
        break;
    case ShelfLayer::Type::GameArt:
        paintGameArt(p, state);
        break;
    case ShelfLayer::Type::Particles: {
        p.setPen(Qt::NoPen);
        for (const Particle& particle : state.particles) {
            const qreal twinkle = 0.55 + 0.45 * std::sin(m_time * 1.7 + particle.phase);
            QColor color = layer.color;
            color.setAlphaF(color.alphaF() * twinkle);
            QRadialGradient glow(particle.pos, particle.size * 2);
            glow.setColorAt(0, color);
            color.setAlpha(0);
            glow.setColorAt(1, color);
            p.setBrush(glow);
            p.drawEllipse(particle.pos, particle.size * 2, particle.size * 2);
        }
        break;
    }
    case ShelfLayer::Type::Waves: {
        p.setPen(Qt::NoPen);
        const qreal w = width();
        const qreal h = height();
        for (int i = 0; i < layer.count; ++i) {
            const qreal phase = m_time * layer.speed * (1.0 + i * 0.35) + i * 1.3;
            const qreal baseline = h * (0.55 + 0.08 * i);
            QPainterPath path(QPointF(0, h));
            for (int x = 0; x <= w + 16; x += 16) {
                const qreal y =
                    baseline + std::sin(x / w * 2 * std::numbers::pi * (1.0 + 0.3 * i) + phase) *
                                   layer.amplitude * (1.0 - i * 0.12);
                path.lineTo(x, y);
            }
            path.lineTo(w, h);
            path.closeSubpath();
            QColor color = layer.color;
            color.setAlphaF(color.alphaF() / (1.0 + i * 0.5));
            p.setBrush(color);
            p.drawPath(path);
        }
        break;
    }
    case ShelfLayer::Type::Vignette: {
        QRadialGradient vignette(rect().center(), std::hypot(width(), height()) / 1.6);
        vignette.setColorAt(0.45, QColor(0, 0, 0, 0));
        vignette.setColorAt(1.0, QColor(0, 0, 0, 230));
        p.fillRect(rect(), vignette);
        break;
    }
    }
}
