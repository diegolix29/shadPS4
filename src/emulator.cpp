// SPDX-FileCopyrightText: Copyright 2025-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <fmt/core.h>
#include <fmt/xchar.h>
#include <hwinfo/hwinfo.h>
#include <magic_enum/magic_enum.hpp>

#include "common/config.h"
#include "common/debug.h"
#include "common/logging/backend.h"
#include "common/logging/log.h"
#include "common/thread.h"
#include "core/ipc/ipc.h"
#ifdef ENABLE_DISCORD_RPC
#include "common/discord_rpc_handler.h"
#endif
#include "common/elf_info.h"
#include "common/memory_patcher.h"
#include "common/ntapi.h"
#include "common/path_util.h"
#include "common/polyfill_thread.h"
#include "common/scm_rev.h"
#include "common/singleton.h"
#include "common/string_util.h"
#include "core/debug_state.h"
#include "core/debugger.h"
#include "core/devtools/widget/module_list.h"
#include "core/dll_mods.h"
#include "core/emulator_settings.h"
#include "core/emulator_state.h"
#include "core/file_format/npbind.h"
#include "core/file_format/psf.h"
#include "core/file_format/trp.h"
#include "core/file_sys/fs.h"
#include "core/file_sys/storage_scheduler.h"
#include "core/libraries/disc_map/disc_map.h"
#include "core/libraries/font/font.h"
#include "core/libraries/font/fontft.h"
#include "core/libraries/jpeg/jpegenc.h"
#include "core/libraries/kernel/kernel.h"
#include "core/libraries/libc_internal/libc_internal.h"
#include "core/libraries/libpng/pngenc.h"
#include "core/libraries/libs.h"
#include "core/libraries/ngs2/ngs2.h"
#include "core/libraries/network/http_host_overrides.h"
#include "core/libraries/np/np_handler/np_handler.h"
#include "core/libraries/np/np_trophy.h"
#include "core/libraries/rtc/rtc.h"
#include "core/libraries/save_data/save_backup.h"
#include "core/libraries/usbd/usbstorage.h"
#include "core/linker.h"
#include "core/memory/kernel.h"
#include "core/user_settings.h"
#include "emulator.h"
#include "video_core/cache_storage.h"
#include "video_core/renderdoc.h"

#ifdef _WIN32
#include <WinSock2.h>
#endif

#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

Frontend::WindowSDL* g_window = nullptr;

