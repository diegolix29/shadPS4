// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
#include <limits>
#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>

#include "common/config.h"
#include "gamepad_navigator.h"
#include "shelf_dialog.h"
#include "shelf_theme.h"

namespace {

constexpr int TitleHeight = 76;
constexpr int HintHeight = 40;
constexpr int SideMargin = 24;
constexpr int MinFocusStep = 8;
constexpr qreal SidewaysGapWeight = 3.0;
constexpr qreal SidewaysOffsetWeight = 0.3;

class FocusMover : public QObject {
public:
    explicit FocusMover(QDialog* dialog) : QObject(dialog), m_dialog(dialog) {}

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        auto* widget = qobject_cast<QWidget*>(watched);
        const bool press = event->type() == QEvent::KeyPress;
        if ((!press && event->type() != QEvent::KeyRelease) || !widget || !widget->hasFocus()) {
            return false;
        }
        const auto* keyEvent = static_cast<QKeyEvent*>(event);
        const int key = keyEvent->key();
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            return select(widget, *keyEvent);
        }
        if (!press) {
            return false;
        }
        const bool horizontal = key == Qt::Key_Left || key == Qt::Key_Right;
        const bool vertical = key == Qt::Key_Up || key == Qt::Key_Down;
        const bool usesHorizontal = qobject_cast<QAbstractSlider*>(widget) ||
                                    qobject_cast<QLineEdit*>(widget) ||
                                    qobject_cast<QAbstractItemView*>(widget);
        if (!vertical && (!horizontal || usesHorizontal)) {
            return false;
        }
        move(widget, key);
        return true;
    }

private:
    // Without this, Enter would press the default button of the dialog instead of the focused one.
    static bool select(QWidget* widget, const QKeyEvent& event) {
        if (qobject_cast<QLineEdit*>(widget) || qobject_cast<QAbstractItemView*>(widget)) {
            return false;
        }
        if (event.isAutoRepeat()) {
            return true;
        }
        if (qobject_cast<QAbstractButton*>(widget)) {
            QKeyEvent space(event.type(), Qt::Key_Space, Qt::NoModifier);
            QApplication::sendEvent(widget, &space);
        } else if (auto* combo = qobject_cast<QComboBox*>(widget);
                   combo && event.type() == QEvent::KeyPress) {
            combo->showPopup();
        }
        return true;
    }

    QRect rectOf(const QWidget* widget) const {
        return QRect(widget->mapTo(m_dialog, QPoint()), widget->size());
    }

    void move(QWidget* from, int key) const {
        const bool horizontal = key == Qt::Key_Left || key == Qt::Key_Right;
        const int sign = key == Qt::Key_Right || key == Qt::Key_Down ? 1 : -1;
        const QRect origin = rectOf(from);

        QWidget* best = nullptr;
        qreal bestScore = std::numeric_limits<qreal>::max();
        for (QWidget* widget : m_dialog->findChildren<QWidget*>()) {
            if (widget == from || widget->window() != m_dialog || !widget->isVisible() ||
                !widget->isEnabled() || !(widget->focusPolicy() & Qt::TabFocus)) {
                continue;
            }
            const QRect target = rectOf(widget);
            const QPoint delta = target.center() - origin.center();
            const int forward = sign * (horizontal ? delta.x() : delta.y());
            if (forward < MinFocusStep) {
                continue;
            }
            const int gap =
                horizontal
                    ? std::max(target.top() - origin.bottom(), origin.top() - target.bottom())
                    : std::max(target.left() - origin.right(), origin.left() - target.right());
            const int offset = std::abs(horizontal ? delta.y() : delta.x());
            const qreal score =
                forward + SidewaysGapWeight * std::max(0, gap) + SidewaysOffsetWeight * offset;
            if (score < bestScore) {
                best = widget;
                bestScore = score;
            }
        }
        if (!best) {
            return;
        }
        best->setFocus(Qt::TabFocusReason);
        for (QWidget* parent = best->parentWidget(); parent; parent = parent->parentWidget()) {
            if (auto* area = qobject_cast<QScrollArea*>(parent)) {
                area->ensureWidgetVisible(best);
            }
        }
    }

    QDialog* m_dialog;
};

QString Css(const QColor& color, int alpha) {
    return QString("rgba(%1,%2,%3,%4)")
        .arg(color.red())
        .arg(color.green())
        .arg(color.blue())
        .arg(alpha);
}

// The .ui files place their contents at a fixed position, which neither centers nor scrolls.
void CenterContents(QDialog& dialog) {
    auto* area = dialog.findChild<QScrollArea*>();
    if (!area) {
        return;
    }
    if (!dialog.layout()) {
        auto* layout = new QVBoxLayout(&dialog);
        layout->addWidget(area);
    }
    area->setFocusPolicy(Qt::NoFocus);
    area->setFrameShape(QFrame::NoFrame);

    QWidget* contents = area->widget();
    auto* inner =
        contents ? contents->findChild<QWidget*>(QString{}, Qt::FindDirectChildrenOnly) : nullptr;
    if (!inner || contents->layout()) {
        return;
    }
    inner->setMinimumSize(inner->size());
    auto* layout = new QHBoxLayout(contents);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(inner, 0, Qt::AlignCenter);
}

} // namespace

