// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
#include <utility>
#include <QAudioOutput>
#include <QDateTime>
#include <QDialog>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMediaPlayer>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QSoundEffect>
#include <QStyle>
#include <QTime>
#include <QTimer>
#include <QUrl>

#include "common/config.h"
#include "common/path_util.h"
#include "compatibility_info.h"
#include "console_shelf.h"
#include "game_info.h"
#include "gui_context_menus.h"
#include "shelf_background.h"
#include "shelf_common.h"
#include "shelf_dialog.h"
#include "shelf_panel.h"

namespace {

constexpr int ArtDelayMs = 140;
constexpr int SkipStep = 6;
constexpr int TileIconSize = 256;
constexpr int HintHeight = 40;
constexpr int HueSnapRange = 4;
constexpr int SearchFilter = 0;
constexpr int FirstLetterFilter = 1;
constexpr int SortFilter = FirstLetterFilter + ShelfLetterBar::CellCount;
constexpr auto SortKey = "ShelfCatalog/Sort";

QString ColorCss(const QColor& color) {
    return QString("rgba(%1,%2,%3,%4)")
        .arg(color.red())
        .arg(color.green())
        .arg(color.blue())
        .arg(color.alpha());
}

QPixmap TileIcon(const QString& name) {
    QPixmap icon =
        QPixmap(QString(":images/%1.png").arg(name))
            .scaled(TileIconSize, TileIconSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPainter p(&icon);
    p.setCompositionMode(QPainter::CompositionMode_SourceIn);
    p.fillRect(icon.rect(), Qt::white);
    return icon;
}

QColor WithAlpha(QColor color, int alpha) {
    color.setAlpha(alpha);
    return color;
}

QString FormatPlayTime(qint64 seconds) {
    const qint64 hours = seconds / 3600;
    const qint64 minutes = seconds % 3600 / 60;
    if (hours > 0) {
        return ConsoleShelf::tr("%1h %2m").arg(hours).arg(minutes);
    }
    return minutes > 0 ? ConsoleShelf::tr("%1m").arg(minutes)
                       : ConsoleShelf::tr("%1s").arg(seconds);
}

} // namespace

ConsoleShelf::ConsoleShelf(std::shared_ptr<GameInfoClass> gameInfo,
                           std::shared_ptr<CompatibilityInfoClass> compatInfo,
                           std::shared_ptr<IpcClient> ipcClient, QWidget* parent)
    : QWidget(parent), m_gameInfo(std::move(gameInfo)), m_compatInfo(std::move(compatInfo)),
      m_ipcClient(std::move(ipcClient)), m_artCache(8) {
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_StyledBackground, false);

    m_sort = static_cast<ShelfSort>(
        std::clamp(QSettings("shadPS4", "Emulator").value(QLatin1String(SortKey)).toInt(), 0,
                   static_cast<int>(ShelfSort::Count) - 1));

    buildUi();
    reloadTheme();
    refreshCatalog();

    if (parent) {
        parent->installEventFilter(this);
        setGeometry(parent->rect());
    }

    GamepadNavigator* navigator = GamepadNavigator::Instance();
    navigator->setHandler(this);
    connect(navigator, &GamepadNavigator::connectionChanged, this,
            &ConsoleShelf::updateControllerLabel);
    updateControllerLabel();
}

ConsoleShelf::~ConsoleShelf() {
    GamepadNavigator::Instance()->setHandler(nullptr);
}

