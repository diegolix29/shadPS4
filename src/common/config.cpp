// SPDX-FileCopyrightText: Copyright 2025 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include <fmt/core.h>
#include <fmt/xchar.h>
#include <toml.hpp>

#include "common/assert.h"
#include "common/config.h"
#include "common/logging/formatter.h"
#include "common/logging/log.h"
#include "common/path_util.h"
#include "common/scm_rev.h"
#include "common/thread.h"
#include "core/emulator_settings.h"
#include "core/user_settings.h"
#include "input/input_handler.h"

using std::nullopt;
using std::optional;
using std::string;

namespace toml {
template <typename TC, typename K>
std::filesystem::path find_fs_path_or(const basic_value<TC>& v, const K& ky,
                                      std::filesystem::path opt) {
    try {
        auto str = find<std::string>(v, ky);
        if (str.empty()) {
            return opt;
        }
        std::u8string u8str(reinterpret_cast<const char8_t*>(str.data()), str.size());
        return std::filesystem::path{u8str};
    } catch (...) {
        return opt;
    }
}

// why is it so hard to avoid exceptions with this library
template <typename T>
std::optional<T> get_optional(const toml::value& v, const std::string& key) {
    if (!v.is_table())
        return std::nullopt;
    const auto& tbl = v.as_table();
    auto it = tbl.find(key);
    if (it == tbl.end())
        return std::nullopt;

    if constexpr (std::is_same_v<T, int>) {
        if (it->second.is_integer()) {
            return static_cast<s32>(toml::get<int>(it->second));
        }
    } else if constexpr (std::is_same_v<T, unsigned int>) {
        if (it->second.is_integer()) {
            return static_cast<u32>(toml::get<unsigned int>(it->second));
        }
    } else if constexpr (std::is_same_v<T, double>) {
        if (it->second.is_floating()) {
            return toml::get<T>(it->second);
        }
    } else if constexpr (std::is_same_v<T, std::string>) {
        if (it->second.is_string()) {
            return toml::get<T>(it->second);
        }
    } else if constexpr (std::is_same_v<T, bool>) {
        if (it->second.is_boolean()) {
            return toml::get<T>(it->second);
        }
    } else if constexpr (std::is_same_v<T, std::array<string, 4>>) {
        if (it->second.is_array()) {
            return toml::get<T>(it->second);
        }
    } else if constexpr (std::is_same_v<T, std::array<bool, 4>>) {
        if (it->second.is_array()) {
            return toml::get<T>(it->second);
        }
    } else if constexpr (std::is_same_v<T, Common::CpuCoreMode>) {
        if (it->second.is_integer()) {
            return static_cast<Common::CpuCoreMode>(toml::get<int>(it->second));
        }

    } else if constexpr (std::is_same_v<T, std::vector<int>>) {
        if (it->second.is_array()) {
            return toml::get<T>(it->second);
        }
    } else if constexpr (std::is_same_v<T, Config::AudioBackend>) {
        if (it->second.is_integer()) {
            return static_cast<Config::AudioBackend>(toml::get<int>(it->second));
        }
    } else if constexpr (std::is_same_v<T, Config::OpenALOutputMode>) {
        if (it->second.is_integer()) {
            return static_cast<Config::OpenALOutputMode>(toml::get<int>(it->second));
        }
    } else if constexpr (std::is_same_v<T, Config::OpenALHrtfMode>) {
        if (it->second.is_integer()) {
            return static_cast<Config::OpenALHrtfMode>(toml::get<int>(it->second));
        }
    } else {
        static_assert(false, "Unsupported type in get_optional<T>");
    }

    return std::nullopt;
}

} // namespace toml

