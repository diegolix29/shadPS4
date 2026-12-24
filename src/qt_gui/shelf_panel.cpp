// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEnterEvent>
#include <QGridLayout>
#include <QGroupBox>
#include <QHoverEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTextDocument>
#include <QTimer>
#include <QVariantAnimation>
#include <QWheelEvent>

#include "shelf_panel.h"

namespace {

constexpr int KeyColumns = 12;
constexpr int CharacterRows = 4;
constexpr std::array<const char*, CharacterRows> LowerKeys = {"1234567890-=", "qwertyuiop[]",
                                                              "asdfghjkl;'\\", "zxcvbnm,./`@"};
constexpr std::array<const char*, CharacterRows> UpperKeys = {"!@#$%^&*()_+", "QWERTYUIOP{}",
                                                              "ASDFGHJKL:\"|", "ZXCVBNM<>?~@"};

constexpr int RefreshMs = 250;
constexpr int AnimationMs = 180;
constexpr int Margin = 48;
constexpr int MaxListWidth = 960;
constexpr int TitleHeight = 84;
constexpr int FooterHeight = 60;
constexpr int HintHeight = 36;
constexpr int RowHeight = 54;
constexpr int WheelStep = 120;

QFont SizedFont(const QWidget* widget, int pixels, bool bold = false) {
    QFont font = widget->font();
    font.setPixelSize(pixels);
    font.setBold(bold);
    return font;
}

QColor WithAlpha(QColor color, int alpha) {
    color.setAlpha(alpha);
    return color;
}

QString CleanLabel(QString text) {
    text.replace("&&", QChar(QChar::Null));
    text.remove('&');
    text.replace(QChar(QChar::Null), "&");
    text = text.simplified();
    return text.endsWith(':') ? text.chopped(1) : text;
}

bool IsExplicitlyHidden(const QWidget* widget) {
    return widget->isHidden() && widget->testAttribute(Qt::WA_WState_ExplicitShowHide);
}

QString GridLabel(const QWidget* widget) {
    const auto* grid = qobject_cast<QGridLayout*>(widget->parentWidget()->layout());
    const int index = grid ? grid->indexOf(widget) : -1;
    if (index < 0) {
        return {};
    }
    int row, column, rowSpan, columnSpan;
    grid->getItemPosition(index, &row, &column, &rowSpan, &columnSpan);
    const auto textAt = [grid](int r, int c) {
        const QLayoutItem* item = grid->itemAtPosition(r, c);
        const auto* label = item ? qobject_cast<QLabel*>(item->widget()) : nullptr;
        return label ? CleanLabel(label->text()) : QString{};
    };
    const QString rowText = textAt(row, 0);
    const QString columnText = textAt(0, column);
    return rowText.isEmpty() || columnText.isEmpty() ? QString{} : rowText + " – " + columnText;
}

} // namespace

ShelfKeyboard::ShelfKeyboard(QWidget* parent) : QWidget(parent) {
    setFocusPolicy(Qt::NoFocus);
    hide();
}

void ShelfKeyboard::setTheme(const ShelfTheme& theme) {
    m_theme = theme;
    update();
}

void ShelfKeyboard::open(const QString& title, const QString& text, QLineEdit::EchoMode echoMode,
                         std::function<void(const QString&)> onAccepted) {
    m_title = title;
    m_text = text;
    m_echoMode = echoMode;
    m_onAccepted = std::move(onAccepted);
    m_row = 1;
    m_column = 0;
    m_shift = false;
    setGeometry(parentWidget()->rect());
    show();
    raise();
}

int ShelfKeyboard::columnCount(int row) const {
    return row < CharacterRows ? KeyColumns : static_cast<int>(Command::Done) + 1;
}

QRectF ShelfKeyboard::boxRect() const {
    const qreal boxWidth = std::min(width() - 32.0, 860.0);
    const qreal boxHeight = std::min(height() - 32.0, 430.0);
    return QRectF((width() - boxWidth) / 2, (height() - boxHeight) / 2, boxWidth, boxHeight);
}

QRectF ShelfKeyboard::keyRect(int row, int column) const {
    const QRectF area = boxRect().adjusted(20, 110, -20, -20);
    const qreal keyWidth = area.width() / columnCount(row);
    const qreal keyHeight = area.height() / (CharacterRows + 1);
    return QRectF(area.left() + column * keyWidth, area.top() + row * keyHeight, keyWidth,
                  keyHeight)
        .adjusted(3, 3, -3, -3);
}

QString ShelfKeyboard::keyLabel(int row, int column) const {
    if (row < CharacterRows) {
        return QString(QLatin1Char((m_shift ? UpperKeys : LowerKeys)[row][column]));
    }
    switch (static_cast<Command>(column)) {
    case Command::Shift:
        return tr("Shift");
    case Command::Space:
        return tr("Space");
    case Command::Erase:
        return tr("Delete");
    case Command::Clear:
        return tr("Clear");
    case Command::Cancel:
        return tr("Cancel");
    case Command::Done:
        return tr("Done");
    }
    return {};
}

void ShelfKeyboard::press(int row, int column) {
    if (row < CharacterRows) {
        m_text += keyLabel(row, column);
        update();
    } else {
        run(static_cast<Command>(column));
    }
}

