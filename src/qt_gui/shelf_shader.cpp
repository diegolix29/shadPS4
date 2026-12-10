// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <QDateTime>
#include <QOffscreenSurface>
#include <QOpenGLContext>

#include "shelf_shader.h"

namespace {

constexpr const char* VertexBody = R"(
out vec2 shelf_uv;
void main() {
    vec2 pos = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    shelf_uv = pos;
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}
)";

constexpr const char* FragmentHeader = R"(
uniform vec3 iResolution;
uniform float iTime;
uniform float iTimeDelta;
uniform float iFrameRate;
uniform int iFrame;
uniform vec4 iMouse;
uniform vec4 iDate;
uniform vec3 iChannelResolution[4];
uniform sampler2D iChannel0;
uniform sampler2D iChannel1;
uniform sampler2D iChannel2;
uniform sampler2D iChannel3;
uniform vec3 iAccent;
uniform float iSelection;
out vec4 shelf_FragColor;
)";

constexpr const char* FragmentFooter = R"(
void main() {
    vec4 color = vec4(0.0, 0.0, 0.0, 1.0);
    mainImage(color, gl_FragCoord.xy);
    shelf_FragColor = vec4(color.rgb, 1.0);
}
)";

} // namespace

ShelfShaderRenderer::ShelfShaderRenderer() = default;

ShelfShaderRenderer::~ShelfShaderRenderer() {
    if (!makeCurrent()) {
        return;
    }
    glDeleteProgram(m_program);
    glDeleteVertexArrays(1, &m_vao);
    glDeleteFramebuffers(1, &m_fbo);
    const GLuint textures[] = {m_target, m_channel, m_blank};
    glDeleteTextures(3, textures);
    m_context->doneCurrent();
}

bool ShelfShaderRenderer::makeCurrent() {
    return m_context && m_surface && m_context->makeCurrent(m_surface.get());
}

GLuint ShelfShaderRenderer::compile(GLenum type, const QByteArray& source, QString* error) {
    const GLuint shader = glCreateShader(type);
    const char* data = source.constData();
    glShaderSource(shader, 1, &data, nullptr);
    glCompileShader(shader);

    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok != GL_TRUE) {
        GLint length = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
        QByteArray log(std::max(length, 1), '\0');
        glGetShaderInfoLog(shader, length, nullptr, log.data());
        if (error) {
            *error = QString::fromUtf8(log).trimmed();
        }
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

bool ShelfShaderRenderer::init(const QString& shaderCode, QString* error) {
    const auto fail = [error](const QString& message) {
        if (error) {
            *error = message;
        }
        return false;
    };

    QSurfaceFormat format;
    format.setRenderableType(QSurfaceFormat::OpenGL);
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);

    m_context = std::make_unique<QOpenGLContext>();
    m_context->setFormat(format);
    if (!m_context->create()) {
        return fail(QStringLiteral("Could not create an OpenGL 3.3 context"));
    }
    m_surface = std::make_unique<QOffscreenSurface>();
    m_surface->setFormat(m_context->format());
    m_surface->create();
    if (!makeCurrent()) {
        return fail(QStringLiteral("Could not activate the OpenGL context"));
    }
    initializeOpenGLFunctions();

    const QByteArray version =
        m_context->isOpenGLES() ? "#version 300 es\nprecision highp float;\nprecision highp int;\n"
                                : "#version 330 core\n";

    const GLuint vertex = compile(GL_VERTEX_SHADER, version + VertexBody, error);
    if (!vertex) {
        return false;
    }
    const QByteArray fragmentSource =
        version + FragmentHeader + "#line 1\n" + shaderCode.toUtf8() + "\n" + FragmentFooter;
    const GLuint fragment = compile(GL_FRAGMENT_SHADER, fragmentSource, error);
    if (!fragment) {
        glDeleteShader(vertex);
        return false;
    }

    m_program = glCreateProgram();
    glAttachShader(m_program, vertex);
    glAttachShader(m_program, fragment);
    glLinkProgram(m_program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);

    GLint linked = GL_FALSE;
    glGetProgramiv(m_program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        GLint length = 0;
        glGetProgramiv(m_program, GL_INFO_LOG_LENGTH, &length);
        QByteArray log(std::max(length, 1), '\0');
        glGetProgramInfoLog(m_program, length, nullptr, log.data());
        return fail(QString::fromUtf8(log).trimmed());
    }

    glGenVertexArrays(1, &m_vao);
    glGenFramebuffers(1, &m_fbo);

    const quint32 black = 0xFF000000;
    glGenTextures(1, &m_blank);
    glBindTexture(GL_TEXTURE_2D, m_blank);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &black);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    glGenTextures(1, &m_channel);
    m_context->doneCurrent();
    return true;
}

