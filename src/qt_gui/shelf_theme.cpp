// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstring>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QObject>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include <miniz.h>

#include "common/config.h"
#include "common/path_util.h"
#include "shelf_theme.h"

namespace {

constexpr auto ThemeFileName = "theme.xml";

QColor ParseColor(const QXmlStreamAttributes& attrs, const char* name, const QColor& fallback) {
    const QString value = attrs.value(QLatin1String(name)).toString().trimmed();
    if (value.isEmpty()) {
        return fallback;
    }
    // Accept #RRGGBBAA as well as Qt's #AARRGGBB.
    if (value.startsWith('#') && value.size() == 9) {
        bool ok = false;
        const uint rgba = value.mid(1).toUInt(&ok, 16);
        if (ok) {
            return QColor((rgba >> 24) & 0xFF, (rgba >> 16) & 0xFF, (rgba >> 8) & 0xFF,
                          rgba & 0xFF);
        }
    }
    const QColor color = QColor::fromString(value);
    return color.isValid() ? color : fallback;
}

qreal ParseReal(const QXmlStreamAttributes& attrs, const char* name, qreal fallback) {
    bool ok = false;
    const qreal value = attrs.value(QLatin1String(name)).toDouble(&ok);
    return ok ? value : fallback;
}

void ParseRange(const QXmlStreamAttributes& attrs, const char* name, qreal& min, qreal& max) {
    const QString value = attrs.value(QLatin1String(name)).toString();
    if (value.isEmpty()) {
        return;
    }
    const QStringList parts = value.split('-', Qt::SkipEmptyParts);
    bool ok = false;
    const qreal first = parts.value(0).toDouble(&ok);
    if (!ok) {
        return;
    }
    min = first;
    max = parts.size() > 1 ? parts[1].toDouble() : first;
    if (max < min) {
        std::swap(min, max);
    }
}

bool ParseBool(const QXmlStreamAttributes& attrs, const char* name, bool fallback) {
    const QString value = attrs.value(QLatin1String(name)).toString().toLower();
    if (value.isEmpty()) {
        return fallback;
    }
    return value == "true" || value == "1" || value == "yes";
}

QString ParseChannel(const QXmlStreamAttributes& attrs, int index, const QString& fallback) {
    const QString name = QStringLiteral("channel%1").arg(index);
    if (!attrs.hasAttribute(name)) {
        return fallback;
    }
    const QString value = attrs.value(name).toString().trimmed();
    if (value.compare(QLatin1String("gameart"), Qt::CaseInsensitive) == 0) {
        return QStringLiteral("gameart");
    }
    const QString id = value.toUpper();
    if (id.size() == 1 && id[0] >= 'A' && id[0] <= 'D') {
        return id;
    }
    return {};
}

QString ResolveSource(const QString& directory, const QString& relative) {
    if (relative.isEmpty() || directory.isEmpty()) {
        return {};
    }
    const QString clean = QDir::cleanPath(relative);
    if (QDir::isAbsolutePath(clean) || clean.startsWith("..")) {
        return {};
    }
    const QString path = QDir(directory).filePath(clean);
    return QFileInfo::exists(path) ? path : QString{};
}

std::optional<ShelfLayer::Type> ParseLayerType(const QString& type) {
    static const QMap<QString, ShelfLayer::Type> types = {
        {"gradient", ShelfLayer::Type::Gradient}, {"image", ShelfLayer::Type::Image},
        {"video", ShelfLayer::Type::Video},       {"particles", ShelfLayer::Type::Particles},
        {"waves", ShelfLayer::Type::Waves},       {"gameart", ShelfLayer::Type::GameArt},
        {"vignette", ShelfLayer::Type::Vignette}, {"shader", ShelfLayer::Type::Shader},
    };
    const auto it = types.constFind(type.toLower());
    if (it == types.constEnd()) {
        return std::nullopt;
    }
    return *it;
}

QColor ShiftHue(const QColor& color, int hue) {
    const int shifted = ((color.hsvHue() + hue - ShelfThemes::NeutralHue) % 360 + 360) % 360;
    return QColor::fromHsv(shifted, color.hsvSaturation(), color.value(), color.alpha());
}

bool IsSafeEntryPath(const QString& path) {
    if (path.isEmpty() || QDir::isAbsolutePath(path) || path.contains(':')) {
        return false;
    }
    const QString clean = QDir::cleanPath(path);
    return clean != ".." && !clean.startsWith("../") && !clean.contains("/../");
}

} // namespace