void ShelfKeyboard::run(Command command) {
    switch (command) {
    case Command::Shift:
        m_shift = !m_shift;
        break;
    case Command::Space:
        m_text += ' ';
        break;
    case Command::Erase:
        m_text.chop(1);
        break;
    case Command::Clear:
        m_text.clear();
        break;
    case Command::Cancel:
        hide();
        break;
    case Command::Done: {
        hide();
        const auto onAccepted = std::move(m_onAccepted);
        onAccepted(m_text);
        break;
    }
    }
    update();
}

void ShelfKeyboard::move(int dx, int dy) {
    const int row = std::clamp(m_row + dy, 0, CharacterRows);
    if (row != m_row) {
        m_column = m_column * columnCount(row) / columnCount(m_row);
        m_row = row;
    }
    m_column = (m_column + dx + columnCount(m_row)) % columnCount(m_row);
    update();
}

void ShelfKeyboard::handlePadButton(PadButton button) {
    switch (button) {
    case PadButton::Left:
        move(-1, 0);
        break;
    case PadButton::Right:
        move(1, 0);
        break;
    case PadButton::Up:
        move(0, -1);
        break;
    case PadButton::Down:
        move(0, 1);
        break;
    case PadButton::Accept:
        press(m_row, m_column);
        break;
    case PadButton::Back:
        run(Command::Cancel);
        break;
    case PadButton::Square:
        run(Command::Erase);
        break;
    case PadButton::Triangle:
        run(Command::Space);
        break;
    case PadButton::L1:
    case PadButton::R1:
        run(Command::Shift);
        break;
    case PadButton::Options:
        run(Command::Done);
        break;
    default:
        break;
    }
}

void ShelfKeyboard::handleKey(QKeyEvent* event) {
    if (event->matches(QKeySequence::Paste)) {
        m_text += QApplication::clipboard()->text().simplified();
        update();
        return;
    }
    switch (event->key()) {
    case Qt::Key_Left:
        move(-1, 0);
        return;
    case Qt::Key_Right:
        move(1, 0);
        return;
    case Qt::Key_Up:
        move(0, -1);
        return;
    case Qt::Key_Down:
        move(0, 1);
        return;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        run(Command::Done);
        return;
    case Qt::Key_Escape:
        run(Command::Cancel);
        return;
    case Qt::Key_Backspace:
        run(Command::Erase);
        return;
    default:
        break;
    }
    const QString text = event->text();
    if (!text.isEmpty() && text[0].isPrint()) {
        m_text += text;
        update();
    }
}

void ShelfKeyboard::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(0, 0, 0, 170));

    const QRectF box = boxRect();
    p.setPen(QPen(WithAlpha(m_theme.accent, 160), 2));
    p.setBrush(QColor(18, 20, 28, 245));
    p.drawRoundedRect(box, 16, 16);

    p.setPen(m_theme.subtext);
    p.setFont(SizedFont(this, 15));
    p.drawText(box.adjusted(24, 14, -24, 0), Qt::AlignLeft | Qt::AlignTop, m_title);

    const QRectF field(box.left() + 23, box.top() + 44, box.width() - 46, 48);
    p.setPen(QPen(m_theme.accent, 2));
    p.setBrush(QColor(0, 0, 0, 120));
    p.drawRoundedRect(field, 8, 8);
    p.setPen(m_theme.text);
    p.setFont(SizedFont(this, 19));
    const QString shown =
        (m_echoMode == QLineEdit::Normal ? m_text : QString(m_text.size(), QChar(0x2022))) + "|";
    p.drawText(
        field.adjusted(14, 0, -14, 0), Qt::AlignVCenter | Qt::AlignLeft,
        p.fontMetrics().elidedText(shown, Qt::ElideLeft, static_cast<int>(field.width()) - 28));

    p.setFont(SizedFont(this, 17, true));
    for (int row = 0; row <= CharacterRows; ++row) {
        for (int column = 0; column < columnCount(row); ++column) {
            const bool focused = row == m_row && column == m_column;
            const bool latched =
                m_shift && row == CharacterRows && static_cast<Command>(column) == Command::Shift;
            p.setPen(Qt::NoPen);
            p.setBrush(focused   ? m_theme.accent
                       : latched ? WithAlpha(m_theme.accent, 110)
                                 : QColor(255, 255, 255, 24));
            const QRectF key = keyRect(row, column);
            p.drawRoundedRect(key, 7, 7);
            p.setPen(m_theme.text);
            p.drawText(key, Qt::AlignCenter, keyLabel(row, column));
        }
    }
}

void ShelfKeyboard::mousePressEvent(QMouseEvent* event) {
    for (int row = 0; row <= CharacterRows; ++row) {
        for (int column = 0; column < columnCount(row); ++column) {
            if (keyRect(row, column).contains(event->position())) {
                m_row = row;
                m_column = column;
                press(row, column);
                return;
            }
        }
    }
}

ShelfPanel::ShelfPanel(ShelfKeyboard* keyboard, QWidget* parent)
    : QWidget(parent), m_keyboard(keyboard) {
    setFocusPolicy(Qt::NoFocus);
    hide();
    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setInterval(RefreshMs);
    connect(m_refreshTimer, &QTimer::timeout, this, &ShelfPanel::refresh);

    m_animation = new QVariantAnimation(this);
    m_animation->setDuration(AnimationMs);
    m_animation->setEasingCurve(QEasingCurve::OutCubic);
    m_animation->setStartValue(0.0);
    m_animation->setEndValue(1.0);
    connect(m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        m_scroll.advance(value.toReal());
        m_tabPosition.advance(value.toReal());
        update();
    });
}