QPushButton* ConsoleShelf::makeButton(const QString& text, const QString& objectName,
                                      QWidget* parent) {
    auto* button = new QPushButton(text, parent);
    button->setObjectName(objectName);
    button->setFocusPolicy(Qt::NoFocus);
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

void ConsoleShelf::buildUi() {
    m_background = new ShelfBackground(this);

    m_catalogView = new ShelfCatalogView(m_catalog, this);
    connect(m_catalogView, &ShelfCatalogView::selectionChanged, this,
            &ConsoleShelf::onSelectionChanged);
    connect(m_catalogView, &ShelfCatalogView::clicked, this, [this]() { setArea(Area::Games); });
    connect(m_catalogView, &ShelfCatalogView::activated, this, &ConsoleShelf::activateCurrent);
    connect(m_catalogView, &ShelfCatalogView::contextRequested, this,
            &ConsoleShelf::openContextMenu);

    m_filterBar = new QWidget(this);
    auto* filters = new QHBoxLayout(m_filterBar);
    filters->setContentsMargins(24, 0, 24, 0);
    filters->setSpacing(12);
    m_search = new QLineEdit(m_filterBar);
    m_search->setObjectName("shelfSearch");
    m_search->setPlaceholderText(tr("Search games"));
    m_search->setClearButtonEnabled(true);
    m_search->setFocusPolicy(Qt::ClickFocus);
    m_search->setFixedWidth(210);
    m_search->installEventFilter(this);
    connect(m_search, &QLineEdit::textChanged, this, &ConsoleShelf::refreshCatalog);
    filters->addWidget(m_search);
    m_letterBar = new ShelfLetterBar(m_filterBar);
    connect(m_letterBar, &ShelfLetterBar::cellClicked, this, [this](int index) {
        m_filterIndex = FirstLetterFilter + index;
        setArea(Area::Filters);
        updateFocusVisuals();
    });
    connect(m_letterBar, &ShelfLetterBar::lettersChanged, this, &ConsoleShelf::refreshCatalog);
    filters->addWidget(m_letterBar, 1);
    m_sortButton = makeButton({}, "shelfFilter", m_filterBar);
    connect(m_sortButton, &QPushButton::clicked, this, &ConsoleShelf::openSortMenu);
    filters->addWidget(m_sortButton);

    m_topBar = new QWidget(this);
    auto* top = new QHBoxLayout(m_topBar);
    top->setContentsMargins(24, 10, 24, 6);
    top->setSpacing(8);

    m_running = new QLabel(m_topBar);
    m_running->setObjectName("shelfRunning");
    top->addWidget(m_running);
    top->addStretch(1);

    m_hueSlider = new QSlider(Qt::Horizontal, m_topBar);
    m_hueSlider->setRange(0, 359);
    m_hueSlider->setValue(Config::getShelfDefaultHue());
    m_hueSlider->setFixedWidth(140);
    m_hueSlider->setFocusPolicy(Qt::NoFocus);
    m_hueSlider->setCursor(Qt::PointingHandCursor);
    m_hueSlider->setToolTip(tr("Theme color"));
    m_hueSlider->setStyleSheet(R"(
        QSlider::groove:horizontal {
            height: 8px; border-radius: 4px;
            background: qlineargradient(x1:0, y1:0, x2:1, y2:0,
                stop:0 #ff0000, stop:0.17 #ffff00, stop:0.33 #00ff00, stop:0.5 #00ffff,
                stop:0.67 #0000ff, stop:0.83 #ff00ff, stop:1 #ff0000);
        }
        QSlider::handle:horizontal {
            width: 14px; margin: -4px 0; border-radius: 7px;
            background: white; border: 2px solid rgba(0, 0, 0, 120);
        }
    )");
    const auto saveHue = []() {
        Config::saveMainWindow(Common::FS::GetUserPath(Common::FS::PathType::UserDir) /
                               "config.toml");
    };
    connect(m_hueSlider, &QSlider::valueChanged, this, [this, saveHue](int hue) {
        const bool nearNeutral = std::abs(hue - ShelfThemes::NeutralHue) <= HueSnapRange;
        Config::setShelfDefaultHue(nearNeutral ? ShelfThemes::NeutralHue : hue);
        m_theme = ShelfThemes::Current();
        m_background->setLayerColors(m_theme);
        applyThemeStyle();
        if (!m_hueSlider->isSliderDown()) {
            saveHue();
        }
    });
    connect(m_hueSlider, &QSlider::sliderReleased, this, saveHue);
    top->addWidget(m_hueSlider);

    m_controller = new QLabel(m_topBar);
    m_controller->setObjectName("shelfSubtext");
    top->addWidget(m_controller);
    m_clock = new QLabel(m_topBar);
    m_clock->setObjectName("shelfClock");
    top->addWidget(m_clock);

    m_systemTiles = {
        {ShelfSystemAction::Settings, tr("Settings"),
         tr("Graphics, audio, input, paths and everything else"), TileIcon("settings_icon")},
        {ShelfSystemAction::Themes, tr("Themes"), tr("Change how the shelf looks and sounds"),
         TileIcon("themes_icon")},
        {ShelfSystemAction::Controllers, tr("Controllers"), tr("Remap your controllers"),
         TileIcon("controller_icon")},
        {ShelfSystemAction::Keyboard, tr("Keyboard"), tr("Remap the keyboard and mouse"),
         TileIcon("keyboard_icon")},
        {ShelfSystemAction::Hotkeys, tr("Hotkeys"), tr("Shortcuts available while playing"),
         TileIcon("hotkeybutton")},
        {ShelfSystemAction::InstallPkg, tr("Install PKG"), tr("Add a game, update or DLC"),
         TileIcon("folder_icon")},
        {ShelfSystemAction::Refresh, tr("Refresh"), tr("Scan your game folders again"),
         TileIcon("refreshlist_icon")},
        {ShelfSystemAction::Fullscreen, tr("Fullscreen"),
         tr("Switch between window and fullscreen"), TileIcon("fullscreen_icon")},
        {ShelfSystemAction::ClassicUi, tr("Classic View"), tr("Go back to the list and grid views"),
         TileIcon("list_mode_icon")},
        {ShelfSystemAction::StopGame, tr("Stop Game"), tr("Close the running game"),
         TileIcon("stop_icon")},
        {ShelfSystemAction::RestartGame, tr("Restart Game"), tr("Start the running game again"),
         TileIcon("restart_game_icon")},
    };

    m_details = new QWidget(this);
    auto* details = new QVBoxLayout(m_details);
    details->setContentsMargins(0, 0, 0, 0);
    details->setSpacing(6);
    m_title = new QLabel(m_details);
    m_title->setObjectName("shelfTitle");
    m_title->setAlignment(Qt::AlignCenter);
    m_title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    details->addWidget(m_title);
    m_meta = new QLabel(m_details);
    m_meta->setObjectName("shelfSubtext");
    m_meta->setAlignment(Qt::AlignCenter);
    m_meta->setTextFormat(Qt::RichText);
    m_meta->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    details->addWidget(m_meta);
    details->addSpacing(8);

    auto* actions = new QHBoxLayout();
    actions->setSpacing(12);
    actions->addStretch(1);
    details->addLayout(actions);
    const std::vector<std::pair<QString, std::function<void()>>> actionEntries = {
        {tr("Play"), [this]() { activateCurrent(); }},
        {tr("Game Settings"), [this]() { emitForSelected(&ConsoleShelf::gameConfigRequested); }},
        {tr("Patches && Cheats"), [this]() { emitForSelected(&ConsoleShelf::cheatsRequested); }},
        {tr("Mods"), [this]() { emitForSelected(&ConsoleShelf::modsRequested); }},
        {tr("More..."), [this]() { openContextMenu(); }},
    };
    for (int i = 0; i < static_cast<int>(actionEntries.size()); ++i) {
        QPushButton* button = makeButton(actionEntries[i].first, "shelfAction", m_details);
        const auto callback = actionEntries[i].second;
        connect(button, &QPushButton::clicked, this, [this, i, callback]() {
            m_actionIndex = i;
            setArea(Area::Actions);
            updateFocusVisuals();
            callback();
        });
        actions->addWidget(button);
        m_actionButtons.push_back(button);
    }
    actions->addStretch(1);

    m_empty = new QLabel(this);
    m_empty->setObjectName("shelfTitle");
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setWordWrap(true);
    m_empty->setText(tr("No games match your search."));
    m_empty->setAttribute(Qt::WA_TransparentForMouseEvents);

    m_hints = new QLabel(this);
    m_hints->setObjectName("shelfHints");
    m_hints->setAlignment(Qt::AlignCenter);

    m_keyboard = new ShelfKeyboard(this);
    m_panel = new ShelfPanel(m_keyboard, this);
    connect(m_panel, &ShelfPanel::navigated, this, [this]() { playSound(m_navSound); });
    connect(m_panel, &ShelfPanel::closed, this, [this](bool saved) {
        playSound(saved ? m_acceptSound : m_backSound);
        layoutShelf();
        restoreFocus();
        if (const auto onClosed = std::exchange(m_onPanelClosed, {})) {
            onClosed(saved);
        }
    });

    m_artTimer = new QTimer(this);
    m_artTimer->setSingleShot(true);
    m_artTimer->setInterval(ArtDelayMs);
    connect(m_artTimer, &QTimer::timeout, this, &ConsoleShelf::loadArt);

    m_clockTimer = new QTimer(this);
    m_clockTimer->setInterval(5000);
    connect(m_clockTimer, &QTimer::timeout, this, &ConsoleShelf::updateClock);
    m_clockTimer->start();
    updateClock();

    m_runningTimer = new QTimer(this);
    m_runningTimer->setInterval(1000);
    connect(m_runningTimer, &QTimer::timeout, this, &ConsoleShelf::updateRunningState);
    m_runningTimer->start();

    m_musicOutput = new QAudioOutput(this);
    m_music = new QMediaPlayer(this);
    m_music->setAudioOutput(m_musicOutput);
    m_music->setLoops(QMediaPlayer::Infinite);

    m_navSound = new QSoundEffect(this);
    m_acceptSound = new QSoundEffect(this);
    m_backSound = new QSoundEffect(this);

    updateRunningState();
}

void ConsoleShelf::applyThemeStyle() {
    const QString text = ColorCss(m_theme.text);
    const QString subtext = ColorCss(m_theme.subtext);
    const QString panel = ColorCss(m_theme.panel);
    const QString accent = ColorCss(m_theme.accent);
    const QString accentSoft = ColorCss(WithAlpha(m_theme.accent, 110));

    setStyleSheet(QString(R"(
        QLabel { color: %1; background: transparent; }
        QLabel#shelfTitle { font-size: 30px; font-weight: 600; }
        QLabel#shelfSubtext { color: %2; font-size: 15px; }
        QLabel#shelfClock { font-size: 20px; font-weight: 600; padding-left: 14px; }
        QLabel#shelfRunning { color: %4; font-size: 15px; font-weight: 600; padding-right: 14px; }
        QLabel#shelfHints { color: %2; font-size: 14px; background: %3; padding: 0 24px; }
        QPushButton#shelfFilter, QPushButton#shelfAction {
            color: %1; background: %3; border: 2px solid transparent; border-radius: 10px;
            padding: 7px 14px; font-size: 14px;
        }
        QPushButton#shelfAction { padding: 10px 26px; font-size: 16px; border-radius: 21px; }
        QPushButton#shelfFilter:hover, QPushButton#shelfAction:hover { border-color: %5; }
        QPushButton#shelfFilter[shelfFocus="true"], QPushButton#shelfAction[shelfFocus="true"] {
            border-color: %4; background: %5;
        }
        QLineEdit#shelfSearch {
            color: %1; background: %3; border: 2px solid transparent; border-radius: 10px;
            padding: 5px 10px; font-size: 14px;
        }
        QLineEdit#shelfSearch:focus, QLineEdit#shelfSearch[shelfFocus="true"] { border-color: %4; }
    )")
                      .arg(text, subtext, panel, accent, accentSoft));

    m_catalogView->setTheme(m_theme);
    m_letterBar->setColors(m_theme.accent, m_theme.text, m_theme.panel);
    m_keyboard->setTheme(m_theme);
    m_panel->setTheme(m_theme);
    if (m_page) {
        m_page->setStyleSheet(ShelfDialogStyle(m_theme));
    }
}

