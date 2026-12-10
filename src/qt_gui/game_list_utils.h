// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <unordered_map>
#include <QColor>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QHash>
#include <QImage>
#include <QPainter>
#include <QPixmap>
#include <QString>
#include "common/path_util.h"
#include "compatibility_info.h"
#include "core/file_sys/fs.h"
#include "core/file_sys/ifile.h"

struct GameInfo {
    std::filesystem::path path;      // root path of game directory
                                     // (normally directory that contains eboot.bin)
    std::filesystem::path icon_path; // path of icon0.png
    std::filesystem::path pic_path;  // path of pic1.png
    std::filesystem::path snd0_path; // path of snd0.at9
    QImage icon;
    std::string size;
    // variables extracted from param.sfo
    std::string name = "Unknown";
    std::string serial = "Unknown";
    std::string version = "Unknown";
    std::string region = "Unknown";
    std::string fw = "Unknown";
    std::string save_dir = "Unknown";

    std::string play_time = "Unknown";
    CompatibilityEntry compatibility = CompatibilityEntry{CompatibilityStatus::Unknown};
};

class GameListUtils : public QObject {
    Q_OBJECT
public:
    // The "has custom config" badge, scaled to `size` and tinted with `color`. Built once per
    // size/color instead of once per game. UI thread only.
    static QPixmap TintedConfigIcon(int size, const QColor& color) {
        static QHash<quint64, QPixmap> cache;
        const quint64 key = (static_cast<quint64>(static_cast<quint32>(size)) << 32) | color.rgba();
        if (const auto it = cache.constFind(key); it != cache.constEnd()) {
            return *it;
        }
        QPixmap pixmap = QPixmap(":images/game_settings.png")
                             .scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QPainter painter(&pixmap);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(pixmap.rect(), color);
        painter.end();
        cache.insert(key, pixmap);
        return pixmap;
    }

    static QString FormatSize(qint64 size) {
        static const QStringList suffixes = {tr("B"), tr("KB"), tr("MB"), tr("GB"), tr("TB")};
        int suffixIndex = 0;

        double gameSize = static_cast<double>(size);
        while (gameSize >= 1024 && suffixIndex < suffixes.size() - 1) {
            gameSize /= 1024;
            ++suffixIndex;
        }

        // Format the size with a specified precision
        QString sizeString;
        if (gameSize < 10.0) {
            sizeString = QString::number(gameSize, 'f', 2);
        } else if (gameSize < 100.0) {
            sizeString = QString::number(gameSize, 'f', 1);
        } else {
            sizeString = QString::number(gameSize, 'f', 0);
        }

        return sizeString + " " + suffixes[suffixIndex];
    }

    static void GetFolderSize(GameInfo& game) {
        if (!Config::GetLoadGameSizeEnabled()) {
            game.size = FormatSize(0).toStdString();
            return;
        }

        std::vector<std::filesystem::path> roots{game.path};
        for (const auto suffix : {"-UPDATE", "-patch"}) {
            if (auto root = Core::FileSys::ResolveGameRoot(
                    Core::FileSys::OverlayPath(game.path, suffix))) {
                roots.push_back(*root);
                break;
            }
        }

        QString gamePath;
        Common::FS::PathToQString(gamePath, game.path);
        const QString cacheName =
            QStringLiteral("size_cache_%1.txt")
                .arg(QString::fromLatin1(
                    QCryptographicHash::hash(gamePath.toUtf8(), QCryptographicHash::Sha1)
                        .toHex()));
        QDir cacheDir =
            QDir(Common::FS::GetUserPath(Common::FS::PathType::MetaDataDir) / game.serial);
        if (!cacheDir.exists()) {
            cacheDir.mkpath(".");
        }
        QFile size_cache_file(cacheDir.absoluteFilePath(cacheName));
        const QFileInfo cacheInfo(size_cache_file);

        bool cacheValid = size_cache_file.exists();
        for (const auto& root : roots) {
            QString rootPath;
            Common::FS::PathToQString(rootPath, root);
            if (QFileInfo(rootPath).lastModified() > cacheInfo.lastModified()) {
                cacheValid = false;
            }
        }

        if (cacheValid && size_cache_file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QTextStream in(&size_cache_file);
            const QString cachedSize = in.readLine();
            size_cache_file.close();
            if (!cachedSize.isEmpty()) {
                game.size = cachedSize.toStdString();
                return;
            }
        }

        qint64 total = 0;
        for (const auto& root : roots) {
            total += static_cast<qint64>(Core::FileSys::GetGameRootSize(root));
        }
        game.size = FormatSize(total).toStdString();

        if (size_cache_file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QTextStream out(&size_cache_file);
            out << QString::fromStdString(game.size) << "\n";
            size_cache_file.close();
        }
    }

