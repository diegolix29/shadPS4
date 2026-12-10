// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>
#include "common/thread.h"
#include "common/types.h"
namespace Config {

enum class ConfigMode {
    Default,
    Global,
    Clean,
};
void setConfigMode(ConfigMode mode);
void setGameSpecificContext(bool is_game_specific);
bool isGameSpecificContext();

struct GameDirectories {
    std::filesystem::path path;
    bool enabled;
};

enum HideCursorState : u32 {
    Never,
    Idle,
    Always,
};

enum class AudioBackend : u32 { SDL, OpenAL };

enum class ReadbackSpeed : u32 {
    Disable,
    Unsafe,
    Low,
    Default,
    Fast,
};

enum OpenALHrtfMode : int {
    HrtfAuto, // Let OpenAL Soft decide (on for headphone-like stereo outputs)
    HrtfOn,   // Force HRTF binaural rendering
    HrtfOff,  // Never use HRTF
};

enum OpenALOutputMode : int {
    OutputAuto,       // Let OpenAL Soft negotiate with the device
    OutputStereo,     // Force stereo output
    OutputQuad,       // Force quadraphonic output
    OutputSurround51, // Force 5.1 surround output
    OutputSurround71, // Force 7.1 surround output
};

void load(const std::filesystem::path& path, bool is_game_specific = false);
void save(const std::filesystem::path& path, bool is_game_specific = false);
void saveMainWindow(const std::filesystem::path& path);

bool getSeparateUpdateEnabled();
int getRcasAttenuation();
void setRcasAttenuation(int value);
std::string getTrophyKey();
void setTrophyKey(std::string key);
bool GetLoadGameSizeEnabled();
std::filesystem::path GetSaveDataPath();
void setLoadGameSizeEnabled(bool enable);
bool getIsFullscreen();
bool getShowLabelsUnderIcons();
void setShowLabelsUnderIcons(bool enable);
bool getEnableColorFilter();
void setEnableColorFilter(bool enable);
bool getShowFpsCounter();
void setShowFpsCounter(bool enable);
bool getToolbarWidgetVisibility(const std::string& name, bool default_value);
void setToolbarWidgetVisibility(const std::string& name, bool is_visible);
std::string getFullscreenMode();
bool isNeoModeConsole();
bool isDevKitConsole();
bool getPlayBGM();
int getBGMvolume();
bool getisTrophyPopupDisabled();
bool getEnableDiscordRPC();
bool getCompatibilityEnabled();
bool getCheckCompatibilityOnStartup();
bool getScreenshotNotificationsEnabled();
void setScreenshotNotificationsEnabled(bool enable);
int getBackgroundImageOpacity();
bool getShowBackgroundImage();
int getLogOpacity();
void setLogOpacity(int opacity);
int getBgOpacity();
void setBgOpacity(int opacity);
int getIconBgOpacity();
void setIconBgOpacity(int opacity);
bool IsShadNetEnabled();
bool getShaderSkipsEnabled();
AudioBackend getAudioBackend();
void setAudioBackend(AudioBackend backend);
bool groupIdenticalLogs();
void setGroupIdenticalLogs(bool enable, bool is_game_specific = false);

std::string getLogFilter();
std::string getLogType();
std::string getUserName();
std::string getUserName(int id);
void setUserName(const std::string& name);
void setUserName(int id, const std::string& name);
std::array<std::string, 4> const getUserNames();
std::string getUpdateChannel();
std::string getChooseHomeTab();
void setSeparateUpdateEnabled(bool use);
std::string getShadnetServer();
void setShadnetServer(const std::string& server);
std::string getShadnetWebApiServer();
void setShadnetWebApiServer(const std::string& server);
std::string getSignalingInfo();
void setSignalingInfo(const std::string& info);

std::array<bool, 4> getShadNetEnabledStates();
void setShadNetEnabledStates(const std::array<bool, 4>& states);
bool getShadNetEnabled(int id);
void setShadNetEnabled(int id, bool enabled);
std::array<std::string, 4> const getShadNetNpids();
std::string getShadNetNpid(int id);
void setShadNetNpid(int id, const std::string& npid);
std::array<std::string, 4> const getShadNetPasswords();
std::string getShadNetPassword(int id);
void setShadNetPassword(int id, const std::string& password);

u16 leftDeadZone();
u16 rightDeadZone();
s16 getCursorState();
int getCursorHideTimeout();
double getTrophyNotificationDuration();

bool getIsMotionControlsEnabled();
bool GetUseUnifiedInputConfig();
void SetUseUnifiedInputConfig(bool use);
bool GetOverrideControllerColor();
void SetOverrideControllerColor(bool enable);
int* GetControllerCustomColor();
void SetControllerCustomColor(int r, int b, int g);

void setFullscreenMode(std::string mode);
std::string getPresentMode();
void setPresentMode(std::string mode);
u32 getWindowWidth();
u32 getWindowHeight();
void setWindowWidth(u32 width);
void setWindowHeight(u32 height);
s32 getWindowPosX();
s32 getWindowPosY();
void setWindowPosX(s32 x);
void setWindowPosY(s32 y);
int getBigPictureScale();
void setBigPictureScale(int scale);
u32 getInternalScreenWidth();
u32 getInternalScreenHeight();
void setInternalScreenWidth(u32 width);
void setInternalScreenHeight(u32 height);
bool debugDump();
void setDebugDump(bool enable);
s32 getGpuId();
bool allowHDR();
bool getEnableAutoBackup();

void setGuiStyle(const std::string& style);
std::string getGuiStyle();
bool getConsoleShelfUI();
void setConsoleShelfUI(bool enable);
std::string getShelfTheme();
void setShelfTheme(const std::string& name);
int getShelfDefaultHue();
void setShelfDefaultHue(int hue);
std::string getShelfThemeIndexUrl();
void setShelfThemeIndexUrl(const std::string& url);
std::string getVersionPath();
void setVersionPath(const std::string& path);
bool getBootLauncher();
void setBootLauncher(bool enabled);
bool getSdlInstalled();
void setSdlInstalled(bool use);
bool getQTInstalled();
void setQTInstalled(bool use);
bool getGameRunning();
void setGameRunning(bool running);
bool debugDump();
bool collectShadersForDebug();
bool showSplash();
bool autoUpdate();
bool alwaysShowChangelog();
std::string sideTrophy();
bool nullGpu();
bool copyGPUCmdBuffers();
void setCopyGPUCmdBuffers(bool enable);
ReadbackSpeed readbackSpeed();
void setReadbackSpeed(ReadbackSpeed mode);
bool setReadbackLinearImages(bool enable);
bool getReadbackLinearImages();
bool setScreenTipDisable(bool enable);
bool getScreenTipDisable();
bool directMemoryAccess();
void setDirectMemoryAccess(bool enable);
bool dumpShaders();
bool patchShaders();
bool IsInlineFetchShader();
bool isRdocEnabled();
bool fpsColor();
u32 vblankFreq();
void setVblankFreq(u32 value);
bool ShouldSkipShader(const u64& hash);
void SetSkippedShaderHashes(const std::string& game_id);
void setMicDevice(std::string device);
std::string getMicDevice();

std::string getCustomBackgroundImage();
void setCustomBackgroundImage(const std::string& path);

void setDebugDump(bool enable);
void setCollectShaderForDebug(bool enable);
void setShowSplash(bool enable);
void setAutoUpdate(bool enable);
void setAlwaysShowChangelog(bool enable);
void setSideTrophy(std::string side);
void setNullGpu(bool enable);
void setAllowHDR(bool enable);
void setEnableAutoBackup(bool enable);
void setCopyGPUCmdBuffers(bool enable);
void setDumpShaders(bool enable);
void setPatchShaders(bool enable);
void setGpuId(s32 selectedGpuId);
void setIsFullscreen(bool enable);
void setFullscreenMode(std::string mode);
void setisTrophyPopupDisabled(bool disable);
void setPlayBGM(bool enable);
void setBGMvolume(int volume);
void setEnableDiscordRPC(bool enable);
void setLanguage(u32 language);
void setUseSpecialPad(int pad, bool use);
bool getUseSpecialPad(int pad);
void setSpecialPadClass(int pad, int type);
int getSpecialPadClass(int pad);
bool patchShaders(); // no set
void setfpsColor(bool enable);
void setNeoMode(bool enable);  // no ui setting
bool vkValidationGpuEnabled(); // no set
int getExtraDmemInMbytes();
void setExtraDmemInMbytes(int value);
int getExtraFmemInMbytes();
void setExtraFmemInMbytes(int value);
bool getUseHostMemoryFallback();
void setUseHostMemoryFallback(bool enable);
int getMemoryCompressionLevel();
void setMemoryCompressionLevel(int level);
bool getIsMotionControlsEnabled();
void setIsMotionControlsEnabled(bool use);
std::string getDefaultControllerID();
void setDefaultControllerID(std::string id);
std::string getActiveControllerID();
void setActiveControllerID(std::string id);
bool getBackgroundControllerInput();
void setBackgroundControllerInput(bool enable);

bool getKeyboardBindingsDisabled();
void setKeyboardBindingsDisabled(bool disable);

bool getXCircleButtonSwap();
void setXCircleButtonSwap(bool swap);

bool isPlayerEnabled(int player_id);
void setPlayerEnabled(int player_id, bool enabled);
std::array<bool, 4> getPlayerEnabledStates();
void setPlayerEnabledStates(const std::array<bool, 4>& states);

bool getLoggingEnabled();
void setLoggingEnabled(bool enable);
bool getFsrEnabled();
void setFsrEnabled(bool enable);
bool getRcasEnabled();

void setRcasEnabled(bool enable);

bool isPipelineCacheArchived();
void setPipelineCacheArchived(bool enable);

enum UsbBackendType : int { Real, SkylandersPortal, InfinityBase, DimensionsToypad };
int getUsbDeviceBackend();
void setUsbDeviceBackend(int value);

// TODO
bool GetLoadGameSizeEnabled();
std::filesystem::path GetSaveDataPath();
void setLoadGameSizeEnabled(bool enable);
bool getCompatibilityEnabled();
bool getCheckCompatibilityOnStartup();
bool getIsConnectedToNetwork();
void setIsConnectedToNetwork(bool connected);
bool GetUseUnifiedInputConfig();
void SetUseUnifiedInputConfig(bool use);
bool GetOverrideControllerColor();
void SetOverrideControllerColor(bool enable);
int* GetControllerCustomColor();
void SetControllerCustomColor(int r, int b, int g);

void setUpdateChannel(const std::string& type);
void setChooseHomeTab(const std::string& type);
void setGameDirectories(const std::vector<std::filesystem::path>& dirs_config);
void setAllGameDirectories(const std::vector<GameDirectories>& dirs_config);
void setSaveDataPath(const std::filesystem::path& path);
void setCompatibilityEnabled(bool use);
void setCheckCompatibilityOnStartup(bool use);
void setBackgroundImageOpacity(int opacity);
void setShowBackgroundImage(bool show);
void setDescriptionVisible(bool visible);
bool getDescriptionVisible();
void setShaderSkipsEnabled(bool enable);

std::string getMainOutputDevice();
void setMainOutputDevice(std::string device);
std::string getPadSpkOutputDevice();
void setPadSpkOutputDevice(std::string device);

OpenALOutputMode GetOpenALOutputMode();
void SetOpenALOutputMode(OpenALOutputMode mode);
OpenALHrtfMode GetOpenALHrtf();
void SetOpenALHrtf(OpenALHrtfMode mode);
std::string GetOpenALMainOutputDevice();
void SetOpenALMainOutputDevice(std::string device);

void setCursorState(s16 cursorState);
void setCursorHideTimeout(int newcursorHideTimeout);
void setTrophyNotificationDuration(double newTrophyNotificationDuration);
void setIsMotionControlsEnabled(bool use);
std::filesystem::path getSysModulesPath();
void setSysModulesPath(const std::filesystem::path& path);
const std::vector<GameDirectories> getAllGameDirectories();

void setLogType(const std::string& type);
void setLogFilter(const std::string& type);
void setSeparateLogFilesEnabled(bool enabled);
bool getSeparateLogFilesEnabled();
void setVkValidation(bool enable);
void setVkSyncValidation(bool enable);
void setRdocEnabled(bool enable);

bool vkValidationEnabled();
bool vkValidationCoreEnabled();
bool vkValidationSyncEnabled();
bool vkValidationGpuEnabled();
bool getVkCrashDiagnosticEnabled();
bool getVkHostMarkersEnabled();
bool getVkGuestMarkersEnabled();
void setVkCrashDiagnosticEnabled(bool enable);
void setVkHostMarkersEnabled(bool enable);
void setVkGuestMarkersEnabled(bool enable);
void setNeoMode(bool enable);
void setDevKitMode(bool enable);
std::string GetHttpHostOverride();
void SetHttpHostOverride(const std::string& host);
// Gui
void setMainWindowGeometry(u32 x, u32 y, u32 w, u32 h);
bool addGameDirectories(const std::filesystem::path& dir, bool enabled = true);
void removeGameDirectories(const std::filesystem::path& dir);
void setGameDirectoriesEnabled(const std::filesystem::path& dir, bool enabled);
void setAddonDirectories(const std::filesystem::path& dir);
void setMainWindowTheme(u32 theme);
void setIconSize(u32 size);
void setIconSizeGrid(u32 size);
void setSliderPosition(u32 pos);
void setSliderPositionGrid(u32 pos);
void setTableMode(u32 mode);
void setMainWindowWidth(u32 width);
void setMainWindowHeight(u32 height);
void setElfViewer(const std::vector<std::string>& elfList);
void setRecentFiles(const std::vector<std::string>& recentFiles);
void setEmulatorLanguage(std::string language);
bool getPauseOnUnfocus();
void setPauseOnUnfocus(bool enable);
bool getShowWelcomeDialog();
void setShowWelcomeDialog(bool enable);
u32 getFpsLimit();
void setFpsLimit(u32 fpsValue);
bool isFpsLimiterEnabled();
void setFpsLimiterEnabled(bool enabled);
u32 getMainWindowGeometryX();
u32 getMainWindowGeometryY();
u32 getMainWindowGeometryW();
u32 getMainWindowGeometryH();
bool isAsyncShaderCompilation();
void setAsyncShaderCompilation(bool enable);
bool isPipelineCacheEnabled();
void setPipelineCacheEnabled(bool enable);
const std::vector<std::filesystem::path> getGameDirectories();
const std::vector<bool> getGameDirectoriesEnabled();
std::filesystem::path getAddonDirectory();
std::filesystem::path getFontsPath();
void setFontsPath(const std::filesystem::path& path);
u32 getMainWindowTheme();
u32 getIconSize();
u32 getIconSizeGrid();
u32 getSliderPosition();
u32 getSliderPositionGrid();
u32 getTableMode();
u32 getMainWindowWidth();
u32 getMainWindowHeight();
std::vector<std::string> getElfViewer();
std::vector<std::string> getRecentFiles();
std::string getEmulatorLanguage();
std::string getSignalingAddr();
void setSignalingAddr(const std::string& addr);
u16 getSignalingPort();
void setSignalingPort(u16 port);

bool IsUPnPEnabled();
void SetUPnPEnabled(bool enable);
bool IsHttpsDisabled();
void SetHttpsDisabled(bool disabled);
int GetP2PPort();
void SetP2PPort(int port);

// One entry of user/host_overrides.json (e.g. key "https://ss4.scej-network.jp:20443").
// SetHostOverride with an empty target removes the entry. Written on the next global save();
// other entries in the file are left as they are.
std::string GetHostOverride(const std::string& key);
void SetHostOverride(const std::string& key, const std::string& target);

// Copies network/ShadNet, trophy/audio and user settings from config.toml into the in-memory
// EmulatorSettings / UserManagement used by the NP code. Called automatically by load().
void SyncToEmulatorSettings();
int getVolumeSlider();
void setVolumeSlider(int volumeValue, bool is_game_specific);
bool isMuteEnabled();
void setMuteEnabled(bool enabled);
bool hasCustomMuteHotkey();

bool IsUseUnifiedInputConfig();
bool IsMiceUsedAsMice();
bool IsKeyboardUsedAsKeyboard();
bool IsImeUrlMailShortPanel();
bool IsImeAccessibilityEnabled();
std::filesystem::path GetFontsDir();
int GetCameraId();

// UI Load/Save overloads
void Load();
void Load(const std::string& profile);
void Save();
void Save(const std::string& profile);

bool GamesMenuUI();
void setGamesMenuUI(bool enable);
bool HubMenuUI();
void setHubMenuUI(bool enable);
bool getRestartWithBaseGame();
void setRestartWithBaseGame(bool enable);
bool DisableHardcodedHotkeys();
void setDisableHardcodedHotkeys(bool disable);
bool UseHomeButtonForHotkeys();
void setUseHomeButtonForHotkeys(bool disable);

bool getEnableMods();
void setEnableMods(bool enable);
bool getEnableUpdates();
void setEnableUpdates(bool enable);

std::string getNexusApiKey();
void setNexusApiKey(const std::string& apiKey);

u32 getApp0ReadBandwidthMibps();
void setApp0ReadBandwidthMibps(u32 value);
bool getApp0ReadDisableTimeStretching();
void setApp0ReadDisableTimeStretching(bool enable);
bool getApp0ReadUnlimitedSequentialReadSpeed();
void setApp0ReadUnlimitedSequentialReadSpeed(bool enable);

Common::CpuCoreMode getCpuCoreMode();
void setCpuCoreMode(Common::CpuCoreMode mode);
std::vector<u32> getCustomCpuCores();
void setCustomCpuCores(const std::vector<u32>& cores);
std::vector<u32> getEffectiveCpuCores();

void setDefaultValues();

constexpr std::string_view GetDefaultGlobalConfig();
std::filesystem::path GetInputConfigFile(const std::string& game_id = "");

// settings
u32 GetLanguage();
}; // namespace Config