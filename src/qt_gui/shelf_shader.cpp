// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <QDateTime>
#include <QOffscreenSurface>
#include <QOpenGLContext>

#include "shelf_shader.h"

namespace {

constexpr const char* VertexBody = R"(
void main() {
    vec2 pos = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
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
uniform float iSampleRate;
uniform float iChannelTime[4];
uniform vec3 iChannelResolution[4];
uniform sampler2D iChannel0;
uniform sampler2D iChannel1;
uniform sampler2D iChannel2;
uniform sampler2D iChannel3;
uniform vec3 iAccent;
uniform float iSelection;
uniform float shelf_HueShift;
out vec4 shelf_FragColor;
)";

constexpr const char* ImageFooter = R"(
vec3 shelf_ShiftHue(vec3 color) {
    float high = max(color.r, max(color.g, color.b));
    float delta = high - min(color.r, min(color.g, color.b));
    if (shelf_HueShift == 0.0 || delta <= 0.0) {
        return color;
    }
    float hue = high == color.r   ? (color.g - color.b) / delta
                : high == color.g ? (color.b - color.r) / delta + 2.0
                                  : (color.r - color.g) / delta + 4.0;
    vec3 sector = mod(vec3(5.0, 3.0, 1.0) + hue + shelf_HueShift * 6.0, 6.0);
    return high - delta * clamp(min(sector, 4.0 - sector), 0.0, 1.0);
}

void main() {
    vec4 color = vec4(0.0, 0.0, 0.0, 1.0);
    mainImage(color, gl_FragCoord.xy);
    shelf_FragColor = vec4(shelf_ShiftHue(clamp(color.rgb, 0.0, 1.0)), 1.0);
}
)";

constexpr const char* BufferFooter = R"(
void main() {
    vec4 color = vec4(0.0);
    mainImage(color, gl_FragCoord.xy);
    shelf_FragColor = color;
}
)";

constexpr const char* ChannelNames[] = {"iChannel0", "iChannel1", "iChannel2", "iChannel3"};

} // namespace

ShelfShaderRenderer::ShelfShaderRenderer() = default;

ShelfShaderRenderer::~ShelfShaderRenderer() {
    if (!makeCurrent()) {
        return;
    }
    for (Buffer& buffer : m_buffers) {
        glDeleteProgram(buffer.program.id);
        glDeleteTextures(2, buffer.textures.data());
    }
    glDeleteProgram(m_image.id);
    glDeleteVertexArrays(1, &m_vao);
    glDeleteFramebuffers(1, &m_fbo);
    glDeleteFramebuffers(1, &m_scaledFbo);
    const GLuint textures[] = {m_output, m_scaled, m_art, m_blank};
    glDeleteTextures(4, textures);
    m_context->doneCurrent();
}

bool ShelfShaderRenderer::makeCurrent() {
    return m_context && m_surface && m_context->makeCurrent(m_surface.get());
}

GLuint ShelfShaderRenderer::compile(GLenum type, const QByteArray& source, const QString& pass,
                                    QString* error) {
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
            *error = QStringLiteral("%1: %2").arg(pass, QString::fromUtf8(log).trimmed());
        }
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

bool ShelfShaderRenderer::link(Program& program, const QByteArray& version, const QString& common,
                               const ShelfShaderProgramSource::Pass& pass, bool isImage,
                               QString* error) {
    const QString passName =
        isImage ? QStringLiteral("Image") : QStringLiteral("Buffer ") + pass.id;
    const GLuint vertex = compile(GL_VERTEX_SHADER, version + VertexBody, passName, error);
    if (!vertex) {
        return false;
    }
    QByteArray fragmentSource = version + FragmentHeader;
    if (!common.isEmpty()) {
        fragmentSource += "#line 1\n" + common.toUtf8() + "\n";
    }
    fragmentSource +=
        "#line 1\n" + pass.code.toUtf8() + "\n" + (isImage ? ImageFooter : BufferFooter);
    const GLuint fragment = compile(GL_FRAGMENT_SHADER, fragmentSource, passName, error);
    if (!fragment) {
        glDeleteShader(vertex);
        return false;
    }

    program.id = glCreateProgram();
    program.channels = pass.channels;
    glAttachShader(program.id, vertex);
    glAttachShader(program.id, fragment);
    glLinkProgram(program.id);
    glDeleteShader(vertex);
    glDeleteShader(fragment);

    GLint linked = GL_FALSE;
    glGetProgramiv(program.id, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        GLint length = 0;
        glGetProgramiv(program.id, GL_INFO_LOG_LENGTH, &length);
        QByteArray log(std::max(length, 1), '\0');
        glGetProgramInfoLog(program.id, length, nullptr, log.data());
        if (error) {
            *error = QStringLiteral("%1: %2").arg(passName, QString::fromUtf8(log).trimmed());
        }
        return false;
    }
    return true;
}

