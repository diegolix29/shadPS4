// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
#include <numeric>
#include <QContextMenuEvent>
#include <QFile>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QVariantAnimation>
#include <QWheelEvent>

#include "common/path_util.h"
#include "game_info.h"
#include "shelf_catalog.h"

namespace {

constexpr int AnimationMs = 220;
constexpr int WheelStep = 120;
constexpr int MinTileSize = 110;
constexpr int MaxTileSize = 460;
constexpr int TileMargin = 20;
constexpr int CoverCacheKiB = 128 * 1024;
constexpr qreal SideScale = 0.62;
constexpr qreal RowSlide = 140;
constexpr auto CollectionsKey = "ShelfCatalog/Collections";

QChar CatalogLetter(const QString& name) {
    const QString trimmed = name.trimmed().normalized(QString::NormalizationForm_D);
    const QChar first = trimmed.isEmpty() ? QChar('#') : trimmed[0].toUpper();
    return first >= QChar('A') && first <= QChar('Z') ? first : QChar('#');
}

double ParseSize(const QString& size) {
    static const QStringList suffixes = {"B", "KB", "MB", "GB", "TB"};
    const QStringList parts = size.split(' ');
    const int exponent = std::max(0, static_cast<int>(suffixes.indexOf(parts.value(1))));
    return parts.value(0).toDouble() * std::pow(1024.0, exponent);
}

qint64 ParsePlayTime(const QString& time) {
    const QStringList parts = time.split(':');
    if (parts.size() != 3) {
        return 0;
    }
    return parts[0].toLongLong() * 3600 + parts[1].toLongLong() * 60 + parts[2].toLongLong();
}

QString KnownOrEmpty(const std::string& value) {
    return value == "Unknown" ? QString{} : QString::fromStdString(value);
}

} // namespace

QColor ShelfCompatColor(CompatibilityStatus status) {
    switch (status) {
    case CompatibilityStatus::Playable:
        return QColor(70, 200, 110);
    case CompatibilityStatus::Ingame:
        return QColor(240, 200, 60);
    case CompatibilityStatus::Menus:
        return QColor(240, 140, 50);
    case CompatibilityStatus::Boots:
        return QColor(220, 80, 80);
    case CompatibilityStatus::Nothing:
        return QColor(150, 60, 60);
    default:
        return QColor(150, 150, 150);
    }
}

ShelfCatalog::ShelfCatalog() {
    const QVariantMap stored =
        QSettings("shadPS4", "Emulator").value(QLatin1String(CollectionsKey)).toMap();
    for (auto it = stored.constBegin(); it != stored.constEnd(); ++it) {
        m_collections.insert(it.key(), it.value().toStringList());
    }
}

void ShelfCatalog::load(const GameInfoClass& gameInfo, CompatibilityInfoClass& compatInfo) {
    const QList<QString> favorites = compatInfo.LoadFavorites();
    m_entries.clear();
    m_entries.reserve(gameInfo.m_games.size());
    for (const GameInfo& game : gameInfo.m_games) {
        ShelfCatalogEntry entry;
        Common::FS::PathToQString(entry.path, game.path);
        Common::FS::PathToQString(entry.iconPath, game.icon_path);
        Common::FS::PathToQString(entry.picPath, game.pic_path);
        entry.icon = game.icon;
        entry.name = QString::fromStdString(game.name);
        entry.serial = QString::fromStdString(game.serial);
        entry.version = KnownOrEmpty(game.version);
        entry.region = KnownOrEmpty(game.region);
        entry.letter = CatalogLetter(entry.name);
        entry.sizeBytes = ParseSize(QString::fromStdString(game.size));
        if (entry.sizeBytes > 0) {
            entry.size = QString::fromStdString(game.size);
        }
        entry.status = compatInfo.GetCompatibilityInfo(game.serial).status;
        entry.favorite = favorites.contains(entry.serial);
        m_entries.push_back(std::move(entry));
    }
    loadPlayRecords();
}

