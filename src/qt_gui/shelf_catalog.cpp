// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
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
constexpr int HeaderHeight = 34;
constexpr int CaptionHeight = 30;
constexpr int RowGap = 14;
constexpr int EmptyRowHeight = 40;
constexpr int SideMargin = 28;
constexpr int CoverCacheSize = 256;
constexpr int WheelStep = 120;
constexpr qreal SelectedScale = 1.1;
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
    result.back().emptyText = tr("Add games here from a game's options menu.");

    addRow("recent", tr("Last Played"), [](const auto& entry) { return entry.lastPlayed > 0; });
    std::sort(result.back().entries.begin(), result.back().entries.end(),
              byDescending(&ShelfCatalogEntry::lastPlayed));
    result.back().emptyText = tr("Games you play will show up here.");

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

    const bool filtered = !search.isEmpty() || !letters.isEmpty();
    std::erase_if(result, [filtered](const ShelfCatalogRow& row) {
        return row.entries.empty() && (filtered || row.emptyText.isEmpty());
    });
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
    : QWidget(parent), m_catalog(catalog), m_covers(CoverCacheSize) {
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

void ShelfCatalogView::setRows(std::vector<ShelfCatalogRow> rows) {
    const QString previousKey = currentRow() ? currentRow()->key : QString{};
    const int previousIndex = m_row;

    m_rows = std::move(rows);
    m_columns.assign(m_rows.size(), 0);
    m_scrolls.assign(m_rows.size(), {});
    m_row = -1;

    const auto& entries = m_catalog.entries();
    for (int i = 0; i < static_cast<int>(m_rows.size()); ++i) {
        const std::vector<int>& items = m_rows[i].entries;
        const QString remembered = m_rememberedPaths.value(m_rows[i].key);
        const auto it = std::find_if(items.begin(), items.end(),
                                     [&](int entry) { return entries[entry].path == remembered; });
        if (it != items.end()) {
            m_columns[i] = static_cast<int>(it - items.begin());
        }
        if (m_rows[i].key == previousKey && !items.empty()) {
            m_row = i;
        }
    }
    if (m_row < 0) {
        for (int i = std::max(previousIndex, 0); i < static_cast<int>(m_rows.size()) && m_row < 0;
             ++i) {
            m_row = m_rows[i].entries.empty() ? -1 : i;
        }
        if (m_row < 0) {
            selectFirstRow();
        }
    }
    updateTargets(false);
}

void ShelfCatalogView::clearCovers() {
    m_covers.clear();
}

void ShelfCatalogView::setColors(const QColor& accent, const QColor& text, const QColor& subtext) {
    m_accent = accent;
    m_text = text;
    m_subtext = subtext;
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

int ShelfCatalogView::currentEntry() const {
    const ShelfCatalogRow* row = currentRow();
    return row && !row->entries.empty() ? row->entries[columnFor(m_row)] : -1;
}

const ShelfCatalogRow* ShelfCatalogView::currentRow() const {
    return m_row >= 0 && m_row < static_cast<int>(m_rows.size()) ? &m_rows[m_row] : nullptr;
}

QPoint ShelfCatalogView::currentCenter() const {
    return currentEntry() < 0 ? rect().center()
                              : tileRect(m_row, columnFor(m_row)).center().toPoint();
}

void ShelfCatalogView::select(int row, int column) {
    m_row = row;
    m_columns[row] = column;
    m_rememberedPaths.insert(m_rows[row].key, m_catalog.entries()[currentEntry()].path);
    updateTargets(true);
    emit selectionChanged();
}

bool ShelfCatalogView::moveRow(int delta) {
    for (int row = m_row + delta; row >= 0 && row < static_cast<int>(m_rows.size()); row += delta) {
        if (!m_rows[row].entries.empty()) {
            select(row, columnFor(row));
            return true;
        }
    }
    return false;
}

bool ShelfCatalogView::moveColumn(int delta) {
    if (currentEntry() < 0) {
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
    const auto it = std::find_if(m_rows.begin(), m_rows.end(),
                                 [](const ShelfCatalogRow& row) { return !row.entries.empty(); });
    const int first = it == m_rows.end() ? -1 : static_cast<int>(it - m_rows.begin());
    if (first < 0 || first == m_row) {
        return false;
    }
    select(first, columnFor(first));
    return true;
}

int ShelfCatalogView::rowHeight(int row) const {
    return HeaderHeight + RowGap +
           (m_rows[row].entries.empty() ? EmptyRowHeight : m_tileSize + CaptionHeight);
}

int ShelfCatalogView::rowTop(int row) const {
    int top = 0;
    for (int i = 0; i < row; ++i) {
        top += rowHeight(i);
    }
    return top;
}

void ShelfCatalogView::updateMetrics() {
    const int tileSize = std::clamp(static_cast<int>(height() * 0.44), 96, 240);
    if (tileSize != m_tileSize) {
        m_tileSize = tileSize;
        m_covers.clear();
    }
    m_spacing = std::max(14, m_tileSize / 8);
}

void ShelfCatalogView::updateTargets(bool animate) {
    m_animation->stop();

    const int rowCount = static_cast<int>(m_rows.size());
    const int contentHeight = rowTop(rowCount);
    qreal vertical = (contentHeight - height()) / 2.0;
    if (contentHeight > height()) {
        const qreal center =
            m_row < 0 ? 0 : rowTop(m_row) + rowHeight(m_row) / 2.0 - height() / 2.0;
        vertical = std::clamp<qreal>(center, 0, contentHeight - height());
    }
    m_vertical.from = m_vertical.value;
    m_vertical.to = vertical;

    const int step = m_tileSize + m_spacing;
    for (int i = 0; i < rowCount; ++i) {
        const int count = static_cast<int>(m_rows[i].entries.size());
        const qreal rowWidth = count * step - m_spacing + 2 * SideMargin;
        qreal target = (rowWidth - width()) / 2.0;
        if (rowWidth > width()) {
            const qreal center =
                SideMargin + columnFor(i) * step + m_tileSize / 2.0 - width() / 2.0;
            target = std::clamp<qreal>(center, 0, rowWidth - width());
        }
        m_scrolls[i].from = m_scrolls[i].value;
        m_scrolls[i].to = target;
    }

    if (animate && isVisible()) {
        m_animation->start();
    } else {
        applyAnimation(1.0);
    }
}

void ShelfCatalogView::applyAnimation(qreal progress) {
    const auto advance = [progress](RowScroll& scroll) {
        scroll.value = scroll.from + (scroll.to - scroll.from) * progress;
    };
    advance(m_vertical);
    for (RowScroll& scroll : m_scrolls) {
        advance(scroll);
    }
    update();
}

QRectF ShelfCatalogView::tileRect(int row, int column) const {
    const qreal x = SideMargin + column * (m_tileSize + m_spacing) - m_scrolls[row].value;
    const qreal y = rowTop(row) + HeaderHeight - m_vertical.value;
    return QRectF(x, y, m_tileSize, m_tileSize);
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
    p.drawRoundedRect(cover.rect(), pixels / 14.0, pixels / 14.0);
    p.end();
    cover.setDevicePixelRatio(ratio);
    m_covers.insert(entry, new QPixmap(cover));
    return cover;
}

void ShelfCatalogView::paintTile(QPainter& p, int row, int column, bool selected) {
    const ShelfCatalogEntry& game = m_catalog.entries()[m_rows[row].entries[column]];
    const QRectF base = tileRect(row, column);
    QRectF tile = base;
    if (selected) {
        const qreal grow = m_tileSize * (SelectedScale - 1.0) / 2.0;
        const qreal border = std::max(3.0, m_tileSize / 50.0);
        tile.adjust(-grow + border, -grow + border, grow - border, grow - border);
        QColor glow = m_accent;
        glow.setAlpha(m_focused ? 255 : 130);
        p.setPen(Qt::NoPen);
        p.setBrush(glow);
        const qreal radius = tile.width() / 14.0 + border;
        p.drawRoundedRect(tile.adjusted(-border, -border, border, border), radius, radius);
    }
    const QPixmap cover = coverFor(m_rows[row].entries[column]);
    p.drawPixmap(tile, cover, cover.rect());

    if (game.favorite) {
        QFont font = p.font();
        font.setPixelSize(std::max(14, m_tileSize / 7));
        p.setFont(font);
        p.setPen(QColor(255, 215, 0));
        p.drawText(tile.adjusted(0, 4, -8, 0), Qt::AlignTop | Qt::AlignRight, "★");
    }
    if (game.status != CompatibilityStatus::Unknown) {
        const qreal size = std::max(8.0, m_tileSize / 16.0);
        p.setPen(QPen(QColor(0, 0, 0, 160), 2));
        p.setBrush(ShelfCompatColor(game.status));
        p.drawEllipse(QRectF(tile.left() + size, tile.bottom() - 2 * size, size, size));
    }

    QFont caption = font();
    caption.setPixelSize(13);
    caption.setBold(selected);
    p.setFont(caption);
    p.setPen(selected ? m_text : m_subtext);
    const QRectF captionRect(base.left(), base.bottom() + 8, base.width(), CaptionHeight - 10);
    p.drawText(captionRect, Qt::AlignCenter,
               QFontMetrics(caption).elidedText(game.name, Qt::ElideRight,
                                                static_cast<int>(captionRect.width())));
}

void ShelfCatalogView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);

    for (int row = 0; row < static_cast<int>(m_rows.size()); ++row) {
        const qreal top = rowTop(row) - m_vertical.value;
        if (top > height() || top + rowHeight(row) < 0) {
            continue;
        }
        const ShelfCatalogRow& data = m_rows[row];
        const bool current = row == m_row;
        p.setOpacity(current ? 1.0 : 0.6);

        QFont title = font();
        title.setPixelSize(18);
        title.setBold(true);
        p.setFont(title);
        p.setPen(m_text);
        p.drawText(QRectF(0, top, width(), HeaderHeight - 8), Qt::AlignCenter,
                   QString("%1  (%2)").arg(data.title).arg(data.entries.size()));

        if (data.entries.empty()) {
            QFont hint = font();
            hint.setPixelSize(14);
            p.setFont(hint);
            p.setPen(m_subtext);
            p.drawText(QRectF(0, top + HeaderHeight - 8, width(), EmptyRowHeight), Qt::AlignCenter,
                       data.emptyText);
            continue;
        }

        const int selected = current ? columnFor(row) : -1;
        for (int column = 0; column < static_cast<int>(data.entries.size()); ++column) {
            const QRectF tile = tileRect(row, column);
            if (column != selected && tile.right() > 0 && tile.left() < width()) {
                paintTile(p, row, column, false);
            }
        }
        if (selected >= 0) {
            paintTile(p, row, selected, true);
        }
    }
}

void ShelfCatalogView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    updateMetrics();
    updateTargets(false);
}

