#include "common/config.hpp"
#include "common/ipc.hpp"
#include "common/startup.hpp"
#include "common/win_headers.hpp"
#include "resource.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

constexpr const wchar_t* kUninstallRegKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Videsk";
constexpr const wchar_t* kSetupWndClass = L"VideskSetupGlassWnd";

std::wstring DefaultInstallDir() {
    wchar_t* localApp = nullptr;
    std::wstring base;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localApp)) && localApp) {
        base = localApp;
        CoTaskMemFree(localApp);
    } else {
        wchar_t buf[MAX_PATH]{};
        GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
        base = buf;
    }
    return base + L"\\Programs\\Videsk";
}

std::wstring StartMenuShortcutPath() {
    wchar_t* programs = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Programs, 0, nullptr, &programs)) && programs) {
        dir = programs;
        CoTaskMemFree(programs);
    }
    return dir.empty() ? std::wstring() : (dir + L"\\Videsk.lnk");
}

bool CreateDirectoryTree(const std::wstring& path) {
    if (path.empty()) return false;
    int rc = SHCreateDirectoryExW(nullptr, path.c_str(), nullptr);
    return rc == ERROR_SUCCESS || rc == ERROR_ALREADY_EXISTS || rc == ERROR_FILE_EXISTS;
}

void StopRunningVidesk() {
    if (videsk::IpcClient::Ping(videsk::kDefaultIpcPipeName, 200)) {
        videsk::IpcRequest req;
        req.command = "SHUTDOWN";
        videsk::IpcResponse resp;
        videsk::IpcClient::Send(req, resp, videsk::kDefaultIpcPipeName, 1500);
        for (int i = 0; i < 20; ++i) {
            if (!videsk::IpcClient::Ping(videsk::kDefaultIpcPipeName, 100)) break;
            Sleep(50);
        }
    }
    HWND uiWnd = FindWindowW(L"VideskMainGlassWnd", L"Videsk");
    if (uiWnd) {
        PostMessageW(uiWnd, WM_CLOSE, 0, 0);
        Sleep(200);
    }
}

bool CreateStartMenuShortcut(const std::wstring& shortcutPath, const std::wstring& exePath) {
    if (shortcutPath.empty()) return false;
    ComPtr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) || !link) {
        return false;
    }
    link->SetPath(exePath.c_str());
    link->SetDescription(L"Videsk Animated Desktop Wallpaper");
    link->SetIconLocation(exePath.c_str(), 0);

    size_t slash = exePath.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        link->SetWorkingDirectory(exePath.substr(0, slash).c_str());
    }

    ComPtr<IPersistFile> pf;
    if (FAILED(link.As(&pf)) || !pf) return false;
    return SUCCEEDED(pf->Save(shortcutPath.c_str(), TRUE));
}