namespace Config {

ConfigMode config_mode = ConfigMode::Default;
bool is_game_specific_context = false;

void setConfigMode(ConfigMode mode) {
    config_mode = mode;
}

void setGameSpecificContext(bool is_game_specific) {
    is_game_specific_context = is_game_specific;
}

bool isGameSpecificContext() {
    return is_game_specific_context;
}

template <typename T>
class ConfigEntry {
public:
    const T default_value;
    T base_value;
    optional<T> game_specific_value;
    ConfigEntry(const T& t = T()) : default_value(t), base_value(t), game_specific_value(nullopt) {}
    ConfigEntry operator=(const T& t) {
        base_value = t;
        return *this;
    }
    const T get() const {
        switch (config_mode) {
        case ConfigMode::Default:
            return game_specific_value.value_or(base_value);
        case ConfigMode::Global:
            return base_value;
        case ConfigMode::Clean:
            return default_value;
        default:
            UNREACHABLE();
        }
    }
    void setFromToml(const toml::value& v, const std::string& key, bool is_game_specific = false) {
        if (is_game_specific) {
            game_specific_value = toml::get_optional<T>(v, key);
        } else {
            base_value = toml::get_optional<T>(v, key).value_or(base_value);
        }
    }
    void set(const T value, bool is_game_specific = false) {
        is_game_specific ? game_specific_value = value : base_value = value;
    }
    void setDefault(bool is_game_specific = false) {
        is_game_specific ? game_specific_value = default_value : base_value = default_value;
    }
    void setTomlValue(toml::ordered_value& data, const std::string& header, const std::string& key,
                      bool is_game_specific = false) {
        if (is_game_specific) {
            data[header][key] = game_specific_value.value_or(base_value);
        } else {
            data[header][key] = base_value;
        }
    }
    // operator T() {
    //     return get();
    // }
};
// General
static ConfigEntry<bool> isNeo(false);
static ConfigEntry<bool> isDevKit(false);
static ConfigEntry<std::string> shadnet_server{"srv.shadps4.net:31313"};
static ConfigEntry<std::string> shadnet_webapi_server{"http://srv.shadps4.net:31315"};
static ConfigEntry<std::string> signaling_info{};
static ConfigEntry<bool> enable_upnp{true};
static ConfigEntry<int> p2p_port{3658}; // 0 = any free port, 3658 = default PS4 port
static ConfigEntry<bool> disable_https{false};
static ConfigEntry<bool> isShadNetEnabled(false);
static ConfigEntry<bool> isTrophyPopupDisabled(false);
static ConfigEntry<double> trophyNotificationDuration(6.0);
static ConfigEntry<std::string> logFilter("");
static ConfigEntry<std::string> logType("sync");
static ConfigEntry<std::array<std::string, 4>> userNames({
    "shadPS4",
    "shadps4-2",
    "shadPS4-3",
    "shadPS4-4",
});
static ConfigEntry<std::array<bool, 4>> playerEnabledStates({true, true, true, true});
static ConfigEntry<std::array<bool, 4>> shadNetEnabledStates({false, false, false, false});
static ConfigEntry<std::array<std::string, 4>> shadNetNpids({"", "", "", ""});
static ConfigEntry<std::array<std::string, 4>> shadNetPasswords({"", "", "", ""});
static std::string chooseHomeTab = "General";
static ConfigEntry<bool> isShowSplash(false);
static bool isAutoUpdate = false;
static ConfigEntry<bool> pauseOnUnfocus(false);
static ConfigEntry<bool> showWelcomeDialog(true);
static ConfigEntry<bool> isDisableHardcodedHotkeys(false);
static ConfigEntry<bool> homeButtonHotkey(false);
static bool isAlwaysShowChangelog = false;
static ConfigEntry<std::string> isSideTrophy("right");
static ConfigEntry<bool> isConnectedToNetwork(false);
static bool enableDiscordRPC = false;
static bool checkCompatibilityOnStartup = false;
static bool compatibilityData = false;
static bool screenshotNotificationsEnabled = true;
static std::filesystem::path sys_modules_path = {};
static bool bootGamesMenu = false;
static bool bootHubMenu = false;
static ConfigEntry<bool> restartWithBaseGame(false);

static ConfigEntry<bool> separateupdatefolder(false);
static ConfigEntry<bool> screenTipDisable(false);
static ConfigEntry<bool> fpsLimiterEnabled(false);
static std::string guiStyle = "Fusion";
static bool consoleShelfUI = true;
static std::string shelfTheme = "";
static int shelfDefaultHue = 215;
static std::string shelfThemeIndexUrl =
    "https://raw.githubusercontent.com/diegolix29/shadlix-shelf-themes/main/index.xml";
static std::string g_customBackgroundImage;
static ConfigEntry<bool> firstBootHandled(false);
static std::string version_path;
static ConfigEntry<string> httpHostOverride("localhost");
// Mirror of user/host_overrides.json, saved as the [HostOverrides] table in config.toml.
// The JSON file is the master copy: it is re-read on every global load.
static std::map<std::string, std::string> g_host_overrides;
// Entries changed from the GUI (SetHostOverride) and not saved yet. An empty value removes the
// entry. Only these are merged into host_overrides.json, so entries added by hand are kept.
static std::map<std::string, std::string> g_host_override_changes;
static std::map<std::string, std::string> CurrentHostOverrides();
static ConfigEntry<bool> enableMods(true);
static ConfigEntry<bool> enableUpdates(true);
static ConfigEntry<u32> app0_read_bandwidth_mibps(0);
static ConfigEntry<bool> app0_read_disable_time_stretching(false);
static ConfigEntry<bool> app0_read_unlimited_sequential_read_speed(false);

// Input
static ConfigEntry<int> cursorState(HideCursorState::Idle);
static ConfigEntry<int> cursorHideTimeout(5);
static ConfigEntry<bool> isMotionControlsEnabled(true);
static ConfigEntry<bool> useUnifiedInputConfig(true);
static ConfigEntry<std::string> micDevice("Default Device");
static ConfigEntry<AudioBackend> audioBackend(AudioBackend::SDL);
static ConfigEntry<std::string> defaultControllerID("");
static ConfigEntry<std::string> activeControllerID("");
static ConfigEntry<bool> backgroundControllerInput(false);
static ConfigEntry<bool> isKeyboardBindingsDisabled(false);
static ConfigEntry<bool> xCircleButtonSwap(false);
static ConfigEntry<bool> useSpecialPads[4] = {false, false, false, false};
static ConfigEntry<int> specialPadClasses[4] = {1, 1, 1, 1};
static ConfigEntry<string> mainOutputDevice("Default Device");
static ConfigEntry<string> padSpkOutputDevice("Default Device");
static ConfigEntry<OpenALOutputMode> openALOutputMode(OpenALOutputMode::OutputAuto);
static ConfigEntry<OpenALHrtfMode> openALHrtfMode(OpenALHrtfMode::HrtfAuto);
static ConfigEntry<string> openALMainOutputDevice("Default Device");
static ConfigEntry<int> extraDmemInMbytes(0);
static ConfigEntry<int> extraFmemInMbytes(0);
static ConfigEntry<bool> useHostMemoryFallback(false);
static ConfigEntry<int> memoryCompressionLevel(0);
static ConfigEntry<int> usbDeviceBackend(UsbBackendType::Real);
static ConfigEntry<s32> cameraId(-1);
static ConfigEntry<bool> imeAccessibilityEnabled(false);
static ConfigEntry<bool> imeUrlMailShortPanel(false);
static ConfigEntry<bool> useMiceAsMice(false);
static ConfigEntry<bool> useKeyboardAsKeyboard(false);

// Non-config runtime-only
static bool overrideControllerColor = false;
static int controllerCustomColorRGB[3] = {0, 0, 255};

// GPU
static ConfigEntry<u32> windowWidth(1280);
static ConfigEntry<u32> windowHeight(720);
static ConfigEntry<s32> windowPosX(SDL_WINDOWPOS_CENTERED);
static ConfigEntry<s32> windowPosY(SDL_WINDOWPOS_CENTERED);
static ConfigEntry<u32> internalScreenWidth(1280);
static ConfigEntry<u32> internalScreenHeight(720);
static ConfigEntry<int> bigPictureScale(1000);
static ConfigEntry<bool> isNullGpu(false);
static ConfigEntry<bool> shouldCopyGPUBuffers(false);
static ConfigEntry<ReadbackSpeed> readbackSpeedMode(ReadbackSpeed::Disable);
static ConfigEntry<bool> readbackLinearImagesEnabled(false);
static ConfigEntry<bool> directMemoryAccessEnabled(false);
static ConfigEntry<bool> shouldDumpShaders(false);
static ConfigEntry<bool> shouldPatchShaders(false);
static ConfigEntry<bool> inlineFetchShader(false);
static ConfigEntry<u32> vblankFrequency(60);
static ConfigEntry<bool> isFullscreen(false);
static ConfigEntry<std::string> fullscreenMode("Windowed");
static ConfigEntry<string> presentMode("Mailbox");
static ConfigEntry<bool> isHDRAllowed(false);
static ConfigEntry<bool> fsrEnabled(true);
static ConfigEntry<bool> rcasEnabled(true);

// Audio / BGM
static bool playBGM = false;
static ConfigEntry<int> rcasAttenuation(250);
static int BGMvolume = 50;

// Vulkan
static ConfigEntry<s32> gpuId(-1);
static ConfigEntry<bool> vkValidation(false);
static ConfigEntry<bool> vkValidationCore(true);
static ConfigEntry<bool> vkValidationSync(false);
static ConfigEntry<bool> vkValidationGpu(false);
static ConfigEntry<bool> vkCrashDiagnostic(false);
static ConfigEntry<bool> vkHostMarkers(false);
static ConfigEntry<bool> vkGuestMarkers(false);
static ConfigEntry<bool> rdocEnable(false);
static ConfigEntry<bool> pipelineCacheEnable(false);
static ConfigEntry<bool> pipelineCacheArchive(true);
static ConfigEntry<bool> asyncShaderCompilation(true);
// CPU
static ConfigEntry<Common::CpuCoreMode> cpuCoreMode(Common::CpuCoreMode::All);
static std::vector<u32> customCpuCores = {};
// Debug
static ConfigEntry<bool> isDebugDump(false);
static ConfigEntry<bool> isShaderDebug(false);
static ConfigEntry<bool> isSeparateLogFilesEnabled(false);
static ConfigEntry<bool> shaderSkipsEnabled(false);
static ConfigEntry<bool> showFpsCounter(false);
static ConfigEntry<bool> fpsColorState(false);
static ConfigEntry<bool> logEnabled(true);

std::unordered_map<std::string, std::vector<std::string>> all_skipped_shader_hashes = {
    {"CUSA16195", {"5f8eaca5", "5469af28"}},
    {"CUSA00035", {"a7b66f58", "efaaab2b"}},
    {"CUSA00018",
     {"7b9fc304d5a8f0de", "f5874f2a8d7f2037", "f5874f2a65f418f9", "25593f798d7f2037",
      "25593f7965f418f9", "2537adba98213a66", "fe36adba8c8b5626"}},
    {"CUSA00093", {"b5a945a8"}},
    {"Default", {"7ee03d3f", "1635154C", "43e07e56", "c7e25f41"}},
    {"CUSA07478", {"3ae1c2c7"}},
    {"CUSA00605", {"27c81bac", "c31d0698", "c7e25f41", "43e07e56"}},
    {"CUSA08809",
     {"9be5b74e", "61a44417", "2a8576db", "b33e9db6", "d0019dd9", "d94ec720", "8fb484ae", "2e27c82",
      "2a6e88d3", "f11eae1f", "baabdd0c", "61c26b46", "b6fee93e", "911e3823", "a0acfa89"}},
    {"CUSA00004", {"586682de"}}};
std::vector<u64> current_skipped_shader_hashes = {};

// GUI
static bool load_game_size = true;
static std::vector<GameDirectories> settings_directories = {};
std::vector<bool> directories_enabled = {};
std::filesystem::path settings_addon_directories = {};
std::filesystem::path save_data_path = {};
u32 main_window_geometry_x = 400;
u32 main_window_geometry_y = 400;
u32 main_window_geometry_w = 1280;
u32 main_window_geometry_h = 720;
u32 settings_dialog_geometry_x = 200;
u32 settings_dialog_geometry_y = 200;
u32 settings_dialog_geometry_w = 900;
u32 settings_dialog_geometry_h = 700;
u32 game_specific_dialog_geometry_x = 200;
u32 game_specific_dialog_geometry_y = 200;
u32 game_specific_dialog_geometry_w = 900;
u32 game_specific_dialog_geometry_h = 700;
u32 mw_themes = 0;
u32 m_icon_size = 36;
u32 m_icon_size_grid = 69;
u32 m_slider_pos = 0;
u32 m_slider_pos_grid = 0;
u32 m_table_mode = 0;
u32 m_window_size_W = 1280;
u32 m_window_size_H = 720;
std::vector<std::string> m_elf_viewer;
std::vector<std::string> m_recent_files;
std::string emulator_language = "en_US";
std::string nexus_api_key = "";
static int backgroundImageOpacity = 50;
static bool showBackgroundImage = true;
static bool descriptionVisible = true;
static int logOpacity = 100;
static int bgOpacity = 100;
static int iconBgOpacity = 150;
static ConfigEntry<bool> enableAutoBackup(false);
static ConfigEntry<bool> showLabelsUnderIcons(true);
static ConfigEntry<bool> enableColorFilter(true);
static std::string updateChannel;
static ConfigEntry<int> volumeSlider(100);
static ConfigEntry<bool> muteEnabled(false);
static ConfigEntry<u32> fpsLimit(60);
static bool isGameRunning = false;
static bool isSDL = false;
static bool isQT = false;
static bool launcher_boot = false;
std::unordered_map<std::string, bool> toolbar_visibility_settings;
static std::filesystem::path fonts_path = {};
static ConfigEntry<bool> isIdenticalLogGrouped(true);
static ConfigEntry<std::string> signaling_addr{""};
static ConfigEntry<u16> signaling_port{};

std::string getSignalingAddr() {
    return signaling_addr.get();
}

void setSignalingAddr(const std::string& addr) {
    signaling_addr.base_value = addr;
}

u16 getSignalingPort() {
    return signaling_port.get();
}

void setSignalingPort(u16 port) {
    signaling_port.base_value = port;
}

bool IsUPnPEnabled() {
    return enable_upnp.get();
}

void SetUPnPEnabled(bool enable) {
    enable_upnp.base_value = enable;
}

bool IsHttpsDisabled() {
    return disable_https.get();
}

void SetHttpsDisabled(bool disabled) {
    disable_https.base_value = disabled;
}

int GetP2PPort() {
    return p2p_port.get();
}

void SetP2PPort(int port) {
    p2p_port.base_value = port;
}
std::string getShadnetServer() {
    return shadnet_server.get();
}

void setShadnetServer(const std::string& server) {
    shadnet_server.base_value = server;
}

std::string getShadnetWebApiServer() {
    return shadnet_webapi_server.get();
}

void setShadnetWebApiServer(const std::string& server) {
    shadnet_webapi_server.base_value = server;
}

std::string getSignalingInfo() {
    return signaling_info.get();
}

void setSignalingInfo(const std::string& info) {
    signaling_info.base_value = info;
}

const std::vector<GameDirectories> getAllGameDirectories() {
    std::vector<Config::GameDirectories> directories;
    auto paths = getGameDirectories();
    auto enabled_states = getGameDirectoriesEnabled();

    for (size_t i = 0; i < paths.size(); ++i) {
        Config::GameDirectories dir;
        dir.path = paths[i];
        // Make sure we don't go out of bounds if arrays mismatch
        dir.enabled = (i < enabled_states.size()) ? enabled_states[i] : true;
        directories.push_back(dir);
    }
    return directories;
}

bool IsUseUnifiedInputConfig() {
    return useUnifiedInputConfig.get();
}

bool IsMiceUsedAsMice() {
    return useMiceAsMice.get();
}

bool IsKeyboardUsedAsKeyboard() {
    return useKeyboardAsKeyboard.get();
}

bool IsImeUrlMailShortPanel() {
    return imeUrlMailShortPanel.get();
}

bool IsImeAccessibilityEnabled() {
    return imeAccessibilityEnabled.get();
}

std::filesystem::path GetFontsDir() {
    return fonts_path;
}

int GetCameraId() {
    return cameraId.get();
}

void Load() {
    load(std::filesystem::path{}, false);
}

void Load(const std::string& profile) {
    load(profile, true);
}

void Save() {
    save(std::filesystem::path{}, false);
}

void Save(const std::string& profile) {
    save(profile, true);
}

bool getToolbarWidgetVisibility(const std::string& name, bool default_value) {
    if (toolbar_visibility_settings.count(name)) {
        return toolbar_visibility_settings.at(name);
    }
    return default_value;
}

std::filesystem::path getFontsPath() {
    if (fonts_path.empty()) {
        return Common::FS::GetUserPath(Common::FS::PathType::FontsDir);
    }
    return fonts_path;
}

void setFontsPath(const std::filesystem::path& path) {
    fonts_path = path;
}

void setToolbarWidgetVisibility(const std::string& name, bool is_visible) {
    toolbar_visibility_settings[name] = is_visible;
}

bool getGameRunning() {
    return isGameRunning;
}

void setGameRunning(bool running) {
    isGameRunning = running;
}

bool getSdlInstalled() {
    return isSDL;
}

void setSdlInstalled(bool use) {
    isSDL = use;
}
bool getQTInstalled() {
    return isQT;
}

void setQTInstalled(bool use) {
    isQT = use;
}

bool groupIdenticalLogs() {
    return isIdenticalLogGrouped.get();
}

void setIdenticalLogGrouped(bool enable, bool is_game_specific) {
    isIdenticalLogGrouped.set(enable, is_game_specific);
}

string GetHttpHostOverride() {
    return httpHostOverride.get();
}

void SetHttpHostOverride(const std::string& host) {
    httpHostOverride.base_value = host;
}

// Settings
u32 m_language = 1; // english

// Keys
static std::string trophyKey = "";

bool getShowWelcomeDialog() {
    return showWelcomeDialog.get();
}

bool isPipelineCacheArchived() {
    return pipelineCacheArchive.get();
}

void setPipelineCacheArchived(bool enable) {
    pipelineCacheArchive.base_value = enable;
}

bool isAsyncShaderCompilation() {
    return asyncShaderCompilation.get();
}

void setAsyncShaderCompilation(bool enable) {
    asyncShaderCompilation.base_value = enable;
}

bool isPipelineCacheEnabled() {
    return pipelineCacheEnable.get();
}

void setPipelineCacheEnabled(bool enable) {
    pipelineCacheEnable.base_value = enable;
}

void setShowWelcomeDialog(bool enable) {
    showWelcomeDialog.base_value = enable;
}

bool getPauseOnUnfocus() {
    return pauseOnUnfocus.get();
}
void setPauseOnUnfocus(bool enable) {
    pauseOnUnfocus.base_value = enable;
}

bool vkValidationCoreEnabled() {
    return vkValidationCore.get();
}

bool allowHDR() {
    return isHDRAllowed.get();
}

int getExtraDmemInMbytes() {
    return extraDmemInMbytes.get();
}

void setExtraDmemInMbytes(int value) {
    extraDmemInMbytes.base_value = value;
}

int getExtraFmemInMbytes() {
    return extraFmemInMbytes.get();
}

void setExtraFmemInMbytes(int value) {
    extraFmemInMbytes.base_value = value;
}

bool getUseHostMemoryFallback() {
    return useHostMemoryFallback.get();
}

void setUseHostMemoryFallback(bool enable) {
    useHostMemoryFallback.base_value = enable;
}

int getMemoryCompressionLevel() {
    return memoryCompressionLevel.get();
}

void setMemoryCompressionLevel(int level) {
    memoryCompressionLevel.base_value = level;
}

int getUsbDeviceBackend() {
    return usbDeviceBackend.get();
}

void setUsbDeviceBackend(int value) {
    usbDeviceBackend.base_value = value;
}

std::string getMainOutputDevice() {
    return mainOutputDevice.get();
}

std::string getPadSpkOutputDevice() {
    return padSpkOutputDevice.get();
}

void setMainOutputDevice(std::string device) {
    mainOutputDevice.base_value = device;
}

void setPadSpkOutputDevice(std::string device) {
    padSpkOutputDevice.base_value = device;
}

OpenALOutputMode GetOpenALOutputMode() {
    return openALOutputMode.get();
}

void SetOpenALOutputMode(OpenALOutputMode mode) {
    openALOutputMode.base_value = mode;
}

OpenALHrtfMode GetOpenALHrtf() {
    return openALHrtfMode.get();
}

void SetOpenALHrtf(OpenALHrtfMode mode) {
    openALHrtfMode.base_value = mode;
}

std::string GetOpenALMainOutputDevice() {
    return openALMainOutputDevice.get();
}

void SetOpenALMainOutputDevice(std::string device) {
    openALMainOutputDevice.base_value = device;
}

std::string getCustomBackgroundImage() {
    return g_customBackgroundImage;
}

void setCustomBackgroundImage(const std::string& path) {
    g_customBackgroundImage = path;
}

std::string getGuiStyle() {
    return guiStyle;
}

void setGuiStyle(const std::string& style) {
    guiStyle = style;
}

bool getConsoleShelfUI() {
    return consoleShelfUI;
}

void setConsoleShelfUI(bool enable) {
    consoleShelfUI = enable;
}

std::string getShelfTheme() {
    return shelfTheme;
}

void setShelfTheme(const std::string& name) {
    shelfTheme = name;
}

int getShelfDefaultHue() {
    return shelfDefaultHue;
}

void setShelfDefaultHue(int hue) {
    shelfDefaultHue = ((hue % 360) + 360) % 360;
}

std::string getShelfThemeIndexUrl() {
    return shelfThemeIndexUrl;
}

void setShelfThemeIndexUrl(const std::string& url) {
    shelfThemeIndexUrl = url;
}

void setVersionPath(const std::string& path) {
    version_path = path;
}

std::string getVersionPath() {
    return version_path;
}

bool getBootLauncher() {
    return launcher_boot;
}

void setBootLauncher(bool enabled) {
    launcher_boot = enabled;
}

bool getEnableAutoBackup() {
    return enableAutoBackup.get();
}

bool GetUseUnifiedInputConfig() {
    return useUnifiedInputConfig.get();
}

void SetUseUnifiedInputConfig(bool use) {
    useUnifiedInputConfig.base_value = use;
}

bool GetOverrideControllerColor() {
    return overrideControllerColor;
}

void SetOverrideControllerColor(bool enable) {
    overrideControllerColor = enable;
}

int* GetControllerCustomColor() {
    return controllerCustomColorRGB;
}

bool getLoggingEnabled() {
    return logEnabled.get();
}

void SetControllerCustomColor(int r, int b, int g) {
    controllerCustomColorRGB[0] = r;
    controllerCustomColorRGB[1] = b;
    controllerCustomColorRGB[2] = g;
}

std::filesystem::path getSysModulesPath() {
    if (sys_modules_path.empty()) {
        return Common::FS::GetUserPath(Common::FS::PathType::SysModuleDir);
    }
    return sys_modules_path;
}

void setSysModulesPath(const std::filesystem::path& path) {
    sys_modules_path = path;
}

u32 getFpsLimit() {
    return fpsLimit.get();
}

void setFpsLimit(u32 fpsValue) {
    fpsLimit.base_value = fpsValue;
}

bool isFpsLimiterEnabled() {
    return fpsLimiterEnabled.get();
}

void setFpsLimiterEnabled(bool enabled) {
    fpsLimiterEnabled.set(enabled, is_game_specific_context);
}

bool GamesMenuUI() {
    return bootGamesMenu;
}

void setGamesMenuUI(bool enable) {
    bootGamesMenu = enable;
}

bool HubMenuUI() {
    return bootHubMenu;
}

void setHubMenuUI(bool enable) {
    bootHubMenu = enable;
}

bool getRestartWithBaseGame() {
    return restartWithBaseGame.get();
}

void setRestartWithBaseGame(bool enable) {
    restartWithBaseGame.base_value = enable;
}

bool getSeparateUpdateEnabled() {
    return separateupdatefolder.get();
}

void setSeparateUpdateEnabled(bool use) {
    separateupdatefolder.set(use, is_game_specific_context);
}

std::string getTrophyKey() {
    return trophyKey;
}

void setTrophyKey(std::string key) {
    trophyKey = key;
}

bool GetLoadGameSizeEnabled() {
    return load_game_size;
}

std::filesystem::path GetSaveDataPath() {
    if (save_data_path.empty()) {
        return Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "savedata";
    }
    return save_data_path;
}

void setLoadGameSizeEnabled(bool enable) {
    load_game_size = enable;
}

bool isNeoModeConsole() {
    return isNeo.get();
}

bool isDevKitConsole() {
    return isDevKit.get();
}

bool getIsFullscreen() {
    return isFullscreen.get();
}

bool getShowLabelsUnderIcons() {
    return showLabelsUnderIcons.get();
}

void setShowLabelsUnderIcons(bool enable) {
    showLabelsUnderIcons.set(enable, is_game_specific_context);
}

bool getEnableColorFilter() {
    return enableColorFilter.get();
}

void setEnableColorFilter(bool enable) {
    enableColorFilter.set(enable, is_game_specific_context);
}

string getFullscreenMode() {
    return fullscreenMode.get();
}

std::string getPresentMode() {
    return presentMode.get();
}

bool getisTrophyPopupDisabled() {
    return isTrophyPopupDisabled.get();
}

bool getPlayBGM() {
    return playBGM;
}

int getBGMvolume() {
    return BGMvolume;
}

bool getEnableDiscordRPC() {
    return enableDiscordRPC;
}

s16 getCursorState() {
    return cursorState.get();
}

int getCursorHideTimeout() {
    return cursorHideTimeout.get();
}

std::string getMicDevice() {
    return micDevice.get();
}

AudioBackend getAudioBackend() {
    return audioBackend.get();
}

void setAudioBackend(AudioBackend backend) {
    audioBackend.set(backend, is_game_specific_context);
}

double getTrophyNotificationDuration() {
    return trophyNotificationDuration.get();
}

u32 getWindowWidth() {
    return windowWidth.get();
}

u32 getWindowHeight() {
    return windowHeight.get();
}

s32 getWindowPosX() {
    return windowPosX.get();
}

s32 getWindowPosY() {
    return windowPosY.get();
}

void setWindowPosX(s32 x) {
    windowPosX.base_value = x;
}

void setWindowPosY(s32 y) {
    windowPosY.base_value = y;
}

int getBigPictureScale() {
    return bigPictureScale.get();
}

void setBigPictureScale(int scale) {
    bigPictureScale.base_value = scale;
}

u32 getInternalScreenWidth() {
    return internalScreenWidth.get();
}

u32 getInternalScreenHeight() {
    return internalScreenHeight.get();
}

s32 getGpuId() {
    return gpuId.get();
}

bool getFsrEnabled() {
    return fsrEnabled.get();
}

void setFsrEnabled(bool enable) {
    fsrEnabled.set(enable, is_game_specific_context);
}

bool getRcasEnabled() {
    return rcasEnabled.get();
}

void setRcasEnabled(bool enable) {
    rcasEnabled.set(enable, is_game_specific_context);
}

int getRcasAttenuation() {
    return rcasAttenuation.get();
}

void setRcasAttenuation(int value) {
    rcasAttenuation.set(value, is_game_specific_context);
}

std::string getLogFilter() {
    return logFilter.get();
}

std::string getLogType() {
    return logType.get();
}

std::string getUserName(int id) {
    return userNames.get()[id];
}

void setUserName(int id, const std::string& name) {
    auto temp = userNames.get();
    temp[id] = name;
    userNames.set(temp);
}

std::array<std::string, 4> const getUserNames() {
    return userNames.get();
}

bool isPlayerEnabled(int player_id) {
    if (player_id < 1 || player_id > 4) {
        return false;
    }
    auto states = playerEnabledStates.get();
    return states[player_id - 1];
}

void setPlayerEnabled(int player_id, bool enabled) {
    if (player_id < 1 || player_id > 4) {
        return;
    }
    auto states = playerEnabledStates.get();
    states[player_id - 1] = enabled;
    playerEnabledStates.set(states);
}

std::array<bool, 4> getPlayerEnabledStates() {
    return playerEnabledStates.get();
}

void setPlayerEnabledStates(const std::array<bool, 4>& states) {
    playerEnabledStates.set(states);
}

bool getShadNetEnabled(int id) {
    return shadNetEnabledStates.get()[id];
}

void setShadNetEnabled(int id, bool enabled) {
    auto temp = shadNetEnabledStates.get();
    temp[id] = enabled;
    shadNetEnabledStates.set(temp);
}

std::array<bool, 4> getShadNetEnabledStates() {
    return shadNetEnabledStates.get();
}

void setShadNetEnabledStates(const std::array<bool, 4>& states) {
    shadNetEnabledStates.set(states);
}

std::string getShadNetNpid(int id) {
    return shadNetNpids.get()[id];
}

void setShadNetNpid(int id, const std::string& npid) {
    auto temp = shadNetNpids.get();
    temp[id] = npid;
    shadNetNpids.set(temp);
}

std::array<std::string, 4> const getShadNetNpids() {
    return shadNetNpids.get();
}

std::string getShadNetPassword(int id) {
    return shadNetPasswords.get()[id];
}

void setShadNetPassword(int id, const std::string& password) {
    auto temp = shadNetPasswords.get();
    temp[id] = password;
    shadNetPasswords.set(temp);
}

std::array<std::string, 4> const getShadNetPasswords() {
    return shadNetPasswords.get();
}

std::string getUpdateChannel() {
    return updateChannel;
}

std::string getChooseHomeTab() {
    return chooseHomeTab;
}

int getVolumeSlider() {
    return volumeSlider.get();
}

void setVolumeSlider(int volumeValue, bool is_game_specific) {
    volumeSlider.set(volumeValue, is_game_specific);
}

bool isMuteEnabled() {
    return muteEnabled.get();
}

void setMuteEnabled(bool enabled) {
    muteEnabled.base_value = enabled;
}

bool hasCustomMuteHotkey() {
    auto hotkey_file = GetInputConfigFile("global");
    std::ifstream file(hotkey_file);
    std::string line;

    while (std::getline(file, line)) {
        std::size_t comment_pos = line.find('#');
        if (comment_pos != std::string::npos) {
            line = line.substr(0, comment_pos);
        }
        line.erase(std::remove_if(line.begin(), line.end(), ::isspace), line.end());
        if (line.empty())
            continue;

        if (line.find("hotkey_volume_mute") != std::string::npos) {
            std::size_t equal_pos = line.find('=');
            if (equal_pos != std::string::npos) {
                std::string value = line.substr(equal_pos + 1);
                value.erase(std::remove_if(value.begin(), value.end(), ::isspace), value.end());
                return value != "unmapped" && !value.empty();
            }
        }
    }
    return false;
}

bool getUseSpecialPad(int pad) {
    if (pad < 1 || pad > 4)
        return false;
    return useSpecialPads[pad - 1].get();
}

int getSpecialPadClass(int pad) {
    if (pad < 1 || pad > 4)
        return 1;
    return specialPadClasses[pad - 1].get();
}

void setUseSpecialPad(int pad, bool use) {
    if (pad < 1 || pad > 4)
        return;
    useSpecialPads[pad - 1].base_value = use;
}

void setSpecialPadClass(int pad, int type) {
    if (pad < 1 || pad > 4)
        return;
    specialPadClasses[pad - 1].base_value = type;
}

bool getIsMotionControlsEnabled() {
    return isMotionControlsEnabled.get();
}

bool debugDump() {
    return isDebugDump.get();
}

bool collectShadersForDebug() {
    return isShaderDebug.get();
}

bool showSplash() {
    return isShowSplash.get();
}

bool autoUpdate() {
    return isAutoUpdate;
}

bool alwaysShowChangelog() {
    return isAlwaysShowChangelog;
}

std::string sideTrophy() {
    return isSideTrophy.get();
}

bool DisableHardcodedHotkeys() {
    return isDisableHardcodedHotkeys.get();
}

void setDisableHardcodedHotkeys(bool disable) {
    isDisableHardcodedHotkeys.base_value = disable;
}

bool UseHomeButtonForHotkeys() {
    return homeButtonHotkey.get();
}

void setUseHomeButtonForHotkeys(bool disable) {
    homeButtonHotkey.base_value = disable;
}

bool getEnableMods() {
    return enableMods.get();
}

void setEnableMods(bool enable) {
    enableMods.base_value = enable;
}

bool getEnableUpdates() {
    return enableUpdates.get();
}

void setEnableUpdates(bool enable) {
    enableUpdates.base_value = enable;
}

bool nullGpu() {
    return isNullGpu.get();
}

bool copyGPUCmdBuffers() {
    return shouldCopyGPUBuffers.get();
}

ReadbackSpeed readbackSpeed() {
    return readbackSpeedMode.get();
}

void setReadbackSpeed(ReadbackSpeed mode) {
    readbackSpeedMode.base_value = mode;
}

bool setReadbackLinearImages(bool enable) {
    return readbackLinearImagesEnabled.base_value = enable;
}

bool getReadbackLinearImages() {
    return readbackLinearImagesEnabled.get();
}

bool setScreenTipDisable(bool enable) {
    return screenTipDisable.base_value = enable;
}

bool getScreenTipDisable() {
    return screenTipDisable.get();
}

bool directMemoryAccess() {
    return directMemoryAccessEnabled.get();
}

bool dumpShaders() {
    return shouldDumpShaders.get();
}

bool patchShaders() {
    return shouldPatchShaders.get();
}

bool IsInlineFetchShader() {
    return inlineFetchShader.get();
}

bool isRdocEnabled() {
    return rdocEnable.get();
}

bool getShowFpsCounter() {
    return showFpsCounter.get();
}

void setShowFpsCounter(bool enable) {
    showFpsCounter.base_value = enable;
}

u32 vblankFreq() {
    return vblankFrequency.get();
}

bool vkValidationEnabled() {
    return vkValidation.get();
}

bool vkValidationSyncEnabled() {
    return vkValidationSync.get();
}

bool vkValidationGpuEnabled() {
    return vkValidationGpu.get();
}

bool getVkCrashDiagnosticEnabled() {
    return vkCrashDiagnostic.get();
}

bool getVkHostMarkersEnabled() {
    return vkHostMarkers.get();
}

bool getVkGuestMarkersEnabled() {
    return vkGuestMarkers.get();
}

void setVkCrashDiagnosticEnabled(bool enable) {
    vkCrashDiagnostic.base_value = enable;
}

void setVkHostMarkersEnabled(bool enable) {
    vkHostMarkers.base_value = enable;
}

void setVkGuestMarkersEnabled(bool enable) {
    vkGuestMarkers.base_value = enable;
}

bool getCompatibilityEnabled() {
    return compatibilityData;
}

bool getCheckCompatibilityOnStartup() {
    return checkCompatibilityOnStartup;
}

bool getScreenshotNotificationsEnabled() {
    return screenshotNotificationsEnabled;
}

void setScreenshotNotificationsEnabled(bool enable) {
    screenshotNotificationsEnabled = enable;
}

void setfpsColor(bool enable) {
    fpsColorState = enable;
}

bool getIsConnectedToNetwork() {
    return isConnectedToNetwork.get();
}

void setIsConnectedToNetwork(bool connected) {
    isConnectedToNetwork.base_value = connected;
}

void setGpuId(s32 selectedGpuId) {
    gpuId.base_value = selectedGpuId;
}

void setWindowWidth(u32 width) {
    windowWidth.base_value = width;
}

void setWindowHeight(u32 height) {
    windowHeight.base_value = height;
}

void setInternalScreenWidth(u32 width) {
    internalScreenWidth.base_value = width;
}

void setInternalScreenHeight(u32 height) {
    internalScreenHeight.base_value = height;
}

void setDebugDump(bool enable) {
    isDebugDump.base_value = enable;
}

void setLoggingEnabled(bool enable) {
    logEnabled.set(enable, is_game_specific_context);
}

void setCollectShaderForDebug(bool enable) {
    isShaderDebug.base_value = enable;
}

bool ShouldSkipShader(const u64& hash) {
    if (!getShaderSkipsEnabled())
        return false;

    return std::find(current_skipped_shader_hashes.begin(), current_skipped_shader_hashes.end(),
                     hash) != current_skipped_shader_hashes.end();
}

void SetSkippedShaderHashes(const std::string& game_id) {
    current_skipped_shader_hashes.clear();

    auto it = all_skipped_shader_hashes.find(game_id);
    if (it != all_skipped_shader_hashes.end()) {
        const auto& hashes = it->second;
        current_skipped_shader_hashes.reserve(hashes.size());
        for (const auto& hash : hashes) {
            try {
                current_skipped_shader_hashes.push_back((u64)std::stoull(hash, nullptr, 16));
            } catch (const std::invalid_argument& ex) {
                LOG_ERROR(Config, "Invalid shader hash format: {}", hash);
            } catch (const std::out_of_range& ex) {
                LOG_ERROR(Config, "Shader hash out of range: {}", hash);
            }
        }
    }
}

void setShowSplash(bool enable) {
    isShowSplash.base_value = enable;
}

void setAutoUpdate(bool enable) {
    isAutoUpdate = enable;
}

void setAlwaysShowChangelog(bool enable) {
    isAlwaysShowChangelog = enable;
}

void setSideTrophy(std::string side) {
    isSideTrophy = side;
}

void setNullGpu(bool enable) {
    isNullGpu.base_value = enable;
}

void setAllowHDR(bool enable) {
    isHDRAllowed.base_value = enable;
}

void setEnableAutoBackup(bool enable) {
    enableAutoBackup.base_value = enable;
}

void setCopyGPUCmdBuffers(bool enable) {
    shouldCopyGPUBuffers.base_value = enable;
}

void setDirectMemoryAccess(bool enable) {
    directMemoryAccessEnabled.base_value = enable;
}

void setDumpShaders(bool enable) {
    shouldDumpShaders.base_value = enable;
}

void setPatchShaders(bool enable) {
    shouldPatchShaders.base_value = enable;
}

void setVkValidation(bool enable) {
    vkValidation.base_value = enable;
}

void setVkSyncValidation(bool enable) {
    vkValidationSync.base_value = enable;
}

void setRdocEnabled(bool enable) {
    rdocEnable.base_value = enable;
}

void setVblankFreq(u32 value) {
    vblankFrequency.base_value = value;
}

void setIsFullscreen(bool enable) {
    isFullscreen.base_value = enable;
}

void setFullscreenMode(string mode) {
    fullscreenMode.base_value = mode;
}

void setPresentMode(std::string mode) {
    presentMode.base_value = mode;
}

void setisTrophyPopupDisabled(bool disable) {
    isTrophyPopupDisabled.base_value = disable;
}

void setPlayBGM(bool enable) {
    playBGM = enable;
}

void setBGMvolume(int volume) {
    BGMvolume = volume;
}

void setEnableDiscordRPC(bool enable) {
    enableDiscordRPC = enable;
}

void setCursorState(s16 newCursorState) {
    cursorState.base_value = newCursorState;
}

void setCursorHideTimeout(int newcursorHideTimeout) {
    cursorHideTimeout.base_value = newcursorHideTimeout;
}

void setMicDevice(std::string device) {
    micDevice.base_value = device;
}

void setTrophyNotificationDuration(double newTrophyNotificationDuration) {
    trophyNotificationDuration.base_value = newTrophyNotificationDuration;
}

void setLanguage(u32 language) {
    m_language = language;
}

void setNeoMode(bool enable) {
    isNeo.base_value = enable;
}

void setDevKitMode(bool enable) {
    isDevKit.base_value = enable;
}

void setLogType(const std::string& type) {
    logType.game_specific_value.reset();
    logType.base_value = type;
}

void setLogFilter(const std::string& type) {
    logFilter.base_value = type;
}

void setSeparateLogFilesEnabled(bool enabled) {
    isSeparateLogFilesEnabled.base_value = enabled;
}

void setUpdateChannel(const std::string& type) {
    updateChannel = type;
}

void setChooseHomeTab(const std::string& type) {
    chooseHomeTab = type;
}

void setIsMotionControlsEnabled(bool use) {
    isMotionControlsEnabled.base_value = use;
}

void setCompatibilityEnabled(bool use) {
    compatibilityData = use;
}

void setCheckCompatibilityOnStartup(bool use) {
    checkCompatibilityOnStartup = use;
}

void setMainWindowGeometry(u32 x, u32 y, u32 w, u32 h) {
    main_window_geometry_x = x;
    main_window_geometry_y = y;
    main_window_geometry_w = w;
    main_window_geometry_h = h;
}

bool addGameDirectories(const std::filesystem::path& dir, bool enabled) {
    for (const auto& directories : settings_directories) {
        if (directories.path == dir) {
            return false;
        }
    }
    settings_directories.push_back({dir, enabled});
    return true;
}

void removeGameDirectories(const std::filesystem::path& dir) {
    auto iterator = std::find_if(
        settings_directories.begin(), settings_directories.end(),
        [&dir](const GameDirectories& directories) { return directories.path == dir; });
    if (iterator != settings_directories.end()) {
        settings_directories.erase(iterator);
    }
}

void setGameDirectoriesEnabled(const std::filesystem::path& dir, bool enabled) {
    auto iterator = std::find_if(
        settings_directories.begin(), settings_directories.end(),
        [&dir](const GameDirectories& directories) { return directories.path == dir; });
    if (iterator != settings_directories.end()) {
        iterator->enabled = enabled;
    }
}

void setAddonDirectories(const std::filesystem::path& dir) {
    settings_addon_directories = dir;
}

void setMainWindowTheme(u32 theme) {
    mw_themes = theme;
}

void setIconSize(u32 size) {
    m_icon_size = size;
}

void setIconSizeGrid(u32 size) {
    m_icon_size_grid = size;
}

void setSliderPosition(u32 pos) {
    m_slider_pos = pos;
}

void setSliderPositionGrid(u32 pos) {
    m_slider_pos_grid = pos;
}

void setTableMode(u32 mode) {
    m_table_mode = mode;
}

void setMainWindowWidth(u32 width) {
    m_window_size_W = width;
}

void setMainWindowHeight(u32 height) {
    m_window_size_H = height;
}

void setSettingsDialogGeometry(u32 x, u32 y, u32 w, u32 h) {
    settings_dialog_geometry_x = x;
    settings_dialog_geometry_y = y;
    settings_dialog_geometry_w = w;
    settings_dialog_geometry_h = h;
}

void getSettingsDialogGeometry(u32& x, u32& y, u32& w, u32& h) {
    x = settings_dialog_geometry_x;
    y = settings_dialog_geometry_y;
    w = settings_dialog_geometry_w;
    h = settings_dialog_geometry_h;
}

void setGameSpecificDialogGeometry(u32 x, u32 y, u32 w, u32 h) {
    game_specific_dialog_geometry_x = x;
    game_specific_dialog_geometry_y = y;
    game_specific_dialog_geometry_w = w;
    game_specific_dialog_geometry_h = h;
}

void getGameSpecificDialogGeometry(u32& x, u32& y, u32& w, u32& h) {
    x = game_specific_dialog_geometry_x;
    y = game_specific_dialog_geometry_y;
    w = game_specific_dialog_geometry_w;
    h = game_specific_dialog_geometry_h;
}

void setElfViewer(const std::vector<std::string>& elfList) {
    m_elf_viewer.resize(elfList.size());
    m_elf_viewer = elfList;
}

void setRecentFiles(const std::vector<std::string>& recentFiles) {
    m_recent_files.resize(recentFiles.size());
    m_recent_files = recentFiles;
}

void setEmulatorLanguage(std::string language) {
    emulator_language = language;
}

void setGameDirectories(const std::vector<std::filesystem::path>& dirs_config) {
    settings_directories.clear();
    for (const auto& dir : dirs_config) {
        settings_directories.push_back({dir, true});
    }
}

void setAllGameDirectories(const std::vector<GameDirectories>& dirs_config) {
    settings_directories = dirs_config;
}

void setSaveDataPath(const std::filesystem::path& path) {
    save_data_path = path;
}

u32 getMainWindowGeometryX() {
    return main_window_geometry_x;
}

u32 getMainWindowGeometryY() {
    return main_window_geometry_y;
}

u32 getMainWindowGeometryW() {
    return main_window_geometry_w;
}

u32 getMainWindowGeometryH() {
    return main_window_geometry_h;
}

const std::vector<std::filesystem::path> getGameDirectories() {
    std::vector<std::filesystem::path> enabled_dirs;
    for (const auto& dir : settings_directories) {
        if (dir.enabled) {
            enabled_dirs.push_back(dir.path);
        }
    }
    return enabled_dirs;
}

const std::vector<bool> getGameDirectoriesEnabled() {
    std::vector<bool> enabled_dirs;
    for (const auto& dir : settings_directories) {
        enabled_dirs.push_back(dir.enabled);
    }
    return enabled_dirs;
}

std::filesystem::path getAddonDirectory() {
    if (settings_addon_directories.empty()) {
        // Default for users without a config file or a config file from before this option existed
        return Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "addcont";
    }
    return settings_addon_directories;
}

u32 getMainWindowTheme() {
    return mw_themes;
}

u32 getIconSize() {
    return m_icon_size;
}

u32 getIconSizeGrid() {
    return m_icon_size_grid;
}

u32 getSliderPosition() {
    return m_slider_pos;
}

u32 getSliderPositionGrid() {
    return m_slider_pos_grid;
}

u32 getTableMode() {
    return m_table_mode;
}

u32 getMainWindowWidth() {
    return m_window_size_W;
}

u32 getMainWindowHeight() {
    return m_window_size_H;
}

std::vector<std::string> getElfViewer() {
    return m_elf_viewer;
}

std::vector<std::string> getRecentFiles() {
    return m_recent_files;
}

std::string getEmulatorLanguage() {
    return emulator_language;
}

std::string getNexusApiKey() {
    return nexus_api_key;
}

u32 getApp0ReadBandwidthMibps() {
    return app0_read_bandwidth_mibps.get();
}

void setApp0ReadBandwidthMibps(u32 value) {
    app0_read_bandwidth_mibps.base_value = value;
}

bool getApp0ReadDisableTimeStretching() {
    return app0_read_disable_time_stretching.get();
}

void setApp0ReadDisableTimeStretching(bool enable) {
    app0_read_disable_time_stretching.base_value = enable;
}

bool getApp0ReadUnlimitedSequentialReadSpeed() {
    return app0_read_unlimited_sequential_read_speed.get();
}

void setApp0ReadUnlimitedSequentialReadSpeed(bool enable) {
    app0_read_unlimited_sequential_read_speed.base_value = enable;
}

void setNexusApiKey(const std::string& apiKey) {
    nexus_api_key = apiKey;
}

u32 GetLanguage() {
    return m_language;
}

bool getSeparateLogFilesEnabled() {
    return isSeparateLogFilesEnabled.get();
}

int getBackgroundImageOpacity() {
    return backgroundImageOpacity;
}

void setBackgroundImageOpacity(int opacity) {
    backgroundImageOpacity = std::clamp(opacity, 0, 100);
}

bool getShowBackgroundImage() {
    return showBackgroundImage;
}

int getLogOpacity() {
    return logOpacity;
}

void setLogOpacity(int opacity) {
    logOpacity = std::clamp(opacity, 0, 100);
}

int getBgOpacity() {
    return bgOpacity;
}

void setBgOpacity(int opacity) {
    bgOpacity = std::clamp(opacity, 0, 100);
}

int getIconBgOpacity() {
    return iconBgOpacity;
}

void setIconBgOpacity(int opacity) {
    iconBgOpacity = std::clamp(opacity, 0, 255);
}

void setShowBackgroundImage(bool show) {
    showBackgroundImage = show;
}

bool getDescriptionVisible() {
    return descriptionVisible;
}

void setDescriptionVisible(bool visible) {
    descriptionVisible = visible;
}

bool IsShadNetEnabled() {
    return isShadNetEnabled.get();
}

void setShadNetEnable(bool sign) {
    isShadNetEnabled.base_value = sign;
}

bool getShaderSkipsEnabled() {
    return shaderSkipsEnabled.get();
}
void setShaderSkipsEnabled(bool enable) {
    shaderSkipsEnabled.base_value = enable;
}

std::string getDefaultControllerID() {
    return defaultControllerID.get();
}

void setDefaultControllerID(std::string id) {
    defaultControllerID = id;
}

std::string getActiveControllerID() {
    return activeControllerID.get();
}

void setActiveControllerID(std::string id) {
    activeControllerID = id;
}

bool getBackgroundControllerInput() {
    return backgroundControllerInput.get();
}

void setBackgroundControllerInput(bool enable) {
    backgroundControllerInput = enable;
}

bool getKeyboardBindingsDisabled() {
    return isKeyboardBindingsDisabled.get();
}

void setKeyboardBindingsDisabled(bool disable) {
    isKeyboardBindingsDisabled.set(disable, is_game_specific_context);
}

bool getXCircleButtonSwap() {
    return xCircleButtonSwap.get();
}

void setXCircleButtonSwap(bool swap) {
    xCircleButtonSwap.set(swap, is_game_specific_context);
}

static void LoadImpl(const std::filesystem::path& path, bool is_game_specific) {
    // If the configuration file does not exist, create it and return, unless it is game specific
    std::error_code error;
    if (!std::filesystem::exists(path, error)) {
        if (!is_game_specific) {
            save(path);
        }
        return;
    }

    toml::value data;

    try {
        std::ifstream ifs;
        ifs.exceptions(std::ifstream::failbit | std::ifstream::badbit);
        ifs.open(path, std::ios_base::binary);
        data = toml::parse(ifs, std::string{fmt::UTF(path.filename().u8string()).data});
    } catch (std::exception& ex) {
        fmt::print("Got exception trying to load config file. Exception: {}\n", ex.what());
        return;
    }

    if (data.contains("General")) {
        const toml::value& general = data.at("General");
        enableAutoBackup.setFromToml(general, "enableAutoBackup", false);
        bootGamesMenu = toml::find_or<bool>(general, "GamesMenuUI", false);
        bootHubMenu = toml::find_or<bool>(general, "HubMenuUI", false);
        restartWithBaseGame.setFromToml(general, "restartWithBaseGame", is_game_specific);
        separateupdatefolder.setFromToml(general, "separateUpdateEnabled", is_game_specific);
        screenTipDisable.setFromToml(general, "screenTipDisable", is_game_specific);
        volumeSlider.setFromToml(general, "volumeSlider", is_game_specific);
        muteEnabled.setFromToml(general, "muteEnabled", is_game_specific);
        extraDmemInMbytes.setFromToml(general, "extraDmemInMbytes", is_game_specific);
        extraFmemInMbytes.setFromToml(general, "extraFmemInMbytes", is_game_specific);
        useHostMemoryFallback.setFromToml(general, "useHostMemoryFallback", is_game_specific);
        memoryCompressionLevel.setFromToml(general, "memoryCompressionLevel", is_game_specific);
        isNeo.setFromToml(general, "isPS4Pro", is_game_specific);
        isDevKit.setFromToml(general, "isDevKit", is_game_specific);
        isShadNetEnabled.setFromToml(general, "isShadNetEnabled", is_game_specific);
        playBGM = toml::find_or<bool>(general, "playBGM", false);
        isTrophyPopupDisabled.setFromToml(general, "isTrophyPopupDisabled", is_game_specific);
        trophyNotificationDuration.setFromToml(general, "trophyNotificationDuration",
                                               is_game_specific);
        BGMvolume = toml::find_or<int>(general, "BGMvolume", 50);
        enableDiscordRPC = toml::find_or<bool>(general, "enableDiscordRPC", true);
        logFilter.setFromToml(general, "logFilter", is_game_specific);
        logType.setFromToml(general, "logType", is_game_specific);
        isIdenticalLogGrouped.setFromToml(general, "isIdenticalLogGrouped", is_game_specific);
        userNames.setFromToml(general, "userNames", false);
        playerEnabledStates.setFromToml(general, "playerEnabledStates", false);
        shadNetEnabledStates.setFromToml(general, "shadNetEnabledStates", false);
        shadNetNpids.setFromToml(general, "shadNetNpids", false);
        shadNetPasswords.setFromToml(general, "shadNetPasswords", false);
        shadnet_server.setFromToml(general, "shadnetServer", false);
        shadnet_webapi_server.setFromToml(general, "shadnetWebApiServer", false);
        signaling_info.setFromToml(general, "signalingInfo", false);
        enable_upnp.setFromToml(general, "enableUPnP", false);
        p2p_port.setFromToml(general, "p2pPort", false);
        disable_https.setFromToml(general, "disableHttps", false);

        if (!Common::g_is_release) {
            updateChannel = toml::find_or<std::string>(general, "updateChannel", "Shadlix");
        }
        if (updateChannel == "Release") {
            updateChannel = "Shadlix";
        }
        if (updateChannel == "Full-Souls") {
            updateChannel = "Shadlix";
        }
        if (updateChannel == "Nightly") {
            updateChannel = "Shadlix";
        }
        if (updateChannel == "mainBB") {
            updateChannel = "Shadlix";
        }
        if (updateChannel == "PartBB") {
            updateChannel = "Shadlix";
        }
        if (updateChannel == "Revert") {
            updateChannel = "Shadlix";
        }
        isShowSplash.setFromToml(general, "showSplash", is_game_specific);
        isAutoUpdate = toml::find_or<bool>(general, "autoUpdate", false);
        pauseOnUnfocus.setFromToml(general, "pauseOnUnfocus", is_game_specific);
        showWelcomeDialog.setFromToml(general, "showWelcomeDialog", false);

        isAlwaysShowChangelog = toml::find_or<bool>(general, "alwaysShowChangelog", false);
        isDisableHardcodedHotkeys.setFromToml(general, "DisableHardcodedHotkeys", is_game_specific);
        homeButtonHotkey.setFromToml(general, "UseHomeButtonForHotkeys", is_game_specific);
        isSideTrophy.setFromToml(general, "sideTrophy", is_game_specific);

        enableMods.setFromToml(general, "enableMods", is_game_specific);
        enableUpdates.setFromToml(general, "enableUpdates", is_game_specific);
        app0_read_bandwidth_mibps.setFromToml(general, "app0_read_bandwidth_mibps",
                                              is_game_specific);
        app0_read_disable_time_stretching.setFromToml(general, "app0_read_disable_time_stretching",
                                                      is_game_specific);
        app0_read_unlimited_sequential_read_speed.setFromToml(
            general, "app0_read_unlimited_sequential_read_speed", is_game_specific);

        compatibilityData = toml::find_or<bool>(general, "compatibilityEnabled", false);
        checkCompatibilityOnStartup =
            toml::find_or<bool>(general, "checkCompatibilityOnStartup", false);
        screenshotNotificationsEnabled =
            toml::find_or<bool>(general, "screenshotNotificationsEnabled", true);
        isConnectedToNetwork.setFromToml(general, "isConnectedToNetwork", is_game_specific);
        httpHostOverride.setFromToml(general, "httpHostOverride", is_game_specific);
        firstBootHandled.setFromToml(general, "firstBootHandled", is_game_specific);
        chooseHomeTab = toml::find_or<std::string>(general, "chooseHomeTab", chooseHomeTab);
        defaultControllerID.setFromToml(general, "defaultControllerID", "");
        activeControllerID.setFromToml(general, "activeControllerID", "");
        sys_modules_path = toml::find_fs_path_or(general, "sysModulesPath", sys_modules_path);
        fonts_path = toml::find_fs_path_or(general, "fontsPath", fonts_path);

        // CPU configuration
        cpuCoreMode.setFromToml(general, "cpuCoreMode", is_game_specific);
        if (auto opt = toml::get_optional<std::vector<int>>(general, "customCpuCores")) {
            customCpuCores.clear();
            for (int core : *opt) {
                if (core >= 0) {
                    customCpuCores.push_back(static_cast<u32>(core));
                }
            }
        }
    }

    if (data.contains("Input")) {
        const toml::value& input = data.at("Input");

        cursorState.setFromToml(input, "cursorState", is_game_specific);
        cursorHideTimeout.setFromToml(input, "cursorHideTimeout", is_game_specific);
        cursorHideTimeout.setFromToml(input, "cursorHideTimeout", is_game_specific);
        for (int p = 1; p <= 4; p++) {
            std::string useKey = "useSpecialPad" + std::to_string(p);
            std::string classKey = "specialPadClass" + std::to_string(p);

            useSpecialPads[p - 1].setFromToml(input, useKey, false);
            specialPadClasses[p - 1].setFromToml(input, classKey, false);
        }
        isMotionControlsEnabled.setFromToml(input, "isMotionControlsEnabled", is_game_specific);
        useUnifiedInputConfig.setFromToml(input, "useUnifiedInputConfig", is_game_specific);
        backgroundControllerInput.setFromToml(input, "backgroundControllerInput", is_game_specific);
        isKeyboardBindingsDisabled.setFromToml(input, "isKeyboardBindingsDisabled",
                                               is_game_specific);
        xCircleButtonSwap.setFromToml(input, "xCircleButtonSwap", is_game_specific);
        usbDeviceBackend.setFromToml(input, "usbDeviceBackend", is_game_specific);
    }

    if (data.contains("Audio")) {
        const toml::value& audio = data.at("Audio");

        micDevice.setFromToml(audio, "micDevice", is_game_specific);
        audioBackend.setFromToml(audio, "audioBackend", is_game_specific);
        mainOutputDevice.setFromToml(audio, "mainOutputDevice", is_game_specific);
        padSpkOutputDevice.setFromToml(audio, "padSpkOutputDevice", is_game_specific);
    }

    if (data.contains("GPU")) {
        const toml::value& gpu = data.at("GPU");

        fsrEnabled.setFromToml(gpu, "fsrEnabled", is_game_specific);
        rcasEnabled.setFromToml(gpu, "rcasEnabled", is_game_specific);
        rcasAttenuation.setFromToml(gpu, "rcasAttenuation", is_game_specific);

        if (is_game_specific) {
            if (auto opt = toml::get_optional<int>(gpu, "readbackSpeedMode")) {
                readbackSpeedMode.game_specific_value = static_cast<ReadbackSpeed>(*opt);
            }
        } else {
            if (auto opt = toml::get_optional<int>(gpu, "readbackSpeedMode")) {
                readbackSpeedMode.base_value = static_cast<ReadbackSpeed>(*opt);
            }
        }
        if (is_game_specific) {
            if (auto opt = toml::get_optional<double>(gpu, "rcasAttenuation")) {
                rcasAttenuation.game_specific_value = static_cast<float>(*opt);
            }
        } else {
            if (auto opt = toml::get_optional<double>(gpu, "rcasAttenuation")) {
                rcasAttenuation.base_value = static_cast<float>(*opt);
            }
        }

        isNullGpu.setFromToml(gpu, "nullGpu", false);
        shouldDumpShaders.setFromToml(gpu, "dumpShaders", is_game_specific);
        shouldPatchShaders.setFromToml(gpu, "patchShaders", is_game_specific);
        inlineFetchShader.setFromToml(gpu, "inlineFetchShader", is_game_specific);
        vblankFrequency.setFromToml(gpu, "vblankFrequency", is_game_specific);
        isHDRAllowed.setFromToml(gpu, "allowHDR", is_game_specific);
        shaderSkipsEnabled.setFromToml(gpu, "shaderSkipsEnabled", is_game_specific);
        fpsLimit.setFromToml(gpu, "fpsLimit", is_game_specific);
        fpsLimiterEnabled.setFromToml(gpu, "fpsLimiterEnabled", is_game_specific);
        windowWidth.setFromToml(gpu, "screenWidth", is_game_specific);
        windowHeight.setFromToml(gpu, "screenHeight", is_game_specific);
        windowPosX.setFromToml(gpu, "windowPosX", false);
        windowPosY.setFromToml(gpu, "windowPosY", false);
        internalScreenWidth.setFromToml(gpu, "internalScreenWidth", is_game_specific);
        internalScreenHeight.setFromToml(gpu, "internalScreenHeight", is_game_specific);
        isNullGpu.setFromToml(gpu, "nullGpu", is_game_specific);
        shouldCopyGPUBuffers.setFromToml(gpu, "copyGPUBuffers", is_game_specific);
        readbackLinearImagesEnabled.setFromToml(gpu, "readbackLinearImages", is_game_specific);
        directMemoryAccessEnabled.setFromToml(gpu, "directMemoryAccess", is_game_specific);
        isFullscreen.setFromToml(gpu, "Fullscreen", is_game_specific);
        fullscreenMode.setFromToml(gpu, "FullscreenMode", is_game_specific);
        if (is_game_specific) {
            if (auto opt = toml::get_optional<std::string>(gpu, "presentMode")) {
                presentMode.game_specific_value = *opt;
            }
        } else {
            if (auto opt = toml::get_optional<std::string>(gpu, "presentMode")) {
                presentMode.base_value = *opt;
            }
        }
    }

    if (data.contains("Vulkan")) {
        const toml::value& vk = data.at("Vulkan");

        gpuId.setFromToml(vk, "gpuId", is_game_specific);
        vkValidationCore.setFromToml(vk, "validation_core", is_game_specific);
        vkValidation.setFromToml(vk, "validation", is_game_specific);
        vkValidationSync.setFromToml(vk, "validation_sync", is_game_specific);
        vkValidationGpu.setFromToml(vk, "validation_gpu", is_game_specific);
        vkCrashDiagnostic.setFromToml(vk, "crashDiagnostic", is_game_specific);
        vkHostMarkers.setFromToml(vk, "hostMarkers", is_game_specific);
        vkGuestMarkers.setFromToml(vk, "guestMarkers", is_game_specific);
        rdocEnable.setFromToml(vk, "rdocEnable", is_game_specific);
        pipelineCacheEnable.setFromToml(vk, "pipelineCacheEnable", is_game_specific);
        pipelineCacheArchive.setFromToml(vk, "pipelineCacheArchive", is_game_specific);
        asyncShaderCompilation.setFromToml(vk, "asyncShaderCompilation", is_game_specific);
    }
    string current_version = {};

    if (data.contains("Debug")) {
        const toml::value& debug = data.at("Debug");

        isDebugDump.setFromToml(debug, "DebugDump", is_game_specific);
        isSeparateLogFilesEnabled =
            toml::find_or<bool>(debug, "isSeparateLogFilesEnabled", is_game_specific);
        isShaderDebug.setFromToml(debug, "CollectShader", is_game_specific);
        showFpsCounter.setFromToml(debug, "showFpsCounter", is_game_specific);
        logEnabled.setFromToml(debug, "logEnabled", is_game_specific);
        current_version = toml::find_or<std::string>(debug, "ConfigVersion", current_version);
    }

    if (data.contains("GUI")) {
        const toml::value& gui = data.at("GUI");

        g_customBackgroundImage = toml::find_or<std::string>(gui, "CustomBackgroundImage", "");
        load_game_size = toml::find_or<bool>(gui, "loadGameSizeEnabled", true);
        showBackgroundImage = toml::find_or<bool>(gui, "showBackgroundImage", true);
        backgroundImageOpacity = toml::find_or<int>(gui, "backgroundImageOpacity", 50);
        logOpacity = toml::find_or<int>(gui, "logOpacity", 100);
        bgOpacity = toml::find_or<int>(gui, "bgOpacity", 100);
        iconBgOpacity = toml::find_or<int>(gui, "iconBgOpacity", 150);

        m_icon_size = toml::find_or<int>(gui, "iconSize", 36);
        m_icon_size_grid = toml::find_or<int>(gui, "iconSizeGrid", 69);
        m_slider_pos = toml::find_or<int>(gui, "sliderPos", 0);
        m_slider_pos_grid = toml::find_or<int>(gui, "sliderPosGrid", 0);
        m_table_mode = toml::find_or<int>(gui, "gameTableMode", 0);

        mw_themes = toml::find_or<int>(gui, "theme", 0);
        guiStyle = toml::find_or<std::string>(gui, "guiStyle", "");
        consoleShelfUI = toml::find_or<bool>(gui, "consoleShelfUI", true);
        shelfTheme = toml::find_or<std::string>(gui, "shelfTheme", "");
        shelfDefaultHue = toml::find_or<int>(gui, "shelfDefaultHue", 215);
        shelfThemeIndexUrl =
            toml::find_or<std::string>(gui, "shelfThemeIndexUrl", shelfThemeIndexUrl);
        version_path = toml::find_or<std::string>(gui, "version_path", "");

        m_window_size_W = toml::find_or<int>(gui, "mw_width", 1280);
        m_window_size_H = toml::find_or<int>(gui, "mw_height", 720);
        main_window_geometry_x = toml::find_or<int>(gui, "geometry_x", 400);
        main_window_geometry_y = toml::find_or<int>(gui, "geometry_y", 400);
        main_window_geometry_w = toml::find_or<int>(gui, "geometry_w", 1280);
        main_window_geometry_h = toml::find_or<int>(gui, "geometry_h", 720);
        settings_dialog_geometry_x = toml::find_or<int>(gui, "settings_geometry_x", 200);
        settings_dialog_geometry_y = toml::find_or<int>(gui, "settings_geometry_y", 200);
        settings_dialog_geometry_w = toml::find_or<int>(gui, "settings_geometry_w", 900);
        settings_dialog_geometry_h = toml::find_or<int>(gui, "settings_geometry_h", 700);
        game_specific_dialog_geometry_x = toml::find_or<int>(gui, "game_specific_geometry_x", 200);
        game_specific_dialog_geometry_y = toml::find_or<int>(gui, "game_specific_geometry_y", 200);
        game_specific_dialog_geometry_w = toml::find_or<int>(gui, "game_specific_geometry_w", 900);
        game_specific_dialog_geometry_h = toml::find_or<int>(gui, "game_specific_geometry_h", 700);
        launcher_boot = toml::find_or<bool>(gui, "launcher_boot", false);
        isQT = toml::find_or<bool>(gui, "isQT", false);
        isSDL = toml::find_or<bool>(gui, "isSDL", false);
        isGameRunning = toml::find_or<bool>(gui, "isGameRunning", false);

        toolbar_visibility_settings.clear();
        if (gui.contains("ToolbarVisibility") && gui.at("ToolbarVisibility").is_table()) {
            for (const auto& [key, value] : gui.at("ToolbarVisibility").as_table()) {
                if (value.is_boolean()) {
                    toolbar_visibility_settings[key] = toml::get<bool>(value);
                }
            }
        }

        std::vector<std::filesystem::path> merged_directories;
        std::vector<bool> merged_directories_enabled;

        const auto directories_array =
            toml::find_or<std::vector<std::u8string>>(gui, "Directories", {});

        try {
            directories_enabled = toml::find<std::vector<bool>>(gui, "DirectoriesEnabled");
        } catch (...) {
            directories_enabled.resize(directories_array.size(), true);
        }
        if (directories_enabled.size() < directories_array.size()) {
            directories_enabled.resize(directories_array.size(), true);
        }

        for (size_t i = 0; i < directories_array.size(); i++) {
            merged_directories.push_back(std::filesystem::path{directories_array[i]});
            merged_directories_enabled.push_back(
                i < directories_enabled.size() ? directories_enabled[i] : true);
        }

        const auto install_dirs_array =
            toml::find_or<std::vector<std::u8string>>(gui, "installDirs", {});

        std::vector<bool> install_dirs_enabled;
        try {
            install_dirs_enabled = toml::find<std::vector<bool>>(gui, "installDirsEnabled");
        } catch (...) {
            install_dirs_enabled.resize(install_dirs_array.size(), true);
        }
        if (install_dirs_enabled.size() < install_dirs_array.size()) {
            install_dirs_enabled.resize(install_dirs_array.size(), true);
        }

        for (size_t i = 0; i < install_dirs_array.size(); i++) {
            std::filesystem::path new_dir = std::filesystem::path{install_dirs_array[i]};
            bool already_exists = false;
            for (const auto& existing_dir : merged_directories) {
                if (existing_dir == new_dir) {
                    already_exists = true;
                    break;
                }
            }
            if (!already_exists) {
                merged_directories.push_back(new_dir);
                merged_directories_enabled.push_back(
                    i < install_dirs_enabled.size() ? install_dirs_enabled[i] : true);
            }
        }

        settings_directories.clear();
        for (size_t i = 0; i < merged_directories.size(); i++) {
            settings_directories.push_back({merged_directories[i], merged_directories_enabled[i]});
        }

        std::filesystem::path addon_dir1 =
            toml::find_fs_path_or(gui, "addonDirectories", std::filesystem::path{});
        std::filesystem::path addon_dir2 =
            toml::find_fs_path_or(gui, "addonInstallDir", std::filesystem::path{});

        if (!addon_dir1.empty()) {
            settings_addon_directories = addon_dir1;
        } else if (!addon_dir2.empty()) {
            settings_addon_directories = addon_dir2;
        }
        save_data_path = toml::find_fs_path_or(gui, "saveDataPath", save_data_path);
        showLabelsUnderIcons.setFromToml(gui, "showLabelsUnderIcons", false);
        enableColorFilter.setFromToml(gui, "enableColorFilter", false);
        m_elf_viewer = toml::find_or<std::vector<std::string>>(gui, "elfDirs", {});
        m_recent_files = toml::find_or<std::vector<std::string>>(gui, "recentFiles", {});
        emulator_language = toml::find_or<std::string>(gui, "emulatorLanguage", emulator_language);
    }

    if (data.contains("Settings")) {
        const toml::value& settings = data.at("Settings");
        m_language = toml::find_or<int>(settings, "consoleLanguage", m_language);
    }

    if (data.contains("Keys")) {
        const toml::value& keys = data.at("Keys");
        trophyKey = toml::find_or<std::string>(keys, "TrophyKey", trophyKey);
    }

    if (data.contains("ShaderSkip")) {
        const toml::value& shader_skip_data = data.at("ShaderSkip");
        for (const auto& [game_id, hash_list] : shader_skip_data.as_table()) {
            std::vector<std::string> hashes;
            for (const auto& hash : hash_list.as_array()) {
                hashes.push_back(hash.as_string());
            }
            all_skipped_shader_hashes[game_id] = std::move(hashes);
        }
    }

    const std::vector<std::string> allowed_languages = {
        "ar_SA", "da_DK", "de_DE", "el_GR", "en_US", "es_ES", "fa_IR", "fi_FI", "fr_FR", "hu_HU",
        "id_ID", "it_IT", "ja_JP", "ko_KR", "lt_LT", "nb_NO", "nl_NL", "pl_PL", "pt_BR", "pt_PT",
        "ro_RO", "ru_RU", "sq_AL", "sv_SE", "tr_TR", "uk_UA", "vi_VN", "zh_CN", "zh_TW"};

    if (std::find(allowed_languages.begin(), allowed_languages.end(), emulator_language) ==
        allowed_languages.end()) {
        emulator_language = "en_US";
        save(path);
    }
}

void sortTomlSections(toml::ordered_value& data) {
    toml::ordered_value ordered_data;
    std::vector<std::string> section_order = {"General", "Input", "Audio", "GPU",     "Vulkan",
                                              "Debug",   "Keys",  "GUI",   "Settings"};
    section_order.insert(section_order.begin() + 8, "ShaderSkip");
    section_order.push_back("HostOverrides");

    for (const auto& section : section_order) {
        if (data.contains(section)) {
            std::vector<std::string> keys;
            for (const auto& item : data.at(section).as_table()) {
                keys.push_back(item.first);
            }

            std::sort(keys.begin(), keys.end(), [](const std::string& a, const std::string& b) {
                return std::lexicographical_compare(
                    a.begin(), a.end(), b.begin(), b.end(), [](char a_char, char b_char) {
                        return std::tolower(a_char) < std::tolower(b_char);
                    });
            });

            toml::ordered_value ordered_section;
            for (const auto& key : keys) {
                ordered_section[key] = data.at(section).at(key);
            }

            ordered_data[section] = ordered_section;
        }
    }

    data = ordered_data;
}

static void SaveImpl(const std::filesystem::path& path, bool is_game_specific) {
    toml::ordered_value data;

    std::error_code error;
    if (std::filesystem::exists(path, error)) {
        try {
            std::ifstream ifs;
            ifs.exceptions(std::ifstream::failbit | std::ifstream::badbit);
            ifs.open(path, std::ios_base::binary);
            data = toml::parse<toml::ordered_type_config>(
                ifs, std::string{fmt::UTF(path.filename().u8string()).data});
        } catch (const std::exception& ex) {
            fmt::print("Exception trying to parse config file. Exception: {}\n", ex.what());
            return;
        }
    } else {
        if (error) {
            fmt::print("Filesystem error: {}\n", error.message());
        }
        fmt::print("Saving new configuration file {}\n", fmt::UTF(path.u8string()));
    }

    if (is_game_specific) {
        data["General"]["volumeSlider"] =
            volumeSlider.game_specific_value.value_or(volumeSlider.base_value);
        data["General"]["muteEnabled"] =
            muteEnabled.game_specific_value.value_or(muteEnabled.base_value);
        data["General"]["isPS4Pro"] = isNeo.game_specific_value.value_or(isNeo.base_value);
        data["General"]["isDevKit"] = isDevKit.game_specific_value.value_or(isDevKit.base_value);
        data["General"]["extraDmemInMbytes"] =
            extraDmemInMbytes.game_specific_value.value_or(extraDmemInMbytes.base_value);
        data["General"]["extraFmemInMbytes"] =
            extraFmemInMbytes.game_specific_value.value_or(extraFmemInMbytes.base_value);
        data["General"]["useHostMemoryFallback"] =
            useHostMemoryFallback.game_specific_value.value_or(useHostMemoryFallback.base_value);
        data["General"]["memoryCompressionLevel"] =
            memoryCompressionLevel.game_specific_value.value_or(memoryCompressionLevel.base_value);
        data["General"]["isShadNetEnabled"] =
            isShadNetEnabled.game_specific_value.value_or(isShadNetEnabled.base_value);
        data["General"]["isTrophyPopupDisabled"] =
            isTrophyPopupDisabled.game_specific_value.value_or(isTrophyPopupDisabled.base_value);
        data["General"]["trophyNotificationDuration"] =
            trophyNotificationDuration.game_specific_value.value_or(
                trophyNotificationDuration.base_value);
        data["General"]["logFilter"] = logFilter.game_specific_value.value_or(logFilter.base_value);
        data["General"]["logType"] = logType.game_specific_value.value_or(logType.base_value);
        data["General"]["isIdenticalLogGrouped"] =
            isIdenticalLogGrouped.game_specific_value.value_or(isIdenticalLogGrouped.base_value);
        data["General"]["restartWithBaseGame"] =
            restartWithBaseGame.game_specific_value.value_or(restartWithBaseGame.base_value);
        data["General"]["separateUpdateEnabled"] =
            separateupdatefolder.game_specific_value.value_or(separateupdatefolder.base_value);
        data["General"]["screenTipDisable"] =
            screenTipDisable.game_specific_value.value_or(screenTipDisable.base_value);
        data["General"]["isSideTrophy"] =
            isSideTrophy.game_specific_value.value_or(isSideTrophy.base_value);
        data["General"]["isConnectedToNetwork"] =
            isConnectedToNetwork.game_specific_value.value_or(isConnectedToNetwork.base_value);
        data["General"]["httpHostOverride"] =
            httpHostOverride.game_specific_value.value_or(httpHostOverride.base_value);
        data["General"]["firstBootHandled"] =
            firstBootHandled.game_specific_value.value_or(firstBootHandled.base_value);
        data["General"]["defaultControllerID"] =
            defaultControllerID.game_specific_value.value_or(defaultControllerID.base_value);
        data["General"]["activeControllerID"] =
            activeControllerID.game_specific_value.value_or(activeControllerID.base_value);
        data["General"]["enableAutoBackup"] =
            enableAutoBackup.game_specific_value.value_or(enableAutoBackup.base_value);
        data["General"]["enableMods"] =
            enableMods.game_specific_value.value_or(enableMods.base_value);
        data["General"]["enableUpdates"] =
            enableUpdates.game_specific_value.value_or(enableUpdates.base_value);
        data["General"]["app0_read_bandwidth_mibps"] =
            app0_read_bandwidth_mibps.game_specific_value.value_or(
                app0_read_bandwidth_mibps.base_value);
        data["General"]["app0_read_disable_time_stretching"] =
            app0_read_disable_time_stretching.game_specific_value.value_or(
                app0_read_disable_time_stretching.base_value);
        data["General"]["app0_read_unlimited_sequential_read_speed"] =
            app0_read_unlimited_sequential_read_speed.game_specific_value.value_or(
                app0_read_unlimited_sequential_read_speed.base_value);
    } else {
        data["General"]["volumeSlider"] = volumeSlider.base_value;
        data["General"]["muteEnabled"] = muteEnabled.base_value;
        data["General"]["isPS4Pro"] = isNeo.base_value;
        data["General"]["isDevKit"] = isDevKit.base_value;
        data["General"]["extraDmemInMbytes"] = extraDmemInMbytes.base_value;
        data["General"]["extraFmemInMbytes"] = extraFmemInMbytes.base_value;
        data["General"]["useHostMemoryFallback"] = useHostMemoryFallback.base_value;
        data["General"]["memoryCompressionLevel"] = memoryCompressionLevel.base_value;
        data["General"]["isShadNetEnabled"] = isShadNetEnabled.base_value;
        data["General"]["isTrophyPopupDisabled"] = isTrophyPopupDisabled.base_value;
        data["General"]["trophyNotificationDuration"] = trophyNotificationDuration.base_value;
        data["General"]["logFilter"] = logFilter.base_value;
        data["General"]["logType"] = logType.base_value;
        data["General"]["isIdenticalLogGrouped"] = isIdenticalLogGrouped.base_value;
        data["General"]["restartWithBaseGame"] = restartWithBaseGame.base_value;
        data["General"]["separateUpdateEnabled"] = separateupdatefolder.base_value;
        data["General"]["screenTipDisable"] = screenTipDisable.base_value;
        data["General"]["isSideTrophy"] = isSideTrophy.base_value;
        data["General"]["isConnectedToNetwork"] = isConnectedToNetwork.base_value;
        data["General"]["httpHostOverride"] = httpHostOverride.base_value;
        data["General"]["firstBootHandled"] = firstBootHandled.base_value;
        data["General"]["defaultControllerID"] = defaultControllerID.base_value;
        data["General"]["activeControllerID"] = activeControllerID.base_value;
        data["General"]["enableAutoBackup"] = enableAutoBackup.base_value;
        data["General"]["enableMods"] = enableMods.base_value;
        data["General"]["enableUpdates"] = enableUpdates.base_value;
        data["General"]["app0_read_bandwidth_mibps"] = app0_read_bandwidth_mibps.base_value;
        data["General"]["app0_read_disable_time_stretching"] =
            app0_read_disable_time_stretching.base_value;
        data["General"]["app0_read_unlimited_sequential_read_speed"] =
            app0_read_unlimited_sequential_read_speed.base_value;
    }
    std::vector<int> custom_cores_int;
    for (u32 core : customCpuCores) {
        custom_cores_int.push_back(static_cast<int>(core));
    }
    data["General"]["customCpuCores"] = custom_cores_int;

    data["General"]["playBGM"] = playBGM;
    data["General"]["BGMvolume"] = BGMvolume;
    data["General"]["enableDiscordRPC"] = enableDiscordRPC;
    data["General"]["userNames"] = userNames.base_value;
    data["General"]["playerEnabledStates"] = playerEnabledStates.base_value;
    data["General"]["shadNetEnabledStates"] = shadNetEnabledStates.base_value;
    data["General"]["shadNetNpids"] = shadNetNpids.base_value;
    data["General"]["shadNetPasswords"] = shadNetPasswords.base_value;
    data["General"]["shadnetServer"] = shadnet_server.base_value;
    data["General"]["shadnetWebApiServer"] = shadnet_webapi_server.base_value;
    data["General"]["signalingInfo"] = signaling_info.base_value;
    data["General"]["enableUPnP"] = enable_upnp.base_value;
    data["General"]["p2pPort"] = p2p_port.base_value;
    data["General"]["disableHttps"] = disable_https.base_value;
    data["General"]["updateChannel"] = updateChannel;
    data["General"]["chooseHomeTab"] = chooseHomeTab;
    data["General"]["showSplash"] = isShowSplash.base_value;
    data["General"]["autoUpdate"] = isAutoUpdate;
    data["General"]["pauseOnUnfocus"] = pauseOnUnfocus.base_value;
    data["General"]["showWelcomeDialog"] = showWelcomeDialog.base_value;
    data["General"]["alwaysShowChangelog"] = isAlwaysShowChangelog;
    data["General"]["DisableHardcodedHotkeys"] = isDisableHardcodedHotkeys.base_value;
    data["General"]["UseHomeButtonForHotkeys"] = homeButtonHotkey.base_value;
    data["General"]["GamesMenuUI"] = bootGamesMenu;
    data["General"]["HubMenuUI"] = bootHubMenu;
    data["General"]["compatibilityEnabled"] = compatibilityData;
    data["General"]["checkCompatibilityOnStartup"] = checkCompatibilityOnStartup;
    data["General"]["screenshotNotificationsEnabled"] = screenshotNotificationsEnabled;
    data["General"]["sysModulesPath"] = string{fmt::UTF(sys_modules_path.u8string()).data};
    data["General"]["fontsPath"] = string{fmt::UTF(fonts_path.u8string()).data};

    if (is_game_specific) {
        data["Input"]["cursorState"] =
            cursorState.game_specific_value.value_or(cursorState.base_value);
        data["Input"]["cursorHideTimeout"] =
            cursorHideTimeout.game_specific_value.value_or(cursorHideTimeout.base_value);
        data["Input"]["isMotionControlsEnabled"] =
            isMotionControlsEnabled.game_specific_value.value_or(
                isMotionControlsEnabled.base_value);
        data["Input"]["useUnifiedInputConfig"] =
            useUnifiedInputConfig.game_specific_value.value_or(useUnifiedInputConfig.base_value);
        data["Input"]["backgroundControllerInput"] =
            backgroundControllerInput.game_specific_value.value_or(
                backgroundControllerInput.base_value);
        data["Input"]["isKeyboardBindingsDisabled"] =
            isKeyboardBindingsDisabled.game_specific_value.value_or(
                isKeyboardBindingsDisabled.base_value);
        data["Input"]["xCircleButtonSwap"] =
            xCircleButtonSwap.game_specific_value.value_or(xCircleButtonSwap.base_value);
        data["Input"]["usbDeviceBackend"] =
            usbDeviceBackend.game_specific_value.value_or(usbDeviceBackend.base_value);
    } else {
        data["Input"]["cursorState"] = cursorState.base_value;
        data["Input"]["cursorHideTimeout"] = cursorHideTimeout.base_value;
        data["Input"]["isMotionControlsEnabled"] = isMotionControlsEnabled.base_value;
        data["Input"]["useUnifiedInputConfig"] = useUnifiedInputConfig.base_value;
        data["Input"]["backgroundControllerInput"] = backgroundControllerInput.base_value;
        data["Input"]["isKeyboardBindingsDisabled"] = isKeyboardBindingsDisabled.base_value;
        data["Input"]["xCircleButtonSwap"] = xCircleButtonSwap.base_value;
        data["Input"]["usbDeviceBackend"] = usbDeviceBackend.base_value;
    }
    for (int p = 1; p <= 4; p++) {
        std::string useKey = "useSpecialPad" + std::to_string(p);
        std::string classKey = "specialPadClass" + std::to_string(p);
        useSpecialPads[p - 1].setTomlValue(data, "Input", useKey, is_game_specific);
        specialPadClasses[p - 1].setTomlValue(data, "Input", classKey, is_game_specific);
    }

    if (is_game_specific) {
        data["Audio"]["micDevice"] = micDevice.game_specific_value.value_or(micDevice.base_value);
        data["Audio"]["audioBackend"] =
            static_cast<int>(audioBackend.game_specific_value.value_or(audioBackend.base_value));
        data["Audio"]["mainOutputDevice"] =
            mainOutputDevice.game_specific_value.value_or(mainOutputDevice.base_value);
        data["Audio"]["padSpkOutputDevice"] =
            padSpkOutputDevice.game_specific_value.value_or(padSpkOutputDevice.base_value);
    } else {
        data["Audio"]["micDevice"] = micDevice.base_value;
        data["Audio"]["audioBackend"] = static_cast<int>(audioBackend.base_value);
        data["Audio"]["mainOutputDevice"] = mainOutputDevice.base_value;
        data["Audio"]["padSpkOutputDevice"] = padSpkOutputDevice.base_value;
    }

    if (is_game_specific) {
        data["GPU"]["rcasAttenuation"] =
            rcasAttenuation.game_specific_value.value_or(rcasAttenuation.base_value);
        data["GPU"]["fsrEnabled"] = fsrEnabled.game_specific_value.value_or(fsrEnabled.base_value);
        data["GPU"]["rcasEnabled"] =
            rcasEnabled.game_specific_value.value_or(rcasEnabled.base_value);
        data["GPU"]["fpsLimit"] = fpsLimit.game_specific_value.value_or(fpsLimit.base_value);
        data["GPU"]["fpsLimiterEnabled"] =
            fpsLimiterEnabled.game_specific_value.value_or(fpsLimiterEnabled.base_value);
        data["GPU"]["screenWidth"] =
            windowWidth.game_specific_value.value_or(windowWidth.base_value);
        data["GPU"]["screenHeight"] =
            windowHeight.game_specific_value.value_or(windowHeight.base_value);
        data["GPU"]["internalScreenWidth"] =
            internalScreenWidth.game_specific_value.value_or(internalScreenWidth.base_value);
        data["GPU"]["internalScreenHeight"] =
            internalScreenHeight.game_specific_value.value_or(internalScreenHeight.base_value);
        data["GPU"]["nullGpu"] = isNullGpu.game_specific_value.value_or(isNullGpu.base_value);
        data["GPU"]["copyGPUBuffers"] =
            shouldCopyGPUBuffers.game_specific_value.value_or(shouldCopyGPUBuffers.base_value);
        data["GPU"]["readbackSpeedMode"] = static_cast<int>(
            readbackSpeedMode.game_specific_value.value_or(readbackSpeedMode.base_value));
        data["GPU"]["readbackLinearImages"] =
            readbackLinearImagesEnabled.game_specific_value.value_or(
                readbackLinearImagesEnabled.base_value);
        data["GPU"]["directMemoryAccess"] = directMemoryAccessEnabled.game_specific_value.value_or(
            directMemoryAccessEnabled.base_value);
        data["GPU"]["dumpShaders"] =
            shouldDumpShaders.game_specific_value.value_or(shouldDumpShaders.base_value);
        data["GPU"]["patchShaders"] =
            shouldPatchShaders.game_specific_value.value_or(shouldPatchShaders.base_value);
        data["GPU"]["inlineFetchShader"] =
            inlineFetchShader.game_specific_value.value_or(inlineFetchShader.base_value);
        data["GPU"]["vblankFrequency"] =
            vblankFrequency.game_specific_value.value_or(vblankFrequency.base_value);
        data["GPU"]["Fullscreen"] =
            isFullscreen.game_specific_value.value_or(isFullscreen.base_value);
        data["GPU"]["FullscreenMode"] =
            fullscreenMode.game_specific_value.value_or(fullscreenMode.base_value);
        data["GPU"]["presentMode"] =
            presentMode.game_specific_value.value_or(presentMode.base_value);
        data["GPU"]["allowHDR"] =
            isHDRAllowed.game_specific_value.value_or(isHDRAllowed.base_value);
        data["GPU"]["shaderSkipsEnabled"] =
            shaderSkipsEnabled.game_specific_value.value_or(shaderSkipsEnabled.base_value);
    } else {
        data["GPU"]["rcasAttenuation"] = rcasAttenuation.base_value;
        data["GPU"]["fsrEnabled"] = fsrEnabled.base_value;
        data["GPU"]["rcasEnabled"] = rcasEnabled.base_value;
        data["GPU"]["fpsLimit"] = fpsLimit.base_value;
        data["GPU"]["fpsLimiterEnabled"] = fpsLimiterEnabled.base_value;
        data["GPU"]["screenWidth"] = windowWidth.base_value;
        data["GPU"]["screenHeight"] = windowHeight.base_value;
        data["GPU"]["windowPosX"] = windowPosX.base_value;
        data["GPU"]["windowPosY"] = windowPosY.base_value;
        data["GPU"]["internalScreenWidth"] = internalScreenWidth.base_value;
        data["GPU"]["internalScreenHeight"] = internalScreenHeight.base_value;
        data["GPU"]["nullGpu"] = isNullGpu.base_value;
        data["GPU"]["copyGPUBuffers"] = shouldCopyGPUBuffers.base_value;
        data["GPU"]["readbackSpeedMode"] = static_cast<int>(readbackSpeedMode.base_value);
        data["GPU"]["readbackLinearImages"] = readbackLinearImagesEnabled.base_value;
        data["GPU"]["directMemoryAccess"] = directMemoryAccessEnabled.base_value;
        data["GPU"]["dumpShaders"] = shouldDumpShaders.base_value;
        data["GPU"]["patchShaders"] = shouldPatchShaders.base_value;
        data["GPU"]["inlineFetchShader"] = inlineFetchShader.base_value;
        data["GPU"]["vblankFrequency"] = vblankFrequency.base_value;
        data["GPU"]["Fullscreen"] = isFullscreen.base_value;
        data["GPU"]["FullscreenMode"] = fullscreenMode.base_value;
        data["GPU"]["presentMode"] = presentMode.base_value;
        data["GPU"]["allowHDR"] = isHDRAllowed.base_value;
        data["GPU"]["shaderSkipsEnabled"] = shaderSkipsEnabled.base_value;
    }

    if (is_game_specific) {
        data["Vulkan"]["gpuId"] = gpuId.game_specific_value.value_or(gpuId.base_value);
        data["Vulkan"]["validation"] =
            vkValidation.game_specific_value.value_or(vkValidation.base_value);
        data["Vulkan"]["validation_core"] =
            vkValidationCore.game_specific_value.value_or(vkValidationCore.base_value);
        data["Vulkan"]["validation_sync"] =
            vkValidationSync.game_specific_value.value_or(vkValidationSync.base_value);
        data["Vulkan"]["validation_gpu"] =
            vkValidationGpu.game_specific_value.value_or(vkValidationGpu.base_value);
        data["Vulkan"]["crashDiagnostic"] =
            vkCrashDiagnostic.game_specific_value.value_or(vkCrashDiagnostic.base_value);
        data["Vulkan"]["hostMarkers"] =
            vkHostMarkers.game_specific_value.value_or(vkHostMarkers.base_value);
        data["Vulkan"]["guestMarkers"] =
            vkGuestMarkers.game_specific_value.value_or(vkGuestMarkers.base_value);
        data["Vulkan"]["rdocEnable"] =
            rdocEnable.game_specific_value.value_or(rdocEnable.base_value);
        data["Vulkan"]["pipelineCacheEnable"] =
            pipelineCacheEnable.game_specific_value.value_or(pipelineCacheEnable.base_value);
        data["Vulkan"]["pipelineCacheArchive"] =
            pipelineCacheArchive.game_specific_value.value_or(pipelineCacheArchive.base_value);
        data["Vulkan"]["asyncShaderCompilation"] =
            asyncShaderCompilation.game_specific_value.value_or(asyncShaderCompilation.base_value);
    } else {
        data["Vulkan"]["gpuId"] = gpuId.base_value;
        data["Vulkan"]["validation"] = vkValidation.base_value;
        data["Vulkan"]["validation_core"] = vkValidationCore.base_value;
        data["Vulkan"]["validation_sync"] = vkValidationSync.base_value;
        data["Vulkan"]["validation_gpu"] = vkValidationGpu.base_value;
        data["Vulkan"]["crashDiagnostic"] = vkCrashDiagnostic.base_value;
        data["Vulkan"]["hostMarkers"] = vkHostMarkers.base_value;
        data["Vulkan"]["guestMarkers"] = vkGuestMarkers.base_value;
        data["Vulkan"]["rdocEnable"] = rdocEnable.base_value;
        data["Vulkan"]["pipelineCacheEnable"] = pipelineCacheEnable.base_value;
        data["Vulkan"]["pipelineCacheArchive"] = pipelineCacheArchive.base_value;
        data["Vulkan"]["asyncShaderCompilation"] = asyncShaderCompilation.base_value;
    }

    if (is_game_specific) {
        data["Debug"]["DebugDump"] =
            isDebugDump.game_specific_value.value_or(isDebugDump.base_value);
        data["Debug"]["CollectShader"] =
            isShaderDebug.game_specific_value.value_or(isShaderDebug.base_value);
        data["Debug"]["isSeparateLogFilesEnabled"] =
            isSeparateLogFilesEnabled.game_specific_value.value_or(
                isSeparateLogFilesEnabled.base_value);
        data["Debug"]["showFpsCounter"] =
            showFpsCounter.game_specific_value.value_or(showFpsCounter.base_value);
        data["Debug"]["logEnabled"] =
            logEnabled.game_specific_value.value_or(logEnabled.base_value);
    } else {
        data["Debug"]["DebugDump"] = isDebugDump.base_value;
        data["Debug"]["CollectShader"] = isShaderDebug.base_value;
        data["Debug"]["isSeparateLogFilesEnabled"] = isSeparateLogFilesEnabled.base_value;
        data["Debug"]["showFpsCounter"] = showFpsCounter.base_value;
        data["Debug"]["logEnabled"] = logEnabled.base_value;
    }
    data["Keys"]["TrophyKey"] = trophyKey;

    if (is_game_specific) {
        data["Settings"]["consoleLanguage"] = m_language;
    } else {
        data["Settings"]["consoleLanguage"] = m_language;
    }

    std::vector<std::string> directories;
    std::vector<bool> directories_enabled;

    // ... (rest of the code remains the same)
    struct DirEntry {
        std::string path_str;
        bool enabled;
    };

    std::vector<DirEntry> sorted_dirs;
    for (const auto& dirInfo : settings_directories) {
        sorted_dirs.push_back(
            {std::string{fmt::UTF(dirInfo.path.u8string()).data}, dirInfo.enabled});
    }

    std::sort(sorted_dirs.begin(), sorted_dirs.end(), [](const DirEntry& a, const DirEntry& b) {
        return std::lexicographical_compare(
            a.path_str.begin(), a.path_str.end(), b.path_str.begin(), b.path_str.end(),
            [](char a_char, char b_char) { return std::tolower(a_char) < std::tolower(b_char); });
    });

    for (const auto& entry : sorted_dirs) {
        directories.push_back(entry.path_str);
        directories_enabled.push_back(entry.enabled);
    }

    data["GUI"]["Directories"] = directories;
    data["GUI"]["DirectoriesEnabled"] = directories_enabled;
    data["GUI"]["installDirs"] = std::vector<std::string>(directories);
    data["GUI"]["installDirsEnabled"] = std::vector<bool>(directories_enabled);
    std::string addon_dir_str = std::string{fmt::UTF(settings_addon_directories.u8string()).data};
    data["GUI"]["addonDirectories"] = addon_dir_str;
    data["GUI"]["addonInstallDir"] = std::string(addon_dir_str);
    data["GUI"]["saveDataPath"] = std::string{fmt::UTF(save_data_path.u8string()).data};
    data["GUI"]["loadGameSizeEnabled"] = load_game_size;
    data["GUI"]["CustomBackgroundImage"] = g_customBackgroundImage;
    data["GUI"]["showLabelsUnderIcons"] = showLabelsUnderIcons.get();
    data["GUI"]["enableColorFilter"] = enableColorFilter.get();
    data["GUI"]["backgroundImageOpacity"] = backgroundImageOpacity;
    data["GUI"]["showBackgroundImage"] = showBackgroundImage;
    data["GUI"]["descriptionVisible"] = descriptionVisible;
    data["GUI"]["logOpacity"] = logOpacity;
    data["GUI"]["bgOpacity"] = bgOpacity;
    data["GUI"]["iconBgOpacity"] = iconBgOpacity;
    data["GUI"]["emulatorLanguage"] = emulator_language;
    data["GUI"]["nexusApiKey"] = nexus_api_key;
    data["GUI"]["isQT"] = isQT;
    data["GUI"]["isSDL"] = isSDL;
    data["GUI"]["isGameRunning"] = isGameRunning;

    data["GUI"]["mw_width"] = m_window_size_W;
    data["GUI"]["mw_height"] = m_window_size_H;
    data["GUI"]["theme"] = mw_themes;
    data["GUI"]["iconSize"] = m_icon_size;
    data["GUI"]["sliderPos"] = m_slider_pos;
    data["GUI"]["iconSizeGrid"] = m_icon_size_grid;
    data["GUI"]["sliderPosGrid"] = m_slider_pos_grid;
    data["GUI"]["gameTableMode"] = m_table_mode;
    data["GUI"]["geometry_x"] = main_window_geometry_x;
    data["GUI"]["geometry_y"] = main_window_geometry_y;
    data["GUI"]["geometry_w"] = main_window_geometry_w;
    data["GUI"]["geometry_h"] = main_window_geometry_h;
    data["GUI"]["elfDirs"] = m_elf_viewer;
    data["GUI"]["recentFiles"] = m_recent_files;
    data["GUI"]["launcher_boot"] = launcher_boot;
    data["GUI"]["guiStyle"] = guiStyle;
    data["GUI"]["consoleShelfUI"] = consoleShelfUI;
    data["GUI"]["shelfTheme"] = shelfTheme;
    data["GUI"]["shelfDefaultHue"] = shelfDefaultHue;
    data["GUI"]["shelfThemeIndexUrl"] = shelfThemeIndexUrl;
    data["GUI"]["version_path"] = version_path;
    toml::value toolbar_map = toml::table{};
    for (const auto& [name, visible] : toolbar_visibility_settings) {
        toolbar_map[name] = visible;
    }
    data["GUI"]["ToolbarVisibility"] = toolbar_map;

    for (const auto& [game_id, hashes] : all_skipped_shader_hashes) {
        data["ShaderSkip"][game_id] = hashes;
    }

    if (!is_game_specific) {
        toml::value host_overrides_table = toml::table{};
        for (const auto& [key, target] : CurrentHostOverrides()) {
            host_overrides_table[key] = target;
        }
        data["HostOverrides"] = host_overrides_table;
    }

    sortTomlSections(data);

    std::ofstream file(path, std::ios::binary);
    file << data;
    file.close();

    saveMainWindow(path);
}

void saveMainWindow(const std::filesystem::path& path) {
    toml::ordered_value data;

    std::error_code error;
    if (std::filesystem::exists(path, error)) {
        try {
            std::ifstream ifs;
            ifs.exceptions(std::ifstream::failbit | std::ifstream::badbit);
            ifs.open(path, std::ios_base::binary);
            data = toml::parse<toml::ordered_type_config>(
                ifs, std::string{fmt::UTF(path.filename().u8string()).data});
        } catch (const std::exception& ex) {
            fmt::print("Exception trying to parse config file. Exception: {}\n", ex.what());
            return;
        }
    } else {
        if (error) {
            fmt::print("Filesystem error: {}\n", error.message());
        }
        fmt::print("Saving new configuration file {}\n", fmt::UTF(path.u8string()));
    }

    data["GUI"]["mw_width"] = m_window_size_W;
    data["GUI"]["mw_height"] = m_window_size_H;
    data["GUI"]["theme"] = mw_themes;
    data["GUI"]["iconSize"] = m_icon_size;
    data["GUI"]["sliderPos"] = m_slider_pos;
    data["GUI"]["iconSizeGrid"] = m_icon_size_grid;
    data["GUI"]["sliderPosGrid"] = m_slider_pos_grid;
    data["GUI"]["gameTableMode"] = m_table_mode;
    data["GUI"]["geometry_x"] = main_window_geometry_x;
    data["GUI"]["geometry_y"] = main_window_geometry_y;
    data["GUI"]["geometry_w"] = main_window_geometry_w;
    data["GUI"]["geometry_h"] = main_window_geometry_h;
    data["GUI"]["elfDirs"] = m_elf_viewer;
    data["GUI"]["recentFiles"] = m_recent_files;
    data["GUI"]["showLabelsUnderIcons"] = showLabelsUnderIcons.get();
    data["GUI"]["enableColorFilter"] = enableColorFilter.get();
    data["GUI"]["launcher_boot"] = launcher_boot;
    data["GUI"]["guiStyle"] = guiStyle;
    data["GUI"]["consoleShelfUI"] = consoleShelfUI;
    data["GUI"]["shelfTheme"] = shelfTheme;
    data["GUI"]["shelfDefaultHue"] = shelfDefaultHue;
    data["GUI"]["shelfThemeIndexUrl"] = shelfThemeIndexUrl;
    data["GUI"]["version_path"] = version_path;
    toml::value toolbar_map = toml::table{};
    for (const auto& [name, visible] : toolbar_visibility_settings) {
        toolbar_map[name] = visible;
    }
    data["GUI"]["ToolbarVisibility"] = toolbar_map;

    sortTomlSections(data);

    std::ofstream file(path, std::ios::binary);
    file << data;
    file.close();
}

void setDefaultValues() {
    // General
    isNeo = false;
    isDevKit = false;
    useHostMemoryFallback = false;
    memoryCompressionLevel = 0;
    extraDmemInMbytes = 0;
    extraFmemInMbytes = 0;

    isShadNetEnabled = false;
    isTrophyPopupDisabled = false;
    trophyNotificationDuration = 6.0;
    enableDiscordRPC = false;
    playBGM = false;
    BGMvolume = 50;
    enableDiscordRPC = true;
    isDisableHardcodedHotkeys = false;
    homeButtonHotkey = false;
    logFilter = "";
    logType = "sync";
    userNames = {"shadPS4", "shadPS4-2", "shadPS4-3", "shadPS4-4"};
    playerEnabledStates = {true, true, true, true};
    shadNetEnabledStates = {false, false, false, false};
    shadNetNpids = {"", "", "", ""};
    shadNetPasswords = {"", "", "", ""};
    shadnet_server = "srv.shadps4.net:31313";
    shadnet_webapi_server = "http://srv.shadps4.net:31315";
    signaling_info = "";
    enable_upnp = true;
    p2p_port = 3658;
    disable_https = false;
    chooseHomeTab = "General";
    isShowSplash = false;
    isSideTrophy = "right";
    compatibilityData = false;

    // Input
    cursorState = HideCursorState::Idle;
    cursorHideTimeout = 5;
    isMotionControlsEnabled = true;
    useUnifiedInputConfig = true;
    overrideControllerColor = false;
    controllerCustomColorRGB[0] = 0;
    controllerCustomColorRGB[1] = 0;
    controllerCustomColorRGB[2] = 255;
    micDevice = "Default Device";
    audioBackend = AudioBackend::SDL;
    backgroundControllerInput = false;
    isKeyboardBindingsDisabled = false;
    mainOutputDevice = "Default Device";
    padSpkOutputDevice = "Default Device";

    // GPU
    isDebugDump = false;
    isShaderDebug = false;
    isShowSplash = false;
    isAutoUpdate = false;
    pauseOnUnfocus = false;
    isAlwaysShowChangelog = false;
    windowWidth = 1280;
    windowHeight = 720;
    internalScreenWidth = 1280;
    internalScreenHeight = 720;
    isNullGpu = false;
    shouldCopyGPUBuffers = false;
    readbackSpeedMode = ReadbackSpeed::Disable;
    shaderSkipsEnabled = false;
    readbackLinearImagesEnabled = false;
    directMemoryAccessEnabled = false;
    shouldDumpShaders = false;
    shouldPatchShaders = false;
    inlineFetchShader = false;
    vblankFrequency = 60;
    isFullscreen = false;
    fullscreenMode = "Windowed";
    presentMode = "Mailbox";
    isHDRAllowed = false;
    fsrEnabled = true;
    rcasEnabled = true;
    rcasAttenuation = 250;
    fpsLimit = 60;
    fpsLimiterEnabled = false;

    // Vulkan
    gpuId = -1;
    vkValidation = false;
    vkValidationSync = false;
    vkValidationGpu = false;
    vkCrashDiagnostic = false;
    vkHostMarkers = false;
    vkGuestMarkers = false;
    rdocEnable = false;
    pipelineCacheEnable = false;
    pipelineCacheArchive = false;
    asyncShaderCompilation = true;

    // Debug
    isDebugDump = false;
    isShaderDebug = false;
    isSeparateLogFilesEnabled = false;
    logEnabled = true;

    // GUI
    load_game_size = true;
    volumeSlider = 100;
    muteEnabled = false;
    isQT = false;
    isSDL = false;
    isGameRunning = false;

    // Settings
    emulator_language = "en_US";
    m_language = 1;
    gpuId = -1;
    compatibilityData = false;
    checkCompatibilityOnStartup = false;
    screenshotNotificationsEnabled = true;
    backgroundImageOpacity = 50;
    showBackgroundImage = true;
    descriptionVisible = true;
    showLabelsUnderIcons = true;
    logOpacity = 100;
    bgOpacity = 100;
    iconBgOpacity = 150;
    enableColorFilter = true;
    launcher_boot = false;
}

constexpr std::string_view GetDefaultGlobalConfig() {
    return R"(# Anything put here will be loaded for all games,
# alongside the game's config or default.ini depending on your preference.

)";
}

