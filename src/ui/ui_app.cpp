#include "ui/ui_app.hpp"
#include "common/config.hpp"
#include "common/ipc.hpp"
#include "common/logger.hpp"
#include "common/monitors.hpp"
#include "common/startup.hpp"
#include "engine/d3d_device.hpp"
#include "engine/engine_app.hpp"
#include "engine/video_decoder.hpp"
#include "resource.h"
#include "ui/controls.hpp"
#include "ui/glass_renderer.hpp"
#include "ui/preview_host.hpp"
#include "ui/theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace videsk {

namespace {

constexpr const wchar_t* kUiMutexName = L"Local\\VideskUiMutex_v1";
constexpr const wchar_t* kUiWndClass = L"VideskMainGlassWnd";
constexpr UINT_PTR kPreviewTimerId = 5101;
constexpr UINT_PTR kStatusPollTimerId = 5102;

enum class ScreenPage { Main, Settings };
enum class SettingsTab { Playback = 0, Performance = 1, Display = 2, General = 3 };

std::wstring FileNameFromPath(const std::wstring& path) {
    if (path.empty()) return {};
    size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? path : path.substr(pos + 1);
}

std::wstring FormatDuration(double sec) {
    if (sec <= 0.0 || !std::isfinite(sec)) return L"--:--";
    int total = static_cast<int>(std::llround(sec));
    int m = total / 60;
    int s = total % 60;
    wchar_t buf[32]{};
    std::swprintf(buf, 32, L"%d:%02d", m, s);
    return buf;
}

std::wstring FormatMemoryMb(uint64_t kb) {
    wchar_t buf[32]{};
    std::swprintf(buf, 32, L"%.1f MB", static_cast<double>(kb) / 1024.0);
    return buf;
}

class VideskUiWindow {
public:
    explicit VideskUiWindow(UiLaunchMode launchMode, const std::wstring& pipeName)
        : launchMode_(launchMode), pipeName_(pipeName) {}

    int Run() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET);

        config_ = LoadConfigOrDefault();
        monitors_ = EnumerateMonitors();
        SyncFromEngine();

        if (!CreateGlassWindow()) {
            MFShutdown();
            CoUninitialize();
            return 1;
        }

        if (!d3d_.Initialize(config_.preferLowPowerGpu, true)) {
            LogError("UI D3D11 initialization failed");
            DestroyWindow(hwnd_);
            MFShutdown();
            CoUninitialize();
            return 1;
        }

        RECT rc{};
        GetClientRect(hwnd_, &rc);
        float scale = GetDpiScale();
        uint32_t physW = std::max<uint32_t>(1, static_cast<uint32_t>(rc.right - rc.left));
        uint32_t physH = std::max<uint32_t>(1, static_cast<uint32_t>(rc.bottom - rc.top));

        if (!renderer_.Initialize(hwnd_, d3d_, physW, physH, scale)) {
            DestroyWindow(hwnd_);
            d3d_.Shutdown();
            MFShutdown();
            CoUninitialize();
            return 1;
        }

        preview_.Initialize(d3d_, renderer_, 640, 360);
        preview_.SetScaling(config_.scaling);

        if (launchMode_ == UiLaunchMode::Settings) {
            page_ = ScreenPage::Settings;
        }
        if (!config_.videoPath.empty() &&
            GetFileAttributesW(config_.videoPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
            LoadPreviewVideo(config_.videoPath);
        }

        UpdatePreviewState();
        Render();

        ShowWindow(hwnd_, SW_SHOWNORMAL);
        UpdateWindow(hwnd_);

        SetTimer(hwnd_, kPreviewTimerId, 16, nullptr);
        SetTimer(hwnd_, kStatusPollTimerId, 1000, nullptr);

        if (launchMode_ == UiLaunchMode::PickVideo) {
            PostMessageW(hwnd_, WM_APP + 1, 0, 0);
        }

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        KillTimer(hwnd_, kPreviewTimerId);
        KillTimer(hwnd_, kStatusPollTimerId);
        preview_.Shutdown();
        renderer_.Shutdown();
        d3d_.Shutdown();

        MFShutdown();
        CoUninitialize();
        return 0;
    }

private:
    float GetDpiScale() const {
        if (!hwnd_) return 1.0f;
        UINT dpi = GetDpiForWindow(hwnd_);
        return dpi > 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
    }

    bool CreateGlassWindow() {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = &VideskUiWindow::StaticWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = static_cast<HICON>(LoadImageW(
            GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_VIDESK_ICON),
            IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));
        wc.lpszClassName = kUiWndClass;
        RegisterClassExW(&wc);

        UINT sysDpi = GetDpiForSystem();
        float scale = sysDpi > 0 ? static_cast<float>(sysDpi) / 96.0f : 1.0f;
        int w = static_cast<int>(std::lround(920.0f * scale));
        int h = static_cast<int>(std::lround(640.0f * scale));

        int sw = GetSystemMetrics(SM_CXSCREEN);
        int sh = GetSystemMetrics(SM_CYSCREEN);
        int x = std::max(0, (sw - w) / 2);
        int y = std::max(0, (sh - h) / 2);

        hwnd_ = CreateWindowExW(
            WS_EX_NOREDIRECTIONBITMAP | WS_EX_APPWINDOW,
            kUiWndClass,
            L"Videsk",
            WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_SYSMENU,
            x, y, w, h,
            nullptr, nullptr, GetModuleHandleW(nullptr), this);
        if (!hwnd_) return false;