void ShelfCatalog::loadPlayRecords() {
    struct PlayRecord {
        qint64 seconds;
        qint64 lastPlayed;
    };
    QHash<QString, PlayRecord> records;

    QString path;
    Common::FS::PathToQString(path, Common::FS::GetUserPath(Common::FS::PathType::UserDir) /
                                        "play_time.txt");
    QFile file(path);
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        while (!file.atEnd()) {
            const QStringList parts =
                QString::fromUtf8(file.readLine()).simplified().split(' ', Qt::SkipEmptyParts);
            if (parts.size() >= 2 && !records.contains(parts[0])) {
                records.insert(parts[0], {ParsePlayTime(parts[1]), parts.value(2).toLongLong()});
            }
        }
    }

    for (ShelfCatalogEntry& entry : m_entries) {
        const PlayRecord record = records.value(entry.serial, {0, 0});
        entry.playSeconds = record.seconds;
        entry.lastPlayed = record.lastPlayed;
    }
}

void ShelfCatalog::setFavorite(const QString& serial, bool favorite) {
    for (ShelfCatalogEntry& entry : m_entries) {
        if (entry.serial == serial) {
            entry.favorite = favorite;
        }
    }
}

QSet<QChar> ShelfCatalog::letters() const {
    QSet<QChar> result;
    for (const ShelfCatalogEntry& entry : m_entries) {
        result.insert(entry.letter);
    }
    return result;
}

std::vector<ShelfCatalogRow> ShelfCatalog::rows(CompatibilityInfoClass& compatInfo,
                                                const QString& search, const QSet<QChar>& letters,
                                                ShelfSort sort) const {
    std::vector<int> visible;
    for (int i = 0; i < static_cast<int>(m_entries.size()); ++i) {
        const ShelfCatalogEntry& entry = m_entries[i];
        const bool matchesSearch = search.isEmpty() ||
                                   entry.name.contains(search, Qt::CaseInsensitive) ||
                                   entry.serial.contains(search, Qt::CaseInsensitive);
        if (matchesSearch && (letters.isEmpty() || letters.contains(entry.letter))) {
            visible.push_back(i);
        }
    }

    const auto byName = [this](int a, int b) {
        return m_entries[a].name.compare(m_entries[b].name, Qt::CaseInsensitive) < 0;
    };
    const auto byDescending = [this, &byName](auto member) {
        return [this, &byName, member](int a, int b) {
            const auto& left = m_entries[a].*member;
            const auto& right = m_entries[b].*member;
            return left != right ? left > right : byName(a, b);
        };
    };
    switch (sort) {
    case ShelfSort::LastPlayed:
        std::sort(visible.begin(), visible.end(), byDescending(&ShelfCatalogEntry::lastPlayed));
        break;
    case ShelfSort::PlayTime:
        std::sort(visible.begin(), visible.end(), byDescending(&ShelfCatalogEntry::playSeconds));
        break;
    case ShelfSort::Size:
        std::sort(visible.begin(), visible.end(), byDescending(&ShelfCatalogEntry::sizeBytes));
        break;
    case ShelfSort::Compatibility:
        std::sort(visible.begin(), visible.end(), byDescending(&ShelfCatalogEntry::status));
        break;
    default:
        std::sort(visible.begin(), visible.end(), byName);
        break;
    }

    std::vector<ShelfCatalogRow> result;
    const auto addRow = [&](const QString& key, const QString& title, const auto& predicate) {
        ShelfCatalogRow row{.key = key, .title = title};
        std::copy_if(visible.begin(), visible.end(), std::back_inserter(row.entries),
                     [&](int index) { return predicate(m_entries[index]); });
        result.push_back(std::move(row));
    };

    addRow("favorites", tr("Favorites"), [](const auto& entry) { return entry.favorite; });

    addRow("recent", tr("Last Played"), [](const auto& entry) { return entry.lastPlayed > 0; });
    std::sort(result.back().entries.begin(), result.back().entries.end(),
              byDescending(&ShelfCatalogEntry::lastPlayed));

    for (auto it = m_collections.constBegin(); it != m_collections.constEnd(); ++it) {
        addRow("collection/" + it.key(), it.key(),
               [&it](const auto& entry) { return it.value().contains(entry.serial); });
        result.back().collection = it.key();
    }

    addRow("all", tr("All Games"), [](const auto&) { return true; });
    addRow("unplayed", tr("Never Played"),
           [](const auto& entry) { return entry.playSeconds == 0 && entry.lastPlayed == 0; });

    for (const CompatibilityStatus status :
         {CompatibilityStatus::Playable, CompatibilityStatus::Ingame, CompatibilityStatus::Menus,
          CompatibilityStatus::Boots, CompatibilityStatus::Nothing}) {
        addRow(QString("status/%1").arg(static_cast<int>(status)),
               compatInfo.GetCompatStatusString(status),
               [status](const auto& entry) { return entry.status == status; });
    }

    QStringList regions;
    for (const ShelfCatalogEntry& entry : m_entries) {
        if (!entry.region.isEmpty() && !regions.contains(entry.region)) {
            regions.push_back(entry.region);
        }
    }
    regions.sort();
    for (const QString& region : regions) {
        addRow("region/" + region, tr("Region: %1").arg(region),
               [&region](const auto& entry) { return entry.region == region; });
    }

    std::erase_if(result, [](const ShelfCatalogRow& row) { return row.entries.empty(); });
    return result;
}

