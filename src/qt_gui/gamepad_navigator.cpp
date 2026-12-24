// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QKeyEvent>
#include <QMenu>
#include <QRadioButton>
#include <QTabWidget>
#include <QTimer>

#include "common/config.h"
#include "gamepad_navigator.h"

namespace {

constexpr int PollIntervalMs = 16;
constexpr quint64 RepeatDelayMs = 380;
constexpr quint64 RepeatIntervalMs = 110;
constexpr Sint16 StickThreshold = 16000;
constexpr int ConnectionCheckFrames = 60;

bool IsRepeating(PadButton button) {
    return button == PadButton::Up || button == PadButton::Down || button == PadButton::Left ||
           button == PadButton::Right || button == PadButton::L2 || button == PadButton::R2;
}

} // namespace

GamepadNavigator* GamepadNavigator::Instance() {
    static GamepadNavigator* instance = new GamepadNavigator(qApp);
    return instance;
}

GamepadNavigator::GamepadNavigator(QObject* parent) : QObject(parent) {
    m_sdlReady = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    m_timer = new QTimer(this);
    m_timer->setInterval(PollIntervalMs);
    connect(m_timer, &QTimer::timeout, this, &GamepadNavigator::poll);
    if (m_sdlReady) {
        m_timer->start();
    }
}

GamepadNavigator::~GamepadNavigator() {
    if (m_gamepad) {
        SDL_CloseGamepad(m_gamepad);
    }
    if (m_sdlReady) {
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    }
}

void GamepadNavigator::setHandler(PadInputHandler* handler) {
    m_handler = handler;
}

void GamepadNavigator::setInputCapture(QWidget* window) {
    m_captureWindow = window;
}

QString GamepadNavigator::controllerName() const {
    if (!m_gamepad) {
        return {};
    }
    const char* name = SDL_GetGamepadName(m_gamepad);
    return name ? QString::fromUtf8(name) : QString{};
}

void GamepadNavigator::refreshConnection() {
    if (m_gamepad && !SDL_GamepadConnected(m_gamepad)) {
        SDL_CloseGamepad(m_gamepad);
        m_gamepad = nullptr;
        m_held.fill(false);
        emit connectionChanged(false);
    }
    if (m_gamepad) {
        return;
    }

    // The remapping dialogs shut SDL down when they close.
    if (!SDL_WasInit(SDL_INIT_GAMEPAD)) {
        SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    }

    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    if (ids && count > 0) {
        m_gamepad = SDL_OpenGamepad(ids[0]);
    }
    SDL_free(ids);

    if (m_gamepad) {
        m_held.fill(true);
        emit connectionChanged(true);
    }
}