constexpr std::string_view GetDefaultInputConfig() {
    return R"(#Feeling lost? Check out the Help section!!

# Keyboard bindings

triangle = f
circle = space
cross = e
square = r

pad_up = w, lalt
pad_up = mousewheelup
pad_down = s, lalt
pad_down = mousewheeldown
pad_left = a, lalt
pad_left = mousewheelleft
pad_right = d, lalt
pad_right = mousewheelright

l1 = rightbutton, lshift
r1 = leftbutton
l2 = rightbutton
r2 = leftbutton, lshift
l3 = x
r3 = q
r3 = middlebutton

options = escape
touchpad = g

key_toggle = i, lalt
mouse_to_joystick = right
mouse_movement_params = 0.5, 1, 0.125
leftjoystick_halfmode = lctrl

axis_left_x_minus = a
axis_left_x_plus = d
axis_left_y_minus = w
axis_left_y_plus = s

# Controller bindings

triangle = triangle
cross = cross
square = square
circle = circle

l1 = l1
l2 = l2
l3 = l3
r1 = r1
r2 = r2
r3 = r3

options = options
touchpad_center = back

pad_up = pad_up
pad_down = pad_down
pad_left = pad_left
pad_right = pad_right

axis_left_x = axis_left_x
axis_left_y = axis_left_y
axis_right_x = axis_right_x
axis_right_y = axis_right_y

# Range of deadzones: 1 (almost none) to 127 (max)
analog_deadzone = leftjoystick, 2, 127
analog_deadzone = rightjoystick, 2, 127

override_controller_color = false, 0, 0, 255
)";
}
std::filesystem::path GetInputConfigFile(const std::string& game_id) {
    // Read configuration file of the game, and if it doesn't exist, generate it from default
    // If that doesn't exist either, generate that from getDefaultConfig() and try again
    // If even the folder is missing, we start with that.

    const auto config_dir = Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "input_config";
    const auto config_file = config_dir / (game_id + ".ini");
    const auto default_config_file = config_dir / "default.ini";

    // Ensure the config directory exists
    if (!std::filesystem::exists(config_dir)) {
        std::filesystem::create_directories(config_dir);
    }

    // Check if the default config exists
    if (!std::filesystem::exists(default_config_file)) {
        // If the default config is also missing, create it from getDefaultConfig()
        const auto default_config = GetDefaultInputConfig();
        std::ofstream default_config_stream(default_config_file);
        if (default_config_stream) {
            default_config_stream << default_config;
        }
    }

    // if empty, we only need to execute the function up until this point
    if (game_id.empty()) {
        return default_config_file;
    }

    if (game_id == "global" && !std::filesystem::exists(config_file)) {
        if (!std::filesystem::exists(config_file)) {
            const auto global_config = GetDefaultGlobalConfig();
            std::ofstream global_config_stream(config_file);
            if (global_config_stream) {
                global_config_stream << global_config;
            }
        }
    }
    if (game_id == "global") {
        std::map<string, string> default_bindings_to_add = {
            {"hotkey_capture_frame", "f12"},
            {"hotkey_screenshot_with_overlays", "lalt, f12"},
            {"hotkey_fullscreen", "f11"},
            {"hotkey_show_fps", "f10"},
            {"hotkey_pause", "f9"},
            {"hotkey_reload_inputs", "f8"},
            {"hotkey_toggle_mouse_to_joystick", "f7"},
            {"hotkey_toggle_mouse_to_gyro", "f6"},
            {"hotkey_toggle_mouse_to_touchpad", "delete"},
            {"hotkey_quit", "lctrl, lshift, end"},
            {"hotkey_volume_up", "kpplus"},
            {"hotkey_volume_down", "kpminus"},
        };
        string legacy_capture_binding;
        bool legacy_capture_binding_found = false;
        std::ifstream global_in(config_file);
        string line;
        while (std::getline(global_in, line)) {
            line.erase(std::remove_if(line.begin(), line.end(),
                                      [](unsigned char c) { return std::isspace(c); }),
                       line.end());
            std::size_t equal_pos = line.find('=');
            if (equal_pos == std::string::npos) {
                continue;
            }
            std::string output_string = line.substr(0, equal_pos);
            if (output_string == "hotkey_renderdoc_capture") {
                legacy_capture_binding = line.substr(equal_pos + 1);
                legacy_capture_binding_found = true;
            }
            default_bindings_to_add.erase(output_string);
        }
        global_in.close();
        if (legacy_capture_binding_found) {
            if (auto it = default_bindings_to_add.find("hotkey_capture_frame");
                it != default_bindings_to_add.end()) {
                it->second = legacy_capture_binding;
            }
        }
        std::ofstream global_out(config_file, std::ios::app);
        for (auto const& b : default_bindings_to_add) {
            global_out << b.first << " = " << b.second << "\n";
        }
    }

    // If game-specific config doesn't exist, create it from the default config
    if (!std::filesystem::exists(config_file)) {
        std::filesystem::copy(default_config_file, config_file);
    }
    return config_file;
}

