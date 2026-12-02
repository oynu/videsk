#include "engine/engine_app.hpp"
#include "common/config.hpp"
#include "common/logger.hpp"
#include "common/monitors.hpp"
#include "common/startup.hpp"
#include "engine/d3d_device.hpp"
#include "engine/desktop_host.hpp"
#include "engine/playback_policy.hpp"
#include "engine/system_monitor.hpp"
#include "engine/tray_icon.hpp"
#include "engine/video_decoder.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

namespace videsk {

namespace {

constexpr const wchar_t* kEngineMutexName = L"Local\\VideskEngineMutex_v1";
constexpr const wchar_t* kEngineWndClass = L"VideskEngineMessageWnd";
constexpr UINT kMsgIpcDispatch = WM_APP + 201;

struct EngineState {
    AppConfig config;
    bool hasVideo = false;
    bool manualPaused = false;
    PlaybackDecision decision{};
    VideoMetadata videoMeta{};
    bool hardwareDecoding = false;
    std::wstring gpuName;
    uint32_t activeMonitorCount = 0;
    std::string lastError;
};

class EngineRuntime {
public:
    explicit EngineRuntime(const std::wstring& pipeName) : pipeName_(pipeName) {}

    int Run(bool fromStartup) {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET);

        if (pipeName_ == kDefaultIpcPipeName) {
            RegisterApplicationRestart(L"--engine", RESTART_NO_PATCH | RESTART_NO_REBOOT);
        }

        if (!CreateMessageWindow()) {
            MFShutdown();
            CoUninitialize();
            return 1;
        }

        // Initialize CPU sampling baseline
        InitCpuSampling();

        // Load persisted configuration
        AppConfig bootCfg;
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            state_.config = LoadConfigOrDefault();
            if (fromStartup && state_.config.startWithWindows && !IsStartWithWindowsEnabled()) {
                SetStartWithWindows(true);
            }
            bootCfg = state_.config;
        }

        if (bootCfg.wallpaperActive && !bootCfg.videoPath.empty()) {
            if (!d3d_.Initialize(bootCfg.preferLowPowerGpu, true)) {
                LogError("Engine failed to initialize D3D11 device");
            } else {
                std::lock_guard<std::mutex> lock(stateMutex_);
                state_.gpuName = d3d_.GpuName();
            }
        }

        tray_.Initialize(msgHwnd_, [this](TrayIcon::Action act) {
            HandleTrayAction(act);
        });

        sysMon_.Start(msgHwnd_, [this](const SystemStateSnapshot&) {
            ReevaluatePolicy();
        });

        wakeEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        waitTimer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!waitTimer_) {
            waitTimer_ = CreateWaitableTimerW(nullptr, TRUE, nullptr);
        }
        renderRunning_ = true;
        renderThread_ = std::thread(&EngineRuntime::RenderLoop, this);

        ipc_.Start([this](const IpcRequest& req) {
            return HandleIpcRequest(req);
        }, pipeName_);