bool ShelfShaderRenderer::init(const ShelfShaderProgramSource& source, QString* error) {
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

    for (const ShelfShaderProgramSource::Pass& pass : source.buffers) {
        Buffer buffer;
        buffer.id = pass.id;
        if (!link(buffer.program, version, source.common, pass, false, error)) {
            m_context->doneCurrent();
            return false;
        }
        m_buffers.push_back(buffer);
    }
    if (!link(m_image, version, source.common, source.image, true, error)) {
        m_context->doneCurrent();
        return false;
    }

    glGenVertexArrays(1, &m_vao);
    glGenFramebuffers(1, &m_fbo);
    glGenFramebuffers(1, &m_scaledFbo);

    const quint32 black = 0xFF000000;
    glGenTextures(1, &m_blank);
    glBindTexture(GL_TEXTURE_2D, m_blank);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &black);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    glGenTextures(1, &m_art);
    m_context->doneCurrent();
    return true;
}

void ShelfShaderRenderer::setChannel0(const QImage& image) {
    m_artImage = image.isNull()
                     ? QImage()
                     : image.convertToFormat(QImage::Format_RGBA8888).mirrored(false, true);
    m_artDirty = true;
}

void ShelfShaderRenderer::setAccent(const QColor& accent) {
    m_accent = accent;
}

void ShelfShaderRenderer::setSelection(int selection) {
    m_selection = selection;
}

void ShelfShaderRenderer::setHueShift(int degrees) {
    m_hueShift = degrees;
}

void ShelfShaderRenderer::uploadChannel() {
    m_artDirty = false;
    if (m_artImage.isNull()) {
        return;
    }
    glBindTexture(GL_TEXTURE_2D, m_art);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m_artImage.width(), m_artImage.height(), 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, m_artImage.constBits());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

GLuint ShelfShaderRenderer::createTexture(const QSize& size, GLenum internalFormat, GLenum type) {
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, size.width(), size.height(), 0, GL_RGBA, type,
                 nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return texture;
}

