// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>
#include <QColor>
#include <QImage>
#include <QOpenGLExtraFunctions>
#include <QSize>
#include <QString>

class QOffscreenSurface;
class QOpenGLContext;

// Runs a Shadertoy-style fragment shader (void mainImage(out vec4, in vec2)) offscreen and reads
// each frame back as an image, so it can be painted as one layer of the shelf background.
class ShelfShaderRenderer : protected QOpenGLExtraFunctions {
public:
    ShelfShaderRenderer();
    ~ShelfShaderRenderer();

    bool init(const QString& shaderCode, QString* error);
    void setChannel0(const QImage& image);
    void setAccent(const QColor& accent);
    void setSelection(int selection);
    QImage render(const QSize& size, float time, float delta, const QPointF& mouse);

private:
    bool makeCurrent();
    void resizeTarget(const QSize& size);
    void uploadChannel();
    GLuint compile(GLenum type, const QByteArray& source, QString* error);

    std::unique_ptr<QOpenGLContext> m_context;
    std::unique_ptr<QOffscreenSurface> m_surface;
    GLuint m_program = 0;
    GLuint m_vao = 0;
    GLuint m_fbo = 0;
    GLuint m_target = 0;
    GLuint m_channel = 0;
    GLuint m_blank = 0;
    QSize m_targetSize;
    QImage m_channelImage;
    bool m_channelDirty = false;
    QColor m_accent{61, 139, 255};
    int m_selection = 0;
    int m_frame = 0;
};