ShelfPanel::~ShelfPanel() {
    delete m_source;
}

void ShelfPanel::setTheme(const ShelfTheme& theme) {
    m_theme = theme;
    update();
}

void ShelfPanel::open(const QString& title, QWidget* source) {
    if (m_source) {
        source->deleteLater();
        return;
    }
    m_title = title;
    m_source = source;
    m_isDialog = source->findChild<QDialogButtonBox*>() != nullptr;
    m_tabs = source->findChild<QTabWidget*>();
    m_noteSource = source->findChild<QTextEdit*>();
    m_saveButton = source->findChild<QAbstractButton*>("saveButton");
    m_defaultNote = m_noteSource ? m_noteSource->toPlainText() : QString{};
    m_dirty = false;

    // Native file pickers cannot be driven with a controller, Qt's own can.
    m_nativeDialogsDisabled = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);

    setGeometry(parentWidget()->rect());
    show();
    raise();
    const int tab = m_tabs ? m_tabs->currentIndex() : 0;
    m_tabPosition.value = tab;
    setTab(tab);
    m_refreshTimer->start();
}

void ShelfPanel::finish(bool saved) {
    m_refreshTimer->stop();
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, m_nativeDialogsDisabled);
    if (m_source) {
        m_source->deleteLater();
        m_source.clear();
    }
    m_rows.clear();
    m_footer.clear();
    m_current = -1;
    hide();
    emit closed(saved);
}

void ShelfPanel::collectItems(QAbstractItemView* view, std::vector<Row>& rows) const {
    const QAbstractItemModel* model = view->model();
    const int count = model ? model->rowCount() : 0;
    if (count == 0) {
        rows.push_back({.kind = RowKind::Info, .label = tr("None")});
    }
    for (int i = 0; i < count; ++i) {
        const QModelIndex index = model->index(i, 0);
        const QVariant checkState = index.data(Qt::CheckStateRole);
        Row row;
        row.kind = RowKind::Item;
        row.label = index.data().toString();
        row.widget = view;
        row.index = index;
        row.checkable = checkState.isValid();
        row.checked = row.checkable && checkState.toInt() == Qt::Checked;
        row.value = view->selectionModel()->isSelected(index) ? tr("Selected") : QString{};
        rows.push_back(row);
    }
}

void ShelfPanel::collect(QWidget* parent, const QString& group, QString& pending,
                         std::vector<Row>& rows) const {
    const auto flushPending = [&]() {
        if (!pending.isEmpty() && !m_isDialog) {
            rows.push_back({.kind = RowKind::Info, .label = pending});
        }
        pending.clear();
    };
    const auto previousIs = [&rows, parent](RowKind kind) {
        return !rows.empty() && rows.back().kind == kind && rows.back().widget &&
               rows.back().widget->parentWidget() == parent;
    };

    for (QObject* child : parent->children()) {
        auto* widget = qobject_cast<QWidget*>(child);
        if (!widget || widget->isWindow() || IsExplicitlyHidden(widget)) {
            continue;
        }

        Row row;
        row.widget = widget;
        row.enabled = widget->isEnabled();
        const auto addField = [&](RowKind kind, const QString& value) {
            const QString gridLabel = GridLabel(widget);
            row.kind = kind;
            row.value = value;
            row.label = !gridLabel.isEmpty() ? gridLabel : !pending.isEmpty() ? pending : group;
            pending.clear();
            rows.push_back(row);
        };

        if (auto* label = qobject_cast<QLabel*>(widget)) {
            const QString text = label->text();
            if (text.isEmpty() || Qt::mightBeRichText(text)) {
                continue;
            }
            if (previousIs(RowKind::Radio) && rows.back().label == group) {
                rows.back().label = CleanLabel(text);
                continue;
            }
            flushPending();
            pending = CleanLabel(text);
        } else if (auto* radio = qobject_cast<QRadioButton*>(widget)) {
            if (!previousIs(RowKind::Radio)) {
                addField(RowKind::Radio, {});
            }
            rows.back().radios.push_back(radio);
            if (radio->isChecked()) {
                rows.back().value = CleanLabel(radio->text());
            }
        } else if (auto* check = qobject_cast<QCheckBox*>(widget)) {
            row.kind = RowKind::Toggle;
            row.label = check->text().isEmpty() ? GridLabel(widget) : CleanLabel(check->text());
            row.checked = check->isChecked();
            rows.push_back(row);
        } else if (auto* button = qobject_cast<QAbstractButton*>(widget)) {
            if (button != m_saveButton && button->objectName() != QLatin1String("closeButton") &&
                !button->text().isEmpty()) {
                row.kind = RowKind::Button;
                row.label = CleanLabel(button->text());
                rows.push_back(row);
            }
        } else if (auto* combo = qobject_cast<QComboBox*>(widget)) {
            addField(RowKind::Choice, combo->currentText());
        } else if (auto* spin = qobject_cast<QAbstractSpinBox*>(widget)) {
            addField(RowKind::Number, spin->text());
        } else if (auto* slider = qobject_cast<QAbstractSlider*>(widget)) {
            if (previousIs(RowKind::Number) && pending.isEmpty()) {
                continue;
            }
            const int range = std::max(1, slider->maximum() - slider->minimum());
            row.fraction = static_cast<qreal>(slider->value() - slider->minimum()) / range;
            addField(RowKind::Slider, QString::number(slider->value()));
        } else if (auto* edit = qobject_cast<QLineEdit*>(widget)) {
            if (edit->isReadOnly()) {
                if (!previousIs(RowKind::Slider)) {
                    addField(RowKind::Info, edit->text());
                }
                continue;
            }
            addField(RowKind::Text, edit->displayText());
        } else if (auto* view = qobject_cast<QAbstractItemView*>(widget)) {
            if (!pending.isEmpty()) {
                rows.push_back({.kind = RowKind::Header, .label = pending});
                pending.clear();
            }
            collectItems(view, rows);
        } else if (auto* scrollArea = qobject_cast<QScrollArea*>(widget)) {
            if (scrollArea->widget()) {
                collect(scrollArea->widget(), group, pending, rows);
            }
        } else if (auto* groupBox = qobject_cast<QGroupBox*>(widget)) {
            flushPending();
            const QString title = CleanLabel(groupBox->title());
            if (!title.isEmpty()) {
                rows.push_back({.kind = RowKind::Header, .label = title});
            }
            collect(groupBox, title.isEmpty() ? group : title, pending, rows);
        } else if (!qobject_cast<QTextEdit*>(widget) && !qobject_cast<QDialogButtonBox*>(widget)) {
            collect(widget, group, pending, rows);
        }
    }
    flushPending();
}

