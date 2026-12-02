#include "ui/preview_host.hpp"

#include <algorithm>

namespace videsk::ui {

PreviewHost::~PreviewHost() {
    Shutdown();
}

bool PreviewHost::Initialize(D3DVideoDevice& d3d, GlassRenderer& renderer, uint32_t physW, uint32_t physH) {
    Shutdown();
    d3d_ = &d3d;
    renderer_ = &renderer;
    width_ = std::max<uint32_t>(16, physW);
    height_ = std::max<uint32_t>(16, physH);
    return CreateSwapChain(width_, height_);
}

void PreviewHost::Shutdown() {
    ClearVideo();
    if (renderer_ && renderer_->PreviewVisual()) {
        renderer_->PreviewVisual()->SetContent(nullptr);
    }
    swapChain_.Reset();
    renderer_ = nullptr;
    d3d_ = nullptr;
}

bool PreviewHost::CreateSwapChain(uint32_t physW, uint32_t physH) {
    if (!d3d_ || !d3d_->DxgiFactory() || !renderer_ || !renderer_->PreviewVisual()) return false;

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = physW;
    desc.Height = physH;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

    if (FAILED(d3d_->DxgiFactory()->CreateSwapChainForComposition(
            d3d_->Device(), &desc, nullptr, &swapChain_)) || !swapChain_) {
        return false;
    }

    renderer_->PreviewVisual()->SetContent(swapChain_.Get());
    if (renderer_->DCompDevice()) {
        renderer_->DCompDevice()->Commit();
    }
    forceClear_ = true;
    return true;
}

bool PreviewHost::LoadVideo(const std::wstring& path, bool hardwareAccel, std::string& outError) {
    if (!d3d_) return false;
    decoder_.Close();
    playing_ = false;
    currentPath_.clear();

    if (path.empty()) return false;
    if (!decoder_.Open(*d3d_, path, hardwareAccel, false, outError)) {
        return false;
    }
    currentPath_ = path;
    forceClear_ = true;
    if (active_) {
        decoder_.Play();
        playing_ = true;
    }
    return true;
}

void PreviewHost::ClearVideo() {
    decoder_.Close();
    currentPath_.clear();
    playing_ = false;
}

void PreviewHost::SetActive(bool active) {
    active_ = active;
    if (!decoder_.IsOpen()) return;
    if (active_ && !playing_) {
        decoder_.Play();
        playing_ = true;
        forceClear_ = true;
    } else if (!active_ && playing_) {
        decoder_.Pause();
        playing_ = false;
    }
}

void PreviewHost::SetScaling(ScalingMode mode) {
    if (scaling_ != mode) {
        scaling_ = mode;
        forceClear_ = true;
    }
}

void PreviewHost::Resize(uint32_t physW, uint32_t physH) {
    uint32_t nw = std::max<uint32_t>(16, physW);
    uint32_t nh = std::max<uint32_t>(16, physH);
    if (nw == width_ && nh == height_) return;
    width_ = nw;
    height_ = nh;
    if (swapChain_) {
        if (FAILED(swapChain_->ResizeBuffers(2, width_, height_, DXGI_FORMAT_B8G8R8A8_UNORM, 0))) {
            swapChain_.Reset();
            CreateSwapChain(width_, height_);
        }
        forceClear_ = true;
    }
}

void PreviewHost::Tick() {
    if (!active_ || !decoder_.IsOpen() || !swapChain_ || !d3d_) return;
    int64_t pts = -1;
    bool newFrame = decoder_.HasNewFrame(pts);
    if (!newFrame && !forceClear_) return;

    ComPtr<ID3D11Texture2D> backBuffer;
    if (SUCCEEDED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuffer))) && backBuffer) {
        if (decoder_.TransferFrameToTexture(*d3d_, backBuffer.Get(), width_, height_, scaling_, forceClear_)) {
            swapChain_->Present(1, 0);
            forceClear_ = false;
        }
    }
}

} // namespace videsk::ui
