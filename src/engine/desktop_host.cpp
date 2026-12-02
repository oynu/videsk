#include "engine/desktop_host.hpp"
#include "common/logger.hpp"

namespace videsk {

namespace {

constexpr const wchar_t* kHostClassName = L"VideskWallpaperHostWnd";

struct ShellHandles {
    HWND progman = nullptr;
    HWND shellView = nullptr;
    HWND childWorkerW = nullptr;
    HWND legacyWorkerW = nullptr;
    bool is24H2ChildMode = false;
};

struct LegacyEnumCtx {
    HWND targetWorkerW = nullptr;
};

BOOL CALLBACK FindLegacyWorkerWProc(HWND hwnd, LPARAM lParam) {
    HWND shellView = FindWindowExW(hwnd, nullptr, L"SHELLDLL_DefView", nullptr);
    if (shellView != nullptr) {
        auto* ctx = reinterpret_cast<LegacyEnumCtx*>(lParam);
        ctx->targetWorkerW = FindWindowExW(nullptr, hwnd, L"WorkerW", nullptr);
        return FALSE;
    }
    return TRUE;
}

ShellHandles LocateDesktopHostHandles() {
    ShellHandles sh{};
    sh.progman = FindWindowW(L"Progman", nullptr);
    if (!sh.progman) {
        return sh;
    }

    DWORD_PTR res = 0;
    SendMessageTimeoutW(sh.progman, 0x052C, 0xD, 0x1, SMTO_NORMAL, 1000, &res);

    sh.shellView = FindWindowExW(sh.progman, nullptr, L"SHELLDLL_DefView", nullptr);
    sh.childWorkerW = FindWindowExW(sh.progman, nullptr, L"WorkerW", nullptr);

    if (sh.shellView && !sh.childWorkerW) {
        SendMessageTimeoutW(sh.progman, 0x052C, 0, 0, SMTO_NORMAL, 1000, &res);
        sh.childWorkerW = FindWindowExW(sh.progman, nullptr, L"WorkerW", nullptr);
    }

    if (sh.shellView) {
        sh.is24H2ChildMode = true;
        return sh;
    }

    // Legacy pre-24H2 Windows 10 / 11 <=23H2 path
    SendMessageTimeoutW(sh.progman, 0x052C, 0, 0, SMTO_NORMAL, 1000, &res);
    LegacyEnumCtx ctx{};
    EnumWindows(FindLegacyWorkerWProc, reinterpret_cast<LPARAM>(&ctx));
    sh.legacyWorkerW = ctx.targetWorkerW;
    return sh;
}

} // namespace

DesktopHost::~DesktopHost() {
    Detach();
}

LRESULT CALLBACK DesktopHost::HostWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_ERASEBKGND) {
        return 1;
    }
    if (msg == WM_NCHITTEST) {
        return HTTRANSPARENT;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool DesktopHost::EnsureWindowClass() {
    if (classRegistered_) return true;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &DesktopHost::HostWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kHostClassName;
    if (RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
        classRegistered_ = true;
        return true;
    }
    return false;
}

bool DesktopHost::Attach(
    D3DVideoDevice& d3d,
    const std::vector<MonitorInfo>& targetMonitors,
    const VirtualDesktopBounds& vbounds)
{
    Detach();
    if (!d3d.IsInitialized() || !d3d.DCompDevice() || targetMonitors.empty()) {
        return false;
    }
    if (!EnsureWindowClass()) {
        return false;
    }

    ShellHandles shell = LocateDesktopHostHandles();
    if (!shell.progman) {
        headlessFallback_ = true;
        attachedToDesktop_ = false;
        LogWarn("Progman desktop window not found; using headless DirectComposition surface");
    } else if (shell.is24H2ChildMode) {
        headlessFallback_ = false;
        attachedToDesktop_ = true;
        LogInfo("Attaching wallpaper via Windows 11 24H2+ Progman child Z-order hierarchy");
    } else if (shell.legacyWorkerW) {
        headlessFallback_ = false;
        attachedToDesktop_ = true;
        LogInfo("Attaching wallpaper via legacy WorkerW hierarchy");
    } else {
        headlessFallback_ = true;
        attachedToDesktop_ = false;
        LogWarn("Desktop host WorkerW unavailable; using unattached DirectComposition fallback");
    }

    for (const auto& mon : targetMonitors) {
        MonitorSurface surf;
        surf.monitor = mon;

        RECT childRect = ToVirtualChildRect(mon, vbounds);
        const DWORD exStyle = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
        const DWORD style = WS_POPUP;

        surf.hwnd = CreateWindowExW(
            exStyle,
            kHostClassName,
            L"VideskSurface",
            style,
            mon.physicalBounds.left,
            mon.physicalBounds.top,
            static_cast<int>(mon.width),
            static_cast<int>(mon.height),
            nullptr,
            nullptr,
            GetModuleHandleW(nullptr),
            nullptr);

        if (!surf.hwnd) {
            LogError("Failed to create wallpaper host window");
            Detach();
            return false;
        }

        SetLayeredWindowAttributes(surf.hwnd, 0, 255, LWA_ALPHA);

        if (shell.is24H2ChildMode && shell.progman) {
            LONG_PTR s = GetWindowLongPtrW(surf.hwnd, GWL_STYLE);
            SetWindowLongPtrW(surf.hwnd, GWL_STYLE, (s & ~WS_POPUP) | WS_CHILD | WS_VISIBLE);
            SetParent(surf.hwnd, shell.progman);
            SetWindowPos(surf.hwnd, shell.shellView,
                         childRect.left, childRect.top,
                         static_cast<int>(mon.width), static_cast<int>(mon.height),
                         SWP_NOACTIVATE | SWP_SHOWWINDOW);
            if (shell.childWorkerW) {
                SetWindowPos(shell.childWorkerW, surf.hwnd, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
        } else if (shell.legacyWorkerW) {
            LONG_PTR s = GetWindowLongPtrW(surf.hwnd, GWL_STYLE);
            SetWindowLongPtrW(surf.hwnd, GWL_STYLE, (s & ~WS_POPUP) | WS_CHILD | WS_VISIBLE);
            SetParent(surf.hwnd, shell.legacyWorkerW);
            SetWindowPos(surf.hwnd, nullptr,
                         childRect.left, childRect.top,
                         static_cast<int>(mon.width), static_cast<int>(mon.height),
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }

        DXGI_SWAP_CHAIN_DESC1 scDesc{};
        scDesc.Width = mon.width;
        scDesc.Height = mon.height;
        scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        scDesc.SampleDesc.Count = 1;
        scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scDesc.BufferCount = 2;
        scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        scDesc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

        HRESULT hr = d3d.DxgiFactory()->CreateSwapChainForComposition(
            d3d.Device(), &scDesc, nullptr, &surf.swapChain);
        if (FAILED(hr) || !surf.swapChain) {
            LogError("CreateSwapChainForComposition failed for monitor");
            DestroyWindow(surf.hwnd);
            Detach();
            return false;
        }

        hr = d3d.DCompDevice()->CreateTargetForHwnd(surf.hwnd, TRUE, &surf.dcompTarget);
        if (FAILED(hr) || !surf.dcompTarget) {
            LogError("CreateTargetForHwnd failed");
            DestroyWindow(surf.hwnd);
            Detach();
            return false;
        }

        hr = d3d.DCompDevice()->CreateVisual(&surf.dcompVisual);
        if (FAILED(hr) || !surf.dcompVisual) {
            LogError("CreateVisual failed");
            DestroyWindow(surf.hwnd);
            Detach();
            return false;
        }

        surf.dcompVisual->SetContent(surf.swapChain.Get());
        surf.dcompTarget->SetRoot(surf.dcompVisual.Get());

        surfaces_.push_back(std::move(surf));
    }

    d3d.DCompDevice()->Commit();
    LogInfo("DesktopHost attached to " + std::to_string(surfaces_.size()) + " monitor(s)");
    return true;
}

void DesktopHost::Detach() {
    const bool wasDesktopAttached = attachedToDesktop_ && !surfaces_.empty();
    for (auto& surf : surfaces_) {
        if (surf.dcompVisual) surf.dcompVisual->SetContent(nullptr);
        if (surf.dcompTarget) surf.dcompTarget->SetRoot(nullptr);
        surf.dcompVisual.Reset();
        surf.dcompTarget.Reset();
        surf.swapChain.Reset();
        if (surf.hwnd) {
            DestroyWindow(surf.hwnd);
            surf.hwnd = nullptr;
        }
    }
    surfaces_.clear();
    attachedToDesktop_ = false;
    headlessFallback_ = false;

    if (wasDesktopAttached) {
        // Trigger clean repaint of Windows desktop background
        HWND progman = FindWindowW(L"Progman", nullptr);
        if (progman) {
            RedrawWindow(progman, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
        }
    }
}

bool DesktopHost::PresentFrame(
    D3DVideoDevice& d3d,
    VideoDecoder& decoder,
    ScalingMode scaling,
    bool forceClear)
{
    if (surfaces_.empty() || !decoder.IsOpen()) return false;

    bool anyOk = true;
    for (auto& surf : surfaces_) {
        ComPtr<ID3D11Texture2D> backBuffer;
        HRESULT hr = surf.swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
        if (FAILED(hr) || !backBuffer) {
            anyOk = false;
            continue;
        }

        if (decoder.TransferFrameToTexture(
                d3d, backBuffer.Get(),
                surf.monitor.width, surf.monitor.height,
                scaling, forceClear)) {
            hr = surf.swapChain->Present(1, 0);
            if (FAILED(hr)) {
                anyOk = false;
            }
        } else {
            anyOk = false;
        }
    }
    return anyOk;
}

} // namespace videsk