void ShelfShaderRenderer::setChannel0(const QImage& image) {
    m_channelImage = image.isNull()
                         ? QImage()
                         : image.convertToFormat(QImage::Format_RGBA8888).mirrored(false, true);
    m_channelDirty = true;
}

void ShelfShaderRenderer::setAccent(const QColor& accent) {
    m_accent = accent;
}

void ShelfShaderRenderer::setSelection(int selection) {
    m_selection = selection;
}

void ShelfShaderRenderer::uploadChannel() {
    m_channelDirty = false;
    if (m_channelImage.isNull()) {
        return;
    }
    glBindTexture(GL_TEXTURE_2D, m_channel);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m_channelImage.width(), m_channelImage.height(), 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, m_channelImage.constBits());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

void ShelfShaderRenderer::resizeTarget(const QSize& size) {
    if (size == m_targetSize && m_target) {
        return;
    }
    m_targetSize = size;
    if (m_target) {
        glDeleteTextures(1, &m_target);
    }
    glGenTextures(1, &m_target);
    glBindTexture(GL_TEXTURE_2D, m_target);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, size.width(), size.height(), 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_target, 0);
}

QImage ShelfShaderRenderer::render(const QSize& size, float time, float delta,
                                   const QPointF& mouse) {
    if (!m_program || size.isEmpty() || !makeCurrent()) {
        return {};
    }
    if (m_channelDirty) {
        uploadChannel();
    }
    resizeTarget(size);

    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    glViewport(0, 0, size.width(), size.height());
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glUseProgram(m_program);

    const auto loc = [this](const char* name) { return glGetUniformLocation(m_program, name); };
    const float w = static_cast<float>(size.width());
    const float h = static_cast<float>(size.height());
    glUniform3f(loc("iResolution"), w, h, 1.0f);
    glUniform1f(loc("iTime"), time);
    glUniform1f(loc("iTimeDelta"), delta);
    glUniform1f(loc("iFrameRate"), delta > 0 ? 1.0f / delta : 30.0f);
    glUniform1i(loc("iFrame"), m_frame++);
    glUniform4f(loc("iMouse"), static_cast<float>(mouse.x()), static_cast<float>(h - mouse.y()),
                0.0f, 0.0f);
    const QDateTime now = QDateTime::currentDateTime();
    glUniform4f(loc("iDate"), static_cast<float>(now.date().year()),
                static_cast<float>(now.date().month() - 1), static_cast<float>(now.date().day()),
                static_cast<float>(now.time().msecsSinceStartOfDay()) / 1000.0f);
    glUniform3f(loc("iAccent"), static_cast<float>(m_accent.redF()),
                static_cast<float>(m_accent.greenF()), static_cast<float>(m_accent.blueF()));
    glUniform1f(loc("iSelection"), static_cast<float>(m_selection));

    const bool hasChannel = !m_channelImage.isNull();
    const GLfloat resolutions[12] = {hasChannel ? static_cast<float>(m_channelImage.width()) : 1.0f,
                                     hasChannel ? static_cast<float>(m_channelImage.height())
                                                : 1.0f,
                                     1.0f,
                                     1.0f,
                                     1.0f,
                                     1.0f,
                                     1.0f,
                                     1.0f,
                                     1.0f,
                                     1.0f,
                                     1.0f,
                                     1.0f};
    glUniform3fv(loc("iChannelResolution"), 4, resolutions);

    const char* channels[] = {"iChannel0", "iChannel1", "iChannel2", "iChannel3"};
    for (int i = 0; i < 4; ++i) {
        glActiveTexture(GL_TEXTURE0 + i);
        glBindTexture(GL_TEXTURE_2D, i == 0 && hasChannel ? m_channel : m_blank);
        glUniform1i(loc(channels[i]), i);
    }
    glActiveTexture(GL_TEXTURE0);

    glBindVertexArray(m_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);

    QImage frame(size, QImage::Format_RGBA8888);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, size.width(), size.height(), GL_RGBA, GL_UNSIGNED_BYTE, frame.bits());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    m_context->doneCurrent();
    return frame.mirrored(false, true);
}