ShelfTheme ShelfTheme::BuiltIn() {
    ShelfTheme theme;
    theme.name = "Default";
    theme.author = "shadPS4";
    theme.version = "1";

    const int hue = Config::getShelfDefaultHue();
    theme.accent = ShiftHue(theme.accent, hue);
    theme.subtext = ShiftHue(theme.subtext, hue);
    theme.shaderAccent = theme.accent;

    ShelfLayer gradient;
    gradient.type = ShelfLayer::Type::Gradient;
    gradient.color = ShiftHue(QColor(8, 16, 48), hue);
    gradient.color2 = ShiftHue(QColor(28, 64, 128), hue);
    gradient.angle = 70;
    theme.layers.push_back(gradient);

    ShelfLayer art;
    art.type = ShelfLayer::Type::GameArt;
    art.opacity = 0.45;
    theme.layers.push_back(art);

    ShelfLayer waves;
    waves.type = ShelfLayer::Type::Waves;
    waves.color = ShiftHue(QColor(120, 180, 255), hue);
    waves.count = 4;
    waves.amplitude = 36;
    waves.speed = 0.25;
    waves.opacity = 0.18;
    theme.layers.push_back(waves);

    ShelfLayer particles;
    particles.type = ShelfLayer::Type::Particles;
    particles.color = ShiftHue(QColor(200, 225, 255), hue);
    particles.count = 70;
    particles.minSize = 1.5;
    particles.maxSize = 4.5;
    particles.minSpeed = 8;
    particles.maxSpeed = 28;
    particles.opacity = 0.55;
    theme.layers.push_back(particles);

    ShelfLayer vignette;
    vignette.type = ShelfLayer::Type::Vignette;
    vignette.opacity = 0.7;
    theme.layers.push_back(vignette);

    return theme;
}