void ShelfPanel::collectFooter() {
    m_footer.clear();
    if (const auto* box = m_source->findChild<QDialogButtonBox*>()) {
        for (QAbstractButton* button : box->buttons()) {
            if (!IsExplicitlyHidden(button)) {
                m_footer.push_back({CleanLabel(button->text()), button, box->buttonRole(button)});
            }
        }
        return;
    }
    if (m_saveButton && m_tabs && m_tabs->currentWidget()->isAncestorOf(m_saveButton)) {
        m_footer.push_back(
            {CleanLabel(m_saveButton->text()), m_saveButton, QDialogButtonBox::AcceptRole});
    }
    m_footer.push_back({tr("Close"), nullptr, QDialogButtonBox::RejectRole});
}

void ShelfPanel::refresh() {
    if (!m_source) {
        return;
    }
    std::vector<Row> collected;
    QString pending;
    collect(m_tabs ? m_tabs->currentWidget() : m_source.data(), {}, pending, collected);

    std::vector<Row> rows;
    for (size_t i = 0; i < collected.size(); ++i) {
        const Row* next = i + 1 < collected.size() ? &collected[i + 1] : nullptr;
        const bool redundantHeader =
            collected[i].kind == RowKind::Header &&
            (!next || next->kind == RowKind::Header || next->label == collected[i].label);
        if (!redundantHeader) {
            rows.push_back(collected[i]);
        }
    }

    int current = -1;
    if (m_current >= 0 && m_current < static_cast<int>(m_rows.size())) {
        const Row& previous = m_rows[m_current];
        const auto it = std::find_if(rows.begin(), rows.end(), [&previous](const Row& row) {
            return row.sameControl(previous);
        });
        current = it != rows.end() ? static_cast<int>(it - rows.begin()) : -1;
    }
    const int previousIndex = m_current;
    m_rows = std::move(rows);
    m_current = current;
    collectFooter();
    m_footerIndex = std::clamp(m_footerIndex, 0, static_cast<int>(m_footer.size()) - 1);

    if (m_current < 0) {
        for (int i = std::max(previousIndex, 0); i < static_cast<int>(m_rows.size()); ++i) {
            if (m_rows[i].selectable()) {
                m_current = i;
                break;
            }
        }
        if (m_current < 0) {
            selectFirst();
        }
        updateNote();
        ensureVisible();
    }
    update();
}

void ShelfPanel::selectFirst() {
    const auto it =
        std::find_if(m_rows.begin(), m_rows.end(), [](const Row& row) { return row.selectable(); });
    m_current = it == m_rows.end() ? -1 : static_cast<int>(it - m_rows.begin());
    m_inFooter = m_current < 0;
    m_footerIndex = 0;
}

void ShelfPanel::setTab(int index) {
    if (m_tabs) {
        m_tabs->setCurrentIndex(index);
    }
    m_rows.clear();
    m_current = -1;
    m_scroll = {};
    m_tabPosition.to = index;
    m_inFooter = false;
    refresh();
    animate();
}

void ShelfPanel::changeTab(int delta) {
    if (!m_tabs || m_tabs->count() < 2) {
        return;
    }
    setTab((m_tabs->currentIndex() + delta + m_tabs->count()) % m_tabs->count());
    emit navigated();
}

void ShelfPanel::moveSelection(int delta) {
    if (m_inFooter) {
        if (delta < 0 && m_current >= 0) {
            m_inFooter = false;
        }
    } else {
        int next = m_current + delta;
        while (next >= 0 && next < static_cast<int>(m_rows.size()) && !m_rows[next].selectable()) {
            next += delta;
        }
        if (next >= static_cast<int>(m_rows.size())) {
            m_inFooter = true;
        } else if (next >= 0) {
            m_current = next;
        }
    }
    updateNote();
    if (!m_inFooter && m_current >= 0) {
        ensureVisible();
    }
    emit navigated();
    update();
}

void ShelfPanel::changed() {
    const bool savesHere = m_saveButton && m_tabs && m_current >= 0 &&
                           m_rows[m_current].kind == RowKind::Toggle &&
                           m_tabs->currentWidget()->isAncestorOf(m_saveButton);
    m_dirty = m_dirty || m_isDialog || savesHere;
    refresh();
}

