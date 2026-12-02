#include "engine/d3d_device.hpp"
#include "common/logger.hpp"

namespace videsk {

D3DVideoDevice::~D3DVideoDevice() {
    Shutdown();
}

bool D3DVideoDevice::Initialize(bool preferLowPowerGpu, bool enableDxgiManager) {
    Shutdown();

    HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&dxgiFactory_));
    if (FAILED(hr) || !dxgiFactory_) {
        LogError("CreateDXGIFactory2 failed");
        return false;
    }

    ComPtr<IDXGIFactory6> factory6;
    if (preferLowPowerGpu && SUCCEEDED(dxgiFactory_.As(&factory6)) && factory6) {
        for (UINT idx = 0;; ++idx) {
            ComPtr<IDXGIAdapter1> cand;
            if (FAILED(factory6->EnumAdapterByGpuPreference(
                    idx, DXGI_GPU_PREFERENCE_MINIMUM_POWER, IID_PPV_ARGS(&cand)))) {
                break;
            }
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(cand->GetDesc1(&desc))) {
                if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0) {
                    adapter_ = cand;
                    gpuName_ = desc.Description;
                    break;
                }
            }
        }
    }

    if (!adapter_) {
        for (UINT idx = 0;; ++idx) {
            ComPtr<IDXGIAdapter1> cand;
            if (FAILED(dxgiFactory_->EnumAdapters1(idx, &cand))) {
                break;
            }
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(cand->GetDesc1(&desc))) {
                if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0) {
                    adapter_ = cand;
                    gpuName_ = desc.Description;
                    break;
                }
            }
        }
    }

    static const D3D_FEATURE_LEVEL kLevels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0
    };

    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
    hr = D3D11CreateDevice(
        adapter_.Get(),
        adapter_ ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        flags,
        kLevels,
        ARRAYSIZE(kLevels),
        D3D11_SDK_VERSION,
        &device_,
        nullptr,
        &context_);

    if (FAILED(hr)) {
        flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        hr = D3D11CreateDevice(
            adapter_.Get(),
            adapter_ ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            flags,
            kLevels,
            ARRAYSIZE(kLevels),
            D3D11_SDK_VERSION,
            &device_,
            nullptr,
            &context_);
    }

    if (FAILED(hr) || !device_ || !context_) {
        LogError("D3D11CreateDevice failed");
        Shutdown();
        return false;
    }

    if (adapter_) {
        adapter_.As(&adapter3_);
    }
    if (gpuName_.empty()) {
        gpuName_ = L"Hardware GPU";
    }

    ComPtr<ID3D11Multithread> multithread;
    if (SUCCEEDED(device_.As(&multithread)) && multithread) {
        multithread->SetMultithreadProtected(TRUE);
    }

    if (FAILED(device_.As(&dxgiDevice_)) || !dxgiDevice_) {
        LogError("QueryInterface IDXGIDevice failed");
        Shutdown();
        return false;
    }

    if (enableDxgiManager) {
        hr = MFCreateDXGIDeviceManager(&resetToken_, &dxgiManager_);
        if (FAILED(hr) || !dxgiManager_) {
            LogError("MFCreateDXGIDeviceManager failed");
            Shutdown();
            return false;
        }
        hr = dxgiManager_->ResetDevice(device_.Get(), resetToken_);
        if (FAILED(hr)) {
            LogError("IMFDXGIDeviceManager::ResetDevice failed");
            Shutdown();
            return false;
        }
    }

    hr = DCompositionCreateDevice(dxgiDevice_.Get(), IID_PPV_ARGS(&dcompDevice_));
    if (FAILED(hr) || !dcompDevice_) {
        LogWarn("DCompositionCreateDevice failed; DComp unavailable");
    }

    LogInfo("D3DVideoDevice initialized on GPU: " + WideToUtf8(gpuName_));
    return true;
}

void D3DVideoDevice::Trim() {
    if (context_) {
        context_->Flush();
    }
    ComPtr<IDXGIDevice3> dxgi3;
    if (dxgiDevice_ && SUCCEEDED(dxgiDevice_.As(&dxgi3)) && dxgi3) {
        dxgi3->Trim();
    }
}

void D3DVideoDevice::Shutdown() {
    dcompDevice_.Reset();
    dxgiManager_.Reset();
    dxgiDevice_.Reset();
    if (context_) {
        context_->ClearState();
        context_->Flush();
    }
    context_.Reset();
    device_.Reset();
    adapter3_.Reset();
    adapter_.Reset();
    dxgiFactory_.Reset();
    resetToken_ = 0;
    gpuName_.clear();
}

bool D3DVideoDevice::IsDeviceLost() const {
    if (!device_) return true;
    return device_->GetDeviceRemovedReason() != S_OK;
}

uint64_t D3DVideoDevice::QueryLocalVramUsageKb() const {
    if (!adapter3_) return 0;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (SUCCEEDED(adapter3_->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
        return info.CurrentUsage / 1024ull;
    }
    return 0;
}

} // namespace videsk