void ConsoleShelf::reloadTheme() {
    m_theme = ShelfThemes::Current();
    m_background->setTheme(m_theme);
    applyThemeStyle();

    const auto loadSound = [](QSoundEffect* effect, const QString& path) {
        effect->setSource(path.isEmpty() ? QUrl() : QUrl::fromLocalFile(path));
        effect->setVolume(0.6f);
    };
    loadSound(m_navSound, m_theme.soundNavigate);
    loadSound(m_acceptSound, m_theme.soundAccept);
    loadSound(m_backSound, m_theme.soundBack);

    stopMusic();
    m_music->setSource(m_theme.music.isEmpty() ? QUrl() : QUrl::fromLocalFile(m_theme.music));
    m_musicOutput->setVolume(static_cast<float>(m_theme.musicVolume));
    if (isVisible()) {
        startMusic();
    }

    m_background->setGameArt(QPixmap());
    scheduleArtUpdate();
}

void ConsoleShelf::rebuild() {
    m_artCache.clear();
    m_catalogView->clearCovers();
    m_catalog.load(*m_gameInfo, *m_compatInfo);
    m_gamesLoaded = true;
    refreshCatalog();
}

void ConsoleShelf::refreshCatalog() {
    m_sortButton->setText(tr("Sort: %1").arg(ShelfCatalog::sortName(m_sort)));
    m_letterBar->setAvailable(m_catalog.letters());

    const QString search = m_search->text().trimmed();
    std::vector<ShelfCatalogRow> rows =
        m_catalog.rows(*m_compatInfo, search, m_letterBar->active(), m_sort);
    const bool noMatches = rows.empty() && !m_catalog.entries().empty();
    const bool filtering = !search.isEmpty() || !m_letterBar->active().isEmpty();

    m_refreshing = true;
    m_catalogView->setRows(std::move(rows),
                           noMatches ? std::vector<ShelfSystemTile>{} : visibleSystemTiles());
    if (filtering && m_catalogView->currentSystemTile()) {
        m_catalogView->selectFirstRow();
    }
    m_refreshing = false;

    if (noMatches) {
        m_area = Area::Filters;
    } else if (m_catalog.entries().empty()) {
        m_area = Area::Games;
    }
    layoutShelf();
    updateInfo();
    updateFocusVisuals();
    scheduleArtUpdate();
}