void ShelfPanel::adjust(int delta) {
    if (m_inFooter) {
        m_footerIndex = std::clamp(m_footerIndex + delta, 0, static_cast<int>(m_footer.size()) - 1);
        emit navigated();
        update();
        return;
    }
    if (m_current < 0) {
        return;
    }
    const Row row = m_rows[m_current];
    if (!row.widget || !row.enabled) {
        return;
    }
    switch (row.kind) {
    case RowKind::Choice: {
        auto* combo = static_cast<QComboBox*>(row.widget.data());
        const int next = combo->currentIndex() + delta;
        if (next < 0 || next >= combo->count()) {
            return;
        }
        combo->setCurrentIndex(next);
        break;
    }
    case RowKind::Radio: {
        const auto it = std::find_if(row.radios.begin(), row.radios.end(),
                                     [](const auto& radio) { return radio && radio->isChecked(); });
        const int next = static_cast<int>(it - row.radios.begin()) + delta;
        if (next < 0 || next >= row.radios.size() || !row.radios[next]) {
            return;
        }
        row.radios[next]->click();
        break;
    }
    case RowKind::Number:
        static_cast<QAbstractSpinBox*>(row.widget.data())->stepBy(delta);
        break;
    case RowKind::Slider: {
        auto* slider = static_cast<QAbstractSlider*>(row.widget.data());
        const int step = std::max(1, (slider->maximum() - slider->minimum()) / 50);
        slider->setValue(slider->value() + delta * step);
        break;
    }
    case RowKind::Toggle: {
        auto* check = static_cast<QCheckBox*>(row.widget.data());
        if (check->isChecked() == (delta > 0)) {
            return;
        }
        check->click();
        break;
    }
    default:
        return;
    }
    emit navigated();
    changed();
}

void ShelfPanel::chooseFrom(const QStringList& options, int current,
                            const std::function<void(int)>& onChosen) {
    QMenu menu(this);
    QList<QAction*> actions;
    for (int i = 0; i < options.size(); ++i) {
        QAction* action = menu.addAction(QString(options[i]).replace("&", "&&"));
        action->setCheckable(true);
        action->setChecked(i == current);
        actions.push_back(action);
    }
    menu.setActiveAction(actions.value(current));
    const QAction* chosen = ExecShelfMenu(menu, m_theme, mapToGlobal(rect().center()));
    const int index = static_cast<int>(actions.indexOf(chosen));
    if (index >= 0 && index != current) {
        onChosen(index);
        changed();
    }
}

void ShelfPanel::editText() {
    const Row row = m_rows[m_current];
    const QPointer<QLineEdit> edit = static_cast<QLineEdit*>(row.widget.data());
    m_keyboard->open(row.label, edit->text(), edit->echoMode(), [this, edit](const QString& text) {
        if (!edit) {
            return;
        }
        // insert() goes through the validator and reports the change as a user edit.
        edit->selectAll();
        edit->insert(text);
        emit edit->editingFinished();
        changed();
    });
}

void ShelfPanel::editNumber() {
    const Row row = m_rows[m_current];
    const QPointer<QWidget> widget = row.widget;
    QString text;
    if (const auto* spin = qobject_cast<QSpinBox*>(widget)) {
        text = QString::number(spin->value());
    } else if (const auto* doubleSpin = qobject_cast<QDoubleSpinBox*>(widget)) {
        text = QString::number(doubleSpin->value());
    }
    m_keyboard->open(row.label, text, QLineEdit::Normal, [this, widget](const QString& value) {
        bool ok = false;
        const double number = QString(value).replace(',', '.').toDouble(&ok);
        if (!ok || !widget) {
            return;
        }
        if (auto* spin = qobject_cast<QSpinBox*>(widget)) {
            spin->setValue(
                static_cast<int>(std::clamp<double>(number, spin->minimum(), spin->maximum())));
        } else if (auto* doubleSpin = qobject_cast<QDoubleSpinBox*>(widget)) {
            doubleSpin->setValue(number);
        }
        changed();
    });
}

void ShelfPanel::activate() {
    if (m_inFooter) {
        triggerFooter(m_footerIndex);
        return;
    }
    if (m_current < 0) {
        return;
    }
    const Row row = m_rows[m_current];
    if (!row.widget || !row.enabled) {
        return;
    }
    switch (row.kind) {
    case RowKind::Toggle:
        static_cast<QAbstractButton*>(row.widget.data())->click();
        changed();
        break;
    case RowKind::Button:
        static_cast<QAbstractButton*>(row.widget.data())->click();
        changed();
        break;
    case RowKind::Choice: {
        const QPointer<QComboBox> combo = static_cast<QComboBox*>(row.widget.data());
        QStringList options;
        for (int i = 0; i < combo->count(); ++i) {
            options << combo->itemText(i);
        }
        chooseFrom(options, combo->currentIndex(), [combo](int index) {
            if (combo) {
                combo->setCurrentIndex(index);
            }
        });
        break;
    }
    case RowKind::Radio: {
        QStringList options;
        int current = -1;
        for (int i = 0; i < row.radios.size(); ++i) {
            options << CleanLabel(row.radios[i]->text());
            current = row.radios[i]->isChecked() ? i : current;
        }
        chooseFrom(options, current, [&row](int index) {
            if (row.radios[index]) {
                row.radios[index]->click();
            }
        });
        break;
    }
    case RowKind::Number:
        editNumber();
        break;
    case RowKind::Text:
        editText();
        break;
    case RowKind::Item: {
        auto* view = static_cast<QAbstractItemView*>(row.widget.data());
        const bool wasSelected = !row.value.isEmpty();
        view->setCurrentIndex(row.index);
        if (row.checkable && wasSelected) {
            view->model()->setData(row.index, row.checked ? Qt::Unchecked : Qt::Checked,
                                   Qt::CheckStateRole);
            changed();
        }
        refresh();
        break;
    }
    default:
        break;
    }
}

