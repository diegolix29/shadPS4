// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <vector>
#include <QCache>
#include <QCoreApplication>
#include <QHash>
#include <QImage>
#include <QMap>
#include <QPixmap>
#include <QSet>
#include <QStringList>
#include <QWidget>

#include "compatibility_info.h"
#include "shelf_common.h"
#include "shelf_theme.h"

class GameInfoClass;
class QVariantAnimation;

enum class ShelfSystemAction {
    Settings,
    Themes,
    Controllers,
    Keyboard,
    Hotkeys,
    InstallPkg,
    Refresh,
    Fullscreen,
    ClassicUi,
    StopGame,
    RestartGame,
};

struct ShelfSystemTile {
    ShelfSystemAction action;
    QString name;
    QString description;
    QPixmap icon;
};

struct ShelfCatalogEntry {
    QString path;
    QString name;
    QString serial;
    QString version;
    QString region;
    QString size;
    QString iconPath;
    QString picPath;
    QImage icon;
    QChar letter;
    double sizeBytes = 0;
    qint64 playSeconds = 0;
    qint64 lastPlayed = 0;
    CompatibilityStatus status = CompatibilityStatus::Unknown;
    bool favorite = false;
};

struct ShelfCatalogRow {
    QString key;
    QString title;
    QString collection;
    // Indices into the catalog, or into the system tiles for the system row.
    std::vector<int> entries;
    bool system = false;
};

enum class ShelfSort { Name, LastPlayed, PlayTime, Size, Compatibility, Count };

QColor ShelfCompatColor(CompatibilityStatus status);

// Snapshot of the game list, organized into the rows shown by the shelf. Entries are identified by
// path because the classic views sort and filter GameInfoClass::m_games in place.
class ShelfCatalog {
    Q_DECLARE_TR_FUNCTIONS(ShelfCatalog)

public:
    ShelfCatalog();

    void load(const GameInfoClass& gameInfo, CompatibilityInfoClass& compatInfo);
    void loadPlayRecords();
    void setFavorite(const QString& serial, bool favorite);

    const std::vector<ShelfCatalogEntry>& entries() const {
        return m_entries;
    }
    QSet<QChar> letters() const;
    std::vector<ShelfCatalogRow> rows(CompatibilityInfoClass& compatInfo, const QString& search,
                                      const QSet<QChar>& letters, ShelfSort sort) const;

    QStringList collections() const {
        return m_collections.keys();
    }
    bool inCollection(const QString& collection, const QString& serial) const;
    void setInCollection(const QString& collection, const QString& serial, bool included);
    void renameCollection(const QString& from, const QString& to);
    void removeCollection(const QString& collection);

    static QString sortName(ShelfSort sort);

private:
    void saveCollections() const;

    std::vector<ShelfCatalogEntry> m_entries;
    QMap<QString, QStringList> m_collections;
};

// Carousel that shows one row at a time. The current tile is always in the center and larger than
// its neighbors, and the strip above it names the rows. System tiles are listed in a row of their
// own.
class ShelfCatalogView : public QWidget {
    Q_OBJECT

public:
    explicit ShelfCatalogView(const ShelfCatalog& catalog, QWidget* parent);

    void setRows(std::vector<ShelfCatalogRow> rows, std::vector<ShelfSystemTile> systemTiles);
    void clearCovers();
    void setTheme(const ShelfTheme& theme);
    void setFocused(bool focused);

    bool hasSelection() const {
        return currentRow() != nullptr;
    }
    int currentEntry() const;
    const ShelfSystemTile* currentSystemTile() const;
    const ShelfCatalogRow* currentRow() const;
    bool moveRow(int delta);
    bool moveColumn(int delta);
    bool selectFirstRow();

signals:
    void selectionChanged();
    void clicked();
    void activated();
    void contextRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    void select(int row, int column);
    bool selectAt(const QPoint& pos);
    void updateMetrics();
    void updateTargets(bool animate);
    void applyAnimation(qreal progress);
    int columnFor(int row) const;
    QString tileKey(int row, int column) const;
    QRectF stripRect() const;
    QRectF tileRect(int column) const;
    QPixmap coverFor(int entry);
    void paintTile(QPainter& p, int column, bool selected);
    void paintGame(QPainter& p, int entry, const QRectF& tile);
    void paintSystemTile(QPainter& p, const ShelfSystemTile& system, const QRectF& tile);

    const ShelfCatalog& m_catalog;
    std::vector<ShelfCatalogRow> m_rows;
    std::vector<ShelfSystemTile> m_systemTiles;
    std::vector<int> m_columns;
    QStringList m_labels;
    QHash<QString, QString> m_rememberedTiles;
    QCache<int, QPixmap> m_covers;

    QVariantAnimation* m_animation = nullptr;
    ShelfAnimatedValue m_position;
    ShelfAnimatedValue m_stripPosition;
    ShelfAnimatedValue m_rowShift;

    ShelfTheme m_theme;
    int m_row = -1;
    int m_tileSize = 0;
    int m_wheelRemainder = 0;
    bool m_focused = false;
    bool m_pressedTile = false;
};

class ShelfLetterBar : public QWidget {
    Q_OBJECT

public:
    explicit ShelfLetterBar(QWidget* parent);

    static constexpr int CellCount = 28;

    void setAvailable(const QSet<QChar>& letters);
    void setFocusIndex(int index);
    void setColors(const QColor& accent, const QColor& text, const QColor& panel);
    void toggle(int index);
    void clear();
    bool isCellEnabled(int index) const;
    const QSet<QChar>& active() const {
        return m_active;
    }

    QSize sizeHint() const override;

signals:
    void lettersChanged();
    void cellClicked(int index);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    static QChar letterAt(int index);
    QRectF cellRect(int index) const;

    QSet<QChar> m_available;
    QSet<QChar> m_active;
    QColor m_accent;
    QColor m_text;
    QColor m_panel;
    int m_focusIndex = -1;
};