bool ShelfCatalog::inCollection(const QString& collection, const QString& serial) const {
    return m_collections.value(collection).contains(serial);
}

void ShelfCatalog::setInCollection(const QString& collection, const QString& serial,
                                   bool included) {
    QStringList& serials = m_collections[collection];
    serials.removeAll(serial);
    if (included) {
        serials.push_back(serial);
    }
    if (serials.isEmpty()) {
        m_collections.remove(collection);
    }
    saveCollections();
}

void ShelfCatalog::renameCollection(const QString& from, const QString& to) {
    if (from == to || to.isEmpty()) {
        return;
    }
    QStringList serials = m_collections.value(to) + m_collections.take(from);
    serials.removeDuplicates();
    m_collections.insert(to, serials);
    saveCollections();
}

void ShelfCatalog::removeCollection(const QString& collection) {
    m_collections.remove(collection);
    saveCollections();
}

void ShelfCatalog::saveCollections() const {
    QVariantMap stored;
    for (auto it = m_collections.constBegin(); it != m_collections.constEnd(); ++it) {
        stored.insert(it.key(), it.value());
    }
    QSettings("shadPS4", "Emulator").setValue(QLatin1String(CollectionsKey), stored);
}

QString ShelfCatalog::sortName(ShelfSort sort) {
    switch (sort) {
    case ShelfSort::LastPlayed:
        return tr("Last Played");
    case ShelfSort::PlayTime:
        return tr("Most Played");
    case ShelfSort::Size:
        return tr("Size");
    case ShelfSort::Compatibility:
        return tr("Compatibility");
    default:
        return tr("Name");
    }
}

ShelfCatalogView::ShelfCatalogView(const ShelfCatalog& catalog, QWidget* parent)
    : QWidget(parent), m_catalog(catalog), m_covers(CoverCacheKiB) {
    setAttribute(Qt::WA_TranslucentBackground);
    setFocusPolicy(Qt::NoFocus);
    m_animation = new QVariantAnimation(this);
    m_animation->setDuration(AnimationMs);
    m_animation->setEasingCurve(QEasingCurve::OutCubic);
    m_animation->setStartValue(0.0);
    m_animation->setEndValue(1.0);
    connect(m_animation, &QVariantAnimation::valueChanged, this,
            [this](const QVariant& value) { applyAnimation(value.toReal()); });
}