void ConsoleShelf::onSelectionChanged() {
    if (m_refreshing) {
        return;
    }
    playSound(m_navSound);
    updateInfo();
    scheduleArtUpdate();
}

const ShelfCatalogEntry* ConsoleShelf::selectedEntry() const {
    const int entry = m_catalogView->currentEntry();
    return entry < 0 ? nullptr : &m_catalog.entries()[entry];
}

int ConsoleShelf::selectedGameIndex() const {
    const ShelfCatalogEntry* entry = selectedEntry();
    if (!entry) {
        return -1;
    }
    const auto& games = m_gameInfo->m_games;
    const auto path = Common::FS::PathFromQString(entry->path);
    const auto it = std::find_if(games.begin(), games.end(),
                                 [&path](const GameInfo& game) { return game.path == path; });
    return it == games.end() ? -1 : static_cast<int>(it - games.begin());
}

void ConsoleShelf::emitForSelected(void (ConsoleShelf::*signal)(int)) {
    if (const int index = selectedGameIndex(); index >= 0) {
        emit(this->*signal)(index);
    }
}

void ConsoleShelf::openPanel(const QString& title, QWidget* source,
                             std::function<void(bool)> onClosed) {
    m_onPanelClosed = std::move(onClosed);
    m_panel->open(title, source);
    layoutShelf();
    restoreFocus();
}

void ConsoleShelf::execPage(const QString& title, QDialog& dialog) {
    PrepareShelfDialog(dialog, title, m_theme, QRect(mapToGlobal(QPoint(0, 0)), size()));
    m_page = &dialog;
    layoutShelf();
    dialog.exec();
    m_page.clear();
    layoutShelf();
}

void ConsoleShelf::layoutShelf() {
    const int w = width();
    const int h = height();
    if (w <= 0 || h <= 0) {
        return;
    }

    m_background->setGeometry(rect());
    const int topHeight = m_topBar->sizeHint().height();
    m_topBar->setGeometry(0, 0, w, topHeight);
    m_hints->setGeometry(0, h - HintHeight, w, HintHeight);
    updateHints();

    const int filterHeight = m_filterBar->sizeHint().height();
    m_filterBar->setGeometry(0, topHeight + 2, w, filterHeight);

    const int margin = std::max(24, w / 28);
    const int detailsHeight = m_details->sizeHint().height();
    const int detailsTop = h - HintHeight - detailsHeight - 24;
    m_details->setGeometry(margin, detailsTop, w - 2 * margin, detailsHeight);

    const int viewTop = topHeight + filterHeight + 12;
    const QRect viewRect(0, viewTop, w, std::max(0, detailsTop - 4 - viewTop));
    m_catalogView->setGeometry(viewRect);
    m_empty->setGeometry(viewRect);

    const bool home = m_panel->isHidden() && !m_page;
    const bool selected = m_catalogView->hasSelection();
    m_topBar->setVisible(home);
    m_hints->setVisible(home);
    m_catalogView->setVisible(home);
    m_empty->setVisible(home && !selected);
    m_details->setVisible(home && selected);
    m_filterBar->setVisible(home && !m_catalog.entries().empty());

    m_panel->setGeometry(rect());
    m_keyboard->setGeometry(rect());

    m_background->lower();
    m_hints->raise();
    m_topBar->raise();
    m_panel->raise();
    m_keyboard->raise();
}

