// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

#include "common/config.h"
#include "common/path_util.h"
#include "shelf_theme_dialog.h"

namespace {

constexpr int FolderRole = Qt::UserRole;
constexpr int CatalogRole = Qt::UserRole + 1;
constexpr int PreviewSize = 96;
constexpr qint64 MaxThemeBytes = 256ll * 1024 * 1024;

} // namespace

ShelfThemeDialog::ShelfThemeDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Shelf Themes"));
    resize(720, 560);

    m_network = new QNetworkAccessManager(this);

    auto* layout = new QVBoxLayout(this);

    auto* urlRow = new QHBoxLayout();
    urlRow->addWidget(new QLabel(tr("Theme catalog URL:"), this));
    m_indexUrl = new QLineEdit(QString::fromStdString(Config::getShelfThemeIndexUrl()), this);
    urlRow->addWidget(m_indexUrl, 1);
    m_refreshButton = new QPushButton(tr("Refresh"), this);
    urlRow->addWidget(m_refreshButton);
    layout->addLayout(urlRow);

    m_list = new QListWidget(this);
    m_list->setIconSize(QSize(PreviewSize, PreviewSize));
    m_list->setSpacing(4);
    layout->addWidget(m_list, 1);

    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    layout->addWidget(m_status);

    auto* buttons = new QHBoxLayout();
    m_applyButton = new QPushButton(tr("Apply"), this);
    m_removeButton = new QPushButton(tr("Remove"), this);
    auto* folderButton = new QPushButton(tr("Open Themes Folder"), this);
    auto* closeButton = new QPushButton(tr("Close"), this);
    buttons->addWidget(m_applyButton);
    buttons->addWidget(m_removeButton);
    buttons->addStretch();
    buttons->addWidget(folderButton);
    buttons->addWidget(closeButton);
    layout->addLayout(buttons);

    connect(m_refreshButton, &QPushButton::clicked, this, &ShelfThemeDialog::refreshCatalog);
    connect(m_applyButton, &QPushButton::clicked, this, &ShelfThemeDialog::applySelected);
    connect(m_removeButton, &QPushButton::clicked, this, &ShelfThemeDialog::removeSelected);
    connect(m_list, &QListWidget::itemActivated, this, &ShelfThemeDialog::applySelected);
    connect(m_list, &QListWidget::currentItemChanged, this, &ShelfThemeDialog::updateButtons);
    connect(folderButton, &QPushButton::clicked, this,
            []() { QDesktopServices::openUrl(QUrl::fromLocalFile(ShelfThemes::ThemesRoot())); });
    connect(closeButton, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_indexUrl, &QLineEdit::editingFinished, this, [this]() {
        Config::setShelfThemeIndexUrl(m_indexUrl->text().trimmed().toStdString());
        Config::saveMainWindow(Common::FS::GetUserPath(Common::FS::PathType::UserDir) /
                               "config.toml");
    });

    rebuildList();
    refreshCatalog();
}

void ShelfThemeDialog::setStatus(const QString& text) {
    m_status->setText(text);
}

void ShelfThemeDialog::rebuildList() {
    const QString current = QString::fromStdString(Config::getShelfTheme());
    const QString previous =
        m_list->currentItem() ? m_list->currentItem()->text().section('\n', 0, 0) : QString{};

    m_list->clear();
    const QStringList installed = ShelfThemes::InstalledThemes();

    auto* builtIn = new QListWidgetItem(tr("Default (built-in)") + "\n" + tr("Animated waves"));
    builtIn->setData(FolderRole, QString{});
    builtIn->setData(CatalogRole, -1);
    m_list->addItem(builtIn);

    for (const QString& folder : installed) {
        const auto theme = ShelfTheme::Load(QDir(ShelfThemes::ThemesRoot()).filePath(folder));
        const QString name = theme ? theme->name : folder;
        QString subtitle = tr("Installed");
        if (theme && !theme->author.isEmpty()) {
            subtitle += " - " + tr("by %1").arg(theme->author);
        }
        auto* item = new QListWidgetItem(name + "\n" + subtitle);
        item->setData(FolderRole, folder);
        item->setData(CatalogRole, -1);
        const QString preview = QDir(ShelfThemes::ThemesRoot()).filePath(folder + "/preview.png");
        if (QFileInfo::exists(preview)) {
            item->setIcon(QIcon(preview));
        }
        m_list->addItem(item);
    }

    for (int i = 0; i < m_catalog.size(); ++i) {
        const ShelfThemeIndexEntry& entry = m_catalog[i];
        const QString folder = ShelfThemes::FolderNameFor(entry.name);
        if (installed.contains(folder)) {
            continue;
        }
        QString subtitle = tr("Available to download");
        if (!entry.author.isEmpty()) {
            subtitle += " - " + tr("by %1").arg(entry.author);
        }
        if (!entry.description.isEmpty()) {
            subtitle += "\n" + entry.description;
        }
        auto* item = new QListWidgetItem(entry.name + "\n" + subtitle);
        item->setData(FolderRole, folder);
        item->setData(CatalogRole, i);
        m_list->addItem(item);
        if (!entry.previewUrl.isEmpty()) {
            loadPreview(item, entry.previewUrl);
        }
    }

    for (int row = 0; row < m_list->count(); ++row) {
        QListWidgetItem* item = m_list->item(row);
        const bool isCurrent =
            item->data(CatalogRole).toInt() < 0 && item->data(FolderRole).toString() == current;
        if (isCurrent) {
            QFont font = item->font();
            font.setBold(true);
            item->setFont(font);
            item->setText(item->text() + "  ✓");
        }
        if (!previous.isEmpty() && item->text().section('\n', 0, 0) == previous) {
            m_list->setCurrentRow(row);
        }
    }
    if (!m_list->currentItem()) {
        m_list->setCurrentRow(0);
    }
    updateButtons();
}