void ShelfCatalogView::setRows(std::vector<ShelfCatalogRow> rows,
                               std::vector<ShelfSystemTile> systemTiles) {
    const bool hadGames = std::any_of(m_rows.begin(), m_rows.end(),
                                      [](const ShelfCatalogRow& row) { return !row.system; });
    const QString previousKey = hadGames && currentRow() ? currentRow()->key : QString{};

    m_rows = std::move(rows);
    m_systemTiles = std::move(systemTiles);
    if (!m_systemTiles.empty()) {
        ShelfCatalogRow system{.key = "system", .title = tr("System"), .system = true};
        system.entries.resize(m_systemTiles.size());
        std::iota(system.entries.begin(), system.entries.end(), 0);
        m_rows.insert(m_rows.begin(), std::move(system));
    }
    m_columns.assign(m_rows.size(), 0);
    m_labels.clear();
    m_row = -1;

    for (int i = 0; i < static_cast<int>(m_rows.size()); ++i) {
        const ShelfCatalogRow& row = m_rows[i];
        const QString remembered = m_rememberedTiles.value(row.key);
        for (int column = 0; column < static_cast<int>(row.entries.size()); ++column) {
            if (tileKey(i, column) == remembered) {
                m_columns[i] = column;
                break;
            }
        }
        if (row.key == previousKey) {
            m_row = i;
        }
        m_labels.push_back(row.system ? row.title
                                      : QString("%1  (%2)").arg(row.title).arg(row.entries.size()));
    }
    if (m_row < 0) {
        selectFirstRow();
    }
    updateTargets(false);
}

void ShelfCatalogView::clearCovers() {
    m_covers.clear();
}

void ShelfCatalogView::setTheme(const ShelfTheme& theme) {
    m_theme = theme;
    update();
}

void ShelfCatalogView::setFocused(bool focused) {
    m_focused = focused;
    update();
}

int ShelfCatalogView::columnFor(int row) const {
    return std::clamp(m_columns[row], 0,
                      std::max(0, static_cast<int>(m_rows[row].entries.size()) - 1));
}

QString ShelfCatalogView::tileKey(int row, int column) const {
    const int entry = m_rows[row].entries[column];
    return m_rows[row].system ? QString::number(static_cast<int>(m_systemTiles[entry].action))
                              : m_catalog.entries()[entry].path;
}

int ShelfCatalogView::currentEntry() const {
    const ShelfCatalogRow* row = currentRow();
    return row && !row->system ? row->entries[columnFor(m_row)] : -1;
}

const ShelfSystemTile* ShelfCatalogView::currentSystemTile() const {
    const ShelfCatalogRow* row = currentRow();
    return row && row->system ? &m_systemTiles[row->entries[columnFor(m_row)]] : nullptr;
}

const ShelfCatalogRow* ShelfCatalogView::currentRow() const {
    return m_row >= 0 && m_row < static_cast<int>(m_rows.size()) ? &m_rows[m_row] : nullptr;
}

void ShelfCatalogView::select(int row, int column) {
    if (row != m_row) {
        m_rowShift.value = row > m_row ? 1 : -1;
        m_position.value = column;
    }
    m_row = row;
    m_columns[row] = column;
    m_rememberedTiles.insert(m_rows[row].key, tileKey(row, column));
    updateTargets(true);
    emit selectionChanged();
}

bool ShelfCatalogView::moveRow(int delta) {
    const int count = static_cast<int>(m_rows.size());
    if (m_row < 0 || count < 2) {
        return false;
    }
    const int row = (m_row + delta + count) % count;
    select(row, columnFor(row));
    return true;
}

bool ShelfCatalogView::moveColumn(int delta) {
    if (!hasSelection()) {
        return false;
    }
    const int current = columnFor(m_row);
    const int next =
        std::clamp(current + delta, 0, static_cast<int>(m_rows[m_row].entries.size()) - 1);
    if (next == current) {
        return false;
    }
    select(m_row, next);
    return true;
}

bool ShelfCatalogView::selectFirstRow() {
    if (m_rows.empty()) {
        return false;
    }
    const auto it = std::find_if(m_rows.begin(), m_rows.end(),
                                 [](const ShelfCatalogRow& row) { return !row.system; });
    const int first = it == m_rows.end() ? 0 : static_cast<int>(it - m_rows.begin());
    if (first == m_row) {
        return false;
    }
    select(first, columnFor(first));
    return true;
}