bool ExtractEmbeddedExe(const std::wstring& destPath, DWORD& outBytes) {
    HMODULE mod = GetModuleHandleW(nullptr);
    HRSRC res = FindResourceW(mod, MAKEINTRESOURCEW(IDR_VIDESK_EXE), RT_RCDATA);
    if (!res) return false;
    DWORD sz = SizeofResource(mod, res);
    HGLOBAL loaded = LoadResource(mod, res);
    if (!loaded || sz == 0) return false;
    const void* data = LockResource(loaded);
    if (!data) return false;

    HANDLE hFile = CreateFileW(destPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    DWORD written = 0;
    BOOL ok = WriteFile(hFile, data, sz, &written, nullptr);
    CloseHandle(hFile);
    outBytes = written;
    return ok && written == sz;
}

bool PerformInstall(
    const std::wstring& installDir,
    bool startWithWindows,
    bool launchAfter,
    std::wstring& outError)
{
    StopRunningVidesk();

    if (!CreateDirectoryTree(installDir)) {
        outError = L"Could not create installation folder.";
        return false;
    }

    const std::wstring exePath = installDir + L"\\Videsk.exe";
    const std::wstring uninstPath = installDir + L"\\VideskUninstall.exe";

    DWORD exeBytes = 0;
    if (!ExtractEmbeddedExe(exePath, exeBytes)) {
        outError = L"Failed to write Videsk.exe (close any running Videsk instance and retry).";
        return false;
    }

    std::wstring selfPath = videsk::GetCurrentExePath();
    if (_wcsicmp(selfPath.c_str(), uninstPath.c_str()) != 0) {
        CopyFileW(selfPath.c_str(), uninstPath.c_str(), FALSE);
    }

    CreateStartMenuShortcut(StartMenuShortcutPath(), exePath);

    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kUninstallRegKey, 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
        auto setStr = [&](const wchar_t* name, const std::wstring& val) {
            RegSetValueExW(hKey, name, 0, REG_SZ,
                           reinterpret_cast<const BYTE*>(val.c_str()),
                           static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
        };
        auto setDword = [&](const wchar_t* name, DWORD val) {
            RegSetValueExW(hKey, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(val));
        };

        setStr(L"DisplayName", L"Videsk");
        setStr(L"DisplayVersion", L"1.0.0");
        setStr(L"Publisher", L"Videsk");
        setStr(L"InstallLocation", installDir);
        setStr(L"DisplayIcon", exePath);
        setStr(L"UninstallString", L"\"" + uninstPath + L"\" --uninstall");
        setStr(L"QuietUninstallString", L"\"" + uninstPath + L"\" --uninstall --silent");
        setDword(L"NoModify", 1);
        setDword(L"NoRepair", 1);
        setDword(L"EstimatedSize", std::max<DWORD>(1024, exeBytes / 1024));
        RegCloseKey(hKey);
    }

    videsk::SetStartWithWindows(startWithWindows, exePath);
    if (startWithWindows) {
        videsk::AppConfig cfg = videsk::LoadConfigOrDefault();
        cfg.startWithWindows = true;
        videsk::SaveConfigAtomic(cfg);
    }

    if (launchAfter) {
        ShellExecuteW(nullptr, L"open", exePath.c_str(), nullptr, installDir.c_str(), SW_SHOWNORMAL);
    }
    return true;
}

std::wstring DetectInstalledDir() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kUninstallRegKey, 0, KEY_QUERY_VALUE, &hKey) == ERROR_SUCCESS) {
        wchar_t buf[MAX_PATH]{};
        DWORD cb = sizeof(buf);
        DWORD type = 0;
        if (RegQueryValueExW(hKey, L"InstallLocation", nullptr, &type, reinterpret_cast<BYTE*>(buf), &cb) == ERROR_SUCCESS &&
            buf[0] != L'\0') {
            RegCloseKey(hKey);
            return buf;
        }
        RegCloseKey(hKey);
    }
    return DefaultInstallDir();
}

bool PerformUninstall(const std::wstring& installDir, bool removeConfig) {
    StopRunningVidesk();
    videsk::SetStartWithWindows(false);
    RegDeleteTreeW(HKEY_CURRENT_USER, kUninstallRegKey);

    std::wstring lnk = StartMenuShortcutPath();
    if (!lnk.empty()) DeleteFileW(lnk.c_str());

    if (removeConfig) {
        std::wstring cfgDir = videsk::GetConfigDirectory();
        DeleteFileW((cfgDir + L"\\config.json").c_str());
        DeleteFileW((cfgDir + L"\\config.json.tmp").c_str());
        DeleteFileW((cfgDir + L"\\videsk.log").c_str());
        DeleteFileW((cfgDir + L"\\videsk.log.old").c_str());
        RemoveDirectoryW(cfgDir.c_str());
    }

    const std::wstring exePath = installDir + L"\\Videsk.exe";
    const std::wstring uninstPath = installDir + L"\\VideskUninstall.exe";
    DeleteFileW(exePath.c_str());

    std::wstring selfPath = videsk::GetCurrentExePath();
    if (_wcsicmp(selfPath.c_str(), uninstPath.c_str()) == 0) {
        // Schedule self-deletion after process exits
        std::wstring cmd = L"/c ping -n 2 127.0.0.1 >nul & del /f /q \"" + uninstPath +
                           L"\" & rmdir /q \"" + installDir + L"\"";
        ShellExecuteW(nullptr, L"open", L"cmd.exe", cmd.c_str(), nullptr, SW_HIDE);
    } else {
        DeleteFileW(uninstPath.c_str());
        RemoveDirectoryW(installDir.c_str());
    }
    return true;
}

// --- Monochrome Liquid Glass Installer GUI ---
class SetupWindow {
public:
    explicit SetupWindow(bool uninstallMode, std::wstring dir)
        : uninstallMode_(uninstallMode), installDir_(std::move(dir)) {}

