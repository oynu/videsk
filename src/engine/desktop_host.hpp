#pragma once
#include "common/monitors.hpp"
#include "common/scaling.hpp"
#include "common/win_headers.hpp"
#include "engine/d3d_device.hpp"
#include "engine/video_decoder.hpp"

#include <vector>

namespace videsk {

class DesktopHost {
public:
    DesktopHost() = default;
    ~DesktopHost();

    DesktopHost(const DesktopHost&) = delete;
    DesktopHost& operator=(const DesktopHost&) = delete;

    bool Attach(
        D3DVideoDevice& d3d,
        const std::vector<MonitorInfo>& targetMonitors,
        const VirtualDesktopBounds& vbounds);

    void Detach();

    bool IsAttached() const { return !surfaces_.empty(); }
    bool IsHeadlessFallback() const { return headlessFallback_; }
    uint32_t SurfaceCount() const { return static_cast<uint32_t>(surfaces_.size()); }

    bool PresentFrame(D3DVideoDevice& d3d, VideoDecoder& decoder, ScalingMode scaling, bool forceClear);

private:
    struct MonitorSurface {
        MonitorInfo monitor;
        HWND hwnd = nullptr;
        ComPtr<IDXGISwapChain1> swapChain;
        ComPtr<IDCompositionTarget> dcompTarget;
        ComPtr<IDCompositionVisual> dcompVisual;
    };

    static LRESULT CALLBACK HostWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    bool EnsureWindowClass();

    std::vector<MonitorSurface> surfaces_;
    bool classRegistered_ = false;
    bool attachedToDesktop_ = false;
    bool headlessFallback_ = false;
};

} // namespace videsk