std::optional<ShelfTheme> ShelfTheme::Load(const QString& directory, QString* error) {
    QFile file(QDir(directory).filePath(ThemeFileName));
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = QObject::tr("Cannot open %1").arg(file.fileName());
        }
        return std::nullopt;
    }

    ShelfTheme theme;
    theme.directory = directory;
    bool sawRoot = false;
    bool inBackground = false;
    bool inShaderLayer = false;

    QXmlStreamReader xml(&file);
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isEndElement() && xml.name() == QLatin1String("background")) {
            inBackground = false;
            continue;
        }
        if (xml.isEndElement() && xml.name() == QLatin1String("layer")) {
            inShaderLayer = false;
            continue;
        }
        if (!xml.isStartElement()) {
            continue;
        }

        const auto name = xml.name();
        const QXmlStreamAttributes attrs = xml.attributes();

        if (name == QLatin1String("shelfTheme")) {
            sawRoot = true;
            theme.name = attrs.value("name").toString();
            theme.author = attrs.value("author").toString();
            theme.version = attrs.value("version").toString();
        } else if (name == QLatin1String("colors")) {
            theme.accent = ParseColor(attrs, "accent", theme.accent);
            theme.text = ParseColor(attrs, "text", theme.text);
            theme.subtext = ParseColor(attrs, "subtext", theme.subtext);
            theme.panel = ParseColor(attrs, "panel", theme.panel);
        } else if (name == QLatin1String("background")) {
            inBackground = true;
        } else if (name == QLatin1String("layer") && inBackground) {
            const auto type = ParseLayerType(attrs.value("type").toString());
            if (!type) {
                continue;
            }
            ShelfLayer layer;
            layer.type = *type;
            layer.opacity = std::clamp(ParseReal(attrs, "opacity", 1.0), 0.0, 1.0);
            layer.color = ParseColor(attrs, "color", ParseColor(attrs, "from", layer.color));
            layer.color2 = ParseColor(attrs, "to", layer.color2);
            layer.angle = ParseReal(attrs, "angle", layer.angle);
            layer.source = ResolveSource(directory, attrs.value("src").toString());
            layer.scroll =
                QPointF(ParseReal(attrs, "scroll-x", 0), ParseReal(attrs, "scroll-y", 0));
            layer.tile = ParseBool(attrs, "tile", !layer.scroll.isNull());
            layer.loop = ParseBool(attrs, "loop", true);
            layer.count = std::clamp(static_cast<int>(ParseReal(attrs, "count", layer.count)), 1,
                                     layer.type == ShelfLayer::Type::Waves ? 12 : 500);
            ParseRange(attrs, "size", layer.minSize, layer.maxSize);
            ParseRange(attrs, "speed", layer.minSpeed, layer.maxSpeed);
            layer.speed = layer.minSpeed;
            if (layer.type == ShelfLayer::Type::Waves) {
                layer.speed = ParseReal(attrs, "speed", 0.3);
            }
            layer.direction = attrs.value("direction").toString().toLower();
            if (layer.direction.isEmpty()) {
                layer.direction = "up";
            }
            layer.amplitude = ParseReal(attrs, "amplitude", layer.amplitude);
            layer.blur = std::clamp(ParseReal(attrs, "blur", 0), 0.0, 64.0);
            layer.scale = std::clamp(ParseReal(attrs, "scale", 0.5), 0.1, 1.0);
            layer.common = ResolveSource(directory, attrs.value("common").toString());
            for (int i = 0; i < 4; ++i) {
                layer.channels[i] = ParseChannel(attrs, i, layer.channels[i]);
            }

            const bool needsSource = layer.type == ShelfLayer::Type::Image ||
                                     layer.type == ShelfLayer::Type::Video ||
                                     layer.type == ShelfLayer::Type::Shader;
            if (needsSource && layer.source.isEmpty()) {
                continue;
            }
            theme.layers.push_back(layer);
            inShaderLayer = layer.type == ShelfLayer::Type::Shader;
        } else if (name == QLatin1String("buffer") && inShaderLayer) {
            ShelfLayer& layer = theme.layers.back();
            const QString id = attrs.value("id").toString().trimmed().toUpper();
            const bool validId = id.size() == 1 && id[0] >= 'A' && id[0] <= 'D';
            const bool duplicate =
                std::any_of(layer.buffers.begin(), layer.buffers.end(),
                            [&id](const ShelfShaderPass& pass) { return pass.id == id; });
            ShelfShaderPass pass;
            pass.id = id;
            pass.source = ResolveSource(directory, attrs.value("src").toString());
            for (int i = 0; i < 4; ++i) {
                pass.channels[i] = ParseChannel(attrs, i, {});
            }
            if (validId && !duplicate && !pass.source.isEmpty()) {
                layer.buffers.push_back(pass);
                std::sort(
                    layer.buffers.begin(), layer.buffers.end(),
                    [](const ShelfShaderPass& a, const ShelfShaderPass& b) { return a.id < b.id; });
            }
        } else if (name == QLatin1String("music")) {
            theme.music = ResolveSource(directory, attrs.value("src").toString());
            theme.musicVolume = std::clamp(ParseReal(attrs, "volume", 0.35), 0.0, 1.0);
        } else if (name == QLatin1String("sounds")) {
            theme.soundNavigate = ResolveSource(directory, attrs.value("navigate").toString());
            theme.soundAccept = ResolveSource(directory, attrs.value("accept").toString());
            theme.soundBack = ResolveSource(directory, attrs.value("back").toString());
        }
    }

    if (xml.hasError() || !sawRoot) {
        if (error) {
            *error = xml.hasError() ? xml.errorString()
                                    : QObject::tr("Missing <shelfTheme> root element");
        }
        return std::nullopt;
    }
    if (theme.name.isEmpty()) {
        theme.name = QFileInfo(directory).fileName();
    }
    if (theme.layers.isEmpty()) {
        theme.layers = BuiltIn().layers;
    }
    return theme;
}