    int Run() {
        D2D1_FACTORY_OPTIONS opts{};
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), &opts,
                          reinterpret_cast<void**>(d2dFactory_.GetAddressOf()));
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                            reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()));

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = &SetupWindow::StaticWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = static_cast<HICON>(LoadImageW(
            GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_VIDESK_ICON),
            IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));
        wc.lpszClassName = kSetupWndClass;
        RegisterClassExW(&wc);

        UINT sysDpi = GetDpiForSystem();
        float scale = sysDpi > 0 ? static_cast<float>(sysDpi) / 96.0f : 1.0f;
        int w = static_cast<int>(std::lround(460.0f * scale));
        int h = static_cast<int>(std::lround(330.0f * scale));
        int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
        int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

        hwnd_ = CreateWindowExW(
            WS_EX_APPWINDOW,
            kSetupWndClass,
            L"Videsk Setup",
            WS_POPUP | WS_SYSMENU,
            x, y, w, h,
            nullptr, nullptr, GetModuleHandleW(nullptr), this);
        if (!hwnd_) return 1;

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

        ShowWindow(hwnd_, SW_SHOWNORMAL);
        UpdateWindow(hwnd_);

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return exitCode_;
    }

private:
    float Scale() const {
        UINT dpi = hwnd_ ? GetDpiForWindow(hwnd_) : 96;
        return dpi > 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
    }

    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        auto* self = reinterpret_cast<SetupWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self) return self->WndProc(hwnd, msg, wParam, lParam);
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    void EnsureTarget() {
        if (rt_ || !hwnd_ || !d2dFactory_) return;
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        D2D1_SIZE_U sz = D2D1::SizeU(
            std::max<UINT>(1, rc.right - rc.left),
            std::max<UINT>(1, rc.bottom - rc.top));
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        D2D1_HWND_RENDER_TARGET_PROPERTIES hprops = D2D1::HwndRenderTargetProperties(hwnd_, sz);
        if (SUCCEEDED(d2dFactory_->CreateHwndRenderTarget(props, hprops, &rt_))) {
            float dpi = 96.0f * Scale();
            rt_->SetDpi(dpi, dpi);
            rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
            rt_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &brush_);
        }
    }

    void DrawTextLine(const std::wstring& txt, const D2D1_RECT_F& r, float sz,
                      DWRITE_FONT_WEIGHT wt, const D2D1_COLOR_F& col,
                      DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING) {
        if (!dwrite_ || !rt_) return;
        ComPtr<IDWriteTextFormat> fmt;
        dwrite_->CreateTextFormat(L"Segoe UI Variable Text", nullptr, wt,
                                  DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, sz, L"en-us", &fmt);
        if (!fmt) return;
        fmt->SetTextAlignment(align);
        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        brush_->SetColor(col);
        rt_->DrawText(txt.c_str(), static_cast<UINT32>(txt.size()), fmt.Get(), r, brush_.Get());
    }

    void Paint() {
        EnsureTarget();
        if (!rt_) return;

        rt_->BeginDraw();
        rt_->Clear(D2D1::ColorF(0.05f, 0.05f, 0.06f, 0.88f));

        const float w = 460.0f;
        const float h = 330.0f;
        hits_.clear();

        // Top close button
        D2D1_RECT_F closeBtn = D2D1::RectF(w - 38.0f, 12.0f, w - 12.0f, 36.0f);
        if (hovered_ == 1) {
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.1f));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(closeBtn, 6, 6), brush_.Get());
        }
        DrawTextLine(L"×", closeBtn, 16.0f, DWRITE_FONT_WEIGHT_NORMAL, D2D1::ColorF(0.8f, 0.8f, 0.82f, 1.0f),
                     DWRITE_TEXT_ALIGNMENT_CENTER);
        hits_.push_back({1, closeBtn});

        // Header
        DrawTextLine(uninstallMode_ ? L"Uninstall Videsk" : L"Install Videsk",
                     D2D1::RectF(28, 28, w - 50, 58), 20.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                     D2D1::ColorF(0.96f, 0.96f, 0.97f, 1.0f));
        DrawTextLine(uninstallMode_
                         ? L"Remove Videsk and restore your standard desktop wallpaper."
                         : L"Ultra-lightweight animated desktop wallpaper for Windows 11.",
                     D2D1::RectF(28, 60, w - 28, 84), 12.5f, DWRITE_FONT_WEIGHT_NORMAL,
                     D2D1::ColorF(0.65f, 0.65f, 0.68f, 1.0f));

        // Info glass card
        D2D1_RECT_F card = D2D1::RectF(28, 100, w - 28, 164);
        brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.05f));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(card, 11, 11), brush_.Get());
        brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.12f));
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(card, 11, 11), brush_.Get(), 1.0f);

        DrawTextLine(L"DESTINATION FOLDER", D2D1::RectF(42, 108, w - 42, 126),
                     10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, D2D1::ColorF(0.50f, 0.50f, 0.54f, 1.0f));
        DrawTextLine(installDir_, D2D1::RectF(42, 128, w - 42, 154),
                     12.0f, DWRITE_FONT_WEIGHT_NORMAL, D2D1::ColorF(0.90f, 0.90f, 0.92f, 1.0f));

        if (!done_) {
            if (!uninstallMode_) {
                auto drawCheck = [&](int id, float cy, bool checked, const std::wstring& lbl) {
                    D2D1_RECT_F row = D2D1::RectF(28, cy, w - 28, cy + 28);
                    D2D1_RECT_F box = D2D1::RectF(30, cy + 5, 48, cy + 23);
                    brush_->SetColor(checked ? D2D1::ColorF(0.96f, 0.96f, 0.97f, 1.0f) : D2D1::ColorF(1, 1, 1, 0.14f));
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(box, 5, 5), brush_.Get());
                    if (checked) {
                        DrawTextLine(L"✓", box, 12.0f, DWRITE_FONT_WEIGHT_BOLD, D2D1::ColorF(0.05f, 0.05f, 0.06f, 1.0f),
                                     DWRITE_TEXT_ALIGNMENT_CENTER);
                    }
                    DrawTextLine(lbl, D2D1::RectF(58, cy, w - 28, cy + 28), 12.5f, DWRITE_FONT_WEIGHT_NORMAL,
                                 D2D1::ColorF(0.90f, 0.90f, 0.92f, 1.0f));
                    hits_.push_back({id, row});
                };
                drawCheck(2, 180, startWithWin_, L"Start with Windows (silent tray daemon)");
                drawCheck(3, 212, launchAfter_, L"Launch Videsk immediately after installation");
            } else {
                D2D1_RECT_F row = D2D1::RectF(28, 188, w - 28, 216);
                D2D1_RECT_F box = D2D1::RectF(30, 193, 48, 211);
                brush_->SetColor(removeConfig_ ? D2D1::ColorF(0.96f, 0.96f, 0.97f, 1.0f) : D2D1::ColorF(1, 1, 1, 0.14f));
                rt_->FillRoundedRectangle(D2D1::RoundedRect(box, 5, 5), brush_.Get());
                if (removeConfig_) {
                    DrawTextLine(L"✓", box, 12.0f, DWRITE_FONT_WEIGHT_BOLD, D2D1::ColorF(0.05f, 0.05f, 0.06f, 1.0f),
                                 DWRITE_TEXT_ALIGNMENT_CENTER);
                }
                DrawTextLine(L"Also remove saved settings and logs", D2D1::RectF(58, 188, w - 28, 216),
                             12.5f, DWRITE_FONT_WEIGHT_NORMAL, D2D1::ColorF(0.90f, 0.90f, 0.92f, 1.0f));
                hits_.push_back({4, row});
            }
        } else {
            DrawTextLine(statusMsg_, D2D1::RectF(28, 188, w - 28, 224),
                         13.5f, DWRITE_FONT_WEIGHT_MEDIUM,
                         failed_ ? D2D1::ColorF(0.95f, 0.55f, 0.55f, 1.0f) : D2D1::ColorF(0.96f, 0.96f, 0.97f, 1.0f));
        }

        // Primary action button
        D2D1_RECT_F actionBtn = D2D1::RectF(w - 168, h - 64, w - 28, h - 26);
        brush_->SetColor(hovered_ == 10 ? D2D1::ColorF(1, 1, 1, 1) : D2D1::ColorF(0.94f, 0.94f, 0.96f, 1));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(actionBtn, 9, 9), brush_.Get());
        std::wstring btnLabel = done_ ? L"Close" : (uninstallMode_ ? L"Uninstall" : L"Install");
        DrawTextLine(btnLabel, actionBtn, 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                     D2D1::ColorF(0.05f, 0.05f, 0.06f, 1.0f), DWRITE_TEXT_ALIGNMENT_CENTER);
        hits_.push_back({10, actionBtn});

        // Subtle outer border
        brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.14f));
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0.5f, 0.5f, w - 0.5f, h - 0.5f), 12, 12), brush_.Get(), 1.0f);

        if (rt_->EndDraw() == static_cast<HRESULT>(D2DERR_RECREATE_TARGET)) {
            rt_.Reset();
            brush_.Reset();
        }
    }

    int Hit(float x, float y) const {
        for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
            if (x >= it->second.left && x <= it->second.right && y >= it->second.top && y <= it->second.bottom) {
                return it->first;
            }
        }
        return -1;
    }

    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        switch (msg) {
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                BeginPaint(hwnd, &ps);
                Paint();
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_NCHITTEST: {
                POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                ScreenToClient(hwnd, &pt);
                float sc = Scale();
                if (static_cast<float>(pt.y) / sc < 44.0f && Hit(pt.x / sc, pt.y / sc) < 0) {
                    return HTCAPTION;
                }
                return HTCLIENT;
            }
            case WM_MOUSEMOVE: {
                float sc = Scale();
                int h = Hit(GET_X_LPARAM(lParam) / sc, GET_Y_LPARAM(lParam) / sc);
                if (h != hovered_) {
                    hovered_ = h;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            case WM_LBUTTONUP: {
                float sc = Scale();
                int h = Hit(GET_X_LPARAM(lParam) / sc, GET_Y_LPARAM(lParam) / sc);
                if (h == 1) {
                    DestroyWindow(hwnd);
                } else if (h == 2) {
                    startWithWin_ = !startWithWin_;
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else if (h == 3) {
                    launchAfter_ = !launchAfter_;
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else if (h == 4) {
                    removeConfig_ = !removeConfig_;
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else if (h == 10) {
                    if (done_) {
                        DestroyWindow(hwnd);
                    } else if (uninstallMode_) {
                        PerformUninstall(installDir_, removeConfig_);
                        done_ = true;
                        statusMsg_ = L"Videsk has been uninstalled.";
                        InvalidateRect(hwnd, nullptr, FALSE);
                    } else {
                        std::wstring err;
                        if (PerformInstall(installDir_, startWithWin_, launchAfter_, err)) {
                            done_ = true;
                            failed_ = false;
                            statusMsg_ = L"Videsk installed successfully.";
                        } else {
                            done_ = true;
                            failed_ = true;
                            statusMsg_ = err;
                            exitCode_ = 1;
                        }
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                }
                return 0;
            }
            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    bool uninstallMode_ = false;
    std::wstring installDir_;
    HWND hwnd_ = nullptr;
    ComPtr<ID2D1Factory> d2dFactory_;
    ComPtr<ID2D1HwndRenderTarget> rt_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    ComPtr<IDWriteFactory> dwrite_;

    std::vector<std::pair<int, D2D1_RECT_F>> hits_;
    int hovered_ = -1;
    bool startWithWin_ = false;
    bool launchAfter_ = true;
    bool removeConfig_ = true;
    bool done_ = false;
    bool failed_ = false;
    std::wstring statusMsg_;
    int exitCode_ = 0;
};

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> args;
    if (argv) {
        for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
        LocalFree(argv);
    }

    bool silent = false;
    bool install = false;
    bool uninstall = false;
    bool startup = false;
    bool launch = false;
    bool keepConfig = false;
    std::wstring dir;

    for (size_t i = 0; i < args.size(); ++i) {
        const auto& a = args[i];
        if (a == L"--silent") silent = true;
        else if (a == L"--install") install = true;
        else if (a == L"--uninstall") uninstall = true;
        else if (a == L"--startup") startup = true;
        else if (a == L"--launch") launch = true;
        else if (a == L"--keep-config") keepConfig = true;
        else if (a == L"--dir" && i + 1 < args.size()) dir = args[++i];
    }

    if (dir.empty()) {
        dir = uninstall ? DetectInstalledDir() : DefaultInstallDir();
    }

    int rc = 0;
    if (silent) {
        if (uninstall) {
            PerformUninstall(dir, !keepConfig);
        } else {
            std::wstring err;
            if (!PerformInstall(dir, startup, launch, err)) {
                rc = 1;
            }
        }
    } else {
        SetupWindow win(uninstall && !install, dir);
        rc = win.Run();
    }

    CoUninitialize();
    return rc;
}
