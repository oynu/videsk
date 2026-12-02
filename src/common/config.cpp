#include "common/config.hpp"
#include "common/logger.hpp"
#include "common/win_headers.hpp"

#include <cstdio>

namespace videsk {

const char* ScalingModeToString(ScalingMode mode) {
    switch (mode) {
        case ScalingMode::Fit: return "fit";
        case ScalingMode::Stretch: return "stretch";
        case ScalingMode::Fill:
        default: return "fill";
    }
}

ScalingMode ScalingModeFromString(const std::string& s) {
    if (s == "fit") return ScalingMode::Fit;
    if (s == "stretch") return ScalingMode::Stretch;
    return ScalingMode::Fill;
}

const char* BatteryModeToString(BatteryMode mode) {
    switch (mode) {
        case BatteryMode::PauseOnBattery: return "pause";
        case BatteryMode::Normal: return "normal";
        case BatteryMode::Optimize:
        default: return "optimize";
    }
}

BatteryMode BatteryModeFromString(const std::string& s) {
    if (s == "pause") return BatteryMode::PauseOnBattery;
    if (s == "normal") return BatteryMode::Normal;
    return BatteryMode::Optimize;
}

std::wstring GetConfigDirectory() {
    wchar_t* appData = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData)) && appData) {
        dir = std::wstring(appData) + L"\\Videsk";
        CoTaskMemFree(appData);
    } else {
        wchar_t buf[MAX_PATH]{};
        GetTempPathW(MAX_PATH, buf);
        dir = std::wstring(buf) + L"Videsk";
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

std::wstring GetConfigFilePath() {
    return GetConfigDirectory() + L"\\config.json";
}

json::Value ConfigToJsonValue(const AppConfig& cfg) {
    json::Object obj;
    obj["videoPath"] = json::Value(WideToUtf8(cfg.videoPath));
    obj["wallpaperActive"] = json::Value(cfg.wallpaperActive);
    obj["scaling"] = json::Value(ScalingModeToString(cfg.scaling));

    json::Array mons;
    for (const auto& m : cfg.enabledMonitors) {
        mons.emplace_back(WideToUtf8(m));
    }
    obj["enabledMonitors"] = json::Value(std::move(mons));

    obj["pauseOnFullscreen"] = json::Value(cfg.pauseOnFullscreen);
    obj["pauseOnMaximized"] = json::Value(cfg.pauseOnMaximized);
    obj["pauseOnDisplayOff"] = json::Value(cfg.pauseOnDisplayOff);
    obj["pauseOnInactivity"] = json::Value(cfg.pauseOnInactivity);
    obj["inactivityTimeoutSec"] = json::Value(cfg.inactivityTimeoutSec);
    obj["audioEnabled"] = json::Value(cfg.audioEnabled);

    obj["hardwareAcceleration"] = json::Value(cfg.hardwareAcceleration);
    obj["preferLowPowerGpu"] = json::Value(cfg.preferLowPowerGpu);
    obj["batteryMode"] = json::Value(BatteryModeToString(cfg.batteryMode));

    obj["startWithWindows"] = json::Value(cfg.startWithWindows);
    obj["minimizeToTray"] = json::Value(cfg.minimizeToTray);
    obj["launchMinimizedAtStartup"] = json::Value(cfg.launchMinimizedAtStartup);
    return json::Value(std::move(obj));
}

bool JsonValueToConfig(const json::Value& val, AppConfig& outCfg) {
    if (!val.IsObject()) return false;
    AppConfig cfg;
    if (const auto* v = val.Get("videoPath")) cfg.videoPath = Utf8ToWide(v->AsString());
    if (const auto* v = val.Get("wallpaperActive")) cfg.wallpaperActive = v->AsBool(false);
    if (const auto* v = val.Get("scaling")) cfg.scaling = ScalingModeFromString(v->AsString("fill"));
    if (const auto* v = val.Get("enabledMonitors")) {
        if (const auto* arr = v->AsArray()) {
            for (const auto& item : *arr) {
                if (item.IsString()) {
                    cfg.enabledMonitors.push_back(Utf8ToWide(item.AsString()));
                }
            }
        }
    }
    if (const auto* v = val.Get("pauseOnFullscreen")) cfg.pauseOnFullscreen = v->AsBool(true);
    if (const auto* v = val.Get("pauseOnMaximized")) cfg.pauseOnMaximized = v->AsBool(false);
    if (const auto* v = val.Get("pauseOnDisplayOff")) cfg.pauseOnDisplayOff = v->AsBool(true);
    if (const auto* v = val.Get("pauseOnInactivity")) cfg.pauseOnInactivity = v->AsBool(true);
    if (const auto* v = val.Get("inactivityTimeoutSec")) {
        uint32_t sec = v->AsUInt32(300);
        cfg.inactivityTimeoutSec = sec < 10 ? 10 : (sec > 86400 ? 86400 : sec);
    }
    if (const auto* v = val.Get("audioEnabled")) cfg.audioEnabled = v->AsBool(false);

    if (const auto* v = val.Get("hardwareAcceleration")) cfg.hardwareAcceleration = v->AsBool(true);
    if (const auto* v = val.Get("preferLowPowerGpu")) cfg.preferLowPowerGpu = v->AsBool(true);
    if (const auto* v = val.Get("batteryMode")) cfg.batteryMode = BatteryModeFromString(v->AsString("optimize"));

    if (const auto* v = val.Get("startWithWindows")) cfg.startWithWindows = v->AsBool(false);
    if (const auto* v = val.Get("minimizeToTray")) cfg.minimizeToTray = v->AsBool(true);
    if (const auto* v = val.Get("launchMinimizedAtStartup")) cfg.launchMinimizedAtStartup = v->AsBool(true);

    outCfg = std::move(cfg);
    return true;
}

std::string SerializeConfigJson(const AppConfig& cfg) {
    return json::Dump(ConfigToJsonValue(cfg), 2);
}

bool DeserializeConfigJson(const std::string& jsonStr, AppConfig& outCfg) {
    json::Value root;
    if (!json::Parse(jsonStr, root)) return false;
    return JsonValueToConfig(root, outCfg);
}

bool SaveConfigAtomic(const AppConfig& cfg, const std::wstring& path) {
    std::wstring target = path.empty() ? GetConfigFilePath() : path;
    // Ensure parent directory exists
    size_t slash = target.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        std::wstring parent = target.substr(0, slash);
        CreateDirectoryW(parent.c_str(), nullptr);
    }

    std::wstring tmpPath = target + L".tmp";
    std::string payload = SerializeConfigJson(cfg);

    HANDLE hFile = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return false;
    }

    DWORD written = 0;
    BOOL ok = WriteFile(hFile, payload.data(), static_cast<DWORD>(payload.size()), &written, nullptr);
    FlushFileBuffers(hFile);
    CloseHandle(hFile);

    if (!ok || written != payload.size()) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }

    if (!MoveFileExW(tmpPath.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }
    return true;
}

AppConfig LoadConfigOrDefault(const std::wstring& path) {
    std::wstring target = path.empty() ? GetConfigFilePath() : path;
    HANDLE hFile = CreateFileW(target.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return AppConfig{};
    }

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(hFile, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 1024 * 1024) {
        CloseHandle(hFile);
        return AppConfig{};
    }

    std::string buf(static_cast<size_t>(sz.QuadPart), '\0');
    DWORD readBytes = 0;
    BOOL ok = ReadFile(hFile, buf.data(), static_cast<DWORD>(buf.size()), &readBytes, nullptr);
    CloseHandle(hFile);
    if (!ok || readBytes != buf.size()) {
        return AppConfig{};
    }

    AppConfig cfg;
    if (!DeserializeConfigJson(buf, cfg)) {
        return AppConfig{};
    }
    return cfg;
}

} // namespace videsk