// CPU configuration functions
Common::CpuCoreMode getCpuCoreMode() {
    return cpuCoreMode.get();
}

void setCpuCoreMode(Common::CpuCoreMode mode) {
    cpuCoreMode.base_value = mode;
}

std::vector<u32> getCustomCpuCores() {
    return customCpuCores;
}

void setCustomCpuCores(const std::vector<u32>& cores) {
    customCpuCores = cores;
}

std::vector<u32> getEffectiveCpuCores() {
    const auto mode = getCpuCoreMode();

    switch (mode) {
    case Common::CpuCoreMode::All: {
        // Return all available cores
        std::vector<u32> all_cores;
        const auto num_cores = std::thread::hardware_concurrency();
        for (u32 i = 0; i < num_cores; ++i) {
            all_cores.push_back(i);
        }
        return all_cores;
    }
    case Common::CpuCoreMode::Efficient: {
        // For simplicity, return half the cores (typically efficient cores)
        // In a real implementation, this would detect actual efficient cores
        const auto num_cores = std::thread::hardware_concurrency();
        const auto efficient_count = num_cores / 2;
        std::vector<u32> efficient_cores;
        for (u32 i = efficient_count; i < num_cores; ++i) {
            efficient_cores.push_back(i);
        }
        return efficient_cores;
    }
    case Common::CpuCoreMode::Custom:
        return getCustomCpuCores();
    default:
        return {};
    }
}