    static QString GetRegion(char region) {
        switch (region) {
        case 'U':
            return "USA";
        case 'E':
            return "Europe";
        case 'J':
            return "Japan";
        case 'H':
            return "Asia";
        case 'I':
            return "World";
        default:
            return "Unknown";
        }
    }

    static QString GetAppType(int type) {
        switch (type) {
        case 0:
            return "Not Specified";
        case 1:
            return "FULL APP";
        case 2:
            return "UPGRADABLE";
        case 3:
            return "DEMO";
        case 4:
            return "FREEMIUM";
        default:
            return "Unknown";
        }
    }

    QImage BlurImage(const QImage& image, const QRect& rect, int radius) {
        int tab[] = {14, 10, 8, 6, 5, 5, 4, 3, 3, 3, 3, 2, 2, 2, 2, 2, 2};
        int alpha = (radius < 1) ? 16 : (radius > 17) ? 1 : tab[radius - 1];

        QImage result = image.convertToFormat(QImage::Format_ARGB32);
        int r1 = rect.top();
        int r2 = rect.bottom();
        int c1 = rect.left();
        int c2 = rect.right();

        int bpl = result.bytesPerLine();
        int rgba[4];
        unsigned char* p;

        int i1 = 0;
        int i2 = 3;

        for (int col = c1; col <= c2; col++) {
            p = result.scanLine(r1) + col * 4;
            for (int i = i1; i <= i2; i++)
                rgba[i] = p[i] << 4;

            p += bpl;
            for (int j = r1; j < r2; j++, p += bpl)
                for (int i = i1; i <= i2; i++)
                    p[i] = (rgba[i] += ((p[i] << 4) - rgba[i]) * alpha / 16) >> 4;
        }

        for (int row = r1; row <= r2; row++) {
            p = result.scanLine(row) + c1 * 4;
            for (int i = i1; i <= i2; i++)
                rgba[i] = p[i] << 4;

            p += 4;
            for (int j = c1; j < c2; j++, p += 4)
                for (int i = i1; i <= i2; i++)
                    p[i] = (rgba[i] += ((p[i] << 4) - rgba[i]) * alpha / 16) >> 4;
        }

        for (int col = c1; col <= c2; col++) {
            p = result.scanLine(r2) + col * 4;
            for (int i = i1; i <= i2; i++)
                rgba[i] = p[i] << 4;

            p -= bpl;
            for (int j = r1; j < r2; j++, p -= bpl)
                for (int i = i1; i <= i2; i++)
                    p[i] = (rgba[i] += ((p[i] << 4) - rgba[i]) * alpha / 16) >> 4;
        }

        for (int row = r1; row <= r2; row++) {
            p = result.scanLine(row) + c2 * 4;
            for (int i = i1; i <= i2; i++)
                rgba[i] = p[i] << 4;

            p -= 4;
            for (int j = c1; j < c2; j++, p -= 4)
                for (int i = i1; i <= i2; i++)
                    p[i] = (rgba[i] += ((p[i] << 4) - rgba[i]) * alpha / 16) >> 4;
        }

        return result;
    }

    // Opacity is a float between 0 and 1
    static QImage ChangeImageOpacity(const QImage& image, const QRect& rect, float opacity) {
        // Convert to ARGB32 format to ensure alpha channel support
        QImage result = image.convertToFormat(QImage::Format_ARGB32);

        // Ensure opacity is between 0 and 1
        opacity = std::clamp(opacity, 0.0f, 1.0f);

        // Convert opacity to integer alpha value (0-255)
        int alpha = static_cast<int>(opacity * 255);

        // Process only the specified rectangle area
        for (int y = rect.top(); y <= rect.bottom(); ++y) {
            QRgb* line = reinterpret_cast<QRgb*>(result.scanLine(y));
            for (int x = rect.left(); x <= rect.right(); ++x) {
                // Get current pixel
                QRgb pixel = line[x];
                // Keep RGB values, but modify alpha while preserving relative transparency
                int newAlpha = (qAlpha(pixel) * alpha) / 255;
                line[x] = qRgba(qRed(pixel), qGreen(pixel), qBlue(pixel), newAlpha);
            }
        }

        return result;
    }
};
