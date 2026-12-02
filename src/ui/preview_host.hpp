#pragma once
#include "common/scaling.hpp"
#include "common/win_headers.hpp"
#include "engine/d3d_device.hpp"
#include "engine/video_decoder.hpp"
#include "ui/glass_renderer.hpp"

#include <string>

namespace videsk::ui {

class PreviewHost {
public:
    PreviewHost() = default;
    ~PreviewHost();

    PreviewHost(const PreviewHost&) = delete;
    PreviewHost& operator=(const PreviewHost&) = delete;

    bool Initialize(D3DVideoDevice& d3d, GlassRenderer& renderer, uint32_t physW, uint32_t physH);
    void Shutdown();

    bool LoadVideo(const std::wstring& path, bool hardwareAccel, std::string& outError);
    void ClearVideo();

    void SetActive(bool active);
    void SetScaling(ScalingMode mode);
    void Resize(uint32_t physW, uint32_t physH);

    // Called from UI timer (~30-60Hz when active); presents only if a new frame is ready.
    void Tick();

    bool HasVideo() const { return decoder_.IsOpen(); }
    const VideoMetadata& Metadata() const { return decoder_.Metadata(); }
    const std::wstring& VideoPath() const { return currentPath_; }

private:
    bool CreateSwapChain(uint32_t physW, uint32_t physH);

    D3DVideoDevice* d3d_ = nullptr;
    GlassRenderer* renderer_ = nullptr;
    ComPtr<IDXGISwapChain1> swapChain_;
    VideoDecoder decoder_;
    std::wstring currentPath_;
    ScalingMode scaling_ = ScalingMode::Fill;
    uint32_t width_ = 640;
    uint32_t height_ = 360;
    bool active_ = false;
    bool playing_ = false;
    bool forceClear_ = true;
};

} // namespace videsk::ui
