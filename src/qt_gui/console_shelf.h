// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <functional>
#include <memory>
#include <vector>
#include <QCache>
#include <QPixmap>
#include <QPointer>
#include <QWidget>

#include "gamepad_navigator.h"
#include "shelf_catalog.h"
#include "shelf_theme.h"

class CompatibilityInfoClass;
class GameInfoClass;
class IpcClient;
class QAudioOutput;
class QDialog;
class QLabel;
class QLineEdit;
class QMediaPlayer;
class QMenu;
class QPushButton;
class QSlider;
class QSoundEffect;
class QTimer;
class ShelfBackground;
class ShelfKeyboard;
class ShelfPanel;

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

    // Shows a dialog's controls inside the shelf. Takes ownership of `source`.
    void openPanel(const QString& title, QWidget* source,
                   std::function<void(bool saved)> onClosed = {});

    // Runs a dialog as a full page over the shelf.
    void execPage(const QString& title, QDialog& dialog);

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
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    enum class Area { Filters, Games, Actions };

    void buildUi();
    void applyThemeStyle();
    void layoutShelf();
    void refreshCatalog();
    void onSelectionChanged();
    void setArea(Area area);
    void moveHorizontal(int delta);
    void moveVertical(int delta);
    bool isFilterEnabled(int index) const;
    void activateFilter();
    void openSortMenu();
    void addCollectionActions(QMenu& menu, const ShelfCatalogEntry& entry);
    void execMenu(QMenu& menu);
    void updateInfo();
    void updateFocusVisuals();
    void updateHints();
    void updateRunningState();
    void updateClock();
    void updateControllerLabel();
    void scheduleArtUpdate();
    void loadArt();
    void openContextMenu();
    void activateCurrent();
    void triggerSystem(ShelfSystemAction action);
    void playSound(QSoundEffect* effect);
    void startMusic();
    void stopMusic();
    const ShelfCatalogEntry* selectedEntry() const;
    int selectedGameIndex() const;
    void emitForSelected(void (ConsoleShelf::*signal)(int));
    std::vector<ShelfSystemTile> visibleSystemTiles() const;
    int actionCount() const;
    QPushButton* makeButton(const QString& text, const QString& objectName, QWidget* parent);

    std::shared_ptr<GameInfoClass> m_gameInfo;
    std::shared_ptr<CompatibilityInfoClass> m_compatInfo;
    std::shared_ptr<IpcClient> m_ipcClient;

    ShelfTheme m_theme;
    ShelfBackground* m_background = nullptr;
    QWidget* m_topBar = nullptr;
    QWidget* m_filterBar = nullptr;
    QLineEdit* m_search = nullptr;
    ShelfLetterBar* m_letterBar = nullptr;
    QPushButton* m_sortButton = nullptr;
    ShelfCatalogView* m_catalogView = nullptr;
    ShelfKeyboard* m_keyboard = nullptr;
    ShelfPanel* m_panel = nullptr;
    QPointer<QDialog> m_page;
    QLabel* m_clock = nullptr;
    QLabel* m_controller = nullptr;
    QLabel* m_running = nullptr;
    QSlider* m_hueSlider = nullptr;
    QLabel* m_title = nullptr;
    QLabel* m_meta = nullptr;
    QLabel* m_empty = nullptr;
    QLabel* m_hints = nullptr;
    QWidget* m_details = nullptr;
    std::vector<ShelfSystemTile> m_systemTiles;
    QList<QPushButton*> m_actionButtons;

    ShelfCatalog m_catalog;
    ShelfSort m_sort = ShelfSort::Name;
    std::function<void(bool)> m_onPanelClosed;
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
    int m_filterIndex = 0;
    int m_actionIndex = 0;
    bool m_gameRunning = false;
    bool m_runningStateKnown = false;
    bool m_contextMenuOpen = false;
    bool m_refreshing = false;
    bool m_gamesLoaded = false;
    QString m_lastLaunchedName;
};