QString ShelfDialogStyle(const ShelfTheme& theme) {
    return QString(R"(
        QDialog { background: #12141c; }
        QDialog[shelfPage="true"] { background: rgba(6, 8, 14, 150); }
        QWidget { color: %1; }
        QLabel, QCheckBox, QRadioButton { background: transparent; }
        QLabel#shelfPageTitle { font-size: 32px; font-weight: 600; }
        QLabel#shelfPageHints { color: %2; font-size: 14px; }
        QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; border: none; }

        QGroupBox {
            background: rgba(0, 0, 0, 90); border: 1px solid rgba(255, 255, 255, 26);
            border-radius: 10px; margin-top: 20px; padding-top: 2px; font-weight: 600;
        }
        QGroupBox::title {
            subcontrol-origin: margin; subcontrol-position: top center; color: %3;
        }
        QGroupBox QGroupBox { background: transparent; border: none; }
        QGroupBox QGroupBox::title { color: %2; }

        QPushButton, QComboBox, QLineEdit {
            background: rgba(255, 255, 255, 22); border: 2px solid transparent;
            border-radius: 8px; padding: 4px 12px; min-height: 20px; outline: none;
        }
        QPushButton:hover, QComboBox:hover { border-color: %4; }
        QPushButton:focus, QComboBox:focus, QLineEdit:focus {
            border-color: %3; background: %4;
        }
        QPushButton:pressed { background: %3; }
        QPushButton:disabled { color: %5; }
        QDialogButtonBox QPushButton, QPushButton[shelfPill="true"] {
            border-radius: 19px; padding: 7px 26px; font-size: 15px; font-weight: 600;
        }
        QComboBox::drop-down { border: none; width: 24px; }
        QComboBox QAbstractItemView {
            background: #12141c; border: 1px solid %3; selection-background-color: %3;
        }

        QCheckBox { border: 2px solid transparent; border-radius: 8px; padding: 4px 8px; }
        QCheckBox:focus { border-color: %3; background: %4; }
        QCheckBox::indicator {
            width: 16px; height: 16px; border-radius: 4px; border: 2px solid %2;
        }
        QCheckBox::indicator:checked { background: %3; border-color: %3; }

        QSlider { min-height: 22px; }
        QSlider::groove:horizontal {
            height: 6px; border-radius: 3px; background: rgba(255, 255, 255, 45);
        }
        QSlider::sub-page:horizontal { border-radius: 3px; background: %3; }
        QSlider::handle:horizontal {
            width: 14px; margin: -4px 0; border-radius: 7px; background: %2;
        }
        QSlider::handle:horizontal:focus { background: white; border: 2px solid %3; }

        QListWidget { background: transparent; border: none; outline: none; }
        QListWidget::item {
            border: 3px solid transparent; border-radius: 12px; padding: 10px; color: %2;
        }
        QListWidget::item:hover { background: rgba(255, 255, 255, 14); }
        QListWidget::item:selected { background: %4; border-color: %5; color: %1; }
        QListWidget::item:selected:active { border-color: %3; }

        QTextEdit, QPlainTextEdit { background: rgba(0, 0, 0, 90); border: none; }
        QScrollBar { background: transparent; border: none; }
        QScrollBar:vertical { width: 10px; }
        QScrollBar:horizontal { height: 10px; }
        QScrollBar::handle {
            background: rgba(255, 255, 255, 60); border-radius: 5px;
            min-width: 40px; min-height: 40px;
        }
        QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
        QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
    )")
        .arg(Css(theme.text, 255), Css(theme.subtext, 255), Css(theme.accent, 255),
             Css(theme.accent, 90), Css(theme.subtext, 110));
}

void PrepareShelfDialog(QDialog& dialog, const QString& title, const ShelfTheme& theme,
                        const QRect& geometry) {
    dialog.setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    dialog.setAttribute(Qt::WA_TranslucentBackground);
    dialog.setProperty(ShelfPageProperty, true);

    CenterContents(dialog);
    dialog.layout()->setContentsMargins(SideMargin, TitleHeight, SideMargin, HintHeight);
    for (auto* box : dialog.findChildren<QDialogButtonBox*>()) {
        box->setCenterButtons(true);
    }
    dialog.setStyleSheet(ShelfDialogStyle(theme));
    dialog.setMinimumSize(0, 0);
    dialog.setGeometry(geometry);

    auto* heading = new QLabel(title, &dialog);
    heading->setObjectName("shelfPageTitle");
    heading->setAlignment(Qt::AlignCenter);
    heading->setGeometry(0, 0, geometry.width(), TitleHeight);

    const bool swap = Config::getXCircleButtonSwap();
    auto* hints = new QLabel(&dialog);
    hints->setObjectName("shelfPageHints");
    hints->setAlignment(Qt::AlignCenter);
    hints->setText(QStringList{
        QDialog::tr("D-pad / Arrows  Move"),
        QDialog::tr("%1 / Enter  Select").arg(swap ? "○" : "✕"),
        QDialog::tr("%1 / Esc  Back").arg(swap ? "✕" : "○"),
    }
                       .join("        "));
    hints->setGeometry(0, geometry.height() - HintHeight, geometry.width(), HintHeight);

    auto* mover = new FocusMover(&dialog);
    for (QWidget* widget : dialog.findChildren<QWidget*>()) {
        if (auto* button = qobject_cast<QPushButton*>(widget)) {
            button->setAutoDefault(false);
        }
        if (qobject_cast<QAbstractButton*>(widget) || qobject_cast<QComboBox*>(widget) ||
            qobject_cast<QSlider*>(widget)) {
            widget->setFocusPolicy(Qt::StrongFocus);
        }
        if (widget->focusPolicy() & Qt::TabFocus) {
            widget->installEventFilter(mover);
        }
    }
}
