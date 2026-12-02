#pragma once
#include "common/json.hpp"
#include "common/scaling.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace videsk {

enum class BatteryMode {
    Optimize = 0,
    PauseOnBattery = 1,
    Normal = 2
};

struct AppConfig {
    std::wstring videoPath;
    bool wallpaperActive = false;
    ScalingMode scaling = ScalingMode::Fill;
    std::vector<std::wstring> enabledMonitors; // empty = all monitors

    // Playback
    bool pauseOnFullscreen = true;
    bool pauseOnMaximized = false;
    bool pauseOnDisplayOff = true;
    bool pauseOnInactivity = true;
    uint32_t inactivityTimeoutSec = 300;
    bool audioEnabled = false; // muted by default

    // Performance
    bool hardwareAcceleration = true;
    bool preferLowPowerGpu = true;
    BatteryMode batteryMode = BatteryMode::Optimize;

    // General
    bool startWithWindows = false;
    bool minimizeToTray = true;
    bool launchMinimizedAtStartup = true;
};

std::wstring GetConfigDirectory();
std::wstring GetConfigFilePath();

json::Value ConfigToJsonValue(const AppConfig& cfg);
bool JsonValueToConfig(const json::Value& val, AppConfig& outCfg);

std::string SerializeConfigJson(const AppConfig& cfg);
bool DeserializeConfigJson(const std::string& jsonStr, AppConfig& outCfg);

bool SaveConfigAtomic(const AppConfig& cfg, const std::wstring& path = {});
AppConfig LoadConfigOrDefault(const std::wstring& path = {});

const char* ScalingModeToString(ScalingMode mode);
ScalingMode ScalingModeFromString(const std::string& s);

const char* BatteryModeToString(BatteryMode mode);
BatteryMode BatteryModeFromString(const std::string& s);

} // namespace videsk