namespace ShelfThemes {

QString ThemesRoot() {
    QString root;
    Common::FS::PathToQString(root, Common::FS::GetUserPath(Common::FS::PathType::CustomThemes));
    const QString path = QDir(root).filePath("shelf");
    QDir().mkpath(path);
    return path;
}

QStringList InstalledThemes() {
    QStringList result;
    const QDir root(ThemesRoot());
    for (const QString& entry : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (QFileInfo::exists(root.filePath(entry + "/" + ThemeFileName))) {
            result.push_back(entry);
        }
    }
    return result;
}

ShelfTheme Current() {
    const QString folder = QString::fromStdString(Config::getShelfTheme());
    if (!folder.isEmpty()) {
        if (auto theme = ShelfTheme::Load(QDir(ThemesRoot()).filePath(folder))) {
            const int hue = Config::getShelfDefaultHue();
            theme->hueShift = hue - NeutralHue;
            theme->shaderAccent = theme->accent;
            for (QColor* color : {&theme->accent, &theme->text, &theme->subtext, &theme->panel}) {
                *color = ShiftHue(*color, hue);
            }
            for (ShelfLayer& layer : theme->layers) {
                layer.color = ShiftHue(layer.color, hue);
                layer.color2 = ShiftHue(layer.color2, hue);
            }
            return *theme;
        }
    }
    return ShelfTheme::BuiltIn();
}

QImage ShiftImageHue(const QImage& image, int degrees) {
    if (degrees == 0 || image.isNull()) {
        return image;
    }
    // Hue in 1/256ths of a 60 degree sector.
    constexpr int Sector = 256;
    constexpr int FullTurn = 6 * Sector;
    const int shift = ((degrees * Sector / 60) % FullTurn + FullTurn) % FullTurn;

    QImage result = image.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < result.height(); ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(result.scanLine(y));
        for (int x = 0; x < result.width(); ++x) {
            const int r = qRed(line[x]);
            const int g = qGreen(line[x]);
            const int b = qBlue(line[x]);
            const int high = std::max({r, g, b});
            const int low = std::min({r, g, b});
            const int delta = high - low;
            if (delta == 0) {
                continue;
            }
            int hue = 0;
            if (high == r) {
                hue = (g - b) * Sector / delta + FullTurn;
            } else if (high == g) {
                hue = (b - r) * Sector / delta + 2 * Sector;
            } else {
                hue = (r - g) * Sector / delta + 4 * Sector;
            }
            hue = (hue + shift) % FullTurn;
            const int rising = low + delta * (hue % Sector) / Sector;
            const int falling = high - delta * (hue % Sector) / Sector;
            const int alpha = qAlpha(line[x]);
            switch (hue / Sector) {
            case 0:
                line[x] = qRgba(high, rising, low, alpha);
                break;
            case 1:
                line[x] = qRgba(falling, high, low, alpha);
                break;
            case 2:
                line[x] = qRgba(low, high, rising, alpha);
                break;
            case 3:
                line[x] = qRgba(low, falling, high, alpha);
                break;
            case 4:
                line[x] = qRgba(rising, low, high, alpha);
                break;
            default:
                line[x] = qRgba(high, low, falling, alpha);
                break;
            }
        }
    }
    return result;
}

QString FolderNameFor(const QString& themeName) {
    QString folder = themeName.trimmed();
    folder.replace(QRegularExpression(R"([^A-Za-z0-9 _\-\.])"), "_");
    while (folder.startsWith('.')) {
        folder.remove(0, 1);
    }
    return folder.isEmpty() ? QStringLiteral("theme") : folder.left(64);
}

QVector<ShelfThemeIndexEntry> ParseIndex(const QByteArray& data, QString* error) {
    QVector<ShelfThemeIndexEntry> entries;
    QXmlStreamReader xml(data);
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement() || xml.name() != QLatin1String("theme")) {
            continue;
        }
        const QXmlStreamAttributes attrs = xml.attributes();
        ShelfThemeIndexEntry entry;
        entry.name = attrs.value("name").toString();
        entry.author = attrs.value("author").toString();
        entry.version = attrs.value("version").toString();
        entry.description = attrs.value("description").toString();
        entry.previewUrl = attrs.value("preview").toString();
        entry.zipUrl = attrs.value("url").toString();
        if (!entry.name.isEmpty() && !entry.zipUrl.isEmpty()) {
            entries.push_back(entry);
        }
    }
    if (xml.hasError() && error) {
        *error = xml.errorString();
    }
    return entries;
}

