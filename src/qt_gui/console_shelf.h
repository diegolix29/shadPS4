// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>
#include <vector>
#include <QCache>
#include <QHash>
#include <QPixmap>
#include <QPointer>
#include <QWidget>

#include "gamepad_navigator.h"
#include "shelf_theme.h"

class CompatibilityInfoClass;
class GameInfoClass;
class IpcClient;
class QAudioOutput;
class QHBoxLayout;
class QLabel;
class QMediaPlayer;
class QPropertyAnimation;
class QPushButton;
class QSlider;
class QSoundEffect;
class QTimer;
class ShelfBackground;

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

class ShelfTile : public QWidget {
    Q_OBJECT

public:
    ShelfTile(int index, const QPixmap& icon, QWidget* parent);

    int index() const {
        return m_index;
    }
    void setSelected(bool selected, bool rowFocused);
    void setAccent(const QColor& accent);
    void setFavorite(bool favorite);

signals:
    void clicked(int index);
    void activated(int index);
    void contextRequested(int index, const QPoint& globalPos);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    int m_index;
    QPixmap m_icon;
    QColor m_accent;
    bool m_selected = false;
    bool m_rowFocused = false;
    bool m_favorite = false;
};

class ConsoleShelf : public QWidget, public PadInputHandler {
    Q_OBJECT

public:
    ConsoleShelf(std::shared_ptr<GameInfoClass> gameInfo,
                 std::shared_ptr<CompatibilityInfoClass> compatInfo,
                 std::shared_ptr<IpcClient> ipcClient, QWidget* parent);
    ~ConsoleShelf() override;

    void rebuild();
    void reloadTheme();
    void showShelf();
    void hideShelf();
    void restoreFocus();

    QWidget* padWidget() override {
        return this;
    }
    bool handlePadButton(PadButton button) override;

signals:
    void launchRequested(int index, const QStringList& args);
    void gameConfigRequested(int index);
    void cheatsRequested(int index);
    void modsRequested(int index);
    void deleteShaderCacheRequested(int index);
    void systemActionRequested(ShelfSystemAction action);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    enum class Area { System, Games, Actions };

    struct SystemItem {
        ShelfSystemAction action;
        QPushButton* button;
    };

    void buildUi();
    void applyThemeStyle();
    void layoutShelf(bool animate);
    void select(int index, bool animate = true);
    void setArea(Area area);
    void moveHorizontal(int delta);
    void updateInfo();
    void updateFocusVisuals();
    void updateHints();
    void updateRunningState();
    void updateClock();
    void updateControllerLabel();
    void scheduleArtUpdate();
    void loadArt();
    void openContextMenu(const QPoint& globalPos);
    void activateCurrent();
    void triggerSystem(ShelfSystemAction action);
    void playSound(QSoundEffect* effect);
    void startMusic();
    void stopMusic();
    bool hasSelection() const;
    QList<QPushButton*> visibleSystemButtons() const;
    QPixmap iconFor(int index) const;
    QPushButton* makeButton(const QString& text, const QString& objectName, QWidget* parent);

    std::shared_ptr<GameInfoClass> m_gameInfo;
    std::shared_ptr<CompatibilityInfoClass> m_compatInfo;
    std::shared_ptr<IpcClient> m_ipcClient;

    ShelfTheme m_theme;
    ShelfBackground* m_background = nullptr;
    QWidget* m_topBar = nullptr;
    QWidget* m_tileLayer = nullptr;
    QLabel* m_clock = nullptr;
    QLabel* m_controller = nullptr;
    QLabel* m_running = nullptr;
    QSlider* m_hueSlider = nullptr;
    QLabel* m_title = nullptr;
    QLabel* m_meta = nullptr;
    QLabel* m_empty = nullptr;
    QLabel* m_hints = nullptr;
    QWidget* m_actionsBar = nullptr;
    std::vector<SystemItem> m_systemItems;
    QList<QPushButton*> m_actionButtons;

    std::vector<ShelfTile*> m_tiles;
    QHash<ShelfTile*, QPropertyAnimation*> m_tileAnimations;
    QCache<QString, QPixmap> m_artCache;

    QTimer* m_artTimer = nullptr;
    QTimer* m_clockTimer = nullptr;
    QTimer* m_runningTimer = nullptr;

    QMediaPlayer* m_music = nullptr;
    QAudioOutput* m_musicOutput = nullptr;
    QSoundEffect* m_navSound = nullptr;
    QSoundEffect* m_acceptSound = nullptr;
    QSoundEffect* m_backSound = nullptr;

    Area m_area = Area::Games;
    int m_selected = 0;
    int m_systemIndex = 0;
    int m_actionIndex = 0;
    bool m_gameRunning = false;
    bool m_runningStateKnown = false;
    bool m_contextMenuOpen = false;
    QString m_lastLaunchedName;
};