void ShelfCatalogView::updateMetrics() {
    const int available = std::min(height() - ShelfStripHeight - 2 * TileMargin, width() / 4);
    const int tileSize = std::clamp(available, MinTileSize, MaxTileSize);
    if (tileSize != m_tileSize) {
        m_tileSize = tileSize;
        m_covers.clear();
    }
}

void ShelfCatalogView::updateTargets(bool animate) {
    m_animation->stop();
    m_position.to = m_row < 0 ? 0 : columnFor(m_row);
    m_stripPosition.to = std::max(0, m_row);
    m_rowShift.to = 0;
    for (ShelfAnimatedValue* value : {&m_position, &m_stripPosition, &m_rowShift}) {
        value->begin();
    }

    if (animate && isVisible()) {
        m_animation->start();
    } else {
        applyAnimation(1.0);
    }
}

void ShelfCatalogView::applyAnimation(qreal progress) {
    for (ShelfAnimatedValue* value : {&m_position, &m_stripPosition, &m_rowShift}) {
        value->advance(progress);
    }
    update();
}

QRectF ShelfCatalogView::stripRect() const {
    return QRectF(TileMargin, 0, width() - 2 * TileMargin, ShelfStripHeight);
}

QRectF ShelfCatalogView::tileRect(int column) const {
    const qreal distance = column - m_position.value;
    const qreal shrink = std::min(1.0, std::abs(distance));
    const qreal sideSize = m_tileSize * SideScale;
    const qreal spacing = m_tileSize / 14.0;
    const qreal size = m_tileSize - (m_tileSize - sideSize) * shrink;
    const qreal offset = shrink * ((m_tileSize + sideSize) / 2 + 2 * spacing) +
                         (std::abs(distance) - shrink) * (sideSize + spacing);
    const QPointF center(width() / 2.0 + std::copysign(offset, distance) +
                             m_rowShift.value * RowSlide,
                         ShelfStripHeight + (height() - ShelfStripHeight) / 2.0);
    return QRectF(center.x() - size / 2, center.y() - size / 2, size, size);
}

QPixmap ShelfCatalogView::coverFor(int entry) {
    if (const QPixmap* cached = m_covers.object(entry)) {
        return *cached;
    }
    const ShelfCatalogEntry& game = m_catalog.entries()[entry];
    const qreal ratio = devicePixelRatioF();
    const int pixels = static_cast<int>(std::lround(m_tileSize * ratio));

    QImage image = game.icon.isNull() ? QImage(game.iconPath) : game.icon;
    QPixmap cover(pixels, pixels);
    cover.fill(Qt::transparent);
    QPainter p(&cover);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(40, 40, 50));
    if (!image.isNull()) {
        image =
            image.scaled(pixels, pixels, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        p.setBrush(QBrush(image.copy((image.width() - pixels) / 2, (image.height() - pixels) / 2,
                                     pixels, pixels)));
    }
    p.drawRoundedRect(cover.rect(), pixels / 24.0, pixels / 24.0);
    p.end();
    cover.setDevicePixelRatio(ratio);
    m_covers.insert(entry, new QPixmap(cover), pixels * pixels / 256);
    return cover;
}

void ShelfCatalogView::paintGame(QPainter& p, int entry, const QRectF& tile) {
    const ShelfCatalogEntry& game = m_catalog.entries()[entry];
    const QPixmap cover = coverFor(entry);
    p.drawPixmap(tile, cover, cover.rect());

    if (game.favorite) {
        QFont star = font();
        star.setPixelSize(std::max(14, static_cast<int>(tile.width() / 8)));
        p.setFont(star);
        p.setPen(QColor(255, 215, 0));
        p.drawText(tile.adjusted(0, 4, -10, 0), Qt::AlignTop | Qt::AlignRight, "★");
    }
    if (game.status != CompatibilityStatus::Unknown) {
        const qreal size = std::max(8.0, tile.width() / 20.0);
        p.setPen(QPen(QColor(0, 0, 0, 160), 2));
        p.setBrush(ShelfCompatColor(game.status));
        p.drawEllipse(QRectF(tile.left() + size, tile.bottom() - 2 * size, size, size));
    }
}