bool InstallFromZip(const QByteArray& zip, const QString& folderName, QString* error) {
    const auto fail = [error](const QString& message) {
        if (error) {
            *error = message;
        }
        return false;
    };

    mz_zip_archive archive{};
    if (!mz_zip_reader_init_mem(&archive, zip.constData(), zip.size(), 0)) {
        return fail(QObject::tr("The downloaded file is not a valid zip archive."));
    }

    const mz_uint fileCount = mz_zip_reader_get_num_files(&archive);
    QString prefix;
    bool foundTheme = false;
    for (mz_uint i = 0; i < fileCount; ++i) {
        mz_zip_archive_file_stat stat;
        if (!mz_zip_reader_file_stat(&archive, i, &stat) || stat.m_is_directory) {
            continue;
        }
        const QString path = QString::fromUtf8(stat.m_filename);
        if (QFileInfo(path).fileName() != ThemeFileName) {
            continue;
        }
        const QString dir = path.left(path.size() - static_cast<int>(strlen(ThemeFileName)));
        if (!foundTheme || dir.size() < prefix.size()) {
            prefix = dir;
            foundTheme = true;
        }
    }
    if (!foundTheme) {
        mz_zip_reader_end(&archive);
        return fail(QObject::tr("The archive does not contain a theme.xml file."));
    }

    const QDir target(QDir(ThemesRoot()).filePath(folderName));
    const QString staging = target.absolutePath() + ".download";
    QDir(staging).removeRecursively();
    QDir().mkpath(staging);

    for (mz_uint i = 0; i < fileCount; ++i) {
        mz_zip_archive_file_stat stat;
        if (!mz_zip_reader_file_stat(&archive, i, &stat) || stat.m_is_directory) {
            continue;
        }
        const QString path = QString::fromUtf8(stat.m_filename);
        if (!path.startsWith(prefix)) {
            continue;
        }
        const QString relative = path.mid(prefix.size());
        if (!IsSafeEntryPath(relative)) {
            continue;
        }

        size_t size = 0;
        void* data = mz_zip_reader_extract_to_heap(&archive, i, &size, 0);
        if (!data) {
            mz_zip_reader_end(&archive);
            QDir(staging).removeRecursively();
            return fail(QObject::tr("Failed to extract %1").arg(relative));
        }

        const QString outPath = QDir(staging).filePath(relative);
        QDir().mkpath(QFileInfo(outPath).absolutePath());
        QFile out(outPath);
        const bool written = out.open(QIODevice::WriteOnly) &&
                             out.write(static_cast<const char*>(data), static_cast<qint64>(size)) ==
                                 static_cast<qint64>(size);
        mz_free(data);
        if (!written) {
            mz_zip_reader_end(&archive);
            QDir(staging).removeRecursively();
            return fail(QObject::tr("Failed to write %1").arg(outPath));
        }
    }
    mz_zip_reader_end(&archive);

    QString loadError;
    if (!ShelfTheme::Load(staging, &loadError)) {
        QDir(staging).removeRecursively();
        return fail(QObject::tr("Invalid theme.xml: %1").arg(loadError));
    }

    QDir(target.absolutePath()).removeRecursively();
    if (!QDir().rename(staging, target.absolutePath())) {
        QDir(staging).removeRecursively();
        return fail(QObject::tr("Failed to move the theme into %1").arg(target.absolutePath()));
    }
    return true;
}

bool Remove(const QString& folderName) {
    if (folderName.isEmpty() || !IsSafeEntryPath(folderName) || folderName.contains('/')) {
        return false;
    }
    return QDir(QDir(ThemesRoot()).filePath(folderName)).removeRecursively();
}

} // namespace ShelfThemes
