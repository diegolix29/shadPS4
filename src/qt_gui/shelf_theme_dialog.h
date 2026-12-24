// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <QDialog>
#include <QVector>

#include "shelf_theme.h"

class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QNetworkAccessManager;
class QPushButton;

class ShelfThemeDialog : public QDialog {
    Q_OBJECT

public:
    explicit ShelfThemeDialog(QWidget* parent = nullptr);

signals:
    void themeChanged();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void refreshCatalog();
    void rebuildList();
    void applySelected();
    void removeSelected();
    void updateButtons();
    void loadPreview(QListWidgetItem* item, const QString& url);
    void setStatus(const QString& text);

    QNetworkAccessManager* m_network = nullptr;
    QLineEdit* m_indexUrl = nullptr;
    QListWidget* m_list = nullptr;
    QLabel* m_description = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_applyButton = nullptr;
    QPushButton* m_removeButton = nullptr;
    QPushButton* m_refreshButton = nullptr;

    QVector<ShelfThemeIndexEntry> m_catalog;
    bool m_busy = false;
};