void ShelfCatalogView::paintSystemTile(QPainter& p, const ShelfSystemTile& system,
                                       const QRectF& tile) {
    QLinearGradient fill(tile.topLeft(), tile.bottomRight());
    fill.setColorAt(0, m_theme.accent);
    fill.setColorAt(1, m_theme.accent.darker(260));
    p.setPen(Qt::NoPen);
    p.setBrush(fill);
    p.drawRoundedRect(tile, tile.width() / 24, tile.width() / 24);

    const qreal iconSize = tile.width() * 0.44;
    p.drawPixmap(QRectF(tile.center().x() - iconSize / 2, tile.top() + tile.height() * 0.17,
                        iconSize, iconSize),
                 system.icon, system.icon.rect());

    QFont name = font();
    name.setPixelSize(std::max(11, static_cast<int>(tile.width() / 11)));
    name.setBold(true);
    p.setFont(name);
    p.setPen(m_theme.text);
    p.drawText(tile.adjusted(6, tile.height() * 0.66, -6, -tile.height() * 0.06),
               Qt::AlignCenter | Qt::TextWordWrap, system.name);
}

void ShelfCatalogView::paintTile(QPainter& p, int column, bool selected) {
    const QRectF tile = tileRect(column);
    if (selected) {
        const qreal highlight = 1.0 - std::min(1.0, std::abs(column - m_position.value));
        const qreal border = std::max(3.0, tile.width() / 90.0);
        const auto drawFrame = [&](qreal grow, int alpha) {
            QColor color = m_theme.accent;
            color.setAlpha(static_cast<int>(alpha * highlight));
            p.setBrush(color);
            const qreal radius = tile.width() / 24 + grow;
            p.drawRoundedRect(tile.adjusted(-grow, -grow, grow, grow), radius, radius);
        };
        p.setPen(Qt::NoPen);
        if (m_focused) {
            for (int ring = 4; ring > 1; --ring) {
                drawFrame(border * ring, 45);
            }
        }
        drawFrame(border, m_focused ? 255 : 110);
    }

    const ShelfCatalogRow& row = m_rows[m_row];
    if (row.system) {
        paintSystemTile(p, m_systemTiles[row.entries[column]], tile);
    } else {
        paintGame(p, row.entries[column], tile);
    }
}

void ShelfCatalogView::paintEvent(QPaintEvent*) {
    if (!hasSelection()) {
        return;
    }
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);

    PaintShelfStrip(p, m_labels, m_row, m_stripPosition.value, stripRect(), font(), m_theme);

    const qreal rowOpacity = 1.0 - std::abs(m_rowShift.value);
    const int selected = columnFor(m_row);
    const int count = static_cast<int>(m_rows[m_row].entries.size());
    for (int column = 0; column < count; ++column) {
        const QRectF tile = tileRect(column);
        if (column == selected || tile.right() < 0 || tile.left() > width()) {
            continue;
        }
        const qreal distance = std::abs(column - m_position.value);
        p.setOpacity(rowOpacity * std::max(0.3, 1.0 - 0.15 * distance));
        paintTile(p, column, false);
    }
    p.setOpacity(rowOpacity);
    paintTile(p, selected, true);
}

void ShelfCatalogView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    updateMetrics();
    updateTargets(false);
}

bool ShelfCatalogView::selectAt(const QPoint& pos) {
    const int count = hasSelection() ? static_cast<int>(m_rows[m_row].entries.size()) : 0;
    for (int column = 0; column < count; ++column) {
        if (tileRect(column).contains(pos)) {
            emit clicked();
            if (column != columnFor(m_row)) {
                select(m_row, column);
            }
            return true;
        }
    }
    return false;
}

void ShelfCatalogView::mousePressEvent(QMouseEvent* event) {
    m_pressedTile = event->button() == Qt::LeftButton && selectAt(event->pos());
    if (m_pressedTile || event->button() != Qt::LeftButton) {
        return;
    }
    const int row =
        ShelfStripIndexAt(event->position(), m_labels, m_stripPosition.value, stripRect(), font());
    if (row >= 0) {
        emit clicked();
        if (row != m_row) {
            select(row, columnFor(row));
        }
    }
}