void ShelfThemeDialog::loadPreview(QListWidgetItem* item, const QString& url) {
    QNetworkReply* reply = m_network->get(QNetworkRequest(QUrl(url)));
    const QString key = item->text();
    connect(reply, &QNetworkReply::finished, this, [this, reply, key]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            return;
        }
        QPixmap pixmap;
        if (!pixmap.loadFromData(reply->readAll())) {
            return;
        }
        for (int row = 0; row < m_list->count(); ++row) {
            if (m_list->item(row)->text() == key) {
                m_list->item(row)->setIcon(QIcon(pixmap));
                break;
            }
        }
    });
}

void ShelfThemeDialog::refreshCatalog() {
    const QUrl url(m_indexUrl->text().trimmed());
    if (!url.isValid() || url.scheme().isEmpty()) {
        setStatus(tr("Enter a valid catalog URL."));
        return;
    }
    Config::setShelfThemeIndexUrl(url.toString().toStdString());

    m_refreshButton->setEnabled(false);
    setStatus(tr("Downloading theme catalog..."));
    QNetworkReply* reply = m_network->get(QNetworkRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        m_refreshButton->setEnabled(true);
        if (reply->error() != QNetworkReply::NoError) {
            setStatus(tr("Could not download the theme catalog: %1").arg(reply->errorString()));
            return;
        }
        QString error;
        m_catalog = ShelfThemes::ParseIndex(reply->readAll(), &error);
        if (!error.isEmpty()) {
            setStatus(tr("The theme catalog is not valid XML: %1").arg(error));
        } else {
            setStatus(tr("%n theme(s) in the catalog.", "", m_catalog.size()));
        }
        rebuildList();
    });
}

void ShelfThemeDialog::updateButtons() {
    QListWidgetItem* item = m_list->currentItem();
    const bool installed = item && item->data(CatalogRole).toInt() < 0;
    const bool removable = installed && !item->data(FolderRole).toString().isEmpty();
    m_applyButton->setEnabled(item && !m_busy);
    m_applyButton->setText(installed || !item ? tr("Apply") : tr("Download && Apply"));
    m_removeButton->setEnabled(removable && !m_busy);
}

void ShelfThemeDialog::applySelected() {
    QListWidgetItem* item = m_list->currentItem();
    if (!item || m_busy) {
        return;
    }
    const QString folder = item->data(FolderRole).toString();
    const int catalogIndex = item->data(CatalogRole).toInt();

    const auto apply = [this](const QString& folderName) {
        Config::setShelfTheme(folderName.toStdString());
        Config::saveMainWindow(Common::FS::GetUserPath(Common::FS::PathType::UserDir) /
                               "config.toml");
        emit themeChanged();
        rebuildList();
        setStatus(tr("Theme applied."));
    };

    if (catalogIndex < 0) {
        apply(folder);
        return;
    }

    const ShelfThemeIndexEntry entry = m_catalog.value(catalogIndex);
    const QUrl zipUrl = QUrl(m_indexUrl->text().trimmed()).resolved(QUrl(entry.zipUrl));
    m_busy = true;
    updateButtons();
    setStatus(tr("Downloading %1...").arg(entry.name));

    QNetworkReply* reply = m_network->get(QNetworkRequest(zipUrl));
    connect(reply, &QNetworkReply::downloadProgress, this,
            [this, reply, entry](qint64 received, qint64 total) {
                if (received > MaxThemeBytes || total > MaxThemeBytes) {
                    reply->abort();
                    return;
                }
                if (total > 0) {
                    setStatus(
                        tr("Downloading %1... %2%").arg(entry.name).arg(received * 100 / total));
                }
            });
    connect(reply, &QNetworkReply::finished, this, [this, reply, entry, folder, apply]() {
        reply->deleteLater();
        m_busy = false;
        updateButtons();
        if (reply->error() != QNetworkReply::NoError) {
            setStatus(tr("Download failed: %1").arg(reply->errorString()));
            return;
        }
        QString error;
        if (!ShelfThemes::InstallFromZip(reply->readAll(), folder, &error)) {
            setStatus(tr("Could not install %1: %2").arg(entry.name, error));
            return;
        }
        apply(folder);
    });
}

void ShelfThemeDialog::removeSelected() {
    QListWidgetItem* item = m_list->currentItem();
    if (!item) {
        return;
    }
    const QString folder = item->data(FolderRole).toString();
    if (folder.isEmpty()) {
        return;
    }
    const QString name = item->text().section('\n', 0, 0);
    if (QMessageBox::question(this, tr("Remove Theme"),
                              tr("Delete the theme \"%1\" from disk?").arg(name)) !=
        QMessageBox::Yes) {
        return;
    }
    const bool wasCurrent = QString::fromStdString(Config::getShelfTheme()) == folder;
    ShelfThemes::Remove(folder);
    if (wasCurrent) {
        Config::setShelfTheme("");
        Config::saveMainWindow(Common::FS::GetUserPath(Common::FS::PathType::UserDir) /
                               "config.toml");
        emit themeChanged();
    }
    rebuildList();
}