// The NP / ShadNet code (taken as-is from upstream) reads its settings from the JSON-based
// EmulatorSettings and the users from UserManagement. This fork keeps config.toml as the
// source of truth, so after every TOML load we copy the relevant values over in memory.
// Nothing is written to the JSON files.
void SyncToEmulatorSettings() {
    auto& es = EmulatorSettings;

    // Network / ShadNet
    const auto shadnet_states = getShadNetEnabledStates();
    bool any_user_shadnet = false;
    for (bool b : shadnet_states) {
        any_user_shadnet |= b;
    }
    es.SetConnectedToNetwork(getIsConnectedToNetwork());
    es.SetShadNetEnabled(IsShadNetEnabled() || any_user_shadnet);
    es.SetShadNetServer(getShadnetServer());
    es.SetShadNetWebApiServer(getShadnetWebApiServer());
    es.SetUPnPEnabled(IsUPnPEnabled());
    es.SetP2PPort(GetP2PPort());
    es.SetForcedHttpsDisabled(IsHttpsDisabled());

    // Trophy UI / audio
    es.SetTrophyPopupDisabled(getisTrophyPopupDisabled());
    es.SetTrophyNotificationDuration(getTrophyNotificationDuration());
    es.SetTrophyNotificationSide(sideTrophy());
    es.SetVolumeSlider(getVolumeSlider());
    es.SetAudioBackend(static_cast<u32>(getAudioBackend()));
    es.SetSDLMainOutputDevice(getMainOutputDevice());
    es.SetOpenALMainOutputDevice(getMainOutputDevice());
    es.SetConsoleLanguage(static_cast<int>(GetLanguage()));

    // Users: one per player slot, user_id = slot + 1 (matches Input::GameController::user_id).
    // Create all 4 at once the first time so pointers handed to LoginUser stay valid.
    auto& users = UserManagement.GetUsers().user;
    if (users.empty()) {
        users.reserve(4);
        for (int i = 0; i < 4; ++i) {
            User u{};
            u.user_id = i + 1;
            u.player_index = i + 1;
            u.user_color = static_cast<u32>(i + 1);
            users.push_back(u);
        }
    }
    const auto names = getUserNames();
    const auto npids = getShadNetNpids();
    const auto passwords = getShadNetPasswords();
    for (int i = 0; i < 4; ++i) {
        User* u = UserManagement.GetUserByID(i + 1);
        if (!u) {
            continue;
        }
        u->user_name = names[i];
        u->shadnet_enabled = shadnet_states[i];
        u->shadnet_npid = npids[i];
        u->shadnet_password = passwords[i];
    }
}