        DragAcceptFiles(hwnd_, TRUE);

        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
        DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
        DWM_SYSTEMBACKDROP_TYPE backdrop = DWMSBT_TRANSIENTWINDOW;
        DwmSetWindowAttribute(hwnd_, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));
        COLORREF border = RGB(64, 64, 68);
        DwmSetWindowAttribute(hwnd_, DWMWA_BORDER_COLOR, &border, sizeof(border));
        MARGINS margins{-1, -1, -1, -1};
        DwmExtendFrameIntoClientArea(hwnd_, &margins);

        return true;
    }

    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        auto* self = reinterpret_cast<VideskUiWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self) return self->WndProc(hwnd, msg, wParam, lParam);
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        switch (msg) {
            case WM_APP + 1:
                OpenFilePicker();
                return 0;

            case WM_NCCALCSIZE:
                if (wParam == TRUE) return 0;
                break;

            case WM_GETMINMAXINFO: {
                auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
                float sc = GetDpiScale();
                mmi->ptMinTrackSize.x = static_cast<LONG>(760.0f * sc);
                mmi->ptMinTrackSize.y = static_cast<LONG>(540.0f * sc);
                return 0;
            }

            case WM_NCHITTEST: {
                POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                ScreenToClient(hwnd, &pt);
                RECT rc{};
                GetClientRect(hwnd, &rc);
                float sc = GetDpiScale();
                int border = static_cast<int>(6.0f * sc);
                bool left = pt.x < border;
                bool right = pt.x >= rc.right - border;
                bool top = pt.y < border;
                bool bottom = pt.y >= rc.bottom - border;
                if (top && left) return HTTOPLEFT;
                if (top && right) return HTTOPRIGHT;
                if (bottom && left) return HTBOTTOMLEFT;
                if (bottom && right) return HTBOTTOMRIGHT;
                if (left) return HTLEFT;
                if (right) return HTRIGHT;
                if (top) return HTTOP;
                if (bottom) return HTBOTTOM;

                float dipX = static_cast<float>(pt.x) / sc;
                float dipY = static_cast<float>(pt.y) / sc;
                if (dipY < 50.0f && controls_.HitTest(dipX, dipY) < 0) {
                    return HTCAPTION;
                }
                return HTCLIENT;
            }

            case WM_SIZE: {
                if (wParam == SIZE_MINIMIZED) {
                    UpdatePreviewState();
                    return 0;
                }
                UINT w = LOWORD(lParam);
                UINT h = HIWORD(lParam);
                if (w > 0 && h > 0 && renderer_.DCompDevice()) {
                    renderer_.Resize(w, h, GetDpiScale());
                    UpdatePreviewState();
                    Render();
                }
                return 0;
            }

            case WM_DPICHANGED: {
                RECT* suggested = reinterpret_cast<RECT*>(lParam);
                SetWindowPos(hwnd, nullptr,
                             suggested->left, suggested->top,
                             suggested->right - suggested->left,
                             suggested->bottom - suggested->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
                RECT rc{};
                GetClientRect(hwnd, &rc);
                renderer_.Resize(
                    static_cast<uint32_t>(std::max<LONG>(1, rc.right - rc.left)),
                    static_cast<uint32_t>(std::max<LONG>(1, rc.bottom - rc.top)),
                    GetDpiScale());
                UpdatePreviewState();
                Render();
                return 0;
            }

            case WM_MOUSEMOVE: {
                float sc = GetDpiScale();
                float x = static_cast<float>(GET_X_LPARAM(lParam)) / sc;
                float y = static_cast<float>(GET_Y_LPARAM(lParam)) / sc;
                int hit = controls_.HitTest(x, y);
                if (hit != hoveredId_) {
                    hoveredId_ = hit;
                    Render();
                }
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                return 0;
            }

            case WM_MOUSELEAVE:
                if (hoveredId_ != -1 || pressedId_ != -1) {
                    hoveredId_ = -1;
                    pressedId_ = -1;
                    Render();
                }
                return 0;

            case WM_LBUTTONDOWN: {
                SetFocus(hwnd);
                float sc = GetDpiScale();
                float x = static_cast<float>(GET_X_LPARAM(lParam)) / sc;
                float y = static_cast<float>(GET_Y_LPARAM(lParam)) / sc;
                pressedId_ = controls_.HitTest(x, y);
                if (pressedId_ >= 0) {
                    SetCapture(hwnd);
                    Render();
                }
                return 0;
            }

            case WM_LBUTTONUP: {
                float sc = GetDpiScale();
                float x = static_cast<float>(GET_X_LPARAM(lParam)) / sc;
                float y = static_cast<float>(GET_Y_LPARAM(lParam)) / sc;
                int hit = controls_.HitTest(x, y);
                int wasPressed = pressedId_;
                pressedId_ = -1;
                if (GetCapture() == hwnd) ReleaseCapture();
                if (wasPressed >= 0 && hit == wasPressed) {
                    controls_.Invoke(wasPressed);
                }
                Render();
                return 0;
            }

            case WM_MOUSEWHEEL: {
                if (page_ == ScreenPage::Settings) {
                    int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                    settingsScroll_ = std::max(0.0f, std::min(maxScroll_, settingsScroll_ - (delta / 120.0f) * 36.0f));
                    Render();
                }
                return 0;
            }

            case WM_KEYDOWN: {
                if (wParam == VK_ESCAPE) {
                    if (page_ == ScreenPage::Settings) {
                        page_ = ScreenPage::Main;
                        UpdatePreviewState();
                        Render();
                    } else {
                        PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    }
                    return 0;
                }
                if (wParam == 'O' && (GetKeyState(VK_CONTROL) & 0x8000)) {
                    OpenFilePicker();
                    return 0;
                }
                if (wParam == VK_SPACE && engineStatus_.wallpaperActive) {
                    ToggleEnginePause();
                    return 0;
                }
                break;
            }

            case WM_DROPFILES: {
                HDROP drop = reinterpret_cast<HDROP>(wParam);
                wchar_t fileBuf[MAX_PATH]{};
                if (DragQueryFileW(drop, 0, fileBuf, MAX_PATH) > 0) {
                    LoadPreviewVideo(fileBuf);
                    page_ = ScreenPage::Main;
                    UpdatePreviewState();
                    Render();
                }
                DragFinish(drop);
                return 0;
            }

            case WM_TIMER: {
                if (wParam == kPreviewTimerId) {
                    preview_.Tick();
                } else if (wParam == kStatusPollTimerId) {
                    SyncFromEngine();
                    Render();
                }
                return 0;
            }

            case WM_DISPLAYCHANGE:
                monitors_ = EnumerateMonitors();
                Render();
                return 0;

            case WM_CLOSE:
                if (!config_.minimizeToTray && !engineStatus_.wallpaperActive) {
                    IpcRequest req;
                    req.command = "SHUTDOWN";
                    IpcResponse resp;
                    IpcClient::Send(req, resp, pipeName_, 300);
                }
                DestroyWindow(hwnd);
                return 0;

            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    D2D1_RECT_F ComputePreviewRect() const {
        const float w = renderer_.LogicalWidth();
        const float h = renderer_.LogicalHeight();
        return D2D1::RectF(24.0f, 56.0f, w - 24.0f, h - 86.0f);
    }

    void UpdatePreviewState() {
        const bool show = (page_ == ScreenPage::Main) && !IsIconic(hwnd_) && preview_.HasVideo();
        const D2D1_RECT_F pr = ComputePreviewRect();
        const float sc = renderer_.DpiScale();
        const uint32_t pw = static_cast<uint32_t>(std::max(16.0f, (pr.right - pr.left) * sc));
        const uint32_t ph = static_cast<uint32_t>(std::max(16.0f, (pr.bottom - pr.top) * sc));
        preview_.Resize(pw, ph);
        preview_.SetActive(show);
        renderer_.SetPreviewRect(pr, ui::theme::kCornerCard, show);
    }

    void LoadPreviewVideo(const std::wstring& path) {
        std::string err;
        if (preview_.LoadVideo(path, config_.hardwareAcceleration, err)) {
            selectedPath_ = path;
            statusToast_.clear();
        } else {
            statusToast_ = Utf8ToWide(err.empty() ? "Unsupported video file" : err);
        }
    }

    void OpenFilePicker() {
        ComPtr<IFileOpenDialog> dlg;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg) {
            return;
        }
        static const COMDLG_FILTERSPEC kFilters[] = {
            {L"Video Files (MP4, MKV, WebM, MOV)", L"*.mp4;*.mkv;*.webm;*.mov;*.m4v;*.avi"},
            {L"All Files", L"*.*"}
        };
        dlg->SetFileTypes(ARRAYSIZE(kFilters), kFilters);
        dlg->SetTitle(L"Select Wallpaper Video");
        if (SUCCEEDED(dlg->Show(hwnd_))) {
            ComPtr<IShellItem> item;
            if (SUCCEEDED(dlg->GetResult(&item)) && item) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                    LoadPreviewVideo(path);
                    CoTaskMemFree(path);
                    page_ = ScreenPage::Main;
                    UpdatePreviewState();
                    Render();
                }
            }
        }
    }

    void ApplyCurrentVideo() {
        std::wstring target = !selectedPath_.empty() ? selectedPath_ : config_.videoPath;
        if (target.empty()) {
            OpenFilePicker();
            return;
        }

        if (!EnsureEngineRunning(pipeName_)) {
            statusToast_ = L"Failed to start background engine";
            Render();
            return;
        }

        config_.videoPath = target;
        config_.wallpaperActive = true;
        SaveConfigAtomic(config_);

        IpcRequest req;
        req.command = "APPLY";
        req.config = config_;
        IpcResponse resp;
        if (IpcClient::Send(req, resp, pipeName_, 6000) && resp.ok) {
            engineStatus_ = resp.status;
            statusToast_.clear();
        } else {
            statusToast_ = Utf8ToWide(resp.error.empty() ? "Failed to apply wallpaper" : resp.error);
        }
        Render();
    }

    void PushConfigUpdate() {
        SaveConfigAtomic(config_);
        SetStartWithWindows(config_.startWithWindows);
        preview_.SetScaling(config_.scaling);

        if (IpcClient::Ping(pipeName_, 150)) {
            IpcRequest req;
            req.command = "UPDATE_CONFIG";
            req.config = config_;
            IpcResponse resp;
            if (IpcClient::Send(req, resp, pipeName_, 3000) && resp.ok) {
                engineStatus_ = resp.status;
            }
        }
        Render();
    }

    void ToggleEnginePause() {
        if (!IpcClient::Ping(pipeName_, 150)) return;
        IpcRequest req;
        req.command = engineStatus_.paused ? "RESUME" : "PAUSE";
        IpcResponse resp;
        if (IpcClient::Send(req, resp, pipeName_, 2000) && resp.ok) {
            engineStatus_ = resp.status;
        }
        Render();
    }

    void StopEngineWallpaper() {
        if (!IpcClient::Ping(pipeName_, 150)) return;
        IpcRequest req;
        req.command = "STOP";
        IpcResponse resp;
        if (IpcClient::Send(req, resp, pipeName_, 2000) && resp.ok) {
            engineStatus_ = resp.status;
            config_.wallpaperActive = false;
        }
        Render();
    }

    void SyncFromEngine() {
        IpcRequest req;
        req.command = "GET_STATUS";
        IpcResponse resp;
        if (IpcClient::Send(req, resp, pipeName_, 150) && resp.ok) {
            engineStatus_ = resp.status;
            // Keep config synced with engine state
            bool hadPendingSelection = !selectedPath_.empty() && selectedPath_ != config_.videoPath;
            if (!hadPendingSelection) {
                config_ = resp.status.config;
            }
        } else {
            engineStatus_.engineRunning = false;
            engineStatus_.playing = false;
            engineStatus_.paused = false;
            engineStatus_.pauseReasonText = config_.wallpaperActive ? "Engine Offline" : "Idle";
        }
    }

    void Render() {
        if (!renderer_.BeginDraw()) return;
        controls_.Clear();

        const float w = renderer_.LogicalWidth();
        const float h = renderer_.LogicalHeight();

        DrawTopBar(w);
        if (page_ == ScreenPage::Main) {
            DrawMainScreen(w, h);
        } else {
            DrawSettingsScreen(w, h);
        }

        // Crisp 1px inner border along the rounded window edge
        renderer_.DrawRoundedStroke(
            D2D1::RectF(0.5f, 0.5f, w - 0.5f, h - 0.5f),
            ui::theme::kCornerWindow,
            ui::theme::kWindowInnerBorder,
            1.0f);

        renderer_.EndDraw();
    }

    void DrawTopBar(float w) {
        // Brand mark + Title
        renderer_.DrawIcon(ui::IconKind::VideskMark, D2D1::Point2F(30.0f, 26.0f), 16.0f, ui::theme::kTextPrimary, 1.5f);
        renderer_.DrawText(L"Videsk", D2D1::RectF(46.0f, 12.0f, 120.0f, 40.0f),
                           14.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, ui::theme::kTextPrimary);

        // Status pill
        std::wstring statusLabel = Utf8ToWide(engineStatus_.pauseReasonText.empty() ? "Idle" : engineStatus_.pauseReasonText);
        if (!statusToast_.empty()) statusLabel = statusToast_;
        const float textW = renderer_.MeasureTextWidth(statusLabel, 11.5f, DWRITE_FONT_WEIGHT_MEDIUM);
        const float pillW = std::min(280.0f, textW + 34.0f);
        const D2D1_RECT_F pill = D2D1::RectF(112.0f, 14.0f, 112.0f + pillW, 38.0f);
        renderer_.DrawGlassPanel(pill, 12.0f, ui::theme::kGlassHeaderPill, ui::theme::kGlassBorder, false);

        const bool activePlay = engineStatus_.playing;
        D2D1_POINT_2F dotC = D2D1::Point2F(pill.left + 14.0f, 26.0f);
        if (activePlay) {
            renderer_.DrawCircleFill(dotC, 5.5f, ui::theme::kStatusActiveHalo);
            renderer_.DrawCircleFill(dotC, 3.0f, ui::theme::kStatusActiveDot);
        } else {
            renderer_.DrawCircleFill(dotC, 3.0f, ui::theme::kStatusPausedDot);
        }
        renderer_.DrawText(statusLabel, D2D1::RectF(pill.left + 24.0f, pill.top, pill.right - 10.0f, pill.bottom),
                           11.5f, DWRITE_FONT_WEIGHT_MEDIUM,
                           activePlay ? ui::theme::kTextPrimary : ui::theme::kTextSecondary);

        // Top-right window controls
        const D2D1_RECT_F closeBtn = D2D1::RectF(w - 44.0f, 12.0f, w - 16.0f, 38.0f);
        const D2D1_RECT_F minBtn = D2D1::RectF(w - 76.0f, 12.0f, w - 48.0f, 38.0f);
        const D2D1_RECT_F settingsBtn = D2D1::RectF(w - 114.0f, 12.0f, w - 82.0f, 38.0f);

        ui::DrawIconButton(renderer_, settingsBtn,
                           page_ == ScreenPage::Settings ? ui::IconKind::BackArrow : ui::IconKind::SettingsGear,
                           hoveredId_ == 101, pressedId_ == 101, true, true);
        controls_.Add(101, settingsBtn, true, [this]() {
            page_ = (page_ == ScreenPage::Main) ? ScreenPage::Settings : ScreenPage::Main;
            settingsScroll_ = 0.0f;
            UpdatePreviewState();
        });

        ui::DrawIconButton(renderer_, minBtn, ui::IconKind::Minimize, hoveredId_ == 102, pressedId_ == 102, true, false);
        controls_.Add(102, minBtn, true, [this]() { ShowWindow(hwnd_, SW_MINIMIZE); });

        ui::DrawIconButton(renderer_, closeBtn, ui::IconKind::Close, hoveredId_ == 103, pressedId_ == 103, true, false);
        controls_.Add(103, closeBtn, true, [this]() { PostMessageW(hwnd_, WM_CLOSE, 0, 0); });
    }

    void DrawMainScreen(float w, float h) {
        const D2D1_RECT_F pr = ComputePreviewRect();

        if (preview_.HasVideo()) {
            // Punch transparent hole so hardware video preview underneath is 100% crisp & untinted
            renderer_.PunchTransparentHole(pr, ui::theme::kCornerCard);
            renderer_.DrawRoundedStroke(pr, ui::theme::kCornerCard, ui::theme::kGlassBorderStrong, 1.0f);

            // Frosted bottom info pill inside preview
            const auto& meta = preview_.Metadata();
            std::wstring fname = FileNameFromPath(preview_.VideoPath());
            wchar_t detailBuf[160]{};
            std::swprintf(detailBuf, 160, L"%u × %u  ·  %.0f fps  ·  %ls  ·  %ls",
                          meta.width, meta.height,
                          meta.fps > 0.1 ? meta.fps : 30.0,
                          Utf8ToWide(meta.codecName.empty() ? "Video" : meta.codecName).c_str(),
                          FormatDuration(meta.durationSec).c_str());

            const D2D1_RECT_F infoPill = D2D1::RectF(pr.left + 16.0f, pr.bottom - 62.0f, pr.right - 16.0f, pr.bottom - 14.0f);
            renderer_.DrawGlassPanel(infoPill, 11.0f, ui::theme::kGlassOverlayDark, ui::theme::kGlassBorder, true);
            renderer_.DrawText(fname, D2D1::RectF(infoPill.left + 16.0f, infoPill.top + 6.0f, infoPill.right - 16.0f, infoPill.top + 26.0f),
                               13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, ui::theme::kTextPrimary);
            renderer_.DrawText(detailBuf, D2D1::RectF(infoPill.left + 16.0f, infoPill.top + 24.0f, infoPill.right - 16.0f, infoPill.bottom - 6.0f),
                               11.5f, DWRITE_FONT_WEIGHT_NORMAL, ui::theme::kTextSecondary);
        } else {
            renderer_.DrawGlassPanel(pr, ui::theme::kCornerCard, ui::theme::kGlassFill, ui::theme::kGlassBorder, true);
            const float cx = (pr.left + pr.right) * 0.5f;
            const float cy = (pr.top + pr.bottom) * 0.5f;
            renderer_.DrawGlassPanel(D2D1::RectF(cx - 28.0f, cy - 58.0f, cx + 28.0f, cy - 2.0f), 14.0f,
                                     ui::theme::kGlassFillElevated, ui::theme::kGlassBorder, true);
            renderer_.DrawIcon(ui::IconKind::FolderFilm, D2D1::Point2F(cx, cy - 30.0f), 22.0f, ui::theme::kTextPrimary, 1.5f);
            renderer_.DrawText(L"Select a video to begin",
                               D2D1::RectF(pr.left + 40.0f, cy + 10.0f, pr.right - 40.0f, cy + 36.0f),
                               16.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, ui::theme::kTextPrimary,
                               DWRITE_TEXT_ALIGNMENT_CENTER);
            renderer_.DrawText(L"Drop an MP4, MKV, or WebM file here — rendered at native resolution",
                               D2D1::RectF(pr.left + 40.0f, cy + 38.0f, pr.right - 40.0f, cy + 60.0f),
                               12.5f, DWRITE_FONT_WEIGHT_NORMAL, ui::theme::kTextSecondary,
                               DWRITE_TEXT_ALIGNMENT_CENTER);
            controls_.Add(200, pr, true, [this]() { OpenFilePicker(); });
        }

        // Bottom bar
        const float barTop = h - 70.0f;
        const float barBot = h - 32.0f;

        // Left: active info + playback controls
        float leftX = 24.0f;
        if (engineStatus_.wallpaperActive) {
            const D2D1_RECT_F pauseBtn = D2D1::RectF(leftX, barTop, leftX + 38.0f, barBot);
            ui::DrawIconButton(renderer_, pauseBtn,
                               engineStatus_.paused ? ui::IconKind::Play : ui::IconKind::Pause,
                               hoveredId_ == 201, pressedId_ == 201, true, true);
            controls_.Add(201, pauseBtn, true, [this]() { ToggleEnginePause(); });
            leftX += 46.0f;

            const D2D1_RECT_F stopBtn = D2D1::RectF(leftX, barTop, leftX + 38.0f, barBot);
            ui::DrawIconButton(renderer_, stopBtn, ui::IconKind::Stop,
                               hoveredId_ == 202, pressedId_ == 202, true, true);
            controls_.Add(202, stopBtn, true, [this]() { StopEngineWallpaper(); });
            leftX += 50.0f;
        }

        std::wstring summary;
        if (engineStatus_.wallpaperActive) {
            summary = FileNameFromPath(engineStatus_.videoPath) + L"  ·  " +
                      std::to_wstring(std::max<uint32_t>(1, engineStatus_.activeMonitorCount)) +
                      (engineStatus_.activeMonitorCount == 1 ? L" display" : L" displays");
        } else if (preview_.HasVideo()) {
            summary = L"Previewing · Click Apply to set as desktop wallpaper";
        } else {
            summary = L"Zero background overhead when idle";
        }
        renderer_.DrawText(summary, D2D1::RectF(leftX, barTop, w - 310.0f, barBot),
                           12.5f, DWRITE_FONT_WEIGHT_NORMAL, ui::theme::kTextSecondary);

        // Right: Select Video + Apply Wallpaper
        const D2D1_RECT_F applyBtn = D2D1::RectF(w - 168.0f, barTop, w - 24.0f, barBot);
        const D2D1_RECT_F selectBtn = D2D1::RectF(w - 302.0f, barTop, w - 178.0f, barBot);

        ui::DrawSecondaryButton(renderer_, selectBtn, L"Select Video",
                                hoveredId_ == 203, pressedId_ == 203, true);
        controls_.Add(203, selectBtn, true, [this]() { OpenFilePicker(); });

        const bool canApply = preview_.HasVideo() || !config_.videoPath.empty();
        const bool alreadyApplied = engineStatus_.wallpaperActive &&
                                    preview_.HasVideo() &&
                                    preview_.VideoPath() == engineStatus_.videoPath;
        ui::DrawPrimaryButton(renderer_, applyBtn,
                              alreadyApplied ? L"Applied" : L"Apply Wallpaper",
                              hoveredId_ == 204, pressedId_ == 204, canApply);
        controls_.Add(204, applyBtn, canApply, [this]() { ApplyCurrentVideo(); });
    }

    void DrawSettingsScreen(float w, float h) {
        // Left navigation rail
        const D2D1_RECT_F rail = D2D1::RectF(24.0f, 56.0f, 206.0f, h - 24.0f);
        renderer_.DrawGlassPanel(rail, ui::theme::kCornerCard, ui::theme::kGlassFill, ui::theme::kGlassBorder, true);

        static const wchar_t* kTabs[] = {L"Playback", L"Performance", L"Display", L"General"};
        for (int i = 0; i < 4; ++i) {
            const int id = 300 + i;
            D2D1_RECT_F item = D2D1::RectF(rail.left + 10.0f, rail.top + 14.0f + i * 44.0f, rail.right - 10.0f, rail.top + 50.0f + i * 44.0f);
            bool sel = (static_cast<int>(settingsTab_) == i);
            bool hov = (hoveredId_ == id);
            if (sel) {
                renderer_.DrawRoundedFill(item, 9.0f, ui::theme::Rgba(1, 1, 1, 0.13f));
                renderer_.DrawRoundedStroke(item, 9.0f, ui::theme::kGlassBorderStrong, 1.0f);
            } else if (hov) {
                renderer_.DrawRoundedFill(item, 9.0f, ui::theme::Rgba(1, 1, 1, 0.06f));
            }
            renderer_.DrawText(kTabs[i], D2D1::RectF(item.left + 14.0f, item.top, item.right - 12.0f, item.bottom),
                               13.5f, sel ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_MEDIUM,
                               sel ? ui::theme::kTextPrimary : ui::theme::kTextSecondary);
            controls_.Add(id, item, true, [this, i]() {
                settingsTab_ = static_cast<SettingsTab>(i);
                settingsScroll_ = 0.0f;
            });
        }

        // Back button at bottom of rail
        const D2D1_RECT_F backBtn = D2D1::RectF(rail.left + 12.0f, rail.bottom - 48.0f, rail.right - 12.0f, rail.bottom - 12.0f);
        ui::DrawSecondaryButton(renderer_, backBtn, L"Back to Preview", hoveredId_ == 310, pressedId_ == 310, true);
        controls_.Add(310, backBtn, true, [this]() {
            page_ = ScreenPage::Main;
            UpdatePreviewState();
        });

        // Right settings panel
        const D2D1_RECT_F panel = D2D1::RectF(222.0f, 56.0f, w - 24.0f, h - 24.0f);
        renderer_.DrawGlassPanel(panel, ui::theme::kCornerCard, ui::theme::kGlassFill, ui::theme::kGlassBorder, true);
        renderer_.PushClip(D2D1::RectF(panel.left + 2.0f, panel.top + 2.0f, panel.right - 2.0f, panel.bottom - 2.0f));

        float y = panel.top + 22.0f - settingsScroll_;
        const float px = panel.left + 24.0f;
        const float pw = (panel.right - panel.left) - 48.0f;
        int nextId = 400;

        auto drawToggleRow = [&](const std::wstring& title, const std::wstring& sub, bool val, auto onToggle) {
            const float rowH = 56.0f;
            const D2D1_RECT_F rowRect = D2D1::RectF(px, y, px + pw, y + rowH);
            const int id = nextId++;
            if (hoveredId_ == id) {
                renderer_.DrawRoundedFill(rowRect, 10.0f, ui::theme::Rgba(1, 1, 1, 0.04f));
            }
            renderer_.DrawText(title, D2D1::RectF(px + 8.0f, y + 8.0f, px + pw - 64.0f, y + 28.0f),
                               13.5f, DWRITE_FONT_WEIGHT_MEDIUM, ui::theme::kTextPrimary);
            renderer_.DrawText(sub, D2D1::RectF(px + 8.0f, y + 28.0f, px + pw - 64.0f, y + 48.0f),
                               11.5f, DWRITE_FONT_WEIGHT_NORMAL, ui::theme::kTextSecondary);
            ui::DrawToggleSwitch(renderer_, D2D1::Point2F(px + pw - 46.0f, y + 17.0f), val, hoveredId_ == id);
            controls_.Add(id, rowRect, true, onToggle);
            y += rowH + 4.0f;
        };

        auto drawHeader = [&](const std::wstring& hTitle) {
            renderer_.DrawText(hTitle, D2D1::RectF(px, y, px + pw, y + 26.0f),
                               18.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, ui::theme::kTextPrimary);
            y += 38.0f;
        };

        if (settingsTab_ == SettingsTab::Playback) {
            drawHeader(L"Playback");
            drawToggleRow(L"Pause on fullscreen apps & games",
                          L"Automatically halts video decoding whenever a fullscreen window is active",
                          config_.pauseOnFullscreen,
                          [this]() { config_.pauseOnFullscreen = !config_.pauseOnFullscreen; PushConfigUpdate(); });
            drawToggleRow(L"Pause on maximized windows",
                          L"Saves resources when an ordinary maximized window covers the desktop",
                          config_.pauseOnMaximized,
                          [this]() { config_.pauseOnMaximized = !config_.pauseOnMaximized; PushConfigUpdate(); });
            drawToggleRow(L"Pause when display turns off or sleeps",
                          L"Stops all frame decoding and rendering on display off, lock, or sleep",
                          config_.pauseOnDisplayOff,
                          [this]() { config_.pauseOnDisplayOff = !config_.pauseOnDisplayOff; PushConfigUpdate(); });
            drawToggleRow(L"Pause on user inactivity",
                          L"Pauses playback automatically after keyboard/mouse idle timeout",
                          config_.pauseOnInactivity,
                          [this]() { config_.pauseOnInactivity = !config_.pauseOnInactivity; PushConfigUpdate(); });

            if (config_.pauseOnInactivity) {
                renderer_.DrawText(L"Inactivity timeout", D2D1::RectF(px + 8.0f, y + 6.0f, px + 200.0f, y + 36.0f),
                                   12.5f, DWRITE_FONT_WEIGHT_MEDIUM, ui::theme::kTextSecondary);
                static const uint32_t kTimeouts[] = {60, 300, 600, 900, 1800};
                int sel = 1;
                for (int i = 0; i < 5; ++i) {
                    if (config_.inactivityTimeoutSec == kTimeouts[i]) sel = i;
                }
                ui::DrawSegmentedControl(
                    renderer_, controls_, 450,
                    D2D1::RectF(px + pw - 270.0f, y + 4.0f, px + pw, y + 38.0f),
                    {L"1m", L"5m", L"10m", L"15m", L"30m"}, sel, hoveredId_,
                    [this](int idx) {
                        static const uint32_t vals[] = {60, 300, 600, 900, 1800};
                        config_.inactivityTimeoutSec = vals[idx];
                        PushConfigUpdate();
                    });
                y += 48.0f;
            }

            drawToggleRow(L"Enable video audio",
                          L"Muted by default to eliminate audio decoding and WASAPI mixer overhead",
                          config_.audioEnabled,
                          [this]() { config_.audioEnabled = !config_.audioEnabled; PushConfigUpdate(); });
        } else if (settingsTab_ == SettingsTab::Performance) {
            drawHeader(L"Performance");
            drawToggleRow(L"Hardware-accelerated video decoding",
                          L"Uses Direct3D 11 DXVA zero-copy decode on the GPU",
                          config_.hardwareAcceleration,
                          [this]() { config_.hardwareAcceleration = !config_.hardwareAcceleration; PushConfigUpdate(); });
            drawToggleRow(L"Prefer integrated low-power GPU",
                          L"Keeps dedicated gaming GPUs idle by running wallpapers on integrated graphics",
                          config_.preferLowPowerGpu,
                          [this]() { config_.preferLowPowerGpu = !config_.preferLowPowerGpu; PushConfigUpdate(); });

            renderer_.DrawText(L"Battery mode (when unplugged)", D2D1::RectF(px + 8.0f, y + 6.0f, px + 260.0f, y + 36.0f),
                               13.0f, DWRITE_FONT_WEIGHT_MEDIUM, ui::theme::kTextPrimary);
            ui::DrawSegmentedControl(
                renderer_, controls_, 470,
                D2D1::RectF(px + pw - 260.0f, y + 4.0f, px + pw, y + 38.0f),
                {L"Optimize", L"Pause", L"Normal"},
                static_cast<int>(config_.batteryMode), hoveredId_,
                [this](int idx) {
                    config_.batteryMode = static_cast<BatteryMode>(idx);
                    PushConfigUpdate();
                });
            y += 54.0f;

            // Live telemetry glass card
            D2D1_RECT_F card = D2D1::RectF(px, y, px + pw, y + 124.0f);
            renderer_.DrawGlassPanel(card, 12.0f, ui::theme::kGlassFillElevated, ui::theme::kGlassBorder, true);
            renderer_.DrawText(L"LIVE ENGINE TELEMETRY", D2D1::RectF(card.left + 16.0f, card.top + 12.0f, card.right - 16.0f, card.top + 30.0f),
                               11.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, ui::theme::kTextMuted);

            std::wstring gpuLine = L"GPU:  " + (engineStatus_.gpuName.empty() ? d3d_.GpuName() : engineStatus_.gpuName);
            wchar_t statLine1[160]{};
            std::swprintf(statLine1, 160, L"Memory:  %ls (Private: %ls)    ·    VRAM:  %ls",
                          FormatMemoryMb(engineStatus_.workingSetKb).c_str(),
                          FormatMemoryMb(engineStatus_.privateBytesKb).c_str(),
                          FormatMemoryMb(engineStatus_.gpuVramKb).c_str());
            wchar_t statLine2[160]{};
            std::swprintf(statLine2, 160, L"CPU:  %.2f%%    ·    Decode:  %ls    ·    State:  %ls",
                          engineStatus_.cpuPercent,
                          engineStatus_.hardwareDecoding ? L"Hardware DXVA" : (engineStatus_.wallpaperActive ? L"Software" : L"Idle"),
                          Utf8ToWide(engineStatus_.pauseReasonText).c_str());

            renderer_.DrawText(gpuLine, D2D1::RectF(card.left + 16.0f, card.top + 36.0f, card.right - 16.0f, card.top + 58.0f),
                               12.5f, DWRITE_FONT_WEIGHT_MEDIUM, ui::theme::kTextPrimary);
            renderer_.DrawText(statLine1, D2D1::RectF(card.left + 16.0f, card.top + 62.0f, card.right - 16.0f, card.top + 84.0f),
                               12.0f, DWRITE_FONT_WEIGHT_NORMAL, ui::theme::kTextSecondary);
            renderer_.DrawText(statLine2, D2D1::RectF(card.left + 16.0f, card.top + 86.0f, card.right - 16.0f, card.top + 108.0f),
                               12.0f, DWRITE_FONT_WEIGHT_NORMAL, ui::theme::kTextSecondary);
            y += 134.0f;
        } else if (settingsTab_ == SettingsTab::Display) {
            drawHeader(L"Display");

            renderer_.DrawText(L"Scaling mode", D2D1::RectF(px + 8.0f, y + 6.0f, px + 200.0f, y + 36.0f),
                               13.5f, DWRITE_FONT_WEIGHT_MEDIUM, ui::theme::kTextPrimary);
            ui::DrawSegmentedControl(
                renderer_, controls_, 480,
                D2D1::RectF(px + pw - 240.0f, y + 4.0f, px + pw, y + 38.0f),
                {L"Fill", L"Fit", L"Stretch"},
                static_cast<int>(config_.scaling), hoveredId_,
                [this](int idx) {
                    config_.scaling = static_cast<ScalingMode>(idx);
                    PushConfigUpdate();
                });
            y += 52.0f;

            renderer_.DrawText(L"Resolution:  Native monitor pixels (automatic, zero transcoding)",
                               D2D1::RectF(px + 8.0f, y, px + pw, y + 24.0f),
                               12.0f, DWRITE_FONT_WEIGHT_NORMAL, ui::theme::kTextSecondary);
            y += 34.0f;

            bool allSelected = config_.enabledMonitors.empty();
            drawToggleRow(L"Use all connected displays",
                          L"Automatically spans wallpaper across every active monitor",
                          allSelected,
                          [this]() {
                              if (config_.enabledMonitors.empty() && !monitors_.empty()) {
                                  config_.enabledMonitors = {monitors_[0].deviceName};
                              } else {
                                  config_.enabledMonitors.clear();
                              }
                              PushConfigUpdate();
                          });

            for (const auto& mon : monitors_) {
                bool enabled = config_.enabledMonitors.empty() ||
                               std::find(config_.enabledMonitors.begin(), config_.enabledMonitors.end(), mon.deviceName) != config_.enabledMonitors.end();
                wchar_t sub[128]{};
                std::swprintf(sub, 128, L"%u × %u  ·  %u Hz%ls",
                              mon.width, mon.height, mon.refreshHz,
                              mon.isPrimary ? L"  ·  Primary" : L"");
                std::wstring dev = mon.deviceName;
                drawToggleRow(mon.friendlyName, sub, enabled, [this, dev]() {
                    if (config_.enabledMonitors.empty()) {
                        for (const auto& m : monitors_) {
                            if (m.deviceName != dev) config_.enabledMonitors.push_back(m.deviceName);
                        }
                        if (config_.enabledMonitors.empty()) config_.enabledMonitors.push_back(dev);
                    } else {
                        auto it = std::find(config_.enabledMonitors.begin(), config_.enabledMonitors.end(), dev);
                        if (it != config_.enabledMonitors.end()) {
                            if (config_.enabledMonitors.size() > 1) config_.enabledMonitors.erase(it);
                        } else {
                            config_.enabledMonitors.push_back(dev);
                            if (config_.enabledMonitors.size() >= monitors_.size()) {
                                config_.enabledMonitors.clear();
                            }
                        }
                    }
                    PushConfigUpdate();
                });
            }
        } else if (settingsTab_ == SettingsTab::General) {
            drawHeader(L"General");
            drawToggleRow(L"Start with Windows",
                          L"Automatically launches the lightweight wallpaper engine at sign-in",
                          config_.startWithWindows,
                          [this]() { config_.startWithWindows = !config_.startWithWindows; PushConfigUpdate(); });
            drawToggleRow(L"Minimize to system tray on close",
                          L"Keeps background wallpaper running cleanly when this window closes",
                          config_.minimizeToTray,
                          [this]() { config_.minimizeToTray = !config_.minimizeToTray; PushConfigUpdate(); });
            drawToggleRow(L"Launch silently at startup",
                          L"Starts directly in the system tray without opening the main window",
                          config_.launchMinimizedAtStartup,
                          [this]() { config_.launchMinimizedAtStartup = !config_.launchMinimizedAtStartup; PushConfigUpdate(); });

            y += 12.0f;
            const D2D1_RECT_F quitBtn = D2D1::RectF(px, y, px + 210.0f, y + 36.0f);
            ui::DrawSecondaryButton(renderer_, quitBtn, L"Quit Background Engine",
                                    hoveredId_ == 495, pressedId_ == 495, engineStatus_.engineRunning);
            controls_.Add(495, quitBtn, engineStatus_.engineRunning, [this]() {
                IpcRequest req;
                req.command = "SHUTDOWN";
                IpcResponse resp;
                IpcClient::Send(req, resp, pipeName_, 1000);
                SyncFromEngine();
            });
            y += 54.0f;

            renderer_.DrawText(L"Videsk 1.0.0  ·  Native Direct3D 11 + Media Foundation",
                               D2D1::RectF(px + 4.0f, y, px + pw, y + 22.0f),
                               11.5f, DWRITE_FONT_WEIGHT_NORMAL, ui::theme::kTextMuted);
            y += 28.0f;
        }

        const float contentH = (y + settingsScroll_) - (panel.top + 22.0f);
        const float viewH = (panel.bottom - panel.top) - 36.0f;
        maxScroll_ = std::max(0.0f, contentH - viewH);
        settingsScroll_ = std::min(settingsScroll_, maxScroll_);

        renderer_.PopClip();
    }

    UiLaunchMode launchMode_;
    std::wstring pipeName_;
    HWND hwnd_ = nullptr;
    D3DVideoDevice d3d_;
    ui::GlassRenderer renderer_;
    ui::PreviewHost preview_;
    ui::ControlRegistry controls_;

    AppConfig config_{};
    EngineStatus engineStatus_{};
    std::vector<MonitorInfo> monitors_;
    std::wstring selectedPath_;
    std::wstring statusToast_;

    ScreenPage page_ = ScreenPage::Main;
    SettingsTab settingsTab_ = SettingsTab::Playback;
    int hoveredId_ = -1;
    int pressedId_ = -1;
    float settingsScroll_ = 0.0f;
    float maxScroll_ = 0.0f;
};

} // namespace

int RunUi(UiLaunchMode mode, const std::wstring& customPipeName) {
    const std::wstring pipe = customPipeName.empty() ? kDefaultIpcPipeName : customPipeName;

    SingleInstanceMutex uiMutex(kUiMutexName);
    if (uiMutex.AlreadyRunning()) {
        HWND existing = FindWindowW(kUiWndClass, L"Videsk");
        if (existing) {
            if (IsIconic(existing)) ShowWindow(existing, SW_RESTORE);
            SetForegroundWindow(existing);
        }
        return 0;
    }

    VideskUiWindow win(mode, pipe);
    return win.Run();
}

} // namespace videsk