void ConsoleShelf::setArea(Area area) {
    if (area == Area::Filters && m_catalog.entries().empty()) {
        area = Area::Games;
    } else if (area != Area::Filters && !m_catalogView->hasSelection()) {
        area = Area::Filters;
    }
    if (area != Area::Filters && m_search->hasFocus()) {
        setFocus(Qt::OtherFocusReason);
    }
    if (m_area == area) {
        return;
    }
    m_area = area;
    updateFocusVisuals();
}

std::vector<ShelfSystemTile> ConsoleShelf::visibleSystemTiles() const {
    std::vector<ShelfSystemTile> tiles;
    std::copy_if(m_systemTiles.begin(), m_systemTiles.end(), std::back_inserter(tiles),
                 [this](const ShelfSystemTile& tile) {
                     return m_gameRunning || (tile.action != ShelfSystemAction::StopGame &&
                                              tile.action != ShelfSystemAction::RestartGame);
                 });
    return tiles;
}

int ConsoleShelf::actionCount() const {
    return m_catalogView->currentSystemTile() ? 1 : static_cast<int>(m_actionButtons.size());
}

void ConsoleShelf::updateFocusVisuals() {
    const auto setFocusProperty = [](QWidget* button, bool focused) {
        if (button->property("shelfFocus").toBool() == focused) {
            return;
        }
        button->setProperty("shelfFocus", focused);
        button->style()->unpolish(button);
        button->style()->polish(button);
    };

    m_actionIndex = std::clamp(m_actionIndex, 0, actionCount() - 1);
    for (int i = 0; i < m_actionButtons.size(); ++i) {
        setFocusProperty(m_actionButtons[i], m_area == Area::Actions && i == m_actionIndex);
    }

    const bool filtering = m_area == Area::Filters;
    setFocusProperty(m_search, filtering && m_filterIndex == SearchFilter);
    setFocusProperty(m_sortButton, filtering && m_filterIndex == SortFilter);
    m_letterBar->setFocusIndex(filtering ? m_filterIndex - FirstLetterFilter : -1);
    m_catalogView->setFocused(m_area == Area::Games);
    updateHints();
}

void ConsoleShelf::updateInfo() {
    updateHints();
    const ShelfSystemTile* system = m_catalogView->currentSystemTile();
    for (int i = 0; i < m_actionButtons.size(); ++i) {
        m_actionButtons[i]->setVisible(i < actionCount());
    }
    m_actionButtons.front()->setText(system ? tr("Open") : tr("Play"));
    if (system) {
        m_title->setText(system->name);
        m_meta->setText((!m_gamesLoaded ? tr("Loading games...")
                         : m_catalog.entries().empty()
                             ? tr("No games found. Add your game folders in Settings.")
                             : system->description)
                            .toHtmlEscaped());
        return;
    }
    const ShelfCatalogEntry* entry = selectedEntry();
    if (!entry) {
        m_title->clear();
        m_meta->clear();
        return;
    }
    m_title->setText(entry->name);

    QStringList parts{entry->serial};
    if (!entry->version.isEmpty()) {
        parts << tr("v%1").arg(entry->version);
    }
    if (!entry->region.isEmpty()) {
        parts << entry->region;
    }
    if (!entry->size.isEmpty()) {
        parts << entry->size;
    }
    if (entry->playSeconds > 0) {
        parts << tr("Played %1").arg(FormatPlayTime(entry->playSeconds));
    }
    if (entry->lastPlayed > 0) {
        const QDate date = QDateTime::fromSecsSinceEpoch(entry->lastPlayed).date();
        parts << tr("Last played %1").arg(QLocale().toString(date, QLocale::ShortFormat));
    }
    QString meta = parts.join("  ·  ").toHtmlEscaped();
    if (entry->status != CompatibilityStatus::Unknown) {
        meta += QString("  ·  <span style=\"color:%1;font-weight:600\">%2</span>")
                    .arg(ShelfCompatColor(entry->status).name(),
                         m_compatInfo->GetCompatStatusString(entry->status).toHtmlEscaped());
    }
    m_meta->setText(meta);
}

void ConsoleShelf::updateHints() {
    const bool swap = Config::getXCircleButtonSwap();
    const QString accept = swap ? "○" : "✕";
    const QString back = swap ? "✕" : "○";

    QStringList hints;
    switch (m_area) {
    case Area::Games:
        if (m_catalogView->currentSystemTile()) {
            hints << tr("%1 / Enter  Open").arg(accept) << tr("L1 R1 / PgUp PgDn  Category")
                  << tr("%1 / Esc  Back to Games").arg(back);
            break;
        }
        hints << tr("%1 / Enter  Play").arg(accept) << tr("OPTIONS / Menu  Options")
              << tr("△ / F2  Game Settings") << tr("□ / F3  Patches") << tr("L1 R1  Category")
              << tr("L2 R2  Skip") << tr("SHARE / F1  Settings");
        break;
    case Area::Filters:
    case Area::Actions:
        hints << tr("%1 / Enter  Select").arg(accept) << tr("%1 / Esc  Back").arg(back);
        break;
    }
    m_hints->setText(hints.join("        "));
    if (m_hints->sizeHint().width() > width()) {
        m_hints->setText(hints.join("   "));
    }
}

