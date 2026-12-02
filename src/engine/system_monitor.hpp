#pragma once
#include "common/win_headers.hpp"
#include "engine/playback_policy.hpp"

#include <atomic>
#include <functional>
#include <mutex>

namespace videsk {

class SystemMonitor {
public:
    using ChangeCallback = std::function<void(const SystemStateSnapshot&)>;

    SystemMonitor() = default;
    ~SystemMonitor();

    SystemMonitor(const SystemMonitor&) = delete;
    SystemMonitor& operator=(const SystemMonitor&) = delete;

    bool Start(HWND hostHwnd, ChangeCallback onChange);
    void Stop();

    // Call from hostHwnd WndProc. Returns true if handled.
    bool HandleWindowMessage(UINT msg, WPARAM wParam, LPARAM lParam, LRESULT& outResult);

    // Forces immediate re-evaluation (e.g. after config update or resume).
    void RefreshNow();

    // Used by automated verification to exercise display-off / suspend transitions.
    void SetSimulatedPower(bool displayOff, bool systemSuspended);

    SystemStateSnapshot Snapshot() const;

private:
    static void CALLBACK WinEventProc(
        HWINEVENTHOOK hook, DWORD event, HWND hwnd,
        LONG idObject, LONG idChild, DWORD dwEventThread, DWORD dwmsEventTime);

    void EvaluateEnvironment();
    void UpdateTimerState();
    bool IsWindowFullscreenOnMonitor(HWND fg) const;
    bool IsIgnoredShellWindow(HWND hwnd) const;

    HWND hwnd_ = nullptr;
    ChangeCallback onChange_;
    HPOWERNOTIFY hDisplayNotify_ = nullptr;
    HPOWERNOTIFY hMonitorNotify_ = nullptr;
    HPOWERNOTIFY hPowerSrcNotify_ = nullptr;
    HWINEVENTHOOK hWinEventHook_ = nullptr;
    bool wtsRegistered_ = false;
    bool timerActive_ = false;
    bool running_ = false;

    mutable std::mutex mutex_;
    SystemStateSnapshot snap_{};
    bool simDisplayOff_ = false;
    bool simSuspended_ = false;
};

} // namespace videsk