void ShelfCatalogView::mouseDoubleClickEvent(QMouseEvent* event) {
    // The first click may have scrolled another tile under the cursor, so the selection made by
    // that click is the one to open.
    if (event->button() == Qt::LeftButton && m_pressedTile) {
        emit activated();
    }
}

void ShelfCatalogView::contextMenuEvent(QContextMenuEvent* event) {
    if (selectAt(event->pos())) {
        emit contextRequested();
    }
}

void ShelfCatalogView::wheelEvent(QWheelEvent* event) {
    const QPoint delta = event->angleDelta();
    m_wheelRemainder += std::abs(delta.x()) > std::abs(delta.y()) ? delta.x() : delta.y();
    const int steps = m_wheelRemainder / WheelStep;
    m_wheelRemainder %= WheelStep;
    if (steps != 0) {
        emit clicked();
        if (stripRect().contains(event->position())) {
            moveRow(steps > 0 ? -1 : 1);
        } else {
            moveColumn(-steps);
        }
    }
    event->accept();
}

ShelfLetterBar::ShelfLetterBar(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_TranslucentBackground);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize ShelfLetterBar::sizeHint() const {
    return QSize(CellCount * 26, 34);
}

QChar ShelfLetterBar::letterAt(int index) {
    return index == 1 ? QChar('#') : QChar('A' + index - 2);
}

QRectF ShelfLetterBar::cellRect(int index) const {
    const qreal cell = std::min(34.0, width() / static_cast<qreal>(CellCount + 1));
    const qreal left = (width() - cell * (CellCount + 1)) / 2;
    if (index == 0) {
        return QRectF(left, 0, cell * 2, height());
    }
    return QRectF(left + cell * (index + 1), 0, cell, height());
}

void ShelfLetterBar::setAvailable(const QSet<QChar>& letters) {
    m_available = letters;
    update();
}

void ShelfLetterBar::setFocusIndex(int index) {
    if (m_focusIndex != index) {
        m_focusIndex = index;
        update();
    }
}

void ShelfLetterBar::setColors(const QColor& accent, const QColor& text, const QColor& panel) {
    m_accent = accent;
    m_text = text;
    m_panel = panel;
    update();
}

bool ShelfLetterBar::isCellEnabled(int index) const {
    return index == 0 || (index > 0 && index < CellCount && m_available.contains(letterAt(index)));
}

void ShelfLetterBar::toggle(int index) {
    if (!isCellEnabled(index)) {
        return;
    }
    if (index == 0) {
        m_active.clear();
    } else if (!m_active.remove(letterAt(index))) {
        m_active.insert(letterAt(index));
    }
    update();
    emit lettersChanged();
}

void ShelfLetterBar::clear() {
    if (!m_active.isEmpty()) {
        toggle(0);
    }
}

void ShelfLetterBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QFont font = this->font();
    font.setPixelSize(13);
    font.setBold(true);
    p.setFont(font);

    for (int i = 0; i < CellCount; ++i) {
        const QRectF cell = cellRect(i).adjusted(1, 3, -1, -3);
        const bool active = i == 0 ? m_active.isEmpty() : m_active.contains(letterAt(i));
        p.setOpacity(isCellEnabled(i) ? 1.0 : 0.3);
        p.setPen(i == m_focusIndex ? QPen(m_text, 2) : QPen(Qt::NoPen));
        p.setBrush(active ? m_accent : m_panel);
        p.drawRoundedRect(cell, 6, 6);
        p.setPen(m_text);
        p.drawText(cell, Qt::AlignCenter, i == 0 ? QStringLiteral("A-Z") : QString(letterAt(i)));
    }
}

void ShelfLetterBar::mousePressEvent(QMouseEvent* event) {
    for (int i = 0; i < CellCount && event->button() == Qt::LeftButton; ++i) {
        if (cellRect(i).contains(event->position())) {
            emit cellClicked(i);
            toggle(i);
            return;
        }
    }
}