// ---------------------------------------------------------------------------------------------
// JSON mirror for upstream compatibility.
// config.toml stays the source of truth. On every global save, the values upstream keeps in JSON
// are written to user/config.json ("Network" section), user/users.json (names + ShadNet accounts,
// matched by player_index) and user/host_overrides.json (catch-all "*" entry built from
// httpHostOverride). Other keys in those files are left untouched. When there is no config.toml
// yet (e.g. coming from upstream), those JSON files are imported first.
// ---------------------------------------------------------------------------------------------

static std::filesystem::path UserDirFile(const char* name) {
    return Common::FS::GetUserPath(Common::FS::PathType::UserDir) / name;
}

static nlohmann::json ReadJsonObject(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return nlohmann::json::object();
    }
    try {
        std::ifstream in(path);
        nlohmann::json j = nlohmann::json::parse(in);
        if (j.is_object()) {
            return j;
        }
    } catch (const std::exception& e) {
        LOG_ERROR(Config, "Failed to parse {}: {}", path.string(), e.what());
    }
    return nlohmann::json::object();
}

static void WriteJsonIfChanged(const std::filesystem::path& path, const nlohmann::json& j) {
    if (ReadJsonObject(path) == j) {
        return;
    }
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        LOG_ERROR(Config, "Failed to write {}", path.string());
        return;
    }
    out << j.dump(2);
}

