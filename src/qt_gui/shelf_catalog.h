// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <vector>
#include <QCache>
#include <QColor>
#include <QCoreApplication>
#include <QHash>
#include <QImage>
#include <QMap>
#include <QPixmap>
#include <QSet>
#include <QStringList>
#include <QWidget>

#include "compatibility_info.h"

class GameInfoClass;
class QVariantAnimation;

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
    QString emptyText;
    QString collection;
    std::vector<int> entries;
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

// Stacked rows of covers. The current row is kept in the vertical center and the current cover in
// the horizontal center; rows that fit on screen are centered as a whole.
class ShelfCatalogView : public QWidget {
    Q_OBJECT

public:
    explicit ShelfCatalogView(const ShelfCatalog& catalog, QWidget* parent);

    void setRows(std::vector<ShelfCatalogRow> rows);
    void clearCovers();
    void setColors(const QColor& accent, const QColor& text, const QColor& subtext);
    void setFocused(bool focused);

    int currentEntry() const;
    const ShelfCatalogRow* currentRow() const;
    QPoint currentCenter() const;
    bool moveRow(int delta);
    bool moveColumn(int delta);
    bool selectFirstRow();

signals:
    void selectionChanged();
    void clicked();
    void activated();
    void contextRequested(const QPoint& globalPos);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    struct RowScroll {
        qreal value = 0;
        qreal from = 0;
        qreal to = 0;
    };

    void select(int row, int column);
    bool selectAt(const QPoint& pos);
    void updateMetrics();
    void updateTargets(bool animate);
    void applyAnimation(qreal progress);
    int rowHeight(int row) const;
    int rowTop(int row) const;
    int columnFor(int row) const;
    QRectF tileRect(int row, int column) const;
    QPixmap coverFor(int entry);
    void paintTile(QPainter& p, int row, int column, bool selected);

    const ShelfCatalog& m_catalog;
    std::vector<ShelfCatalogRow> m_rows;
    std::vector<int> m_columns;
    std::vector<RowScroll> m_scrolls;
    RowScroll m_vertical;
    QHash<QString, QString> m_rememberedPaths;
    QCache<int, QPixmap> m_covers;
    QVariantAnimation* m_animation = nullptr;

    QColor m_accent;
    QColor m_text;
    QColor m_subtext;
    int m_row = -1;
    int m_tileSize = 0;
    int m_spacing = 0;
    int m_wheelRemainder = 0;
    bool m_focused = false;
    bool m_pressedCover = false;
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
