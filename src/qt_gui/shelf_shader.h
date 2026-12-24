// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <memory>
#include <vector>
#include <QColor>
#include <QImage>
#include <QOpenGLExtraFunctions>
#include <QSize>
#include <QString>
#include <QVector>

class QOffscreenSurface;
class QOpenGLContext;

struct ShelfShaderProgramSource {
    struct Pass {
        QString id;
        QString code;
        std::array<QString, 4> channels;
    };

    QString common;
    QVector<Pass> buffers;
    Pass image;
};

// Runs a Shadertoy-style shader offscreen: Buffer A-D passes (each reading the previous frame of
// any buffer, itself included), then the Image pass, read back as one image per frame.
class ShelfShaderRenderer : protected QOpenGLExtraFunctions {
public:
    ShelfShaderRenderer();
    ~ShelfShaderRenderer();

    bool init(const ShelfShaderProgramSource& source, QString* error);
    void setChannel0(const QImage& image);
    void setAccent(const QColor& accent);
    void setSelection(int selection);
    void setHueShift(int degrees);
    // Draws at `size` and returns the image scaled to `outputSize`.
    QImage render(const QSize& size, const QSize& outputSize, float time, float delta,
                  const QPointF& mouse);

private:
    struct Program {
        GLuint id = 0;
        std::array<QString, 4> channels;
    };

    struct Buffer {
        QString id;
        Program program;
        std::array<GLuint, 2> textures{};
        int current = 0;
    };

    bool makeCurrent();
    GLuint compile(GLenum type, const QByteArray& source, const QString& pass, QString* error);
    bool link(Program& program, const QByteArray& version, const QString& common,
              const ShelfShaderProgramSource::Pass& pass, bool isImage, QString* error);
    void resizeTargets(const QSize& size);
    void resizeScaled(const QSize& size);
    GLuint createTexture(const QSize& size, GLenum internalFormat, GLenum type);
    void uploadChannel();
    void draw(const Program& program, GLuint target, const QSize& size, float time, float delta,
              const QPointF& mouse);
    GLuint resolveChannel(const QString& name, QSize* size) const;

    std::unique_ptr<QOpenGLContext> m_context;
    std::unique_ptr<QOffscreenSurface> m_surface;
    std::vector<Buffer> m_buffers;
    Program m_image;
    GLuint m_vao = 0;
    GLuint m_fbo = 0;
    GLuint m_scaledFbo = 0;
    GLuint m_output = 0;
    GLuint m_scaled = 0;
    GLuint m_art = 0;
    GLuint m_blank = 0;
    GLenum m_bufferFormat = GL_RGBA16F;
    QSize m_size;
    QSize m_scaledSize;
    QImage m_artImage;
    bool m_artDirty = false;
    QColor m_accent{61, 139, 255};
    int m_selection = 0;
    int m_hueShift = 0;
    int m_frame = 0;
};
