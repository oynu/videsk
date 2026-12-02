#include "engine/system_monitor.hpp"
#include "common/logger.hpp"

#include <algorithm>
#include <cmath>

namespace videsk {

namespace {
constexpr UINT_PTR kMonitorPollTimerId = 4101;
constexpr UINT kPollIntervalMs = 500;
SystemMonitor* g_activeMonitorForHook = nullptr;

bool SnapshotsEqual(const SystemStateSnapshot& a, const SystemStateSnapshot& b) {
    return a.fullscreenActive == b.fullscreenActive &&
           a.maximizedActive == b.maximizedActive &&
           a.displayOff == b.displayOff &&
           a.systemSuspended == b.systemSuspended &&
           a.sessionLocked == b.sessionLocked &&
           a.idleSeconds == b.idleSeconds &&
           a.onBattery == b.onBattery &&
           a.osEnergySaver == b.osEnergySaver;
}
} // namespace

SystemMonitor::~SystemMonitor() {
    Stop();
}

bool SystemMonitor::Start(HWND hostHwnd, ChangeCallback onChange) {
    Stop();
    hwnd_ = hostHwnd;
    onChange_ = std::move(onChange);
    running_ = true;

    hDisplayNotify_ = RegisterPowerSettingNotification(hwnd_, &GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_WINDOW_HANDLE);
    hMonitorNotify_ = RegisterPowerSettingNotification(hwnd_, &GUID_MONITOR_POWER_ON, DEVICE_NOTIFY_WINDOW_HANDLE);
    hPowerSrcNotify_ = RegisterPowerSettingNotification(hwnd_, &GUID_ACDC_POWER_SOURCE, DEVICE_NOTIFY_WINDOW_HANDLE);
    wtsRegistered_ = WTSRegisterSessionNotification(hwnd_, NOTIFY_FOR_THIS_SESSION) != FALSE;

    g_activeMonitorForHook = this;
    hWinEventHook_ = SetWinEventHook(
        EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
        nullptr, &SystemMonitor::WinEventProc,
        0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    EvaluateEnvironment();
    UpdateTimerState();
    return true;
}

void SystemMonitor::Stop() {
    if (!running_) return;
    running_ = false;

    if (hwnd_ && timerActive_) {
        KillTimer(hwnd_, kMonitorPollTimerId);
        timerActive_ = false;
    }
    if (hWinEventHook_) {
        UnhookWinEvent(hWinEventHook_);
        hWinEventHook_ = nullptr;
    }
    if (g_activeMonitorForHook == this) {
        g_activeMonitorForHook = nullptr;
    }
    if (wtsRegistered_ && hwnd_) {
        WTSUnRegisterSessionNotification(hwnd_);
        wtsRegistered_ = false;
    }
    if (hDisplayNotify_) { UnregisterPowerSettingNotification(hDisplayNotify_); hDisplayNotify_ = nullptr; }
    if (hMonitorNotify_) { UnregisterPowerSettingNotification(hMonitorNotify_); hMonitorNotify_ = nullptr; }
    if (hPowerSrcNotify_) { UnregisterPowerSettingNotification(hPowerSrcNotify_); hPowerSrcNotify_ = nullptr; }
    hwnd_ = nullptr;
}

void CALLBACK SystemMonitor::WinEventProc(
    HWINEVENTHOOK, DWORD event, HWND, LONG, LONG, DWORD, DWORD)
{
    if (event == EVENT_SYSTEM_FOREGROUND && g_activeMonitorForHook && g_activeMonitorForHook->running_) {
        g_activeMonitorForHook->EvaluateEnvironment();
    }
}

bool SystemMonitor::HandleWindowMessage(UINT msg, WPARAM wParam, LPARAM lParam, LRESULT& outResult) {
    if (!running_) return false;

    if (msg == WM_TIMER && wParam == kMonitorPollTimerId) {
        EvaluateEnvironment();
        outResult = 0;
        return true;
    }

    if (msg == WM_WTSSESSION_CHANGE) {
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            bool locked = snap_.sessionLocked;
            if (wParam == WTS_SESSION_LOCK) locked = true;
            else if (wParam == WTS_SESSION_UNLOCK) locked = false;
            if (locked != snap_.sessionLocked) {
                snap_.sessionLocked = locked;
                changed = true;
            }
        }
        UpdateTimerState();
        if (changed && onChange_) onChange_(Snapshot());
        outResult = 0;
        return true;
    }

    if (msg == WM_POWERBROADCAST) {
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (wParam == PBT_APMSUSPEND) {
                if (!snap_.systemSuspended) {
                    snap_.systemSuspended = true;
                    changed = true;
                }
            } else if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
                if (snap_.systemSuspended) {
                    snap_.systemSuspended = false;
                    changed = true;
                }
            } else if (wParam == PBT_POWERSETTINGCHANGE && lParam != 0) {
                const auto* ps = reinterpret_cast<const POWERBROADCAST_SETTING*>(lParam);
                if (IsEqualGUID(ps->PowerSetting, GUID_CONSOLE_DISPLAY_STATE) ||
                    IsEqualGUID(ps->PowerSetting, GUID_MONITOR_POWER_ON)) {
                    if (ps->DataLength >= sizeof(DWORD)) {
                        DWORD val = *reinterpret_cast<const DWORD*>(ps->Data);
                        bool off = (val == 0) || simDisplayOff_;
                        if (off != snap_.displayOff) {
                            snap_.displayOff = off;
                            changed = true;
                        }
                    }
                }
            }
        }
        UpdateTimerState();
        if (wParam == PBT_APMPOWERSTATUSCHANGE || wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
            EvaluateEnvironment();
        } else if (changed && onChange_) {
            onChange_(Snapshot());
        }
        outResult = TRUE;
        return true;
    }

    return false;
}

