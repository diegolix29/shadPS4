// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
#include <functional>
#include <QAudioOutput>
#include <QContextMenuEvent>
#include <QCursor>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMediaPlayer>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QSlider>
#include <QSoundEffect>
#include <QStyle>
#include <QTime>
#include <QTimer>
#include <QUrl>
#include <QWheelEvent>

#include "common/config.h"
#include "common/path_util.h"
#include "compatibility_info.h"
#include "console_shelf.h"
#include "game_info.h"
#include "gui_context_menus.h"
#include "shelf_background.h"

namespace {

constexpr int AnimationMs = 220;
constexpr int ArtDelayMs = 140;
constexpr int PageStep = 6;
constexpr int IconResolution = 256;

QString ColorCss(const QColor& color) {
    return QString("rgba(%1,%2,%3,%4)")
        .arg(color.red())
        .arg(color.green())
        .arg(color.blue())
        .arg(color.alpha());
}

QColor WithAlpha(QColor color, int alpha) {
    color.setAlpha(alpha);
    return color;
}

QColor CompatColor(CompatibilityStatus status) {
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

} // namespace

ShelfTile::ShelfTile(int index, const QPixmap& icon, QWidget* parent)
    : QWidget(parent), m_index(index), m_icon(icon) {
    setAttribute(Qt::WA_TranslucentBackground);
    setCursor(Qt::PointingHandCursor);
}

void ShelfTile::setSelected(bool selected, bool rowFocused) {
    if (m_selected == selected && m_rowFocused == rowFocused) {
        return;
    }
    m_selected = selected;
    m_rowFocused = rowFocused;
    update();
}

void ShelfTile::setAccent(const QColor& accent) {
    m_accent = accent;
    update();
}

void ShelfTile::setFavorite(bool favorite) {
    m_favorite = favorite;
    update();
}

void ShelfTile::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);

    const qreal border = m_selected ? std::max(3.0, width() / 60.0) : 0.0;
    const QRectF outer = QRectF(rect()).adjusted(1, 1, -1, -1);
    const QRectF inner = outer.adjusted(border, border, -border, -border);
    const qreal radius = width() / 14.0;

    if (m_selected) {
        QColor glow = m_accent;
        glow.setAlpha(m_rowFocused ? 255 : 140);
        p.setPen(Qt::NoPen);
        p.setBrush(glow);
        p.drawRoundedRect(outer, radius + border, radius + border);
    }

    QPainterPath clip;
    clip.addRoundedRect(inner, radius, radius);
    p.setClipPath(clip);
    if (m_icon.isNull()) {
        p.fillRect(inner, QColor(40, 40, 50));
    } else {
        p.drawPixmap(inner, m_icon, m_icon.rect());
    }
    if (!m_selected) {
        p.fillRect(inner, QColor(0, 0, 0, 70));
    }
    p.setClipping(false);

    if (m_favorite) {
        const qreal size = std::max(14.0, width() / 7.0);
        QFont font = p.font();
        font.setPixelSize(static_cast<int>(size));
        p.setFont(font);
        p.setPen(QColor(255, 215, 0));
        p.drawText(inner.adjusted(0, 4, -6, 0), Qt::AlignTop | Qt::AlignRight, "★");
    }
}

void ShelfTile::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        if (m_selected) {
            emit activated(m_index);
        } else {
            emit clicked(m_index);
        }
    }
    QWidget::mousePressEvent(event);
}

void ShelfTile::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        emit activated(m_index);
    }
}

void ShelfTile::contextMenuEvent(QContextMenuEvent* event) {
    emit clicked(m_index);
    emit contextRequested(m_index, event->globalPos());
}