namespace Core {

Emulator::Emulator() {
#ifdef _WIN32
    Common::NtApi::Initialize();
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
    SetErrorMode(SetErrorMode(0) | SEM_NOGPFAULTERRORBOX);
    WORD versionWanted = MAKEWORD(2, 2);
    WSADATA wsaData;
    WSAStartup(versionWanted, &wsaData);
#endif
}

Emulator::~Emulator() {}

void Emulator::Shutdown() {
    static bool exit_done = false;
    static std::mutex exit_mutex;
    std::scoped_lock l{exit_mutex};
    if (exit_done) {
        return;
    }
    if (Core::FileSys::GetApp0StorageScheduler().IsEnabled()) {
        const auto storage_stats = Core::FileSys::GetApp0StorageScheduler().GetStats();
        LOG_DEBUG(
            Kernel_Fs,
            "app0 HDD summary: bytes={} chunks={} sequential={} positioned={} modeled_wait_ms={} "
            "oversleep_ms={} host_overrun_ms={} host_wait_ms={} prefetched={} demand={} "
            "max_staging={} max_queue={}",
            storage_stats.bytes_read, storage_stats.chunks, storage_stats.sequential_chunks,
            storage_stats.positioned_chunks, storage_stats.modeled_wait_ns / 1'000'000,
            storage_stats.timer_oversleep_ns / 1'000'000, storage_stats.host_overrun_ns / 1'000'000,
            storage_stats.host_wait_ns / 1'000'000, storage_stats.prefetched_chunks,
            storage_stats.demand_chunks, storage_stats.max_staging_buffers,
            storage_stats.max_queue_depth);
    }
    const auto* elf_info = Common::Singleton<Common::ElfInfo>::Instance();
    if (elf_info->initialized) {
        UpdatePlayTime(std::string(elf_info->GameSerial()));
    }
    if (controllers) {
        controllers->Cleanup();
    }
}

s32 ReadCompiledSdkVersion(const std::string& guest_or_host_path) {
    auto* mnt = Common::Singleton<Core::FileSys::MntPoints>::Instance();
    std::unique_ptr<Core::FileSys::IFile> handle;
    if (!guest_or_host_path.empty() && guest_or_host_path.front() == '/') {
        handle = mnt->Open(guest_or_host_path, /*writable=*/false);
    }

    Core::Loader::Elf elf;
    if (handle) {
        elf.Open(std::move(handle));
    } else {
        elf.Open(std::filesystem::path{guest_or_host_path});
    }

    if (!elf.IsElfFile()) {
        return 0;
    }
    return 0;
}

// Host-path port of upstream's ExtractTrophies. Maps each trophyNN.trp to its NP comm id,
// extracts it to TrophyDir/<npcommid>/{Icons,Xml} and creates each user's progress file
// (<home>/<user_id>/trophy/<npcommid>.xml). If the old fork already unlocked trophies for this
// game (MetaData/<serial>/TrophyFiles/trophyNN/Xml/TROP.XML), that file seeds the progress.
static std::map<s32, std::string> ExtractTrophies(const std::filesystem::path& npbind_host,
                                                  const std::filesystem::path& trophy_dir_host,
                                                  const std::filesystem::path& legacy_dir) {
    std::map<s32, std::string> trophy_index_map{};

    NPBindFile npbind;
    if (npbind_host.empty() || !npbind.Load(npbind_host.string())) {
        LOG_WARNING(Common_Filesystem, "Failed to load npbind.dat file");
        return trophy_index_map;
    }
    const auto np_comm_ids = npbind.GetNpCommIds();
    if (np_comm_ids.empty()) {
        LOG_WARNING(Common_Filesystem, "No NPCommIDs in npbind.dat");
        return trophy_index_map;
    }
    Common::ElfInfo::Instance().SetNpCommIds(np_comm_ids);

    std::error_code ec;
    if (trophy_dir_host.empty() || !std::filesystem::is_directory(trophy_dir_host, ec)) {
        LOG_WARNING(Common_Filesystem, "Game does not contain a trophy directory");
        return trophy_index_map;
    }

    const std::string pattern = "trophy";
    for (const auto& entry : std::filesystem::directory_iterator(trophy_dir_host, ec)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const std::string name_lower = Common::ToLower(entry.path().filename().string());
        if (!name_lower.ends_with(".trp")) {
            continue;
        }
        const std::string stem = name_lower.substr(0, name_lower.size() - 4);
        if (!stem.starts_with(pattern)) {
            continue;
        }
        s32 trophy_index;
        try {
            trophy_index = std::stoi(stem.substr(pattern.length()));
        } catch (...) {
            continue;
        }
        if (static_cast<s32>(np_comm_ids.size()) <= trophy_index) {
            LOG_WARNING(Common_Filesystem, "Trophy index {} does not have a corresponding NPCommId",
                        trophy_index);
            continue;
        }

        const std::string np_comm_id = np_comm_ids[trophy_index];
        trophy_index_map[trophy_index] = np_comm_id;

        const auto trophy_output_dir =
            Common::FS::GetUserPath(Common::FS::PathType::TrophyDir) / np_comm_id;
        if (!std::filesystem::exists(trophy_output_dir)) {
            // The TRP extractor checks for a lowercase ".trp" extension.
            std::filesystem::path trp_source = entry.path();
            std::filesystem::path temp_copy;
            if (trp_source.extension() != ".trp") {
                temp_copy = std::filesystem::temp_directory_path() / (np_comm_id + ".trp");
                std::filesystem::copy_file(trp_source, temp_copy,
                                           std::filesystem::copy_options::overwrite_existing, ec);
                trp_source = temp_copy;
            }
            TRP trp;
            const bool ok = trp.Extract(trp_source, np_comm_id, trophy_output_dir);
            if (!temp_copy.empty()) {
                std::filesystem::remove(temp_copy, ec);
            }
            if (!ok) {
                LOG_ERROR(Loader, "Couldn't extract trophy file {}", entry.path().string());
                continue;
            }
        }

        const auto legacy_trop =
            legacy_dir / fmt::format("trophy{:02d}", trophy_index) / "Xml" / "TROP.XML";
        const auto tropconf = trophy_output_dir / "Xml" / "TROPCONF.XML";
        for (const User& user : UserManagement.GetAllUsers()) {
            const auto user_trophy_file = EmulatorSettings.GetHomeDir() /
                                          std::to_string(user.user_id) / "trophy" /
                                          (np_comm_id + ".xml");
            if (std::filesystem::exists(user_trophy_file)) {
                continue;
            }
            std::filesystem::create_directories(user_trophy_file.parent_path(), ec);
            const auto& source = std::filesystem::exists(legacy_trop) ? legacy_trop : tropconf;
            std::filesystem::copy_file(source, user_trophy_file, ec);
            if (ec) {
                LOG_ERROR(Loader, "Failed to copy {} to {}: {}", source.string(),
                          user_trophy_file.string(), ec.message());
            }
        }
    }

    if (trophy_index_map.empty()) {
        LOG_WARNING(Common_Filesystem, "No usable trophy files found in {}",
                    trophy_dir_host.string());
    }
    return trophy_index_map;
}

// Archive-backed games have no host path for their files, so code that needs real files reads
// them from a copy made through the mount (which also honours update overlays).
static std::filesystem::path MaterializeGuestPath(Core::FileSys::MntPoints* mnt,
                                                  const std::string& guest_path,
                                                  const std::filesystem::path& host_root) {
    std::error_code ec;
    const auto host_path = mnt->GetHostPath(guest_path);
    if (!host_path.empty() && std::filesystem::exists(host_path, ec)) {
        return host_path;
    }
    if (!mnt->Exists(guest_path)) {
        return host_path;
    }
    const auto dest = host_root / guest_path.substr(1);
    if (mnt->IsDirectory(guest_path)) {
        std::filesystem::create_directories(dest, ec);
        if (auto dir = mnt->OpenDir(guest_path)) {
            Core::FileSys::DirEntry entry;
            while (dir->Next(entry)) {
                if (entry.name == "." || entry.name == "..") {
                    continue;
                }
                MaterializeGuestPath(mnt, guest_path + "/" + entry.name, host_root);
            }
        }
        return dest;
    }
    const auto data = mnt->ReadFile(guest_path);
    if (!data) {
        return host_path;
    }
    std::filesystem::create_directories(dest.parent_path(), ec);
    std::ofstream out(dest, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data->data()),
              static_cast<std::streamsize>(data->size()));
    return out.good() ? dest : host_path;
}