void SystemMonitor::RefreshNow() {
    if (!running_) return;
    EvaluateEnvironment();
    UpdateTimerState();
}

void SystemMonitor::SetSimulatedPower(bool displayOff, bool systemSuspended) {
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        simDisplayOff_ = displayOff;
        simSuspended_ = systemSuspended;
        if (snap_.displayOff != displayOff || snap_.systemSuspended != systemSuspended) {
            snap_.displayOff = displayOff;
            snap_.systemSuspended = systemSuspended;
            changed = true;
        }
    }
    UpdateTimerState();
    if (changed && onChange_) {
        onChange_(Snapshot());
    }
}

SystemStateSnapshot SystemMonitor::Snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return snap_;
}

void SystemMonitor::UpdateTimerState() {
    if (!hwnd_ || !running_) return;
    bool sleepState = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        sleepState = snap_.displayOff || snap_.systemSuspended || snap_.sessionLocked;
    }
    if (sleepState && timerActive_) {
        KillTimer(hwnd_, kMonitorPollTimerId);
        timerActive_ = false;
    } else if (!sleepState && !timerActive_) {
        SetTimer(hwnd_, kMonitorPollTimerId, kPollIntervalMs, nullptr);
        timerActive_ = true;
    }
}

bool SystemMonitor::IsIgnoredShellWindow(HWND hwnd) const {
    if (!hwnd || !IsWindow(hwnd)) return true;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == GetCurrentProcessId()) return true;

    wchar_t cls[128]{};
    if (GetClassNameW(hwnd, cls, 128) > 0) {
        if (wcscmp(cls, L"Progman") == 0 ||
            wcscmp(cls, L"WorkerW") == 0 ||
            wcscmp(cls, L"Shell_TrayWnd") == 0 ||
            wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
            wcscmp(cls, L"NotifyIconOverflowWindow") == 0 ||
            wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0 ||
            wcscmp(cls, L"ApplicationManager_ImmersiveShellWindow") == 0 ||
            wcscmp(cls, L"EdgeUiInputTopWndClass") == 0 ||
            wcscmp(cls, L"DummyDWMListenerWindow") == 0 ||
            wcscmp(cls, L"ForegroundStaging") == 0 ||
            wcscmp(cls, L"Shell_InputSwitchTopLevelWindow") == 0 ||
            wcscmp(cls, L"MultitaskingViewFrame") == 0) {
            return true;
        }
    }
    return false;
}