// The old fork behaviour replaced every request host and forced plain http. In upstream's
// host_overrides.json format that is the catch-all "*" entry with an http:// target.
static std::string HostOverrideTarget(std::string host) {
    while (!host.empty() && std::isspace(static_cast<unsigned char>(host.back()))) {
        host.pop_back();
    }
    while (!host.empty() && std::isspace(static_cast<unsigned char>(host.front()))) {
        host.erase(host.begin());
    }
    if (host.empty() || host.find("://") != std::string::npos) {
        return host;
    }
    return "http://" + host;
}

// Writes `path` as a copy of the global host_overrides.json with the "*" entry set from `host`
// (or removed when `host` is empty). Entries for specific hosts are kept as they are.
static void WriteHostOverridesJson(const std::filesystem::path& path, const std::string& host) {
    nlohmann::json j = ReadJsonObject(UserDirFile("host_overrides.json"));
    for (const auto& [key, value] : g_host_override_changes) {
        if (value.empty()) {
            j.erase(key);
        } else {
            j[key] = value;
        }
    }
    const std::string target = HostOverrideTarget(host);
    if (target.empty()) {
        j.erase("*");
    } else {
        j["*"] = target;
    }
    WriteJsonIfChanged(path, j);
}

// Upstream's HTTP code reads this env var (if set) instead of user/host_overrides.json.
static void SetHostOverridesEnv(const std::filesystem::path& path) {
    const std::string value = path.empty() ? std::string{} : path.string();
#ifdef _WIN32
    _putenv_s("SHADPS4_HTTP_HOST_OVERRIDES_JSON", value.c_str());
#else
    if (value.empty()) {
        unsetenv("SHADPS4_HTTP_HOST_OVERRIDES_JSON");
    } else {
        setenv("SHADPS4_HTTP_HOST_OVERRIDES_JSON", value.c_str(), 1);
    }
#endif
}