void ConsoleShelf::updateClock() {
    m_clock->setText(QLocale().toString(QTime::currentTime(), QLocale::ShortFormat));
}

void ConsoleShelf::updateControllerLabel() {
    GamepadNavigator* navigator = GamepadNavigator::Instance();
    m_controller->setText(navigator->isConnected()
                              ? QString("\U0001F3AE %1").arg(navigator->controllerName())
                              : tr("No controller"));
}

void ConsoleShelf::updateRunningState() {
    const bool running = Config::getGameRunning();
    if (running == m_gameRunning && m_runningStateKnown) {
        return;
    }
    const bool changed = m_runningStateKnown;
    m_runningStateKnown = true;
    m_gameRunning = running;
    if (changed) {
        m_catalog.loadPlayRecords();
        refreshCatalog();
    }
    m_running->setText(running ? (m_lastLaunchedName.isEmpty()
                                      ? tr("● Game running")
                                      : tr("● Running: %1").arg(m_lastLaunchedName))
                               : QString{});
    if (isVisible()) {
        m_background->setAnimating(!running);
        running ? stopMusic() : startMusic();
    }
}

void ConsoleShelf::scheduleArtUpdate() {
    m_background->setSelection(std::max(0, m_catalogView->currentEntry()));
    m_artTimer->start();
}

void ConsoleShelf::loadArt() {
    const ShelfCatalogEntry* entry = selectedEntry();
    if (!entry) {
        m_background->setGameArt(QPixmap());
        return;
    }
    const QString path = entry->picPath;
    if (QPixmap* cached = m_artCache.object(path)) {
        m_background->setGameArt(*cached);
        return;
    }
    QPixmap art(path);
    if (art.isNull()) {
        m_background->setGameArt(QPixmap());
        return;
    }
    m_artCache.insert(path, new QPixmap(art));
    m_background->setGameArt(art);
}

void ConsoleShelf::playSound(QSoundEffect* effect) {
    if (effect && effect->source().isValid() && isVisible()) {
        effect->play();
    }
}

void ConsoleShelf::startMusic() {
    if (m_music->source().isValid() && !m_gameRunning) {
        m_music->play();
    }
}

void ConsoleShelf::stopMusic() {
    m_music->pause();
}

void ConsoleShelf::activateCurrent() {
    if (const ShelfSystemTile* system = m_catalogView->currentSystemTile()) {
        triggerSystem(system->action);
        return;
    }
    const int index = selectedGameIndex();
    if (index < 0) {
        return;
    }
    playSound(m_acceptSound);
    m_lastLaunchedName = selectedEntry()->name;
    emit launchRequested(index, {});
}

void ConsoleShelf::triggerSystem(ShelfSystemAction action) {
    playSound(m_acceptSound);
    emit systemActionRequested(action);
}

void ConsoleShelf::openContextMenu() {
    const int index = selectedGameIndex();
    if (index < 0 || m_contextMenuOpen) {
        return;
    }
    const ShelfCatalogEntry entry = *selectedEntry();

    const auto runAction = [this, index](GameAction action) {
        GuiContextMenus menus;
        menus.ExecuteGameAction(
            action, index, m_gameInfo->m_games, m_compatInfo, m_ipcClient, nullptr,
            [this, index](QStringList args) { emit launchRequested(index, args); });
    };

    QMenu menu(this);
    menu.addAction(tr("Play"), this, [this]() { activateCurrent(); });
    menu.addAction(tr("Play with global config only"), this, [this, entry, runAction]() {
        m_lastLaunchedName = entry.name;
        runAction(GameAction::LaunchGlobalConfig);
    });
    menu.addSeparator();
    menu.addAction(tr("Game Settings"), this, [this, index]() { emit gameConfigRequested(index); });
    menu.addAction(tr("Patches && Cheats"), this, [this, index]() { emit cheatsRequested(index); });
    menu.addAction(tr("Mods Manager"), this, [this, index]() { emit modsRequested(index); });
    menu.addSeparator();
    menu.addAction(entry.favorite ? tr("Remove from Favorites") : tr("Add to Favorites"), this,
                   [this, entry, runAction]() {
                       runAction(GameAction::ToggleFavorite);
                       m_catalog.setFavorite(entry.serial, !entry.favorite);
                       refreshCatalog();
                   });
    addCollectionActions(menu, entry);
    menu.addSeparator();

    QMenu* folders = menu.addMenu(tr("Open Folder"));
    folders->addAction(tr("Game Folder"), this,
                       [runAction]() { runAction(GameAction::OpenGameFolder); });
    folders->addAction(tr("Update Folder"), this,
                       [runAction]() { runAction(GameAction::OpenUpdateFolder); });
    folders->addAction(tr("Mods Folder"), this,
                       [runAction]() { runAction(GameAction::OpenModsFolder); });

    QMenu* copy = menu.addMenu(tr("Copy Info"));
    copy->addAction(tr("Name"), this, [runAction]() { runAction(GameAction::CopyName); });
    copy->addAction(tr("Serial"), this, [runAction]() { runAction(GameAction::CopySerial); });
    copy->addAction(tr("All"), this, [runAction]() { runAction(GameAction::CopyAll); });

    menu.addSeparator();
    menu.addAction(tr("Delete Shader Cache"), this,
                   [this, index]() { emit deleteShaderCacheRequested(index); });
    menu.addAction(tr("More options in Classic View"), this,
                   [this]() { triggerSystem(ShelfSystemAction::ClassicUi); });

    execMenu(menu);
}