bool SystemMonitor::IsWindowFullscreenOnMonitor(HWND fg) const {
    if (!fg || IsIgnoredShellWindow(fg)) return false;
    if (!IsWindowVisible(fg) || IsIconic(fg)) return false;

    LONG_PTR ex = GetWindowLongPtrW(fg, GWL_EXSTYLE);
    if ((ex & (WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE)) != 0) {
        return false;
    }

    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(fg, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) {
        return false;
    }

    RECT wr{};
    if (FAILED(DwmGetWindowAttribute(fg, DWMWA_EXTENDED_FRAME_BOUNDS, &wr, sizeof(wr)))) {
        if (!GetWindowRect(fg, &wr)) return false;
    }

    HMONITOR hMon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    if (!hMon) return false;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, &mi)) return false;

    const LONG mw = std::max<LONG>(1, mi.rcMonitor.right - mi.rcMonitor.left);
    const LONG mh = std::max<LONG>(1, mi.rcMonitor.bottom - mi.rcMonitor.top);
    const LONG ww = wr.right - wr.left;
    const LONG wh = wr.bottom - wr.top;

    const bool coversWidth = ww >= static_cast<LONG>(mw * 0.98) && wr.left <= mi.rcMonitor.left + 8;
    const bool coversHeight = wh >= static_cast<LONG>(mh * 0.98) && wr.top <= mi.rcMonitor.top + 8;
    return coversWidth && coversHeight;
}

void SystemMonitor::EvaluateEnvironment() {
    bool fullscreen = false;
    bool maximized = false;

    QUERY_USER_NOTIFICATION_STATE quns = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED(SHQueryUserNotificationState(&quns))) {
        if (quns == QUNS_RUNNING_D3D_FULL_SCREEN || quns == QUNS_PRESENTATION_MODE) {
            fullscreen = true;
        }
    }

    HWND fg = GetForegroundWindow();
    if (fg && !IsIgnoredShellWindow(fg)) {
        if (!fullscreen && IsWindowFullscreenOnMonitor(fg)) {
            fullscreen = true;
        }
        if (IsZoomed(fg) && IsWindowVisible(fg) && !IsIconic(fg)) {
            maximized = true;
        }
    }

    if (!fullscreen) {
        struct EnumFsCtx {
            const SystemMonitor* self;
            HWND fg;
            bool found;
        } ctx{this, fg, false};

        EnumWindows([](HWND h, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<EnumFsCtx*>(lp);
            if (!IsWindowVisible(h) || IsIconic(h) || c->self->IsIgnoredShellWindow(h)) {
                return TRUE;
            }
            if (h != c->fg && GetWindowTextLengthW(h) == 0) {
                return TRUE;
            }
            if (c->self->IsWindowFullscreenOnMonitor(h)) {
                c->found = true;
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ctx));

        fullscreen = ctx.found;
    }

    uint32_t idleSec = 0;
    LASTINPUTINFO lii{};
    lii.cbSize = sizeof(lii);
    if (GetLastInputInfo(&lii)) {
        DWORD now = GetTickCount();
        idleSec = static_cast<uint32_t>(now - lii.dwTime) / 1000u;
    }

    bool onBattery = false;
    bool energySaver = false;
    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps)) {
        onBattery = (sps.ACLineStatus == 0);
        energySaver = (sps.SystemStatusFlag != 0);
    }

    SystemStateSnapshot next{};
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        next = snap_;
        next.fullscreenActive = fullscreen;
        next.maximizedActive = maximized;
        next.displayOff = snap_.displayOff || simDisplayOff_;
        next.systemSuspended = snap_.systemSuspended || simSuspended_;
        next.idleSeconds = idleSec;
        next.onBattery = onBattery;
        next.osEnergySaver = energySaver;

        changed = !SnapshotsEqual(snap_, next);
        snap_ = next;
    }

    if (changed && onChange_) {
        onChange_(next);
    }
}

} // namespace videsk