static bool AnyUserShadNetEnabled() {
    for (bool b : getShadNetEnabledStates()) {
        if (b) {
            return true;
        }
    }
    return false;
}

static void MirrorToJson() {
    // config.json - upstream "Network" section
    const auto config_path = UserDirFile("config.json");
    nlohmann::json config = ReadJsonObject(config_path);
    auto& net = config["Network"];
    if (!net.is_object()) {
        net = nlohmann::json::object();
    }
    net["connected_to_network"] = isConnectedToNetwork.base_value;
    net["shad_net_enabled"] = isShadNetEnabled.base_value || AnyUserShadNetEnabled();
    net["shadnet_server"] = shadnet_server.base_value;
    net["shadnet_webapi_server"] = shadnet_webapi_server.base_value;
    net["enable_upnp"] = enable_upnp.base_value;
    net["p2p_port"] = p2p_port.base_value;
    net["disable_https"] = disable_https.base_value;
    WriteJsonIfChanged(config_path, config);

    // users.json - update the user in each player slot, keep everything else (ids, colors, ...)
    const auto users_path = UserDirFile("users.json");
    nlohmann::json users = ReadJsonObject(users_path);
    auto& users_obj = users["Users"];
    if (!users_obj.is_object()) {
        users_obj = nlohmann::json::object();
    }
    const auto defaults = UserManager{}.CreateDefaultUsers().user;
    auto& list = users_obj["user"];
    if (!list.is_array() || list.empty()) {
        list = nlohmann::json(defaults);
    }
    const auto names = getUserNames();
    const auto states = getShadNetEnabledStates();
    const auto npids = getShadNetNpids();
    const auto passwords = getShadNetPasswords();
    for (int i = 0; i < 4; ++i) {
        nlohmann::json* entry = nullptr;
        for (auto& u : list) {
            if (u.value("player_index", 0) == i + 1) {
                entry = &u;
                break;
            }
        }
        if (!entry) {
            if (i >= static_cast<int>(defaults.size())) {
                continue;
            }
            list.push_back(nlohmann::json(defaults[i]));
            entry = &list.back();
        }
        (*entry)["user_name"] = names[i];
        (*entry)["shadnet_enabled"] = states[i];
        (*entry)["shadnet_npid"] = npids[i];
        (*entry)["shadnet_password"] = passwords[i];
    }
    WriteJsonIfChanged(users_path, users);

    WriteHostOverridesJson(UserDirFile("host_overrides.json"), httpHostOverride.base_value);
    for (const auto& [key, value] : g_host_override_changes) {
        if (value.empty()) {
            g_host_overrides.erase(key);
        } else {
            g_host_overrides[key] = value;
        }
    }
    g_host_override_changes.clear();
}

template <typename T>
static void ReadJsonValue(const nlohmann::json& obj, const char* key, T& out) {
    try {
        if (obj.contains(key)) {
            out = obj.at(key).get<T>();
        }
    } catch (const std::exception& e) {
        LOG_WARNING(Config, "Ignoring JSON key '{}': {}", key, e.what());
    }
}

static void ImportFromJson() {
    const nlohmann::json config = ReadJsonObject(UserDirFile("config.json"));
    if (config.contains("Network") && config["Network"].is_object()) {
        const auto& net = config["Network"];
        ReadJsonValue(net, "connected_to_network", isConnectedToNetwork.base_value);
        ReadJsonValue(net, "shad_net_enabled", isShadNetEnabled.base_value);
        ReadJsonValue(net, "shadnet_server", shadnet_server.base_value);
        ReadJsonValue(net, "shadnet_webapi_server", shadnet_webapi_server.base_value);
        ReadJsonValue(net, "enable_upnp", enable_upnp.base_value);
        ReadJsonValue(net, "p2p_port", p2p_port.base_value);
        ReadJsonValue(net, "disable_https", disable_https.base_value);
        LOG_INFO(Config, "Imported network settings from config.json");
    }

    const nlohmann::json users = ReadJsonObject(UserDirFile("users.json"));
    if (users.contains("Users") && users["Users"].is_object() && users["Users"].contains("user") &&
        users["Users"]["user"].is_array()) {
        for (const auto& u : users["Users"]["user"]) {
            if (!u.is_object()) {
                continue;
            }
            const int slot = u.value("player_index", 0) - 1;
            if (slot < 0 || slot >= 4) {
                continue;
            }
            setUserName(slot, u.value("user_name", getUserName(slot)));
            setShadNetEnabled(slot, u.value("shadnet_enabled", false));
            setShadNetNpid(slot, u.value("shadnet_npid", std::string{}));
            setShadNetPassword(slot, u.value("shadnet_password", std::string{}));
        }
        LOG_INFO(Config, "Imported users and ShadNet accounts from users.json");
    }

    const nlohmann::json overrides = ReadJsonObject(UserDirFile("host_overrides.json"));
    if (overrides.contains("*") && overrides["*"].is_string()) {
        httpHostOverride.base_value = overrides["*"].get<std::string>();
    }
}

// g_host_overrides with the "*" entry taken from httpHostOverride (the Qt GUI field).
static std::map<std::string, std::string> CurrentHostOverrides() {
    auto entries = g_host_overrides;
    for (const auto& [key, value] : g_host_override_changes) {
        if (value.empty()) {
            entries.erase(key);
        } else {
            entries[key] = value;
        }
    }
    const std::string target = HostOverrideTarget(httpHostOverride.base_value);
    if (target.empty()) {
        entries.erase("*");
    } else {
        entries["*"] = target;
    }
    return entries;
}

// host_overrides.json is the master copy. Read it into the TOML-side values (httpHostOverride for
// the "*" entry, g_host_overrides for everything) and write config.toml if they changed.
// If the JSON file doesn't exist yet, create it from config.toml's [HostOverrides] table.
static void SyncHostOverridesFromJson(const std::filesystem::path& toml_path) {
    // What config.toml currently has.
    g_host_overrides.clear();
    try {
        const auto data = toml::parse(toml_path);
        if (data.contains("HostOverrides") && data.at("HostOverrides").is_table()) {
            for (const auto& [key, value] : data.at("HostOverrides").as_table()) {
                if (value.is_string()) {
                    g_host_overrides[key] = value.as_string();
                }
            }
        }
    } catch (const std::exception& e) {
        LOG_WARNING(Config, "Could not read [HostOverrides] from config.toml: {}", e.what());
    }

    const auto json_path = UserDirFile("host_overrides.json");
    std::error_code ec;
    if (!std::filesystem::exists(json_path, ec)) {
        WriteJsonIfChanged(json_path, nlohmann::json(CurrentHostOverrides()));
        return;
    }

    std::map<std::string, std::string> entries;
    for (const auto& [key, value] : ReadJsonObject(json_path).items()) {
        if (value.is_string()) {
            entries[key] = value.get<std::string>();
        }
    }
    const auto star = entries.find("*");
    const std::string star_value = star != entries.end() ? star->second : std::string{};

    if (entries != g_host_overrides || star_value != httpHostOverride.base_value) {
        g_host_overrides = std::move(entries);
        httpHostOverride.base_value = star_value;
        SaveImpl(toml_path, false);
        LOG_INFO(Config, "config.toml host overrides updated from host_overrides.json");
    }
}

void load(const std::filesystem::path& path, bool is_game_specific) {
    std::error_code ec;
    if (!is_game_specific && !std::filesystem::exists(path, ec)) {
        ImportFromJson();
    }
    LoadImpl(path, is_game_specific);
    SyncToEmulatorSettings();

    if (!is_game_specific) {
        SyncHostOverridesFromJson(path);
        SetHostOverridesEnv({});
    } else if (httpHostOverride.game_specific_value.has_value() &&
               *httpHostOverride.game_specific_value != httpHostOverride.base_value) {
        // Per-game override: write a copy of the global file with this game's "*" entry and
        // point upstream's HTTP code at it for this run.
        const auto game_file = Common::FS::GetUserPath(Common::FS::PathType::CustomConfigs) /
                               (path.stem().string() + ".host_overrides.json");
        WriteHostOverridesJson(game_file, *httpHostOverride.game_specific_value);
        SetHostOverridesEnv(game_file);
    }
}

std::string GetHostOverride(const std::string& key) {
    if (const auto it = g_host_override_changes.find(key); it != g_host_override_changes.end()) {
        return it->second;
    }
    if (const auto it = g_host_overrides.find(key); it != g_host_overrides.end()) {
        return it->second;
    }
    return {};
}

void SetHostOverride(const std::string& key, const std::string& target) {
    if (key.empty() || key == "*") {
        return; // "*" is httpHostOverride
    }
    g_host_override_changes[key] = target;
}

void save(const std::filesystem::path& path, bool is_game_specific) {
    SaveImpl(path, is_game_specific);
    if (!is_game_specific) {
        MirrorToJson();
    }
}

} // namespace Config