void ShelfPanel::triggerFooter(int index) {
    if (index < 0 || index >= static_cast<int>(m_footer.size())) {
        return;
    }
    const FooterItem item = m_footer[index];
    switch (item.role) {
    case QDialogButtonBox::RejectRole:
        requestClose();
        return;
    case QDialogButtonBox::ResetRole:
        if (QMessageBox::question(window(), m_title,
                                  tr("Reset all of these settings to their defaults?")) !=
            QMessageBox::Yes) {
            return;
        }
        break;
    default:
        break;
    }
    if (item.button) {
        item.button->click();
    }
    m_dirty = false;
    if (m_isDialog && item.role == QDialogButtonBox::AcceptRole) {
        finish(true);
    } else {
        refresh();
    }
}

void ShelfPanel::save() {
    const auto it = std::find_if(m_footer.begin(), m_footer.end(), [](const FooterItem& item) {
        return item.role == QDialogButtonBox::AcceptRole;
    });
    if (it != m_footer.end()) {
        triggerFooter(static_cast<int>(it - m_footer.begin()));
    }
}

void ShelfPanel::requestClose() {
    if (m_dirty) {
        const auto answer = QMessageBox::question(
            window(), m_title, tr("Save your changes?"),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
        if (answer == QMessageBox::Cancel) {
            return;
        }
        if (answer == QMessageBox::Save) {
            if (m_isDialog) {
                save();
                return;
            }
            m_saveButton->click();
        }
    }
    for (const FooterItem& item : m_footer) {
        if (item.role == QDialogButtonBox::RejectRole && item.button) {
            item.button->click();
            break;
        }
    }
    finish(false);
}

void ShelfPanel::updateNote() {
    m_note.clear();
    if (m_inFooter || m_current < 0) {
        return;
    }
    // The dialogs describe a control while the mouse is over it (or over its group).
    for (QWidget* widget = m_rows[m_current].widget;
         widget && m_noteSource && widget != m_source && m_note.isEmpty();
         widget = widget->parentWidget()) {
        QEnterEvent enter({}, {}, {});
        QCoreApplication::sendEvent(widget, &enter);
        QHoverEvent hoverEnter(QEvent::HoverEnter, QPointF(), QPointF(), QPointF());
        QCoreApplication::sendEvent(widget, &hoverEnter);
        const QString note = m_noteSource->toPlainText();
        if (note != m_defaultNote) {
            m_note = note.trimmed();
        }
        QHoverEvent hoverLeave(QEvent::HoverLeave, QPointF(), QPointF(), QPointF());
        QCoreApplication::sendEvent(widget, &hoverLeave);
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(widget, &leave);
    }
    if (m_note.isEmpty() && m_rows[m_current].widget) {
        m_note = m_rows[m_current].widget->toolTip();
    }
    if (m_note.isEmpty() && !m_isDialog) {
        m_note = m_defaultNote;
    }
}

void ShelfPanel::handlePadButton(PadButton button) {
    switch (button) {
    case PadButton::Up:
        moveSelection(-1);
        break;
    case PadButton::Down:
        moveSelection(1);
        break;
    case PadButton::Left:
        adjust(-1);
        break;
    case PadButton::Right:
        adjust(1);
        break;
    case PadButton::Accept:
        activate();
        break;
    case PadButton::Back:
        requestClose();
        break;
    case PadButton::Options:
        save();
        break;
    case PadButton::L1:
        changeTab(-1);
        break;
    case PadButton::R1:
        changeTab(1);
        break;
    default:
        break;
    }
}

QRect ShelfPanel::listRect() const {
    const int top = TitleHeight + (m_tabs ? ShelfStripHeight + 12 : 0);
    const int listWidth = std::min(MaxListWidth, width() - 2 * Margin);
    const int visibleRows = std::max(0, noteRect().top() - top) / RowHeight;
    return QRect((width() - listWidth) / 2, top, listWidth, visibleRows * RowHeight);
}

QRect ShelfPanel::noteRect() const {
    const int noteWidth = std::min(MaxListWidth, width() - 2 * Margin);
    const int noteHeight = std::clamp(height() / 6, 76, 150);
    return QRect((width() - noteWidth) / 2, height() - HintHeight - FooterHeight - noteHeight,
                 noteWidth, noteHeight);
}

int ShelfPanel::contentHeight() const {
    return static_cast<int>(m_rows.size()) * RowHeight;
}

QRect ShelfPanel::rowRect(int index) const {
    const QRect list = listRect();
    const int spare = std::max(0, list.height() - contentHeight());
    return QRect(list.left(), list.top() + spare / 2 + index * RowHeight - qRound(m_scroll.value),
                 list.width(), RowHeight);
}

QRect ShelfPanel::valueRect(int index) const {
    const QRect row = rowRect(index);
    const int valueWidth = row.width() * 42 / 100;
    return QRect(row.right() - valueWidth - 12, row.top(), valueWidth, row.height());
}

QStringList ShelfPanel::tabLabels() const {
    QStringList labels;
    for (int i = 0; m_tabs && i < m_tabs->count(); ++i) {
        labels << CleanLabel(m_tabs->tabText(i));
    }
    return labels;
}

QRectF ShelfPanel::tabArea() const {
    return QRectF(Margin / 2, TitleHeight, width() - Margin, ShelfStripHeight);
}

std::vector<QRect> ShelfPanel::footerRects() const {
    std::vector<QRect> rects;
    const QFontMetrics metrics(SizedFont(this, 16, true));
    const int top = height() - HintHeight - FooterHeight + 10;
    int left = 0;
    for (const FooterItem& item : m_footer) {
        const int itemWidth = metrics.horizontalAdvance(item.text) + 56;
        rects.emplace_back(left, top, itemWidth, FooterHeight - 18);
        left += itemWidth + 12;
    }
    for (QRect& rect : rects) {
        rect.translate((width() - left + 12) / 2, 0);
    }
    return rects;
}

void ShelfPanel::ensureVisible() {
    if (m_current >= 0) {
        scrollTo((m_current - listRect().height() / RowHeight / 2) * RowHeight);
    }
}

void ShelfPanel::scrollTo(int target) {
    m_scroll.to = std::clamp(target, 0, std::max(0, contentHeight() - listRect().height()));
    animate();
}

void ShelfPanel::animate() {
    m_animation->stop();
    m_scroll.begin();
    m_tabPosition.begin();
    m_animation->start();
}

void ShelfPanel::paintRow(QPainter& p, int index) {
    const Row& row = m_rows[index];
    const QRect rect = rowRect(index).adjusted(0, 2, 0, -2);

    if (row.kind == RowKind::Header) {
        p.setFont(SizedFont(this, 15, true));
        const QString title = row.label.toUpper();
        const int titleWidth = p.fontMetrics().horizontalAdvance(title) + 40;
        const int middle = rect.center().y() + 6;
        p.fillRect(QRect(rect.left(), middle, (rect.width() - titleWidth) / 2, 1),
                   WithAlpha(m_theme.accent, 90));
        p.fillRect(QRect(rect.right() - (rect.width() - titleWidth) / 2, middle,
                         (rect.width() - titleWidth) / 2, 1),
                   WithAlpha(m_theme.accent, 90));
        p.setPen(m_theme.accent);
        p.drawText(rect.adjusted(0, 12, 0, 0), Qt::AlignCenter, title);
        return;
    }

    const bool focused = index == m_current && !m_inFooter;
    p.setOpacity(row.enabled ? 1.0 : 0.45);
    if (focused) {
        QLinearGradient fill(rect.topLeft(), rect.topRight());
        fill.setColorAt(0, WithAlpha(m_theme.accent, 50));
        fill.setColorAt(0.5, WithAlpha(m_theme.accent, 150));
        fill.setColorAt(1, WithAlpha(m_theme.accent, 50));
        p.setPen(QPen(m_theme.accent, 2));
        p.setBrush(fill);
    } else {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 90));
    }
    p.drawRoundedRect(rect.adjusted(1, 1, -1, -1), 6, 6);

    p.setFont(SizedFont(this, 18));
    const bool labelOnly =
        row.kind == RowKind::Button || (row.kind == RowKind::Info && row.value.isEmpty());
    if (labelOnly) {
        const QRect area = rect.adjusted(20, 0, -20, 0);
        p.setPen(row.kind == RowKind::Info ? m_theme.subtext : m_theme.text);
        p.drawText(area, Qt::AlignCenter,
                   p.fontMetrics().elidedText(row.label, Qt::ElideRight, area.width()));
        p.setOpacity(1.0);
        return;
    }

    const QRect value = valueRect(index).adjusted(0, 2, 0, -2);
    const bool wideLabel =
        row.kind == RowKind::Toggle || row.kind == RowKind::Item || row.value.isEmpty();
    const int labelRight = wideLabel ? rect.right() - 100 : value.left() - 8;
    const QRect labelRect(rect.left() + 24, rect.top(), labelRight - rect.left() - 24,
                          rect.height());
    p.setPen(row.kind == RowKind::Info ? m_theme.subtext : m_theme.text);
    p.drawText(labelRect, Qt::AlignVCenter | Qt::AlignLeft,
               p.fontMetrics().elidedText(row.label, Qt::ElideRight, labelRect.width()));

    const auto drawSwitch = [&]() {
        const QRectF track(rect.right() - 62, rect.center().y() - 11, 46, 22);
        p.setPen(Qt::NoPen);
        p.setBrush(row.checked ? m_theme.accent : QColor(255, 255, 255, 50));
        p.drawRoundedRect(track, 11, 11);
        p.setBrush(Qt::white);
        p.drawEllipse(
            QRectF(row.checked ? track.right() - 20 : track.left() + 2, track.top() + 2, 18, 18));
    };
    const auto drawValue = [&](const QRect& area, int alignment) {
        p.setPen(m_theme.text);
        p.drawText(area, alignment | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(row.value, Qt::ElideMiddle, area.width()));
    };

    switch (row.kind) {
    case RowKind::Toggle:
        drawSwitch();
        break;
    case RowKind::Item:
        if (row.checkable) {
            drawSwitch();
        }
        if (!row.value.isEmpty()) {
            p.setPen(Qt::NoPen);
            p.setBrush(m_theme.accent);
            p.drawEllipse(QRectF(rect.left() + 9, rect.center().y() - 3, 7, 7));
        }
        break;
    case RowKind::Slider: {
        const QRectF track(value.left() + 26, value.center().y() - 3, value.width() - 100, 6);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 50));
        p.drawRoundedRect(track, 3, 3);
        p.setBrush(m_theme.accent);
        p.drawRoundedRect(QRectF(track.left(), track.top(), track.width() * row.fraction, 6), 3, 3);
        drawValue(value.adjusted(value.width() - 70, 0, -22, 0), Qt::AlignRight);
        break;
    }
    case RowKind::Text:
    case RowKind::Info:
        drawValue(value, Qt::AlignRight);
        break;
    default:
        drawValue(value.adjusted(24, 0, -24, 0), Qt::AlignHCenter);
        break;
    }

    if (row.adjustable()) {
        p.setPen(focused ? m_theme.text : m_theme.subtext);
        p.drawText(value, Qt::AlignVCenter | Qt::AlignLeft, "‹");
        p.drawText(value, Qt::AlignVCenter | Qt::AlignRight, "›");
    }
    p.setOpacity(1.0);
}

