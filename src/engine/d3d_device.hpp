#pragma once
#include "common/win_headers.hpp"
#include <cstdint>
#include <string>

namespace videsk {

class D3DVideoDevice {
public:
    D3DVideoDevice() = default;
    ~D3DVideoDevice();

    D3DVideoDevice(const D3DVideoDevice&) = delete;
    D3DVideoDevice& operator=(const D3DVideoDevice&) = delete;

    bool Initialize(bool preferLowPowerGpu, bool enableDxgiManager);
    void Trim();
    void Shutdown();

    bool IsInitialized() const { return device_ != nullptr; }
    bool IsDeviceLost() const;

    ID3D11Device* Device() const { return device_.Get(); }
    ID3D11DeviceContext* Context() const { return context_.Get(); }
    IDXGIFactory2* DxgiFactory() const { return dxgiFactory_.Get(); }
    IDXGIDevice* DxgiDevice() const { return dxgiDevice_.Get(); }
    IMFDXGIDeviceManager* DxgiManager() const { return dxgiManager_.Get(); }
    IDCompositionDevice* DCompDevice() const { return dcompDevice_.Get(); }

    const std::wstring& GpuName() const { return gpuName_; }
    uint64_t QueryLocalVramUsageKb() const;

private:
    ComPtr<IDXGIFactory2> dxgiFactory_;
    ComPtr<IDXGIAdapter1> adapter_;
    ComPtr<IDXGIAdapter3> adapter3_;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<IDXGIDevice> dxgiDevice_;
    ComPtr<IMFDXGIDeviceManager> dxgiManager_;
    ComPtr<IDCompositionDevice> dcompDevice_;
    UINT resetToken_ = 0;
    std::wstring gpuName_;
};

} // namespace videsk