bool GamepadNavigator::isPressed(PadButton button) const {
    const auto pressed = [this](SDL_GamepadButton b) { return SDL_GetGamepadButton(m_gamepad, b); };
    const Sint16 lx = SDL_GetGamepadAxis(m_gamepad, SDL_GAMEPAD_AXIS_LEFTX);
    const Sint16 ly = SDL_GetGamepadAxis(m_gamepad, SDL_GAMEPAD_AXIS_LEFTY);

    switch (button) {
    case PadButton::Up:
        return pressed(SDL_GAMEPAD_BUTTON_DPAD_UP) || ly < -StickThreshold;
    case PadButton::Down:
        return pressed(SDL_GAMEPAD_BUTTON_DPAD_DOWN) || ly > StickThreshold;
    case PadButton::Left:
        return pressed(SDL_GAMEPAD_BUTTON_DPAD_LEFT) || lx < -StickThreshold;
    case PadButton::Right:
        return pressed(SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || lx > StickThreshold;
    case PadButton::Accept:
        return pressed(Config::getXCircleButtonSwap() ? SDL_GAMEPAD_BUTTON_EAST
                                                      : SDL_GAMEPAD_BUTTON_SOUTH);
    case PadButton::Back:
        return pressed(Config::getXCircleButtonSwap() ? SDL_GAMEPAD_BUTTON_SOUTH
                                                      : SDL_GAMEPAD_BUTTON_EAST);
    case PadButton::Options:
        return pressed(SDL_GAMEPAD_BUTTON_START);
    case PadButton::Select:
        return pressed(SDL_GAMEPAD_BUTTON_BACK) || pressed(SDL_GAMEPAD_BUTTON_TOUCHPAD);
    case PadButton::Triangle:
        return pressed(SDL_GAMEPAD_BUTTON_NORTH);
    case PadButton::Square:
        return pressed(SDL_GAMEPAD_BUTTON_WEST);
    case PadButton::L1:
        return pressed(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
    case PadButton::R1:
        return pressed(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    case PadButton::L2:
        return SDL_GetGamepadAxis(m_gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > StickThreshold;
    case PadButton::R2:
        return SDL_GetGamepadAxis(m_gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > StickThreshold;
    default:
        return false;
    }
}

void GamepadNavigator::poll() {
    if (Config::getGameRunning()) {
        return;
    }

    if (--m_connectionCheckCountdown <= 0) {
        m_connectionCheckCountdown = ConnectionCheckFrames;
        refreshConnection();
    }
    if (!m_gamepad) {
        return;
    }

    SDL_UpdateGamepads();

    const bool capturing = m_captureWindow && m_captureWindow->isVisible();
    const bool acceptsInput = QApplication::activeWindow() != nullptr && !capturing;
    const quint64 now = SDL_GetTicks();

    for (size_t i = 0; i < m_held.size(); ++i) {
        const auto button = static_cast<PadButton>(i);
        const bool down = isPressed(button);

        if (!down) {
            m_held[i] = false;
            continue;
        }

        bool fire = false;
        if (!m_held[i]) {
            m_held[i] = true;
            m_nextRepeat[i] = now + RepeatDelayMs;
            fire = true;
        } else if (IsRepeating(button) && now >= m_nextRepeat[i]) {
            m_nextRepeat[i] = now + RepeatIntervalMs;
            fire = true;
        }

        if (fire && acceptsInput) {
            QMetaObject::invokeMethod(
                this, [this, button]() { dispatch(button); }, Qt::QueuedConnection);
        }
    }
}

void GamepadNavigator::dispatch(PadButton button) {
    QWidget* popup = QApplication::activePopupWidget();
    QWidget* modal = QApplication::activeModalWidget();
    QWidget* active = QApplication::activeWindow();

    QWidget* handlerWidget = m_handler ? m_handler->padWidget() : nullptr;
    const bool handlerOwnsWindow = handlerWidget && active == handlerWidget->window();

    if (!popup && !modal && handlerOwnsWindow) {
        if (handlerWidget->isVisible()) {
            m_handler->handlePadButton(button);
        }
        return;
    }

    bridgeToFocusWidget(button);
}

void GamepadNavigator::sendKey(QWidget* target, int key, Qt::KeyboardModifiers modifiers) {
    if (!target) {
        return;
    }
    QKeyEvent press(QEvent::KeyPress, key, modifiers);
    QApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, key, modifiers);
    QApplication::sendEvent(target, &release);
}

bool GamepadNavigator::switchTab(QWidget* from, int delta) {
    QTabWidget* tabs = nullptr;
    for (QWidget* w = from; w && !tabs; w = w->parentWidget()) {
        tabs = qobject_cast<QTabWidget*>(w);
    }
    if (!tabs && from) {
        for (QTabWidget* candidate : from->window()->findChildren<QTabWidget*>()) {
            if (candidate->isVisible()) {
                tabs = candidate;
                break;
            }
        }
    }
    if (!tabs || tabs->count() == 0) {
        return false;
    }

    int index = tabs->currentIndex();
    for (int step = 0; step < tabs->count(); ++step) {
        index = (index + delta + tabs->count()) % tabs->count();
        if (tabs->isTabEnabled(index) && tabs->isTabVisible(index)) {
            tabs->setCurrentIndex(index);
            if (QWidget* page = tabs->currentWidget()) {
                for (QWidget* child : page->findChildren<QWidget*>()) {
                    if (child->isVisible() && child->isEnabled() &&
                        (child->focusPolicy() & Qt::TabFocus)) {
                        child->setFocus(Qt::TabFocusReason);
                        break;
                    }
                }
            }
            return true;
        }
    }
    return false;
}

void GamepadNavigator::bridgeToFocusWidget(PadButton button) {
    QWidget* popup = QApplication::activePopupWidget();
    QWidget* target =
        popup ? (popup->focusWidget() ? popup->focusWidget() : popup) : QApplication::focusWidget();
    if (!target) {
        target = QApplication::activeModalWidget();
    }
    if (!target) {
        target = QApplication::activeWindow();
    }
    if (!target) {
        return;
    }

    auto* itemView = qobject_cast<QAbstractItemView*>(target);
    auto* menu = qobject_cast<QMenu*>(target);
    auto* button_widget = qobject_cast<QAbstractButton*>(target);
    auto* combo = qobject_cast<QComboBox*>(target);
    const bool usesArrows = itemView || menu || qobject_cast<QAbstractSpinBox*>(target) ||
                            qobject_cast<QRadioButton*>(target);

    const bool isPage =
        !popup && !target->isWindow() && target->window()->property(ShelfPageProperty).toBool();

    const auto atEdge = [itemView](bool forward) {
        if (!itemView || !itemView->model()) {
            return false;
        }
        const QModelIndex current = itemView->currentIndex();
        if (!current.isValid()) {
            return false;
        }
        const int rows = itemView->model()->rowCount(current.parent());
        return forward ? current.row() >= rows - 1 : current.row() <= 0;
    };

    switch (button) {
    case PadButton::Up:
        if (isPage) {
            sendKey(target, Qt::Key_Up);
        } else if (usesArrows && !(itemView && !popup && atEdge(false))) {
            sendKey(target, Qt::Key_Up);
        } else {
            sendKey(target, Qt::Key_Backtab, Qt::ShiftModifier);
        }
        break;
    case PadButton::Down:
        if (isPage) {
            sendKey(target, Qt::Key_Down);
        } else if (usesArrows && !(itemView && !popup && atEdge(true))) {
            sendKey(target, Qt::Key_Down);
        } else {
            sendKey(target, Qt::Key_Tab);
        }
        break;
    case PadButton::Left:
        if (!isPage && button_widget && !qobject_cast<QRadioButton*>(target)) {
            sendKey(target, Qt::Key_Backtab, Qt::ShiftModifier);
        } else {
            sendKey(target, Qt::Key_Left);
        }
        break;
    case PadButton::Right:
        if (!isPage && button_widget && !qobject_cast<QRadioButton*>(target)) {
            sendKey(target, Qt::Key_Tab);
        } else {
            sendKey(target, Qt::Key_Right);
        }
        break;
    case PadButton::Accept:
        if ((button_widget || combo) && !popup) {
            sendKey(target, Qt::Key_Space);
        } else {
            sendKey(target, Qt::Key_Return);
        }
        break;
    case PadButton::Back:
        sendKey(target, Qt::Key_Escape);
        break;
    case PadButton::L1:
        if (!popup) {
            switchTab(target, -1);
        }
        break;
    case PadButton::R1:
        if (!popup) {
            switchTab(target, 1);
        }
        break;
    default:
        break;
    }
}