void ShelfShaderRenderer::resizeTargets(const QSize& size) {
    if (size == m_size && m_output) {
        return;
    }
    m_size = size;
    m_frame = 0;

    glDeleteTextures(1, &m_output);
    m_output = createTexture(size, GL_RGBA8, GL_UNSIGNED_BYTE);

    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    for (Buffer& buffer : m_buffers) {
        glDeleteTextures(2, buffer.textures.data());
        buffer.textures = {};
        buffer.current = 0;
        for (GLuint& texture : buffer.textures) {
            const bool isFloat = m_bufferFormat == GL_RGBA16F;
            texture =
                createTexture(size, m_bufferFormat, isFloat ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
            if (isFloat && glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                m_bufferFormat = GL_RGBA8;
                m_size = {};
                resizeTargets(size);
                return;
            }
            glClearColor(0, 0, 0, 0);
            glClear(GL_COLOR_BUFFER_BIT);
        }
    }
}

void ShelfShaderRenderer::resizeScaled(const QSize& size) {
    if (size == m_scaledSize) {
        return;
    }
    m_scaledSize = size;
    glDeleteTextures(1, &m_scaled);
    m_scaled = createTexture(size, GL_RGBA8, GL_UNSIGNED_BYTE);
    glBindFramebuffer(GL_FRAMEBUFFER, m_scaledFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_scaled, 0);
}

GLuint ShelfShaderRenderer::resolveChannel(const QString& name, QSize* size) const {
    if (name == QLatin1String("gameart") && !m_artImage.isNull()) {
        *size = m_artImage.size();
        return m_art;
    }
    for (const Buffer& buffer : m_buffers) {
        if (buffer.id == name) {
            *size = m_size;
            return buffer.textures[buffer.current];
        }
    }
    *size = QSize(1, 1);
    return m_blank;
}

void ShelfShaderRenderer::draw(const Program& program, GLuint target, const QSize& size, float time,
                               float delta, const QPointF& mouse) {
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target, 0);
    glViewport(0, 0, size.width(), size.height());
    glUseProgram(program.id);

    const auto loc = [&program, this](const char* name) {
        return glGetUniformLocation(program.id, name);
    };
    const float w = static_cast<float>(size.width());
    const float h = static_cast<float>(size.height());
    glUniform3f(loc("iResolution"), w, h, 1.0f);
    glUniform1f(loc("iTime"), time);
    glUniform1f(loc("iTimeDelta"), delta);
    glUniform1f(loc("iFrameRate"), delta > 0 ? 1.0f / delta : 30.0f);
    glUniform1i(loc("iFrame"), m_frame);
    glUniform4f(loc("iMouse"), static_cast<float>(mouse.x()), static_cast<float>(h - mouse.y()),
                0.0f, 0.0f);
    const QDateTime now = QDateTime::currentDateTime();
    glUniform4f(loc("iDate"), static_cast<float>(now.date().year()),
                static_cast<float>(now.date().month() - 1), static_cast<float>(now.date().day()),
                static_cast<float>(now.time().msecsSinceStartOfDay()) / 1000.0f);
    glUniform1f(loc("iSampleRate"), 44100.0f);
    glUniform3f(loc("iAccent"), static_cast<float>(m_accent.redF()),
                static_cast<float>(m_accent.greenF()), static_cast<float>(m_accent.blueF()));
    glUniform1f(loc("iSelection"), static_cast<float>(m_selection));
    glUniform1f(loc("shelf_HueShift"), static_cast<float>(m_hueShift) / 360.0f);

    std::array<GLfloat, 12> resolutions{};
    const std::array<GLfloat, 4> channelTimes{time, time, time, time};
    for (int i = 0; i < 4; ++i) {
        QSize channelSize;
        const GLuint texture = resolveChannel(program.channels[i], &channelSize);
        resolutions[i * 3] = static_cast<float>(channelSize.width());
        resolutions[i * 3 + 1] = static_cast<float>(channelSize.height());
        resolutions[i * 3 + 2] = 1.0f;
        glActiveTexture(GL_TEXTURE0 + i);
        glBindTexture(GL_TEXTURE_2D, texture);
        glUniform1i(loc(ChannelNames[i]), i);
    }
    glActiveTexture(GL_TEXTURE0);
    glUniform3fv(loc("iChannelResolution"), 4, resolutions.data());
    glUniform1fv(loc("iChannelTime"), 4, channelTimes.data());

    glBindVertexArray(m_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
}

QImage ShelfShaderRenderer::render(const QSize& size, const QSize& outputSize, float time,
                                   float delta, const QPointF& mouse) {
    if (!m_image.id || size.isEmpty() || outputSize.isEmpty() || !makeCurrent()) {
        return {};
    }
    if (m_artDirty) {
        uploadChannel();
    }
    resizeTargets(size);
    resizeScaled(outputSize);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);

    for (Buffer& buffer : m_buffers) {
        const int write = 1 - buffer.current;
        draw(buffer.program, buffer.textures[write], size, time, delta, mouse);
        buffer.current = write;
    }
    draw(m_image, m_output, size, time, delta, mouse);
    ++m_frame;

    // OpenGL images start at the bottom, so this flips the frame as well.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_scaledFbo);
    glBlitFramebuffer(0, 0, size.width(), size.height(), 0, outputSize.height(), outputSize.width(),
                      0, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_scaledFbo);

    QImage frame(outputSize, QImage::Format_RGB32);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    if (m_context->isOpenGLES()) {
        frame.convertTo(QImage::Format_RGBX8888);
        glReadPixels(0, 0, outputSize.width(), outputSize.height(), GL_RGBA, GL_UNSIGNED_BYTE,
                     frame.bits());
    } else {
        glReadPixels(0, 0, outputSize.width(), outputSize.height(), GL_BGRA, GL_UNSIGNED_BYTE,
                     frame.bits());
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    m_context->doneCurrent();
    return frame;
}
