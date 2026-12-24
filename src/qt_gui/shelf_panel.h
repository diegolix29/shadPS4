// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <functional>
#include <vector>
#include <QAbstractButton>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QRadioButton>
#include <QTabWidget>
#include <QTextEdit>
#include <QWidget>

#include "gamepad_navigator.h"
#include "shelf_common.h"
#include "shelf_theme.h"

class QAbstractItemView;
class QTimer;
class QVariantAnimation;

// On-screen keyboard for typing with a controller. Physical typing works too.
class ShelfKeyboard : public QWidget {
    Q_OBJECT

public:
    explicit ShelfKeyboard(QWidget* parent);

    void setTheme(const ShelfTheme& theme);
    void open(const QString& title, const QString& text, QLineEdit::EchoMode echoMode,
              std::function<void(const QString&)> onAccepted);
    void handlePadButton(PadButton button);
    void handleKey(QKeyEvent* event);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    enum class Command { Shift, Space, Erase, Clear, Cancel, Done };

    int columnCount(int row) const;
    QRectF boxRect() const;
    QRectF keyRect(int row, int column) const;
    QString keyLabel(int row, int column) const;
    void press(int row, int column);
    void run(Command command);
    void move(int dx, int dy);

    ShelfTheme m_theme;
    QString m_title;
    QString m_text;
    QLineEdit::EchoMode m_echoMode = QLineEdit::Normal;
    std::function<void(const QString&)> m_onAccepted;
    int m_row = 1;
    int m_column = 0;
    bool m_shift = false;
};

// Console-style menu for an existing dialog. The dialog is never shown: its tabs and
// controls are listed as rows, and every change is made on the real controls, so its own loading,
// validation and saving code stays in charge.
class ShelfPanel : public QWidget {
    Q_OBJECT

public:
    ShelfPanel(ShelfKeyboard* keyboard, QWidget* parent);
    ~ShelfPanel() override;

    void setTheme(const ShelfTheme& theme);
    void open(const QString& title, QWidget* source);
    void handlePadButton(PadButton button);

signals:
    void closed(bool saved);
    void navigated();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    enum class RowKind { Header, Info, Toggle, Choice, Radio, Number, Slider, Text, Button, Item };

    struct Row {
        RowKind kind = RowKind::Info;
        QString label;
        QString value;
        QPointer<QWidget> widget;
        QPersistentModelIndex index;
        QList<QPointer<QRadioButton>> radios;
        qreal fraction = 0;
        bool checked = false;
        bool checkable = false;
        bool enabled = true;

        bool selectable() const {
            return kind != RowKind::Header && kind != RowKind::Info;
        }
        bool adjustable() const {
            return kind == RowKind::Choice || kind == RowKind::Radio || kind == RowKind::Number ||
                   kind == RowKind::Slider;
        }
        bool sameControl(const Row& other) const {
            return kind == other.kind && widget == other.widget && index == other.index;
        }
    };

    struct FooterItem {
        QString text;
        QPointer<QAbstractButton> button;
        QDialogButtonBox::ButtonRole role;
    };

    void collect(QWidget* parent, const QString& group, QString& pending,
                 std::vector<Row>& rows) const;
    void collectItems(QAbstractItemView* view, std::vector<Row>& rows) const;
    void collectFooter();
    void refresh();
    void setTab(int index);
    void changeTab(int delta);
    void moveSelection(int delta);
    void selectFirst();
    void adjust(int delta);
    void activate();
    void chooseFrom(const QStringList& options, int current,
                    const std::function<void(int)>& onChosen);
    void editText();
    void editNumber();
    void changed();
    void triggerFooter(int index);
    void save();
    void requestClose();
    void finish(bool saved);
    void updateNote();
    void ensureVisible();
    void scrollTo(int target);
    void animate();

    QRect listRect() const;
    QRect noteRect() const;
    int contentHeight() const;
    QRect rowRect(int index) const;
    QRect valueRect(int index) const;
    QStringList tabLabels() const;
    QRectF tabArea() const;
    std::vector<QRect> footerRects() const;
    void paintRow(QPainter& p, int index);
    void paintNote(QPainter& p);
    void paintFooter(QPainter& p);

    ShelfKeyboard* m_keyboard;
    ShelfTheme m_theme;
    QString m_title;
    QPointer<QWidget> m_source;
    QPointer<QTabWidget> m_tabs;
    QPointer<QTextEdit> m_noteSource;
    QPointer<QAbstractButton> m_saveButton;
    QString m_defaultNote;
    QString m_note;
    QTimer* m_refreshTimer = nullptr;
    QVariantAnimation* m_animation = nullptr;
    ShelfAnimatedValue m_scroll;
    ShelfAnimatedValue m_tabPosition;

    std::vector<Row> m_rows;
    std::vector<FooterItem> m_footer;
    int m_current = -1;
    int m_footerIndex = 0;
    int m_wheelRemainder = 0;
    bool m_inFooter = false;
    bool m_isDialog = false;
    bool m_dirty = false;
    bool m_nativeDialogsDisabled = false;
};