ConsoleShelf::ConsoleShelf(std::shared_ptr<GameInfoClass> gameInfo,
                           std::shared_ptr<CompatibilityInfoClass> compatInfo,
                           std::shared_ptr<IpcClient> ipcClient, QWidget* parent)
    : QWidget(parent), m_gameInfo(std::move(gameInfo)), m_compatInfo(std::move(compatInfo)),
      m_ipcClient(std::move(ipcClient)), m_artCache(8) {
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_StyledBackground, false);

    buildUi();
    reloadTheme();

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

    m_tileLayer = new QWidget(this);
    m_tileLayer->setAttribute(Qt::WA_TranslucentBackground);

    m_topBar = new QWidget(this);
    auto* top = new QHBoxLayout(m_topBar);
    top->setContentsMargins(24, 10, 24, 6);
    top->setSpacing(8);

    const std::vector<std::pair<ShelfSystemAction, QString>> systemEntries = {
        {ShelfSystemAction::Settings, tr("Settings")},
        {ShelfSystemAction::Themes, tr("Themes")},
        {ShelfSystemAction::Controllers, tr("Controllers")},
        {ShelfSystemAction::Keyboard, tr("Keyboard")},
        {ShelfSystemAction::Hotkeys, tr("Hotkeys")},
        {ShelfSystemAction::InstallPkg, tr("Install PKG")},
        {ShelfSystemAction::Refresh, tr("Refresh")},
        {ShelfSystemAction::Fullscreen, tr("Fullscreen")},
        {ShelfSystemAction::ClassicUi, tr("Classic View")},
        {ShelfSystemAction::StopGame, tr("Stop Game")},
        {ShelfSystemAction::RestartGame, tr("Restart Game")},
    };
    for (const auto& [action, text] : systemEntries) {
        QPushButton* button = makeButton(text, "shelfSystem", m_topBar);
        connect(button, &QPushButton::clicked, this, [this, action]() {
            setArea(Area::System);
            triggerSystem(action);
        });
        top->addWidget(button);
        m_systemItems.push_back({action, button});
    }
    top->addStretch(1);

    m_hueSlider = new QSlider(Qt::Horizontal, m_topBar);
    m_hueSlider->setRange(0, 359);
    m_hueSlider->setValue(Config::getShelfDefaultHue());
    m_hueSlider->setFixedWidth(140);
    m_hueSlider->setFocusPolicy(Qt::NoFocus);
    m_hueSlider->setCursor(Qt::PointingHandCursor);
    m_hueSlider->setToolTip(tr("Background color"));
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
        Config::setShelfDefaultHue(hue);
        m_theme = ShelfTheme::BuiltIn();
        m_background->setLayerColors(m_theme);
        applyThemeStyle();
        if (!m_hueSlider->isSliderDown()) {
            saveHue();
        }
    });
    connect(m_hueSlider, &QSlider::sliderReleased, this, saveHue);
    top->addWidget(m_hueSlider);

    m_running = new QLabel(m_topBar);
    m_running->setObjectName("shelfRunning");
    top->addWidget(m_running);
    m_controller = new QLabel(m_topBar);
    m_controller->setObjectName("shelfSubtext");
    top->addWidget(m_controller);
    m_clock = new QLabel(m_topBar);
    m_clock->setObjectName("shelfClock");
    top->addWidget(m_clock);

    m_title = new QLabel(this);
    m_title->setObjectName("shelfTitle");
    m_meta = new QLabel(this);
    m_meta->setObjectName("shelfSubtext");
    m_meta->setTextFormat(Qt::RichText);

    m_actionsBar = new QWidget(this);
    auto* actions = new QHBoxLayout(m_actionsBar);
    actions->setContentsMargins(0, 0, 0, 0);
    actions->setSpacing(12);
    const std::vector<std::pair<QString, std::function<void()>>> actionEntries = {
        {tr("Play"), [this]() { activateCurrent(); }},
        {tr("Game Settings"), [this]() { emit gameConfigRequested(m_selected); }},
        {tr("Patches && Cheats"), [this]() { emit cheatsRequested(m_selected); }},
        {tr("Mods"), [this]() { emit modsRequested(m_selected); }},
        {tr("More..."),
         [this]() {
             const QPushButton* more = m_actionButtons.value(4);
             openContextMenu(more ? more->mapToGlobal(QPoint(0, more->height())) : QCursor::pos());
         }},
    };
    for (int i = 0; i < static_cast<int>(actionEntries.size()); ++i) {
        QPushButton* button = makeButton(actionEntries[i].first, "shelfAction", m_actionsBar);
        const auto callback = actionEntries[i].second;
        connect(button, &QPushButton::clicked, this, [this, i, callback]() {
            if (!hasSelection()) {
                return;
            }
            m_actionIndex = i;
            setArea(Area::Actions);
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
    m_empty->setText(tr("Loading games..."));

    m_hints = new QLabel(this);
    m_hints->setObjectName("shelfHints");
    m_hints->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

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
        QPushButton#shelfSystem, QPushButton#shelfAction {
            color: %1; background: %3; border: 2px solid transparent; border-radius: 10px;
            padding: 7px 14px; font-size: 14px;
        }
        QPushButton#shelfAction { padding: 10px 22px; font-size: 16px; }
        QPushButton#shelfSystem:hover, QPushButton#shelfAction:hover { border-color: %5; }
        QPushButton#shelfSystem[shelfFocus="true"], QPushButton#shelfAction[shelfFocus="true"] {
            border-color: %4; background: %5;
        }
    )")
                      .arg(text, subtext, panel, accent, accentSoft));

    for (ShelfTile* tile : m_tiles) {
        tile->setAccent(m_theme.accent);
    }
}

