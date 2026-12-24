// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <QObject>
#include <QPointer>

#define SDL_ENABLE_GAMEPAD
#include <SDL3/SDL.h>

class QTimer;
class QWidget;

enum class PadButton {
    Up,
    Down,
    Left,
    Right,
    Accept,
    Back,
    Options,
    Select,
    Triangle,
    Square,
    L1,
    R1,
    L2,
    R2,
    Count,
};

// Windows with this property move the focus themselves when they receive an arrow key.
constexpr auto ShelfPageProperty = "shelfPage";

class PadInputHandler {
public:
    virtual ~PadInputHandler() = default;
    virtual QWidget* padWidget() = 0;
    virtual bool handlePadButton(PadButton button) = 0;
};

// Polls the first connected gamepad and routes its buttons: to the registered handler while its
// window is active and nothing modal is open, otherwise to the focused widget as key events, so
// every existing dialog, menu and popup can be driven with a controller.
class GamepadNavigator : public QObject {
    Q_OBJECT

public:
    static GamepadNavigator* Instance();

    void setHandler(PadInputHandler* handler);
    // Leaves the gamepad alone while `window` is visible, because it is waiting for a button to
    // map.
    void setInputCapture(QWidget* window);
    bool isConnected() const {
        return m_gamepad != nullptr;
    }
    QString controllerName() const;

signals:
    void connectionChanged(bool connected);

private:
    explicit GamepadNavigator(QObject* parent = nullptr);
    ~GamepadNavigator() override;

    void poll();
    void refreshConnection();
    void dispatch(PadButton button);
    void bridgeToFocusWidget(PadButton button);
    void sendKey(QWidget* target, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    bool switchTab(QWidget* from, int delta);
    bool isPressed(PadButton button) const;

    SDL_Gamepad* m_gamepad = nullptr;
    QTimer* m_timer = nullptr;
    PadInputHandler* m_handler = nullptr;
    QPointer<QWidget> m_captureWindow;
    bool m_sdlReady = false;
    int m_connectionCheckCountdown = 0;

    std::array<bool, static_cast<size_t>(PadButton::Count)> m_held{};
    std::array<quint64, static_cast<size_t>(PadButton::Count)> m_nextRepeat{};
};
