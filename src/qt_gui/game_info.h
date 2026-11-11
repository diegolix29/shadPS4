// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <QFutureWatcher>
#include <QtConcurrent>

#include "common/config.h"
#include "core/file_format/psf.h"
#include "core/file_sys/fs.h"
#include "game_list_utils.h"

class GameInfoClass : public QObject {
    Q_OBJECT
public:
    GameInfoClass();
    ~GameInfoClass();

    // Result of scanning the game folders. Built off the UI thread by LoadFromDisk, then handed
    // to SetGames on the UI thread.
    struct LoadedGames {
        QVector<GameInfo> games;
        QVector<GameInfo> zar_games;
    };

    // Scans `dirs` for games and .zar files, reads their metadata and folder sizes and sorts
    // them. Touches no GUI state, so it can run on any thread.
    static LoadedGames LoadFromDisk(const std::vector<std::filesystem::path>& dirs);

    // Starts LoadFromDisk on a worker thread. The future finishes when everything is loaded.
    static QFuture<LoadedGames> LoadFromDiskAsync();

    // Replaces the game lists. UI thread only.
    void SetGames(LoadedGames loaded);

    // Loads everything with a progress dialog; the UI keeps responding while it runs.
    void GetGameInfo(QWidget* parent = nullptr);
    QVector<GameInfo> m_games;
    QVector<GameInfo> m_games_backup;
    QVector<GameInfo> m_zar_games;

    static void SceUpdateChecker(const std::string sceItem, std::filesystem::path& gameItem,
                                 std::filesystem::path& update_folder,
                                 std::filesystem::path& patch_folder,
                                 std::filesystem::path& game_folder) {
        const std::string rel_path = "sce_sys/" + sceItem;
        for (const auto& overlay : {update_folder, patch_folder}) {
            const auto root = Core::FileSys::ResolveGameRoot(overlay);
            if (!root) {
                continue;
            }
            if (auto path = Core::FileSys::ResolveGameFilePath(*root, rel_path)) {
                gameItem = *path;
                return;
            }
        }
        gameItem = Core::FileSys::ResolveGameFilePath(game_folder, rel_path)
                       .value_or(game_folder / "sce_sys" / sceItem);
    }

    static bool CompareStrings(const GameInfo& a, const GameInfo& b) {
        std::string name_a = a.name, name_b = b.name;
        std::transform(name_a.begin(), name_a.end(), name_a.begin(), ::tolower);
        std::transform(name_b.begin(), name_b.end(), name_b.begin(), ::tolower);
        return name_a < name_b;
    }

    static GameInfo readGameInfo(const std::filesystem::path& filePath) {
        GameInfo game;
        game.path = filePath;
        std::filesystem::path param_sfo_path;
        std::filesystem::path game_update_path = Core::FileSys::OverlayPath(filePath, "-UPDATE");
        std::filesystem::path game_patch_path = Core::FileSys::OverlayPath(filePath, "-patch");
        SceUpdateChecker("param.sfo", param_sfo_path, game_update_path, game_patch_path, game.path);

        PSF psf;
        if (psf.Open(param_sfo_path)) {
            SceUpdateChecker("icon0.png", game.icon_path, game_update_path, game_patch_path,
                             game.path);
            QString iconpath;
            Common::FS::PathToQString(iconpath, game.icon_path);
            game.icon = QImage(iconpath);
            SceUpdateChecker("pic1.png", game.pic_path, game_update_path, game_patch_path,
                             game.path);
            SceUpdateChecker("snd0.at9", game.snd0_path, game_update_path, game_patch_path,
                             game.path);

            if (const auto title = psf.GetString("TITLE"); title.has_value()) {
                game.name = *title;
            }
            if (const auto title_id = psf.GetString("TITLE_ID"); title_id.has_value()) {
                game.serial = *title_id;
            }
            if (const auto content_id = psf.GetString("CONTENT_ID");
                content_id.has_value() && !content_id->empty()) {
                game.region = GameListUtils::GetRegion(content_id->at(0)).toStdString();
            }
            if (const auto fw_int_opt = psf.GetInteger("SYSTEM_VER"); fw_int_opt.has_value()) {
                uint32_t fw_int = *fw_int_opt;
                if (fw_int == 0) {
                    game.fw = "0.00";
                } else {
                    u8 major_bcd = (fw_int >> 24) & 0xFF;
                    u8 minor_bcd = (fw_int >> 16) & 0xFF;

                    int major = ((major_bcd >> 4) * 10) + (major_bcd & 0xF);
                    int minor = ((minor_bcd >> 4) * 10) + (minor_bcd & 0xF);

                    QString fw = QString("%1.%2").arg(major).arg(minor, 2, 10, QChar('0'));
                    game.fw = fw.toStdString();
                }
            }

            if (auto app_ver = psf.GetString("APP_VER"); app_ver.has_value()) {
                game.version = *app_ver;
            }
            if (const auto play_time = psf.GetString("PLAY_TIME"); play_time.has_value()) {
                game.play_time = *play_time;
            }
            if (const auto save_dir = psf.GetString("INSTALL_DIR_SAVEDATA"); save_dir.has_value()) {
                game.save_dir = *save_dir;
            } else {
                game.save_dir = game.serial;
            }
        }
        return game;
    }
};