        // Auto-resume last active wallpaper on startup / crash recovery
        {
            if (bootCfg.wallpaperActive && !bootCfg.videoPath.empty() &&
                GetFileAttributesW(bootCfg.videoPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
                ApplyWallpaperInternal(bootCfg, false);
            } else {
                UpdateTrayTooltip();
            }
        }

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        ShutdownInternal();
        MFShutdown();
        CoUninitialize();
        return 0;
    }

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        auto* self = reinterpret_cast<EngineRuntime*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self) {
            return self->WndProc(hwnd, msg, wParam, lParam);
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        LRESULT res = 0;
        if (sysMon_.HandleWindowMessage(msg, wParam, lParam, res)) {
            return res;
        }
        if (tray_.HandleWindowMessage(msg, wParam, lParam, res)) {
            return res;
        }
        if (msg == WM_DISPLAYCHANGE) {
            LogInfo("Display topology changed; re-attaching wallpaper host");
            bool active = false;
            AppConfig cfg;
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                active = state_.hasVideo;
                cfg = state_.config;
            }
            if (active) {
                std::lock_guard<std::mutex> rlock(renderMutex_);
                RebuildDesktopHost(cfg);
                forceClearNextFrame_ = true;
                WakeRenderThread();
            }
            return 0;
        }
        if (msg == kMsgIpcDispatch) {
            auto* task = reinterpret_cast<std::function<void()>*>(lParam);
            if (task) {
                (*task)();
                delete task;
            }
            return 0;
        }
        if (msg == WM_CLOSE || msg == WM_DESTROY) {
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    bool CreateMessageWindow() {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &EngineRuntime::StaticWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kEngineWndClass;
        RegisterClassExW(&wc);

        msgHwnd_ = CreateWindowExW(
            WS_EX_TOOLWINDOW,
            kEngineWndClass,
            L"VideskEngine",
            WS_POPUP,
            0, 0, 0, 0,
            nullptr, nullptr, GetModuleHandleW(nullptr), this);
        return msgHwnd_ != nullptr;
    }

    void RunOnMainThreadSync(std::function<void()> fn) {
        if (!msgHwnd_) return;
        if (GetCurrentThreadId() == GetWindowThreadProcessId(msgHwnd_, nullptr)) {
            fn();
            return;
        }
        HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        auto* wrapped = new std::function<void()>([&fn, done]() {
            fn();
            SetEvent(done);
        });
        if (!PostMessageW(msgHwnd_, kMsgIpcDispatch, 0, reinterpret_cast<LPARAM>(wrapped))) {
            delete wrapped;
            CloseHandle(done);
            return;
        }
        WaitForSingleObject(done, 15000);
        CloseHandle(done);
    }

    void ShutdownInternal() {
        ipc_.Stop();
        renderRunning_ = false;
        WakeRenderThread();
        if (renderThread_.joinable()) {
            renderThread_.join();
        }
        if (waitTimer_) { CloseHandle(waitTimer_); waitTimer_ = nullptr; }
        if (wakeEvent_) { CloseHandle(wakeEvent_); wakeEvent_ = nullptr; }

        {
            std::lock_guard<std::mutex> rlock(renderMutex_);
            decoder_.Close();
            host_.Detach();
            d3d_.Shutdown();
        }
        sysMon_.Stop();
        tray_.Shutdown();
        if (msgHwnd_) {
            DestroyWindow(msgHwnd_);
            msgHwnd_ = nullptr;
        }
    }

    void RebuildDesktopHost(const AppConfig& cfg) {
        auto allMonitors = EnumerateMonitors();
        auto targets = FilterEnabledMonitors(allMonitors, cfg.enabledMonitors);
        auto vbounds = ComputeVirtualBounds(allMonitors);

        host_.Attach(d3d_, targets, vbounds);

        std::lock_guard<std::mutex> lock(stateMutex_);
        state_.activeMonitorCount = host_.SurfaceCount();
    }

    bool ApplyWallpaperInternal(const AppConfig& nextCfg, bool persist) {
        std::string err;
        bool ok = false;

        {
            std::lock_guard<std::mutex> rlock(renderMutex_);

            // Re-init D3D device if GPU preference changed
            bool needD3dReinit = !d3d_.IsInitialized() || d3d_.IsDeviceLost();
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                if (state_.config.preferLowPowerGpu != nextCfg.preferLowPowerGpu) {
                    needD3dReinit = true;
                }
            }
            if (needD3dReinit) {
                decoder_.Close();
                host_.Detach();
                d3d_.Initialize(nextCfg.preferLowPowerGpu, true);
            }

            decoder_.Close();
            if (!nextCfg.videoPath.empty()) {
                if (decoder_.Open(d3d_, nextCfg.videoPath, nextCfg.hardwareAcceleration, nextCfg.audioEnabled, err)) {
                    RebuildDesktopHost(nextCfg);
                    forceClearNextFrame_ = true;
                    trimmedAfterFirstFrame_ = false;
                    ok = true;
                }
            }
        }

        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            state_.config = nextCfg;
            state_.config.wallpaperActive = ok;
            state_.hasVideo = ok;
            state_.manualPaused = false;
            state_.lastError = err;
            if (ok) {
                state_.videoMeta = decoder_.Metadata();
                state_.hardwareDecoding = decoder_.IsHardwareAccelerated();
                state_.gpuName = d3d_.GpuName();
            } else {
                state_.videoMeta = {};
                state_.hardwareDecoding = false;
            }
            if (persist) {
                SaveConfigAtomic(state_.config);
                SetStartWithWindows(state_.config.startWithWindows);
            }
        }

        ReevaluatePolicy();
        return ok;
    }

    void TrimEngineMemory() {
        d3d_.Trim();
        SetProcessWorkingSetSizeEx(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1), 0);
    }

    void StopWallpaperInternal() {
        {
            std::lock_guard<std::mutex> rlock(renderMutex_);
            decoder_.Close();
            host_.Detach();
            d3d_.Trim();
            d3d_.Shutdown();
        }
        SetProcessWorkingSetSizeEx(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1), 0);
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            state_.hasVideo = false;
            state_.manualPaused = false;
            state_.config.wallpaperActive = false;
            state_.videoMeta = {};
            state_.activeMonitorCount = 0;
            state_.lastError.clear();
            SaveConfigAtomic(state_.config);
        }
        ReevaluatePolicy();
    }

    void UpdateConfigInternal(const AppConfig& nextCfg) {
        bool needReopen = false;
        bool needReattach = false;
        bool audioChanged = false;
        bool scalingChanged = false;
        bool needRestart = false;

        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            needReopen = (state_.config.hardwareAcceleration != nextCfg.hardwareAcceleration ||
                          state_.config.preferLowPowerGpu != nextCfg.preferLowPowerGpu) && state_.hasVideo;
            needReattach = (state_.config.enabledMonitors != nextCfg.enabledMonitors) && state_.hasVideo;
            audioChanged = (state_.config.audioEnabled != nextCfg.audioEnabled);
            scalingChanged = (state_.config.scaling != nextCfg.scaling);
            needRestart = (state_.config.startWithWindows != nextCfg.startWithWindows);

            // Preserve current active wallpaper path if caller didn't clear it
            std::wstring prevPath = state_.config.videoPath;
            bool prevActive = state_.config.wallpaperActive;
            state_.config = nextCfg;
            if (state_.config.videoPath.empty() && !prevPath.empty()) {
                state_.config.videoPath = prevPath;
                state_.config.wallpaperActive = prevActive;
            }
            SaveConfigAtomic(state_.config);
        }

        if (needRestart) {
            SetStartWithWindows(nextCfg.startWithWindows);
        }
        if (needReopen) {
            AppConfig cfgCopy;
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                cfgCopy = state_.config;
            }
            ApplyWallpaperInternal(cfgCopy, false);
            return;
        }
        if (needReattach) {
            std::lock_guard<std::mutex> rlock(renderMutex_);
            RebuildDesktopHost(nextCfg);
            forceClearNextFrame_ = true;
        }
        if (audioChanged) {
            std::lock_guard<std::mutex> rlock(renderMutex_);
            decoder_.SetAudioEnabled(nextCfg.audioEnabled);
        }
        if (scalingChanged) {
            forceClearNextFrame_ = true;
        }
        sysMon_.RefreshNow();
        ReevaluatePolicy();
    }

    void ReevaluatePolicy() {
        PlaybackDecision nextDec{};
        bool prevPlay = false;
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            prevPlay = state_.decision.shouldPlay;
            nextDec = EvaluatePlaybackPolicy(
                state_.config, state_.hasVideo, state_.manualPaused, sysMon_.Snapshot());
            state_.decision = nextDec;
        }

        if (prevPlay != nextDec.shouldPlay || forceClearNextFrame_) {
            WakeRenderThread();
        }
        UpdateTrayTooltip();
    }

    void UpdateTrayTooltip() {
        std::wstring tip;
        bool hasVid = false;
        bool paused = false;
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            tip = Utf8ToWide(state_.decision.reasonSummary);
            hasVid = state_.hasVideo;
            paused = !state_.decision.shouldPlay;
        }
        tray_.UpdateTooltip(tip, hasVid, paused);
    }

    void WakeRenderThread() {
        if (wakeEvent_) {
            SetEvent(wakeEvent_);
        }
    }

    void CancelWaitTimer() {
        if (waitTimer_) {
            CancelWaitableTimer(waitTimer_);
        }
    }

    void SleepWaitTimerMs(double ms) {
        if (!waitTimer_ || !wakeEvent_) {
            Sleep(static_cast<DWORD>(std::max(1.0, ms)));
            return;
        }
        LARGE_INTEGER due{};
        const double clampedMs = std::clamp(ms, 1.0, 100.0);
        due.QuadPart = -static_cast<LONGLONG>(clampedMs * 10000.0);
        SetWaitableTimer(waitTimer_, &due, 0, nullptr, nullptr, FALSE);
        HANDLE waits[2] = {wakeEvent_, waitTimer_};
        WaitForMultipleObjects(2, waits, FALSE, INFINITE);
    }

    void RenderLoop() {
        bool decoderPlaying = false;
        ULONGLONG lastPresentTick = 0;

        while (renderRunning_) {
            bool shouldPlay = false;
            bool hasVideo = false;
            ScalingMode scaling = ScalingMode::Fill;
            double videoFps = 30.0;
            double targetMaxFps = 0.0;

            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                hasVideo = state_.hasVideo;
                shouldPlay = state_.decision.shouldPlay && hasVideo;
                scaling = state_.config.scaling;
                if (state_.videoMeta.fps > 1.0) videoFps = state_.videoMeta.fps;
                targetMaxFps = state_.decision.targetMaxFps;
            }

            if (!shouldPlay) {
                if (decoderPlaying) {
                    std::lock_guard<std::mutex> rlock(renderMutex_);
                    decoder_.Pause();
                    decoderPlaying = false;
                    TrimEngineMemory();
                }
                CancelWaitTimer();
                // Zero-CPU wait until policy or wallpaper changes
                WaitForSingleObject(wakeEvent_, INFINITE);
                continue;
            }

            bool presented = false;
            double effectiveFps = (targetMaxFps > 0.0) ? std::min(videoFps, targetMaxFps) : videoFps;
            effectiveFps = std::clamp(effectiveFps, 10.0, 120.0);
            const double frameIntervalMs = 1000.0 / effectiveFps;

            {
                std::lock_guard<std::mutex> rlock(renderMutex_);
                if (!decoder_.IsOpen()) {
                    decoderPlaying = false;
                } else {
                    if (d3d_.IsDeviceLost()) {
                        LogWarn("D3D device lost; recovering...");
                        AppConfig cfgCopy;
                        {
                            std::lock_guard<std::mutex> lock(stateMutex_);
                            cfgCopy = state_.config;
                        }
                        decoder_.Close();
                        host_.Detach();
                        if (d3d_.Initialize(cfgCopy.preferLowPowerGpu, true)) {
                            std::string err;
                            if (decoder_.Open(d3d_, cfgCopy.videoPath, cfgCopy.hardwareAcceleration, cfgCopy.audioEnabled, err)) {
                                RebuildDesktopHost(cfgCopy);
                                forceClearNextFrame_ = true;
                            }
                        }
                    }

                    if (!decoderPlaying && decoder_.IsOpen()) {
                        decoder_.Play();
                        decoderPlaying = true;
                    }

                    int64_t pts = -1;
                    bool force = forceClearNextFrame_.exchange(false);
                    bool newFrame = decoder_.HasNewFrame(pts);

                    if (newFrame || force) {
                        ULONGLONG now = GetTickCount64();
                        bool throttleSkip = (targetMaxFps > 0.0) && !force &&
                                            (now - lastPresentTick + 1 < static_cast<ULONGLONG>(frameIntervalMs));
                        if (!throttleSkip) {
                            if (host_.PresentFrame(d3d_, decoder_, scaling, force)) {
                                presented = true;
                                lastPresentTick = now;
                                if (!trimmedAfterFirstFrame_.exchange(true)) {
                                    TrimEngineMemory();
                                }
                            }
                        }
                    }
                }
            }

            if (!renderRunning_) break;
            if (presented) {
                SleepWaitTimerMs(std::max(2.0, frameIntervalMs - 1.5));
            } else {
                SleepWaitTimerMs(std::min(8.0, frameIntervalMs * 0.45));
            }
        }
    }

    void InitCpuSampling() {
        FILETIME ftCreate{}, ftExit{}, ftKernel{}, ftUser{};
        GetProcessTimes(GetCurrentProcess(), &ftCreate, &ftExit, &ftKernel, &ftUser);
        lastKernelTime_ = (static_cast<uint64_t>(ftKernel.dwHighDateTime) << 32) | ftKernel.dwLowDateTime;
        lastUserTime_ = (static_cast<uint64_t>(ftUser.dwHighDateTime) << 32) | ftUser.dwLowDateTime;
        lastWallTimeNs_ = GetTickCount64() * 10000ULL;
        SYSTEM_INFO si{};
        GetSystemInfo(&si);
        cpuCores_ = std::max<uint32_t>(1, si.dwNumberOfProcessors);
    }

    double SampleCpuPercent() {
        std::lock_guard<std::mutex> lock(cpuMutex_);
        ULONGLONG now100ns = GetTickCount64() * 10000ULL;
        ULONGLONG elapsed = now100ns - lastWallTimeNs_;
        if (elapsed < 2500000ULL) { // reuse sample within 250ms
            return lastCpuPercent_;
        }
        FILETIME ftCreate{}, ftExit{}, ftKernel{}, ftUser{};
        if (GetProcessTimes(GetCurrentProcess(), &ftCreate, &ftExit, &ftKernel, &ftUser)) {
            uint64_t k = (static_cast<uint64_t>(ftKernel.dwHighDateTime) << 32) | ftKernel.dwLowDateTime;
            uint64_t u = (static_cast<uint64_t>(ftUser.dwHighDateTime) << 32) | ftUser.dwLowDateTime;
            uint64_t procDelta = (k - lastKernelTime_) + (u - lastUserTime_);
            lastCpuPercent_ = (static_cast<double>(procDelta) / static_cast<double>(elapsed)) * 100.0 / cpuCores_;
            lastKernelTime_ = k;
            lastUserTime_ = u;
            lastWallTimeNs_ = now100ns;
        }
        return lastCpuPercent_;
    }

    EngineStatus BuildStatus() {
        EngineStatus st;
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            st.engineRunning = true;
            st.wallpaperActive = state_.hasVideo;
            st.playing = state_.hasVideo && state_.decision.shouldPlay;
            st.paused = state_.hasVideo && !state_.decision.shouldPlay;
            st.pauseReasonsMask = state_.decision.activeReasons;
            st.pauseReasonText = state_.decision.reasonSummary;
            st.videoPath = state_.config.videoPath;
            st.videoWidth = state_.videoMeta.width;
            st.videoHeight = state_.videoMeta.height;
            st.videoFps = state_.videoMeta.fps;
            st.durationSec = state_.videoMeta.durationSec;
            st.codecName = state_.videoMeta.codecName;
            st.hardwareDecoding = state_.hardwareDecoding;
            st.gpuName = state_.gpuName;
            st.activeMonitorCount = state_.activeMonitorCount;
            st.lastError = state_.lastError;
            st.config = state_.config;
        }

        PROCESS_MEMORY_COUNTERS_EX pmc{};
        if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
            st.workingSetKb = pmc.WorkingSetSize / 1024ull;
            st.privateBytesKb = pmc.PrivateUsage / 1024ull;
        }
        st.gpuVramKb = d3d_.QueryLocalVramUsageKb();
        st.cpuPercent = SampleCpuPercent();
        return st;
    }

    IpcResponse HandleIpcRequest(const IpcRequest& req) {
        IpcResponse resp;
        if (req.command == "PING") {
            resp.ok = true;
            resp.status.engineRunning = true;
            return resp;
        }
        if (req.command == "GET_STATUS") {
            resp.ok = true;
            resp.status = BuildStatus();
            return resp;
        }
        if (req.command == "APPLY") {
            bool ok = false;
            RunOnMainThreadSync([&]() {
                ok = ApplyWallpaperInternal(req.config, true);
            });
            resp.ok = ok;
            resp.status = BuildStatus();
            resp.error = resp.status.lastError;
            return resp;
        }
        if (req.command == "UPDATE_CONFIG") {
            RunOnMainThreadSync([&]() {
                UpdateConfigInternal(req.config);
            });
            resp.ok = true;
            resp.status = BuildStatus();
            return resp;
        }
        if (req.command == "PAUSE") {
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                state_.manualPaused = true;
            }
            RunOnMainThreadSync([this]() { ReevaluatePolicy(); });
            resp.ok = true;
            resp.status = BuildStatus();
            return resp;
        }
        if (req.command == "RESUME") {
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                state_.manualPaused = false;
            }
            RunOnMainThreadSync([this]() {
                sysMon_.RefreshNow();
                ReevaluatePolicy();
            });
            resp.ok = true;
            resp.status = BuildStatus();
            return resp;
        }
        if (req.command == "STOP") {
            RunOnMainThreadSync([this]() {
                StopWallpaperInternal();
            });
            resp.ok = true;
            resp.status = BuildStatus();
            return resp;
        }
        if (req.command == "SIMULATE_POWER") {
            RunOnMainThreadSync([&]() {
                bool dispOff = (req.param == "display_off");
                bool susp = (req.param == "suspend");
                sysMon_.SetSimulatedPower(dispOff, susp);
            });
            resp.ok = true;
            resp.status = BuildStatus();
            return resp;
        }
        if (req.command == "SHUTDOWN") {
            resp.ok = true;
            resp.status = BuildStatus();
            if (msgHwnd_) {
                PostMessageW(msgHwnd_, WM_CLOSE, 0, 0);
            }
            return resp;
        }

        resp.ok = false;
        resp.error = "Unknown IPC command";
        return resp;
    }

    void HandleTrayAction(TrayIcon::Action act) {
        if (act == TrayIcon::Action::Quit) {
            PostMessageW(msgHwnd_, WM_CLOSE, 0, 0);
            return;
        }
        if (act == TrayIcon::Action::TogglePause) {
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                state_.manualPaused = !state_.manualPaused;
            }
            sysMon_.RefreshNow();
            ReevaluatePolicy();
            return;
        }

        const wchar_t* args = nullptr;
        if (act == TrayIcon::Action::ChangeWallpaper) args = L"--pick";
        else if (act == TrayIcon::Action::OpenSettings) args = L"--settings";

        std::wstring exe = GetCurrentExePath();
        ShellExecuteW(nullptr, L"open", exe.c_str(), args, nullptr, SW_SHOWNORMAL);
    }

    std::wstring pipeName_;
    HWND msgHwnd_ = nullptr;
    D3DVideoDevice d3d_;
    VideoDecoder decoder_;
    DesktopHost host_;
    SystemMonitor sysMon_;
    TrayIcon tray_;
    IpcServer ipc_;

    std::mutex stateMutex_;
    EngineState state_{};

    std::mutex renderMutex_;
    std::thread renderThread_;
    std::atomic<bool> renderRunning_{false};
    std::atomic<bool> forceClearNextFrame_{false};
    std::atomic<bool> trimmedAfterFirstFrame_{false};
    HANDLE wakeEvent_ = nullptr;
    HANDLE waitTimer_ = nullptr;

    std::mutex cpuMutex_;
    uint64_t lastKernelTime_ = 0;
    uint64_t lastUserTime_ = 0;
    ULONGLONG lastWallTimeNs_ = 0;
    uint32_t cpuCores_ = 1;
    double lastCpuPercent_ = 0.0;
};

} // namespace