static std::vector<std::filesystem::path> GetActiveModFolders(const std::string& serial) {
    const auto mods_root = Common::FS::GetUserPath(Common::FS::PathType::ModsFolder) / serial;
    const auto active_dir = mods_root / "Active";

    std::error_code ec;
    std::set<std::string> unordered;
    for (const auto& entry : std::filesystem::directory_iterator(active_dir, ec)) {
        if (entry.is_directory(ec)) {
            unordered.insert(Common::FS::PathToUTF8String(entry.path().filename()));
        }
    }

    std::vector<std::string> ordered;
    std::ifstream order_file(mods_root / "load_order.txt");
    std::string line;
    while (std::getline(order_file, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (unordered.erase(line) > 0) {
            ordered.push_back(line);
        }
    }

    const auto to_path = [&](const std::string& name) {
        return active_dir / std::u8string{name.begin(), name.end()};
    };
    std::vector<std::filesystem::path> folders;
    for (const auto& name : unordered) {
        folders.push_back(to_path(name));
    }
    for (const auto& name : ordered) {
        folders.push_back(to_path(name));
    }
    return folders;
}

void Emulator::Run(std::filesystem::path file, std::vector<std::string> args,
                   std::optional<std::filesystem::path> p_game_folder) {
    Common::SetCurrentThreadName("shadPS4:Main");
    if (waitForDebuggerBeforeRun) {
        Debugger::WaitForDebuggerAttach();
    }

    if (std::filesystem::is_directory(file)) {
        file /= "eboot.bin";
    }

    std::filesystem::path game_folder;

    // Archive detection.
    std::filesystem::path archive_path;
    std::filesystem::path archive_inner;
    {
        std::filesystem::path accum;
        bool found = false;
        for (const auto& comp : file) {
            if (!found) {
                accum /= comp;
                if (comp.extension() == ".zar") {
                    found = true;
                    archive_path = accum;
                }
            } else {
                archive_inner /= comp;
            }
        }
        // Only treat it as an archive if the .zar element is a real file.
        if (found && !std::filesystem::is_regular_file(archive_path)) {
            found = false;
        }
        if (found && archive_inner.empty()) {
            archive_inner = "eboot.bin";
        }
    }
    const bool from_archive = !archive_path.empty();

    const auto rebase_to_base_game = [](std::filesystem::path& folder) {
        if (const auto base = FileSys::BaseGameFromOverlay(folder)) {
            if (const auto resolved = FileSys::ResolveGameRoot(*base)) {
                LOG_INFO(Loader, "Launched from overlay {}, using base game {} as /app0",
                         folder.string(), resolved->string());
                folder = *resolved;
            } else {
                LOG_WARNING(Loader, "Launched from overlay {} but no base game was found",
                            folder.string());
            }
        }
    };

    std::filesystem::path eboot_name;

    if (from_archive) {
        game_folder = archive_path;
        file = archive_path / archive_inner;
        eboot_name = archive_inner;
        rebase_to_base_game(game_folder);
    }

    if (!from_archive) {
        if (p_game_folder.has_value()) {
            game_folder = p_game_folder.value();
            eboot_name = std::filesystem::relative(file, game_folder);
        } else {
            game_folder = file.parent_path();
            eboot_name = std::filesystem::relative(file, game_folder);
            rebase_to_base_game(game_folder);
        }
    }

    // Applications expect to be run from /app0 so mount the file's parent path as app0.
    auto* mnt = Common::Singleton<Core::FileSys::MntPoints>::Instance();
    mnt->Mount(game_folder, "/app0", true);
    mnt->Mount(game_folder, "/hostapp", true);

    std::string id;
    std::string title;
    std::string app_version;
    u32 sdk_version;
    u32 fw_version;
    bool param_sfo_exists = false;
    Common::PSFAttributes psf_attributes{};

    if (auto psf_handle = mnt->Open("/app0/sce_sys/param.sfo", /*writable=*/false)) {
        std::vector<u8> psf_buf(psf_handle->Size());
        if (psf_handle->Read(psf_buf.data(), psf_buf.size()) == static_cast<s64>(psf_buf.size())) {
            auto* param_sfo = Common::Singleton<PSF>::Instance();
            ASSERT_MSG(param_sfo->Open(psf_buf), "Failed to open param.sfo");
            param_sfo_exists = true;

            const auto content_id = param_sfo->GetString("CONTENT_ID");
            const auto title_id = param_sfo->GetString("TITLE_ID");
            if (content_id.has_value() && !content_id->empty()) {
                id = std::string(*content_id, 7, 9);
            } else if (title_id.has_value()) {
                id = *title_id;
            }
            title = param_sfo->GetString("TITLE").value_or("Unknown title");
            fw_version = param_sfo->GetInteger("SYSTEM_VER").value_or(0x4700000);
            app_version = param_sfo->GetString("APP_VER").value_or("Unknown version");
            if (const auto raw_attributes = param_sfo->GetInteger("ATTRIBUTE")) {
                psf_attributes.raw = *raw_attributes;
            }

            // Extract sdk version from pubtool info.
            std::string_view pubtool_info =
                param_sfo->GetString("PUBTOOLINFO").value_or("Unknown value");
            u64 sdk_ver_offset = pubtool_info.find("sdk_ver");

            if (sdk_ver_offset == pubtool_info.npos) {
                // Default to using firmware version if SDK version is not found.
                sdk_version = fw_version;
            } else {
                // Increment offset to account for sdk_ver= part of string.
                sdk_ver_offset += 8;
                u64 sdk_ver_len = pubtool_info.find(",", sdk_ver_offset);
                if (sdk_ver_len == pubtool_info.npos) {
                    // If there's no more commas, this is likely the last entry of pubtool info.
                    // Use string length instead.
                    sdk_ver_len = pubtool_info.size();
                }
                sdk_ver_len -= sdk_ver_offset;
                std::string sdk_ver_string =
                    pubtool_info.substr(sdk_ver_offset, sdk_ver_len).data();
                // Number is stored in base 16.
                sdk_version = std::stoi(sdk_ver_string, nullptr, 16);
            }
        }
    }

    if (!id.empty() && FileSys::MntPoints::enable_mods) {
        mnt->MountMods(GetActiveModFolders(id));
    }

    Core::FileSys::GetApp0StorageScheduler().Configure(Config::getApp0ReadBandwidthMibps());
    // Switch to configured log
    Config::getSeparateLogFilesEnabled() ? id + ".log" : "shad_log.txt";

    auto guest_eboot_path = "/app0/" + eboot_name.generic_string();

    auto& game_info = Common::ElfInfo::Instance();
    game_info.initialized = true;
    game_info.game_serial = id;
    game_info.title = title;
    game_info.app_ver = app_version;
    game_info.firmware_ver = fw_version & 0xFFF00000;
    game_info.raw_firmware_ver = fw_version;
    game_info.sdk_ver = ReadCompiledSdkVersion(guest_eboot_path);
    game_info.psf_attributes = psf_attributes;

    if (auto splash = mnt->ReadFile("/app0/sce_sys/pic1.png")) {
        game_info.splash_data = std::move(*splash);
    } else {
        LOG_INFO(Loader, "No splash image found at /app0/sce_sys/pic1.png");
    }

    game_info.game_folder = game_folder;
    const auto archive_files_root =
        Common::FS::GetUserPath(Common::FS::PathType::CacheDir) / "zar_meta" / id;
    std::filesystem::path npbindPath =
        MaterializeGuestPath(mnt, "/app0/sce_sys/npbind.dat", archive_files_root);
    std::filesystem::path trophyDir =
        MaterializeGuestPath(mnt, "/app0/sce_sys/trophy", archive_files_root);
    Config::load(Common::FS::GetUserPath(Common::FS::PathType::CustomConfigs) / (id + ".toml"),
                 true);

    if (!id.empty() && Config::getSeparateLogFilesEnabled()) {
        Common::Log::Initialize(id + ".log");
    } else {
        Common::Log::Initialize();
    }
    Common::Log::Start();
    if (!mnt->Exists(guest_eboot_path)) {
        LOG_CRITICAL(Loader, "eboot.bin does not exist: {}", guest_eboot_path);
        std::quick_exit(0);
    }

    LOG_INFO(Loader, "Starting shadps4 emulator v{} ", Common::g_version);
    LOG_INFO(Loader, "Revision {}", Common::g_scm_rev);
    LOG_INFO(Loader, "Branch {}", Common::g_scm_branch);
    LOG_INFO(Loader, "Description {}", Common::g_scm_desc);
    LOG_INFO(Loader, "Remote {}", Common::g_scm_remote_url);

    const bool has_game_config = std::filesystem::exists(
        Common::FS::GetUserPath(Common::FS::PathType::CustomConfigs) / (id + ".toml"));
    LOG_INFO(Config, "Game-specific config exists: {}", has_game_config);

    LOG_INFO(Config, "General LogType: {}", Config::getLogType());
    LOG_INFO(Config, "General isIdenticalLogGrouped: {}", Config::groupIdenticalLogs());
    LOG_INFO(Config, "General isNeo: {}", Config::isNeoModeConsole());
    LOG_INFO(Config, "General isDevKit: {}", Config::isDevKitConsole());
    LOG_INFO(Config, "General isConnectedToNetwork: {}", Config::getIsConnectedToNetwork());
    LOG_INFO(Config, "General isShadNetEnabled: {}", Config::getShadNetEnabled(0));
    LOG_INFO(Config, "GPU isNullGpu: {}", Config::nullGpu());
    LOG_INFO(Config, "GPU readbackSpeed: {}", magic_enum::enum_name(Config::readbackSpeed()));
    LOG_INFO(Config, "GPU readbackLinearImages: {}", Config::getReadbackLinearImages());
    LOG_INFO(Config, "GPU directMemoryAccess: {}", Config::directMemoryAccess());
    LOG_INFO(Config, "GPU shouldDumpShaders: {}", Config::dumpShaders());
    LOG_INFO(Config, "GPU vblankFrequency: {}", Config::vblankFreq());
    LOG_INFO(Config, "GPU shouldCopyGPUBuffers: {}", Config::copyGPUCmdBuffers());
    LOG_INFO(Config, "Vulkan gpuId: {}", Config::getGpuId());
    LOG_INFO(Config, "Vulkan vkValidation: {}", Config::vkValidationEnabled());
    LOG_INFO(Config, "Vulkan vkValidationCore: {}", Config::vkValidationCoreEnabled());
    LOG_INFO(Config, "Vulkan vkValidationSync: {}", Config::vkValidationSyncEnabled());
    LOG_INFO(Config, "Vulkan vkValidationGpu: {}", Config::vkValidationGpuEnabled());
    LOG_INFO(Config, "Vulkan crashDiagnostics: {}", Config::getVkCrashDiagnosticEnabled());
    LOG_INFO(Config, "Vulkan hostMarkers: {}", Config::getVkHostMarkersEnabled());
    LOG_INFO(Config, "Vulkan guestMarkers: {}", Config::getVkGuestMarkersEnabled());
    LOG_INFO(Config, "Vulkan rdocEnable: {}", Config::isRdocEnabled());
    hwinfo::Memory ram;
    hwinfo::OS os;
    const auto cpus = hwinfo::getAllCPUs();
    for (const auto& cpu : cpus) {
        LOG_INFO(Config, "CPU Model: {}", cpu.modelName());
        LOG_INFO(Config, "CPU Physical Cores: {}, Logical Cores: {}", cpu.numPhysicalCores(),
                 cpu.numLogicalCores());
    }
    LOG_INFO(Config, "Total RAM: {} GB", std::round(ram.total_Bytes() / pow(1024, 3)));
    LOG_INFO(Config, "Operating System: {}", os.name());

    if (param_sfo_exists) {
        LOG_INFO(Loader, "Game id: {} Title: {}", id, title);
        LOG_INFO(Loader, "Fw: {:#x} App Version: {}", fw_version, app_version);
        LOG_INFO(Loader, "param.sfo SDK version: {:#x}", sdk_version);
        LOG_INFO(Loader, "eboot SDK version: {:#x}", game_info.sdk_ver);
        LOG_INFO(Loader, "PSVR Supported: {}", (bool)psf_attributes.support_ps_vr.Value());
        LOG_INFO(Loader, "PSVR Required: {}", (bool)psf_attributes.require_ps_vr.Value());
    }
    if (!args.empty()) {
        const auto argc = std::min<size_t>(args.size(), 32);
        for (auto i = 0; i < argc; i++) {
            LOG_INFO(Loader, "Game argument {}: {}", i, args[i]);
        }
        if (args.size() > 32) {
            LOG_ERROR(Loader, "Too many game arguments, only passing the first 32");
        }
    } else {
        args.insert(args.begin(), guest_eboot_path);
    }

    std::vector<std::string> modSuffixes = {"-mods", "-MODS", "-Mods"};
    bool foundMods = false;

    for (const auto& suffix : modSuffixes) {
        const auto mods_folder = FileSys::OverlayPath(game_folder, suffix);
        if (std::filesystem::exists(mods_folder) && !std::filesystem::is_empty(mods_folder)) {
            LOG_INFO(Loader, "Files found in game mods folder: {}", mods_folder.string());
            foundMods = true;
            break;
        }
    }

    Common::Singleton<FileSys::HandleTable>::Instance()->CreateStdHandles();

    memory = Core::Memory::Instance();
    controllers = Common::Singleton<Input::GameControllers>::Instance();
    linker = Common::Singleton<Core::Linker>::Instance();

    VideoCore::LoadRenderDoc();

    if (!id.empty()) {
        MemoryPatcher::g_game_serial = id;

        // Old per-serial extraction, still used by the Qt trophy viewer.
        const auto legacyTrophyDir =
            Common::FS::GetUserPath(Common::FS::PathType::MetaDataDir) / id / "TrophyFiles";
        if (!std::filesystem::exists(legacyTrophyDir)) {
            TRP trp;
            const auto trophy_game_root = Core::FileSys::IsZArchiveFile(game_folder)
                                              ? trophyDir.parent_path().parent_path()
                                              : game_folder;
            if (!trp.Extract(trophy_game_root, id)) {
                LOG_ERROR(Loader, "Couldn't extract trophies");
            }
        }

        // NP trophy code: extract per NP comm id and build the trophy index map.
        game_info.trophy_index_map = ExtractTrophies(npbindPath, trophyDir, legacyTrophyDir);
    }
    if (Config::getShaderSkipsEnabled()) {
        Config::SetSkippedShaderHashes("Default");
        Config::SetSkippedShaderHashes(id);
    }

    std::string game_title = fmt::format("{} - {} <{}>", id, title, app_version);
    std::string window_title = "";
    std::string remote_url(Common::g_scm_remote_url);
    std::string remote_host = Common::GetRemoteNameFromLink();
    if (Common::g_is_release) {
        if (remote_host == "shadps4-emu" || remote_url.length() == 0) {
            window_title = fmt::format("shadPS4 v{} | {}", Common::g_version, game_title);
        } else {
            window_title =
                fmt::format("shadPS4 {}/v{} | {}", remote_host, Common::g_version, game_title);
        }
    } else {
        if (remote_host == "shadps4-emu" || remote_url.length() == 0) {
            window_title = fmt::format("shadPS4 v{} {} {} | {}", Common::g_version,
                                       Common::g_scm_branch, Common::g_scm_desc, game_title);
        } else {
            window_title = fmt::format("shadPS4 v{} {}/{} {} | {}", Common::g_version, remote_host,
                                       Common::g_scm_branch, Common::g_scm_desc, game_title);
        }
    }
    window = std::make_unique<Frontend::WindowSDL>(
        Config::getWindowWidth(), Config::getWindowHeight(), controllers, window_title);

    g_window = window.get();

    if (auto icon = mnt->ReadFile("/app0/sce_sys/icon0.png")) {
        window->SetIcon(*icon);
    } else {
        window->SetIcon({});
    }

    const auto& mount_data_dir = Common::FS::GetUserPath(Common::FS::PathType::GameDataDir) / id;
    if (!std::filesystem::exists(mount_data_dir)) {
        std::filesystem::create_directory(mount_data_dir);
    }
    mnt->Mount(mount_data_dir, "/data");

    // Mounting temp folders
    const auto& mount_temp_dir = Common::FS::GetUserPath(Common::FS::PathType::TempDataDir) / id;
    if (std::filesystem::exists(mount_temp_dir)) {
        std::filesystem::remove_all(mount_temp_dir);
    }
    std::filesystem::create_directory(mount_temp_dir);
    mnt->Mount(mount_temp_dir, "/temp0");
    mnt->Mount(mount_temp_dir, "/temp");

    const auto& mount_download_dir =
        Common::FS::GetUserPath(Common::FS::PathType::DownloadDir) / id;
    if (!std::filesystem::exists(mount_download_dir)) {
        std::filesystem::create_directory(mount_download_dir);
    }
    mnt->Mount(mount_download_dir, "/download0");

    const auto mount_usb_dir = Libraries::UsbStorage::GetUsbMountPath();
    std::error_code ec_usb;
    std::filesystem::create_directories(mount_usb_dir, ec_usb);
    mnt->Mount(mount_usb_dir, "/mnt/usb0");

    const auto& mount_captures_dir = Common::FS::GetUserPath(Common::FS::PathType::CapturesDir);
    if (!std::filesystem::exists(mount_captures_dir)) {
        std::filesystem::create_directory(mount_captures_dir);
    }
    VideoCore::SetOutputDir(mount_captures_dir, id);

    const auto& fonts_dir = Config::getFontsPath();
    if (!std::filesystem::exists(fonts_dir)) {
        std::filesystem::create_directory(fonts_dir);
    }

    const char* sandbox_root = Libraries::Kernel::sceKernelGetFsSandboxRandomWord();
    std::string guest_font_dir = "/";
    guest_font_dir.append(sandbox_root).append("/common/font");
    const auto& host_font_dir = fonts_dir / "font";
    if (!std::filesystem::exists(host_font_dir)) {
        std::filesystem::create_directory(host_font_dir);
    }
    mnt->Mount(host_font_dir, guest_font_dir);

    guest_font_dir.append("2");
    const auto& host_font2_dir = fonts_dir / "font2";
    if (!std::filesystem::exists(host_font2_dir)) {
        std::filesystem::create_directory(host_font2_dir);
    }
    mnt->Mount(host_font2_dir, guest_font_dir);

    if (std::filesystem::is_empty(host_font_dir) || std::filesystem::is_empty(host_font2_dir)) {
        LOG_WARNING(Loader, "No dumped system fonts, expect missing text or instability");
    }

    Libraries::InitHLELibs(&linker->GetHLESymbols());

    std::jthread init_thread{[&, this]() {
        // Load the module with the linker.
        if (linker->LoadModule(guest_eboot_path) == -1) {
            LOG_CRITICAL(Loader, "Failed to load game's eboot.bin: {}", guest_eboot_path);
            std::quick_exit(0);
        }

        // DLL mods (user/mods/<mod>/mod.json, e.g. BBSC) go in once the game's code is in memory,
        // before it runs.
        Core::DllMods::ApplyEnvironment(id);
        Core::DllMods::LoadEnabledDlls(id);

        LoadSystemModules(game_info.game_serial);

        mnt->IterateDirectory("/app0/sce_module", [this](const auto& path, const auto is_file) {
            if (is_file) {
                LOG_INFO(Loader, "Loading {}", fmt::UTF(path.u8string()));
                linker->LoadModule(path);
            }
        });

#ifdef ENABLE_DISCORD_RPC
        // Discord RPC
        if (Config::getEnableDiscordRPC()) {
            auto* rpc = Common::Singleton<DiscordRPCHandler::RPC>::Instance();
            if (rpc->getRPCEnabled() == false) {
                rpc->init();
            }
            rpc->setStatusPlaying(game_info.title, id);
        }
#endif

        Libraries::Http::SetHostOverridesTitleId(id);

        if (!id.empty()) {
            start_time = std::chrono::steady_clock::now();

            play_time_thread = std::jthread([this, id](std::stop_token stop) {
                while (Common::StoppableTimedWait(stop, std::chrono::seconds(60))) {
                    UpdatePlayTime(id);
                    start_time = std::chrono::steady_clock::now();
                }
            });
        }

        linker->Execute(args);
    }};

    window->InitTimers();
    while (window->IsOpen()) {
        window->WaitEvent();
    }

    UpdatePlayTime(id);
    Storage::DataBase::Instance().Close();

    std::quick_exit(0);
}

void Emulator::Restart(std::filesystem::path eboot_path, const std::vector<std::string>& guest_args,
                       std::filesystem::path game_root) {
    std::vector<std::string> args;

    // 1. Declare variables in the outer scope
    std::filesystem::path game_folder;
    bool from_archive = false;

    // 2. Assign values based on the condition
    if (!game_root.empty()) {
        game_folder = game_root;
        // Optionally check archive status here if game_root could be an archive
        from_archive =
            std::filesystem::is_regular_file(game_folder) && game_folder.extension() == ".zar";
    } else {
        auto& game_info = Common::ElfInfo::Instance();
        game_folder = game_info.GetGameFolder();
        from_archive =
            std::filesystem::is_regular_file(game_folder) && game_folder.extension() == ".zar";
    }

    args.push_back("--log-append");

    // 3. Variables are now safely accessible here
    if (from_archive) {
        // Archive-backed base game: relaunch by pointing --game at the
        // .zar itself. Run() re-detects the extension and re-mounts it.
        std::filesystem::path relaunch = game_folder;
        std::string guest = Common::FS::PathToUTF8String(eboot_path);
        for (const std::string_view prefix : {"/app0/", "/hostapp/"}) {
            if (guest.starts_with(prefix)) {
                guest.erase(0, prefix.size());
                break;
            }
        }
        if (!guest.empty() && guest != "eboot.bin") {
            relaunch /= guest;
        }

        args.push_back("--game");
        args.push_back(Common::FS::PathToUTF8String(relaunch));
    } else {
        auto mnt = Common::Singleton<Core::FileSys::MntPoints>::Instance();
        auto game_path = mnt->GetHostPath("/app0");

        args.push_back("--game");
        args.push_back(Common::FS::PathToUTF8String(eboot_path));

        args.push_back("--override-root");
        args.push_back(Common::FS::PathToUTF8String(game_path));
    }

    if (FileSys::MntPoints::ignore_game_patches) {
        args.push_back("--ignore-game-patch");
    }

    if (!MemoryPatcher::patch_file.empty()) {
        args.push_back("--patch");
        args.push_back(MemoryPatcher::patch_file);
    }
    args.push_back("--wait-for-pid");
    args.push_back(std::to_string(Debugger::GetCurrentPid()));

    if (waitForDebuggerBeforeRun) {
        args.push_back("--wait-for-debugger");
    }

    if (guest_args.size() > 0) {
        args.push_back("--");
        for (const auto& arg : guest_args) {
            args.push_back(arg);
        }
    }

    Libraries::SaveData::Backup::StopThread();
    Relaunch(std::move(args));
}

[[noreturn]] void Emulator::Relaunch(std::vector<std::string> args) {
    const auto guest_args = std::find(args.begin(), args.end(), "--");
    args.insert(guest_args, {"--wait-for-pid", std::to_string(Debugger::GetCurrentPid())});

    LOG_INFO(Common, "Relaunching the emulator with args: {}", fmt::join(args, " "));
    Common::Log::Denitializer();

    auto& ipc = IPC::Instance();

    if (ipc.IsEnabled()) {
        ipc.SendRestart(args);
        while (true) {
            std::this_thread::sleep_for(std::chrono::minutes(1));
        }
    }
#if defined(_WIN32)
    std::wstring cmdline;
    // Emulator executable
    const auto executable = Common::UTF8ToUTF16W(executableName);
    cmdline += L"\"";
    cmdline += executable;
    cmdline += L"\"";
    for (const auto& arg : args) {
        cmdline += L" \"";
        cmdline += Common::UTF8ToUTF16W(arg);
        cmdline += L"\"";
    }
    cmdline += L'\0';

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    bool success = CreateProcessW(executable.c_str(), cmdline.data(), nullptr, nullptr, TRUE, 0,
                                  nullptr, nullptr, &si, &pi);

    if (!success) {
        std::cerr << "Failed to restart game: {}" << GetLastError() << std::endl;
        std::quick_exit(1);
    }

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
#elif defined(__APPLE__) || defined(__linux__)
    std::vector<char*> argv;

    argv.push_back(const_cast<char*>(executableName));

    for (const auto& arg : args) {
        argv.push_back(const_cast<char*>(arg.c_str()));
    }
    argv.push_back(nullptr);

    pid_t pid = fork();
    if (pid == 0) {
        execvp(executableName, argv.data());
        std::cerr << "Failed to restart game: execvp failed" << std::endl;
        std::quick_exit(1);
    } else if (pid < 0) {
        std::cerr << "Failed to restart game: fork failed" << std::endl;
        std::quick_exit(1);
    }
#else
#error "Unsupported platform"
#endif

    std::quick_exit(0);
}

void Emulator::LoadSystemModules(const std::string& game_serial) {
    constexpr auto ModulesToLoad = std::to_array<SysModules>(
        {{"libSceNgs2.sprx", &Libraries::Ngs2::RegisterLib},
         {"libSceUlt.sprx", nullptr},
         {"libSceRtc.sprx", &Libraries::Rtc::RegisterLib},
         {"libSceJpegDec.sprx", nullptr},
         {"libSceJpegEnc.sprx", &Libraries::JpegEnc::RegisterLib},
         {"libScePngEnc.sprx", &Libraries::PngEnc::RegisterLib},
         {"libSceJson.sprx", nullptr},
         {"libSceJson2.sprx", nullptr},
         {"libSceLibcInternal.sprx", &Libraries::LibcInternal::RegisterLib},
         {"libSceCesCs.sprx", nullptr},
         {"libSceAudiodec.sprx", nullptr},
         {"libSceFont.sprx", &Libraries::Font::RegisterLib},
         {"libSceFontFt.sprx", &Libraries::FontFt::RegisterLib},
         {"libSceFreeTypeOt.sprx", nullptr}});

    std::vector<std::filesystem::path> found_modules;
    const auto& sys_module_path = Config::getSysModulesPath();
    for (const auto& entry : std::filesystem::directory_iterator(sys_module_path)) {
        found_modules.push_back(entry.path());
    }
    for (const auto& [module_name, init_func] : ModulesToLoad) {
        const auto it = std::ranges::find_if(
            found_modules, [&](const auto& path) { return path.filename() == module_name; });
        if (it != found_modules.end()) {
            LOG_INFO(Loader, "Loading {}", it->string());
            if (linker->LoadModule(*it) != -1) {
                continue;
            }
        }
        if (init_func) {
            LOG_INFO(Loader, "Can't Load {} switching to HLE", module_name);
            init_func(&linker->GetHLESymbols());
        } else {
            LOG_INFO(Loader, "No HLE available for {} module", module_name);
        }
    }
    if (!game_serial.empty() && std::filesystem::exists(sys_module_path / game_serial)) {
        for (const auto& entry :
             std::filesystem::directory_iterator(sys_module_path / game_serial)) {
            LOG_INFO(Loader, "Loading {} from game serial file {}", entry.path().string(),
                     game_serial);
            linker->LoadModule(entry.path());
        }
    }
}

void Emulator::UpdatePlayTime(const std::string& serial) {
    const auto user_dir = Common::FS::GetUserPath(Common::FS::PathType::UserDir);
    const auto filePath = (user_dir / "play_time.txt").string();

    std::ifstream in(filePath);
    if (!in && !std::ofstream(filePath)) {
        LOG_INFO(Loader, "Error opening play_time.txt");
        return;
    }

    auto end_time = std::chrono::steady_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(end_time - start_time);
    int total_seconds = static_cast<int>(duration.count());

    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) {
        lines.push_back(line);
    }
    in.close();

    int accumulated_seconds = 0;
    bool found = false;

    for (const auto& l : lines) {
        std::istringstream iss(l);
        std::string s, time_str;
        if (iss >> s >> time_str && s == serial) {
            int h, m, s_;
            char c1, c2;
            std::istringstream ts(time_str);
            if (ts >> h >> c1 >> m >> c2 >> s_ && c1 == ':' && c2 == ':') {
                accumulated_seconds = h * 3600 + m * 60 + s_;
                found = true;
                break;
            }
        }
    }

    accumulated_seconds += total_seconds;
    int hours = accumulated_seconds / 3600;
    int minutes = (accumulated_seconds % 3600) / 60;
    int seconds = accumulated_seconds % 60;

    std::string playTimeSaved = fmt::format("{:d}:{:02d}:{:02d}", hours, minutes, seconds);

    const std::time_t last_time_played = std::time(nullptr);

    std::ofstream outfile(filePath, std::ios::trunc);
    bool lineUpdated = false;
    for (const auto& l : lines) {
        std::istringstream iss(l);
        std::string s;
        if (iss >> s && s == serial) {
            outfile << fmt::format("{} {} {}\n", serial, playTimeSaved, last_time_played);
            lineUpdated = true;
        } else {
            outfile << l << "\n";
        }
    }

    if (!lineUpdated) {
        outfile << fmt::format("{} {} {}\n", serial, playTimeSaved, last_time_played);
    }

    LOG_INFO(Loader, "Playing time for {}: {} {}", serial, playTimeSaved, last_time_played);
}

} // namespace Core