bool ShelfCatalogView::selectAt(const QPoint& pos) {
    for (int row = 0; row < static_cast<int>(m_rows.size()); ++row) {
        for (int column = 0; column < static_cast<int>(m_rows[row].entries.size()); ++column) {
            if (tileRect(row, column).contains(pos)) {
                emit clicked();
                if (row != m_row || column != columnFor(row)) {
                    select(row, column);
                }
                return true;
            }
        }
    }
    return false;
}

void ShelfCatalogView::mousePressEvent(QMouseEvent* event) {
    m_pressedCover = event->button() == Qt::LeftButton && selectAt(event->pos());
}

void ShelfCatalogView::mouseDoubleClickEvent(QMouseEvent* event) {
    // The first click may have scrolled another cover under the cursor, so the selection made by
    // that click is the one to launch.
    if (event->button() == Qt::LeftButton && m_pressedCover) {
        emit activated();
    }
}

void ShelfCatalogView::contextMenuEvent(QContextMenuEvent* event) {
    if (selectAt(event->pos())) {
        emit contextRequested(event->globalPos());
    }
}

void ShelfCatalogView::wheelEvent(QWheelEvent* event) {
    const QPoint delta = event->angleDelta();
    const bool horizontal = std::abs(delta.x()) > std::abs(delta.y());
    m_wheelRemainder += horizontal ? delta.x() : delta.y();
    const int steps = m_wheelRemainder / WheelStep;
    m_wheelRemainder %= WheelStep;
    if (steps != 0) {
        emit clicked();
        if (horizontal || (event->modifiers() & Qt::ShiftModifier)) {
            moveColumn(-steps);
        } else {
            moveRow(steps > 0 ? -1 : 1);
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
