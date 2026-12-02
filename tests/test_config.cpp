#include "test_framework.hpp"
#include "common/config.hpp"
#include "common/win_headers.hpp"

using namespace videsk;

TEST_CASE(Config_RoundTripUnicodeAndSpecialChars) {
    wchar_t tmpDir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmpDir);
    std::wstring path = std::wstring(tmpDir) + L"videsk_test_cfg.json";
    DeleteFileW(path.c_str());

    AppConfig cfg;
    cfg.videoPath = L"C:\\Videos\\Café #1 (100%)\\loop \"wallpaper\".mkv";
    cfg.wallpaperActive = true;
    cfg.scaling = ScalingMode::Fit;
    cfg.enabledMonitors = {L"\\\\.\\DISPLAY1", L"\\\\.\\DISPLAY2"};
    cfg.pauseOnFullscreen = true;
    cfg.pauseOnMaximized = true;
    cfg.pauseOnDisplayOff = false;
    cfg.pauseOnInactivity = true;
    cfg.inactivityTimeoutSec = 600;
    cfg.audioEnabled = false;
    cfg.hardwareAcceleration = true;
    cfg.preferLowPowerGpu = true;
    cfg.batteryMode = BatteryMode::PauseOnBattery;
    cfg.startWithWindows = true;
    cfg.minimizeToTray = false;
    cfg.launchMinimizedAtStartup = false;

    ASSERT_TRUE(SaveConfigAtomic(cfg, path));

    AppConfig loaded = LoadConfigOrDefault(path);
    ASSERT_EQ(loaded.videoPath, cfg.videoPath);
    ASSERT_EQ(loaded.wallpaperActive, true);
    ASSERT_EQ(loaded.scaling, ScalingMode::Fit);
    ASSERT_EQ(loaded.enabledMonitors.size(), static_cast<size_t>(2));
    ASSERT_EQ(loaded.enabledMonitors[0], L"\\\\.\\DISPLAY1");
    ASSERT_EQ(loaded.enabledMonitors[1], L"\\\\.\\DISPLAY2");
    ASSERT_EQ(loaded.pauseOnFullscreen, true);
    ASSERT_EQ(loaded.pauseOnMaximized, true);
    ASSERT_EQ(loaded.pauseOnDisplayOff, false);
    ASSERT_EQ(loaded.pauseOnInactivity, true);
    ASSERT_EQ(loaded.inactivityTimeoutSec, 600u);
    ASSERT_EQ(loaded.audioEnabled, false);
    ASSERT_EQ(loaded.batteryMode, BatteryMode::PauseOnBattery);
    ASSERT_EQ(loaded.startWithWindows, true);
    ASSERT_EQ(loaded.minimizeToTray, false);
    ASSERT_EQ(loaded.launchMinimizedAtStartup, false);

    DeleteFileW(path.c_str());
}

TEST_CASE(Config_CorruptedJsonFallsBackToDefaults) {
    wchar_t tmpDir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmpDir);
    std::wstring path = std::wstring(tmpDir) + L"videsk_test_corrupt.json";

    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    ASSERT_TRUE(h != INVALID_HANDLE_VALUE);
    const char* junk = "{not valid json!!!";
    DWORD written = 0;
    WriteFile(h, junk, static_cast<DWORD>(strlen(junk)), &written, nullptr);
    CloseHandle(h);

    AppConfig loaded = LoadConfigOrDefault(path);
    ASSERT_FALSE(loaded.wallpaperActive);
    ASSERT_FALSE(loaded.audioEnabled); // Audio MUST default to muted
    ASSERT_TRUE(loaded.hardwareAcceleration);
    ASSERT_TRUE(loaded.preferLowPowerGpu);
    ASSERT_EQ(loaded.scaling, ScalingMode::Fill);

    DeleteFileW(path.c_str());
}