void ConsoleShelf::addCollectionActions(QMenu& menu, const ShelfCatalogEntry& entry) {
    const QString serial = entry.serial;
    QMenu* collections = menu.addMenu(tr("Collections"));
    for (const QString& name : m_catalog.collections()) {
        const bool included = m_catalog.inCollection(name, serial);
        QAction* action = collections->addAction(
            QString(name).replace("&", "&&"), this, [this, name, serial, included]() {
                m_catalog.setInCollection(name, serial, !included);
                refreshCatalog();
            });
        action->setCheckable(true);
        action->setChecked(included);
    }
    collections->addSeparator();
    collections->addAction(tr("New Collection..."), this, [this, serial]() {
        m_keyboard->open(tr("Collection name"), {}, QLineEdit::Normal,
                         [this, serial](const QString& text) {
                             if (const QString name = text.trimmed(); !name.isEmpty()) {
                                 m_catalog.setInCollection(name, serial, true);
                                 refreshCatalog();
                             }
                         });
    });

    const ShelfCatalogRow* row = m_catalogView->currentRow();
    if (!row || row->collection.isEmpty()) {
        return;
    }
    const QString current = row->collection;
    collections->addSeparator();
    collections->addAction(tr("Rename This Collection..."), this, [this, current]() {
        m_keyboard->open(tr("Collection name"), current, QLineEdit::Normal,
                         [this, current](const QString& text) {
                             m_catalog.renameCollection(current, text.trimmed());
                             refreshCatalog();
                         });
    });
    collections->addAction(tr("Delete This Collection"), this, [this, current]() {
        m_catalog.removeCollection(current);
        refreshCatalog();
    });
}

void ConsoleShelf::execMenu(QMenu& menu) {
    m_contextMenuOpen = true;
    ExecShelfMenu(menu, m_theme, mapToGlobal(rect().center()));
    m_contextMenuOpen = false;
    restoreFocus();
}

void ConsoleShelf::openSortMenu() {
    m_filterIndex = SortFilter;
    setArea(Area::Filters);
    updateFocusVisuals();

    QMenu menu(this);
    for (int i = 0; i < static_cast<int>(ShelfSort::Count); ++i) {
        const auto sort = static_cast<ShelfSort>(i);
        QAction* action = menu.addAction(ShelfCatalog::sortName(sort), this, [this, sort]() {
            m_sort = sort;
            QSettings("shadPS4", "Emulator")
                .setValue(QLatin1String(SortKey), static_cast<int>(sort));
            refreshCatalog();
        });
        action->setCheckable(true);
        action->setChecked(sort == m_sort);
    }
    execMenu(menu);
}

bool ConsoleShelf::isFilterEnabled(int index) const {
    return index == SearchFilter || index == SortFilter ||
           m_letterBar->isCellEnabled(index - FirstLetterFilter);
}

void ConsoleShelf::activateFilter() {
    if (m_filterIndex == SearchFilter) {
        m_keyboard->open(tr("Search games"), m_search->text(), QLineEdit::Normal,
                         [this](const QString& text) { m_search->setText(text); });
    } else if (m_filterIndex == SortFilter) {
        openSortMenu();
    } else {
        playSound(m_acceptSound);
        m_letterBar->toggle(m_filterIndex - FirstLetterFilter);
    }
}

void ConsoleShelf::moveHorizontal(int delta) {
    switch (m_area) {
    case Area::Games:
        m_catalogView->moveColumn(delta);
        break;
    case Area::Filters: {
        int next = m_filterIndex + delta;
        while (next > SearchFilter && next < SortFilter && !isFilterEnabled(next)) {
            next += delta;
        }
        if (next >= SearchFilter && next <= SortFilter) {
            m_filterIndex = next;
            playSound(m_navSound);
            updateFocusVisuals();
        }
        break;
    }
    case Area::Actions: {
        const int next = std::clamp(m_actionIndex + delta, 0, actionCount() - 1);
        if (next != m_actionIndex) {
            m_actionIndex = next;
            playSound(m_navSound);
            updateFocusVisuals();
        }
        break;
    }
    }
}

void ConsoleShelf::moveVertical(int delta) {
    const Area previous = m_area;
    setArea(static_cast<Area>(std::clamp(static_cast<int>(m_area) + delta,
                                         static_cast<int>(Area::Filters),
                                         static_cast<int>(Area::Actions))));
    if (m_area != previous) {
        playSound(m_navSound);
    }
}

