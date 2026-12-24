// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <optional>
#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>

struct ShelfShaderPass {
    QString id;
    QString source;
    std::array<QString, 4> channels;
};

struct ShelfLayer {
    enum class Type { Gradient, Image, Video, Shader, Particles, Waves, GameArt, Vignette };

    Type type = Type::Gradient;
    qreal opacity = 1.0;
    QColor color = Qt::white;
    QColor color2 = Qt::black;
    qreal angle = 90.0;
    QString source;
    QPointF scroll;
    bool tile = false;
    bool loop = true;
    int count = 60;
    qreal minSize = 1.5;
    qreal maxSize = 4.0;
    qreal minSpeed = 10.0;
    qreal maxSpeed = 40.0;
    QString direction = "up";
    qreal amplitude = 30.0;
    qreal speed = 0.3;
    qreal blur = 0.0;
    qreal scale = 0.5;
    QString common;
    std::array<QString, 4> channels{QStringLiteral("gameart"), {}, {}, {}};
    QVector<ShelfShaderPass> buffers;
};

struct ShelfTheme {
    QString name;
    QString author;
    QString version;
    QString directory;

    QColor accent{61, 139, 255};
    QColor text{Qt::white};
    QColor subtext{176, 196, 222};
    QColor panel{0, 0, 0, 150};

    // Degrees added to the hue of rendered layers. Shaders get the accent before the shift because
    // their output is shifted as a whole.
    int hueShift = 0;
    QColor shaderAccent = accent;

    QVector<ShelfLayer> layers;

    QString music;
    qreal musicVolume = 0.35;
    QString soundNavigate;
    QString soundAccept;
    QString soundBack;

    static ShelfTheme BuiltIn();
    static std::optional<ShelfTheme> Load(const QString& directory, QString* error = nullptr);
};

struct ShelfThemeIndexEntry {
    QString name;
    QString author;
    QString version;
    QString description;
    QString previewUrl;
    QString zipUrl;
};

namespace ShelfThemes {

// The color slider position that leaves a theme as its author made it.
constexpr int NeutralHue = 215;

QString ThemesRoot();
QStringList InstalledThemes();
ShelfTheme Current();
QImage ShiftImageHue(const QImage& image, int degrees);
QString FolderNameFor(const QString& themeName);
QVector<ShelfThemeIndexEntry> ParseIndex(const QByteArray& xml, QString* error = nullptr);
bool InstallFromZip(const QByteArray& zip, const QString& folderName, QString* error = nullptr);
bool Remove(const QString& folderName);

} // namespace ShelfThemes