int RunEngine(bool fromStartup, const std::wstring& customPipeName) {
    const std::wstring pipe = customPipeName.empty() ? kDefaultIpcPipeName : customPipeName;

    std::unique_ptr<SingleInstanceMutex> instanceLock;
    if (pipe == kDefaultIpcPipeName) {
        instanceLock = std::make_unique<SingleInstanceMutex>(kEngineMutexName);
        if (instanceLock->AlreadyRunning()) {
            LogInfo("Videsk engine already running; exiting duplicate instance");
            return 0;
        }
    }

    LogInfo("Starting Videsk background engine");
    EngineRuntime runtime(pipe);
    return runtime.Run(fromStartup);
}

bool EnsureEngineRunning(const std::wstring& pipeName) {
    if (IpcClient::Ping(pipeName, 200)) {
        return true;
    }

    std::wstring exe = GetCurrentExePath();
    std::wstring cmd = L"\"" + exe + L"\" --engine";
    if (pipeName != kDefaultIpcPipeName) {
        cmd += L" --pipe \"" + pipeName + L"\"";
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(
            exe.c_str(),
            cmd.data(),
            nullptr, nullptr, FALSE,
            DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP,
            nullptr, nullptr, &si, &pi)) {
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    for (int i = 0; i < 30; ++i) {
        if (IpcClient::Ping(pipeName, 150)) {
            return true;
        }
        Sleep(50);
    }
    return false;
}

} // namespace videsk