void ShelfPanel::paintNote(QPainter& p) {
    if (m_note.isEmpty()) {
        return;
    }
    const QRect note = noteRect().adjusted(16, 4, -16, -4);
    const int flags = Qt::AlignCenter | Qt::TextWordWrap;
    p.setFont(SizedFont(this, 16));
    if (p.fontMetrics().boundingRect(note, flags, m_note).height() > note.height()) {
        p.setFont(SizedFont(this, 13));
    }
    p.setPen(m_theme.subtext);
    p.drawText(note, flags, m_note);
}

void ShelfPanel::paintFooter(QPainter& p) {
    const std::vector<QRect> footer = footerRects();
    p.setFont(SizedFont(this, 16, true));
    for (int i = 0; i < static_cast<int>(footer.size()); ++i) {
        const bool focused = m_inFooter && i == m_footerIndex;
        const qreal radius = footer[i].height() / 2.0;
        p.setPen(Qt::NoPen);
        p.setBrush(focused ? m_theme.accent : QColor(0, 0, 0, 110));
        p.drawRoundedRect(footer[i], radius, radius);
        p.setPen(m_theme.text);
        p.drawText(footer[i], Qt::AlignCenter, m_footer[i].text);
    }

    QStringList hints;
    if (m_tabs) {
        hints << tr("L1 R1 / PgUp PgDn  Tabs");
    }
    hints << tr("◄ ►  Change") << tr("OPTIONS / Menu  Save");
    p.setPen(m_theme.subtext);
    p.setFont(SizedFont(this, 14));
    p.drawText(QRect(0, height() - HintHeight, width(), HintHeight), Qt::AlignCenter,
               hints.join("        "));
}