void ConsoleShelf::reloadTheme() {
    m_theme = ShelfThemes::Current();
    m_background->setTheme(m_theme);
    applyThemeStyle();
    m_hueSlider->setVisible(m_theme.directory.isEmpty());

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

QPixmap ConsoleShelf::iconFor(int index) const {
    const GameInfo& game = m_gameInfo->m_games[index];
    QImage image = game.icon;
    if (image.isNull()) {
        QString path;
        Common::FS::PathToQString(path, game.icon_path);
        image.load(path);
    }
    if (image.isNull()) {
        return {};
    }
    return QPixmap::fromImage(image.scaled(
        IconResolution, IconResolution, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
}

void ConsoleShelf::rebuild() {
    for (ShelfTile* tile : m_tiles) {
        delete m_tileAnimations.take(tile);
        tile->deleteLater();
    }
    m_tiles.clear();
    m_tileAnimations.clear();
    m_artCache.clear();

    m_empty->setText(tr("No games found.\nAdd your game folders in Settings."));
    const QList<QString> favorites = m_compatInfo->LoadFavorites();
    const int count = static_cast<int>(m_gameInfo->m_games.size());
    m_tiles.reserve(count);
    for (int i = 0; i < count; ++i) {
        auto* tile = new ShelfTile(i, iconFor(i), m_tileLayer);
        tile->setAccent(m_theme.accent);
        tile->setFavorite(
            favorites.contains(QString::fromStdString(m_gameInfo->m_games[i].serial)));
        connect(tile, &ShelfTile::clicked, this, [this](int index) {
            setArea(Area::Games);
            select(index);
        });
        connect(tile, &ShelfTile::activated, this, [this](int index) {
            setArea(Area::Games);
            select(index, false);
            activateCurrent();
        });
        connect(tile, &ShelfTile::contextRequested, this,
                [this](int, const QPoint& pos) { openContextMenu(pos); });
        tile->show();
        m_tiles.push_back(tile);
    }

    m_selected = std::clamp(m_selected, 0, std::max(0, count - 1));
    if (count == 0 && m_area != Area::System) {
        m_area = Area::Games;
    }
    layoutShelf(false);
    updateInfo();
    updateFocusVisuals();
    scheduleArtUpdate();
}

bool ConsoleShelf::hasSelection() const {
    return m_selected >= 0 && m_selected < static_cast<int>(m_tiles.size());
}

void ConsoleShelf::layoutShelf(bool animate) {
    const int w = width();
    const int h = height();
    if (w <= 0 || h <= 0) {
        return;
    }

    m_background->setGeometry(rect());
    m_tileLayer->setGeometry(rect());

    const int topHeight = m_topBar->sizeHint().height();
    m_topBar->setGeometry(0, 0, w, topHeight);

    const int hintHeight = 40;
    m_hints->setGeometry(0, h - hintHeight, w, hintHeight);

    const int tileSize = std::clamp(static_cast<int>(h * 0.17), 72, 220);
    const int bigSize = static_cast<int>(tileSize * 1.45);
    const int spacing = std::max(12, tileSize / 7);
    const int anchorX = std::max(24, static_cast<int>(w * 0.07));
    const int rowCenter = topHeight + static_cast<int>(h * 0.15) + bigSize / 2;

    const int count = static_cast<int>(m_tiles.size());
    for (int i = 0; i < count; ++i) {
        ShelfTile* tile = m_tiles[i];
        QRect target;
        if (i == m_selected) {
            target = QRect(anchorX, rowCenter - bigSize / 2, bigSize, bigSize);
        } else if (i < m_selected) {
            const int x = anchorX - (m_selected - i) * (tileSize + spacing);
            target = QRect(x, rowCenter - tileSize / 2, tileSize, tileSize);
        } else {
            const int x = anchorX + bigSize + spacing + (i - m_selected - 1) * (tileSize + spacing);
            target = QRect(x, rowCenter - tileSize / 2, tileSize, tileSize);
        }

        const bool visibleNow = target.right() > -bigSize && target.left() < w + bigSize;
        const bool wasVisible = !tile->isHidden() && tile->geometry().right() > -bigSize &&
                                tile->geometry().left() < w + bigSize;

        QPropertyAnimation* anim = m_tileAnimations.value(tile);
        if (anim) {
            anim->stop();
        }
        if (!visibleNow && !wasVisible) {
            tile->setGeometry(target);
            tile->hide();
            continue;
        }
        tile->show();
        if (!animate || !wasVisible) {
            tile->setGeometry(target);
            continue;
        }
        if (!anim) {
            anim = new QPropertyAnimation(tile, "geometry", tile);
            anim->setDuration(AnimationMs);
            anim->setEasingCurve(QEasingCurve::OutCubic);
            m_tileAnimations.insert(tile, anim);
        }
        anim->setStartValue(tile->geometry());
        anim->setEndValue(target);
        anim->start();
    }

    const int infoTop = rowCenter + bigSize / 2 + 18;
    const int infoWidth = w - anchorX * 2;
    m_title->setGeometry(anchorX, infoTop, infoWidth, 44);
    m_meta->setGeometry(anchorX, infoTop + 46, infoWidth, 26);
    const int actionsTop = infoTop + 86;
    m_actionsBar->setGeometry(anchorX, actionsTop, w - anchorX, m_actionsBar->sizeHint().height());

    m_empty->setGeometry(0, topHeight, w, h - topHeight - hintHeight);

    const bool empty = count == 0;
    m_empty->setVisible(empty);
    m_title->setVisible(!empty);
    m_meta->setVisible(!empty);
    m_actionsBar->setVisible(!empty);

    m_background->lower();
    m_hints->raise();
    m_topBar->raise();
}

void ConsoleShelf::select(int index, bool animate) {
    const int count = static_cast<int>(m_tiles.size());
    if (count == 0) {
        return;
    }
    index = std::clamp(index, 0, count - 1);
    if (index == m_selected) {
        updateFocusVisuals();
        return;
    }
    m_selected = index;
    playSound(m_navSound);
    layoutShelf(animate);
    updateInfo();
    updateFocusVisuals();
    scheduleArtUpdate();
}

void ConsoleShelf::setArea(Area area) {
    if (area != Area::System && !hasSelection()) {
        area = Area::System;
    }
    if (m_area == area) {
        return;
    }
    m_area = area;
    updateFocusVisuals();
    updateHints();
}

QList<QPushButton*> ConsoleShelf::visibleSystemButtons() const {
    QList<QPushButton*> buttons;
    for (const SystemItem& item : m_systemItems) {
        if (!item.button->isHidden()) {
            buttons.push_back(item.button);
        }
    }
    return buttons;
}

void ConsoleShelf::updateFocusVisuals() {
    const auto setFocusProperty = [](QPushButton* button, bool focused) {
        if (button->property("shelfFocus").toBool() == focused) {
            return;
        }
        button->setProperty("shelfFocus", focused);
        button->style()->unpolish(button);
        button->style()->polish(button);
    };

    const QList<QPushButton*> system = visibleSystemButtons();
    m_systemIndex = std::clamp(m_systemIndex, 0, std::max(0, static_cast<int>(system.size()) - 1));
    for (const SystemItem& item : m_systemItems) {
        setFocusProperty(item.button,
                         m_area == Area::System && system.value(m_systemIndex) == item.button);
    }

    m_actionIndex =
        std::clamp(m_actionIndex, 0, std::max(0, static_cast<int>(m_actionButtons.size()) - 1));
    for (int i = 0; i < m_actionButtons.size(); ++i) {
        setFocusProperty(m_actionButtons[i], m_area == Area::Actions && i == m_actionIndex);
    }

    for (ShelfTile* tile : m_tiles) {
        tile->setSelected(tile->index() == m_selected, m_area == Area::Games);
    }
    updateHints();
}

void ConsoleShelf::updateInfo() {
    if (!hasSelection()) {
        m_title->clear();
        m_meta->clear();
        return;
    }
    const GameInfo& game = m_gameInfo->m_games[m_selected];
    m_title->setText(QString::fromStdString(game.name));

    QStringList parts;
    parts << QString::fromStdString(game.serial);
    if (game.version != "Unknown") {
        parts << tr("v%1").arg(QString::fromStdString(game.version));
    }
    if (game.region != "Unknown") {
        parts << QString::fromStdString(game.region);
    }
    if (!game.size.empty()) {
        parts << QString::fromStdString(game.size);
    }
    if (!game.play_time.empty() && game.play_time != "Unknown" && game.play_time != "0") {
        parts << tr("Played %1").arg(QString::fromStdString(game.play_time));
    }
    QString meta = parts.join("  ·  ").toHtmlEscaped();
    const CompatibilityStatus status = game.compatibility.status;
    if (status != CompatibilityStatus::Unknown) {
        meta += QString("  ·  <span style=\"color:%1;font-weight:600\">%2</span>")
                    .arg(CompatColor(status).name(),
                         m_compatInfo->GetCompatStatusString(status).toHtmlEscaped());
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
        hints << tr("%1 / Enter  Play").arg(accept) << tr("OPTIONS / Menu  Options")
              << tr("△ / F2  Game Settings") << tr("□ / F3  Patches") << tr("L1 R1  Page")
              << tr("SHARE / F1  Settings");
        break;
    case Area::Actions:
    case Area::System:
        hints << tr("%1 / Enter  Select").arg(accept) << tr("%1 / Esc  Back").arg(back);
        break;
    }
    m_hints->setText(hints.join("        "));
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
    m_runningStateKnown = true;
    m_gameRunning = running;
    m_running->setText(running ? (m_lastLaunchedName.isEmpty()
                                      ? tr("● Game running")
                                      : tr("● Running: %1").arg(m_lastLaunchedName))
                               : QString{});
    for (const SystemItem& item : m_systemItems) {
        if (item.action == ShelfSystemAction::StopGame ||
            item.action == ShelfSystemAction::RestartGame) {
            item.button->setVisible(running);
        }
    }
    if (isVisible()) {
        m_background->setAnimating(!running);
        running ? stopMusic() : startMusic();
    }
    updateFocusVisuals();
}

void ConsoleShelf::scheduleArtUpdate() {
    m_background->setSelection(m_selected);
    m_artTimer->start();
}

void ConsoleShelf::loadArt() {
    if (!hasSelection()) {
        m_background->setGameArt(QPixmap());
        return;
    }
    const GameInfo& game = m_gameInfo->m_games[m_selected];
    QString path;
    Common::FS::PathToQString(path, game.pic_path);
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
    if (!hasSelection()) {
        return;
    }
    playSound(m_acceptSound);
    m_lastLaunchedName = QString::fromStdString(m_gameInfo->m_games[m_selected].name);
    emit launchRequested(m_selected, {});
}

void ConsoleShelf::triggerSystem(ShelfSystemAction action) {
    playSound(m_acceptSound);
    emit systemActionRequested(action);
}

void ConsoleShelf::openContextMenu(const QPoint& globalPos) {
    if (!hasSelection() || m_contextMenuOpen) {
        return;
    }
    const int index = m_selected;
    const GameInfo& game = m_gameInfo->m_games[index];
    const bool favorite =
        m_compatInfo->LoadFavorites().contains(QString::fromStdString(game.serial));

    const auto runAction = [this, index](GameAction action) {
        GuiContextMenus menus;
        menus.ExecuteGameAction(
            action, index, m_gameInfo->m_games, m_compatInfo, m_ipcClient, nullptr,
            [this, index](QStringList args) { emit launchRequested(index, args); });
    };

    QMenu menu(this);
    menu.setStyleSheet(QString("QMenu { font-size: 15px; padding: 6px; }"
                               "QMenu::item { padding: 8px 28px; }"
                               "QMenu::item:selected { background: %1; }")
                           .arg(ColorCss(WithAlpha(m_theme.accent, 160))));
    menu.addAction(tr("Play"), this, [this]() { activateCurrent(); });
    menu.addAction(tr("Play with global config only"), this, [this, index, runAction]() {
        m_lastLaunchedName = QString::fromStdString(m_gameInfo->m_games[index].name);
        runAction(GameAction::LaunchGlobalConfig);
    });
    menu.addSeparator();
    menu.addAction(tr("Game Settings"), this, [this, index]() { emit gameConfigRequested(index); });
    menu.addAction(tr("Patches && Cheats"), this, [this, index]() { emit cheatsRequested(index); });
    menu.addAction(tr("Mods Manager"), this, [this, index]() { emit modsRequested(index); });
    menu.addAction(favorite ? tr("Remove from Favorites") : tr("Add to Favorites"), this,
                   [this, index, runAction, favorite]() {
                       runAction(GameAction::ToggleFavorite);
                       if (index < static_cast<int>(m_tiles.size())) {
                           m_tiles[index]->setFavorite(!favorite);
                       }
                   });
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

    m_contextMenuOpen = true;
    menu.exec(globalPos);
    m_contextMenuOpen = false;
    restoreFocus();
}

void ConsoleShelf::moveHorizontal(int delta) {
    switch (m_area) {
    case Area::Games:
        select(m_selected + delta);
        break;
    case Area::Actions: {
        const int next =
            std::clamp(m_actionIndex + delta, 0, static_cast<int>(m_actionButtons.size()) - 1);
        if (next != m_actionIndex) {
            m_actionIndex = next;
            playSound(m_navSound);
            updateFocusVisuals();
        }
        break;
    }
    case Area::System: {
        const int count = static_cast<int>(visibleSystemButtons().size());
        const int next = std::clamp(m_systemIndex + delta, 0, std::max(0, count - 1));
        if (next != m_systemIndex) {
            m_systemIndex = next;
            playSound(m_navSound);
            updateFocusVisuals();
        }
        break;
    }
    }
}

bool ConsoleShelf::handlePadButton(PadButton button) {
    if (m_contextMenuOpen) {
        return false;
    }

    switch (button) {
    case PadButton::Left:
        moveHorizontal(-1);
        return true;
    case PadButton::Right:
        moveHorizontal(1);
        return true;
    case PadButton::Up:
        if (m_area == Area::Actions) {
            setArea(Area::Games);
        } else if (m_area == Area::Games) {
            setArea(Area::System);
        }
        playSound(m_navSound);
        return true;
    case PadButton::Down:
        if (m_area == Area::System) {
            setArea(Area::Games);
        } else if (m_area == Area::Games) {
            setArea(Area::Actions);
        }
        playSound(m_navSound);
        return true;
    case PadButton::Accept:
        if (m_area == Area::Games) {
            activateCurrent();
        } else if (m_area == Area::Actions) {
            if (QPushButton* action = m_actionButtons.value(m_actionIndex)) {
                action->click();
            }
        } else if (QPushButton* system = visibleSystemButtons().value(m_systemIndex)) {
            system->click();
        }
        return true;
    case PadButton::Back:
        playSound(m_backSound);
        if (m_area != Area::Games) {
            setArea(Area::Games);
        }
        return true;
    case PadButton::Options:
        if (hasSelection()) {
            ShelfTile* tile = m_tiles[m_selected];
            openContextMenu(tile->mapToGlobal(QPoint(tile->width() / 2, tile->height() / 2)));
        }
        return true;
    case PadButton::Triangle:
        if (hasSelection()) {
            playSound(m_acceptSound);
            emit gameConfigRequested(m_selected);
        }
        return true;
    case PadButton::Square:
        if (hasSelection()) {
            playSound(m_acceptSound);
            emit cheatsRequested(m_selected);
        }
        return true;
    case PadButton::Select:
        triggerSystem(ShelfSystemAction::Settings);
        return true;
    case PadButton::L1:
        setArea(Area::Games);
        select(m_selected - PageStep);
        return true;
    case PadButton::R1:
        setArea(Area::Games);
        select(m_selected + PageStep);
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

    if (event->key() == Qt::Key_Home || event->key() == Qt::Key_End) {
        setArea(Area::Games);
        select(event->key() == Qt::Key_Home ? 0 : static_cast<int>(m_tiles.size()) - 1);
        return;
    }
    const auto it = keys.constFind(event->key());
    if (it != keys.constEnd() && handlePadButton(*it)) {
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void ConsoleShelf::wheelEvent(QWheelEvent* event) {
    const QPoint delta = event->angleDelta();
    const int step = (std::abs(delta.y()) >= std::abs(delta.x()) ? delta.y() : -delta.x());
    if (step == 0) {
        return;
    }
    setArea(Area::Games);
    select(m_selected + (step > 0 ? -1 : 1));
    event->accept();
}

bool ConsoleShelf::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize) {
        setGeometry(parentWidget()->rect());
    }
    return QWidget::eventFilter(watched, event);
}

void ConsoleShelf::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    layoutShelf(false);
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
    layoutShelf(false);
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