bool ConsoleShelf::handlePadButton(PadButton button) {
    if (m_contextMenuOpen) {
        return false;
    }
    if (m_keyboard->isVisible()) {
        m_keyboard->handlePadButton(button);
        return true;
    }
    if (m_panel->isVisible()) {
        m_panel->handlePadButton(button);
        return true;
    }

    switch (button) {
    case PadButton::Left:
        moveHorizontal(-1);
        return true;
    case PadButton::Right:
        moveHorizontal(1);
        return true;
    case PadButton::Up:
        moveVertical(-1);
        return true;
    case PadButton::Down:
        moveVertical(1);
        return true;
    case PadButton::Accept:
        if (m_area == Area::Games) {
            activateCurrent();
        } else if (m_area == Area::Actions) {
            if (QPushButton* action = m_actionButtons.value(m_actionIndex)) {
                action->click();
            }
        } else {
            activateFilter();
        }
        return true;
    case PadButton::Back:
        playSound(m_backSound);
        if (m_area != Area::Games) {
            setArea(Area::Games);
        } else {
            m_catalogView->selectFirstRow();
        }
        return true;
    case PadButton::Options:
        openContextMenu();
        return true;
    case PadButton::Triangle:
        playSound(m_acceptSound);
        emitForSelected(&ConsoleShelf::gameConfigRequested);
        return true;
    case PadButton::Square:
        playSound(m_acceptSound);
        emitForSelected(&ConsoleShelf::cheatsRequested);
        return true;
    case PadButton::Select:
        triggerSystem(ShelfSystemAction::Settings);
        return true;
    case PadButton::L1:
    case PadButton::R1:
        setArea(Area::Games);
        m_catalogView->moveRow(button == PadButton::L1 ? -1 : 1);
        return true;
    case PadButton::L2:
    case PadButton::R2:
        setArea(Area::Games);
        m_catalogView->moveColumn(button == PadButton::L2 ? -SkipStep : SkipStep);
        return true;
    default:
        return false;
    }
}

void ConsoleShelf::keyPressEvent(QKeyEvent* event) {
    static const QHash<int, PadButton> keys = {
        {Qt::Key_Left, PadButton::Left},      {Qt::Key_Right, PadButton::Right},
        {Qt::Key_Up, PadButton::Up},          {Qt::Key_Down, PadButton::Down},
        {Qt::Key_Return, PadButton::Accept},  {Qt::Key_Enter, PadButton::Accept},
        {Qt::Key_Space, PadButton::Accept},   {Qt::Key_Escape, PadButton::Back},
        {Qt::Key_Backspace, PadButton::Back}, {Qt::Key_Menu, PadButton::Options},
        {Qt::Key_F2, PadButton::Triangle},    {Qt::Key_F3, PadButton::Square},
        {Qt::Key_F1, PadButton::Select},      {Qt::Key_PageUp, PadButton::L1},
        {Qt::Key_PageDown, PadButton::R1},
    };

    if (m_keyboard->isVisible()) {
        m_keyboard->handleKey(event);
        return;
    }
    const auto it = keys.constFind(event->key());
    if (m_panel->isVisible()) {
        if (it != keys.constEnd()) {
            m_panel->handlePadButton(*it);
        }
        return;
    }
    if (event->key() == Qt::Key_Home || event->key() == Qt::Key_End) {
        setArea(Area::Games);
        if (const ShelfCatalogRow* row = m_catalogView->currentRow()) {
            const int columns = static_cast<int>(row->entries.size());
            m_catalogView->moveColumn(event->key() == Qt::Key_Home ? -columns : columns);
        }
        return;
    }
    if (it != keys.constEnd() && *it == PadButton::Accept && m_area == Area::Filters &&
        m_filterIndex == SearchFilter) {
        m_search->setFocus(Qt::OtherFocusReason);
        return;
    }
    if (it != keys.constEnd() && handlePadButton(*it)) {
        event->accept();
        return;
    }
    const QString text = event->text();
    const bool typing = !text.isEmpty() && text[0].isPrint() &&
                        !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier));
    if (typing && !m_catalog.entries().empty()) {
        m_search->setFocus(Qt::OtherFocusReason);
        m_search->insert(text);
        return;
    }
    QWidget::keyPressEvent(event);
}

bool ConsoleShelf::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize) {
        setGeometry(parentWidget()->rect());
    }
    if (watched == m_search && event->type() == QEvent::FocusIn) {
        m_filterIndex = SearchFilter;
        setArea(Area::Filters);
        updateFocusVisuals();
    }
    if (watched == m_search && event->type() == QEvent::KeyPress) {
        switch (static_cast<QKeyEvent*>(event)->key()) {
        case Qt::Key_Escape:
            m_search->clear();
            [[fallthrough]];
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Down:
            setFocus(Qt::OtherFocusReason);
            setArea(Area::Games);
            return true;
        default:
            break;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ConsoleShelf::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    layoutShelf();
}

void ConsoleShelf::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    m_background->setAnimating(!m_gameRunning);
    startMusic();
    updateRunningState();
}

void ConsoleShelf::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    m_background->setAnimating(false);
    stopMusic();
}

void ConsoleShelf::showShelf() {
    if (parentWidget()) {
        setGeometry(parentWidget()->rect());
    }
    show();
    raise();
    if (m_catalog.entries().empty()) {
        layoutShelf();
    } else {
        rebuild();
    }
    restoreFocus();
}

void ConsoleShelf::hideShelf() {
    hide();
}

void ConsoleShelf::restoreFocus() {
    if (!isVisible()) {
        return;
    }
    activateWindow();
    setFocus(Qt::OtherFocusReason);
}