void ShelfPanel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(6, 8, 14, 140));

    p.setPen(m_theme.text);
    p.setFont(SizedFont(this, 32, true));
    p.drawText(QRect(Margin, 10, width() - 2 * Margin, TitleHeight - 10), Qt::AlignCenter,
               p.fontMetrics().elidedText(m_title, Qt::ElideRight, width() - 2 * Margin));
    if (m_tabs) {
        PaintShelfStrip(p, tabLabels(), m_tabs->currentIndex(), m_tabPosition.value, tabArea(),
                        font(), m_theme);
    }

    const QRect list = listRect();
    p.setClipRect(list);
    for (int i = 0; i < static_cast<int>(m_rows.size()); ++i) {
        if (rowRect(i).intersects(list)) {
            paintRow(p, i);
        }
    }
    p.setClipping(false);

    paintNote(p);
    paintFooter(p);
}

void ShelfPanel::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    ensureVisible();
}

void ShelfPanel::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        return;
    }
    const QPoint pos = event->pos();

    const int tab =
        ShelfStripIndexAt(event->position(), tabLabels(), m_tabPosition.value, tabArea(), font());
    if (tab >= 0) {
        setTab(tab);
        return;
    }
    const std::vector<QRect> footer = footerRects();
    for (int i = 0; i < static_cast<int>(footer.size()); ++i) {
        if (footer[i].contains(pos)) {
            triggerFooter(i);
            return;
        }
    }
    if (!listRect().contains(pos)) {
        return;
    }
    for (int i = 0; i < static_cast<int>(m_rows.size()); ++i) {
        if (!rowRect(i).contains(pos) || !m_rows[i].selectable()) {
            continue;
        }
        m_current = i;
        m_inFooter = false;
        updateNote();
        update();
        if (!m_rows[i].adjustable()) {
            activate();
            return;
        }
        const QRect value = valueRect(i);
        if (value.contains(pos)) {
            const int edge = value.width() / 4;
            if (pos.x() < value.left() + edge) {
                adjust(-1);
            } else if (pos.x() > value.right() - edge) {
                adjust(1);
            } else {
                activate();
            }
        }
        return;
    }
}

void ShelfPanel::wheelEvent(QWheelEvent* event) {
    m_wheelRemainder += event->angleDelta().y();
    const int steps = m_wheelRemainder / WheelStep;
    m_wheelRemainder %= WheelStep;
    scrollTo(qRound(m_scroll.to) - steps * RowHeight * 2);
    event->accept();
}
