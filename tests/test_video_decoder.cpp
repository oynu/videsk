#include "test_framework.hpp"
#include "common/logger.hpp"
#include "engine/d3d_device.hpp"
#include "engine/video_decoder.hpp"

#include <string>
#include <vector>

using namespace videsk;

namespace {

std::wstring TestMediaDir() {
    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring dir(exePath);
    size_t pos = dir.find_last_of(L"\\/");
    if (pos != std::wstring::npos) dir.resize(pos);
    return dir + L"\\test_media";
}

bool VerifyTextureHasNonBlackPixels(D3DVideoDevice& d3d, ID3D11Texture2D* tex, uint32_t w, uint32_t h) {
    D3D11_TEXTURE2D_DESC desc{};
    tex->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;

    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(d3d.Device()->CreateTexture2D(&desc, nullptr, &staging)) || !staging) {
        return false;
    }
    d3d.Context()->CopyResource(staging.Get(), tex);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(d3d.Context()->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
        return false;
    }

    bool nonBlack = false;
    const uint8_t* base = static_cast<const uint8_t*>(mapped.pData);
    for (uint32_t y = h / 4; y < (h * 3) / 4 && !nonBlack; y += 16) {
        const uint8_t* row = base + y * mapped.RowPitch;
        for (uint32_t x = w / 4; x < (w * 3) / 4; x += 16) {
            const uint8_t* px = row + x * 4;
            if (px[0] > 10 || px[1] > 10 || px[2] > 10) {
                nonBlack = true;
                break;
            }
        }
    }
    d3d.Context()->Unmap(staging.Get(), 0);
    return nonBlack;
}

ComPtr<ID3D11Texture2D> CreateRenderTargetTex(D3DVideoDevice& d3d, uint32_t w, uint32_t h) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = w;
    desc.Height = h;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> tex;
    d3d.Device()->CreateTexture2D(&desc, nullptr, &tex);
    return tex;
}

void RunFormatDecodeCheck(
    D3DVideoDevice& d3d,
    const std::wstring& filename,
    uint32_t expectedW,
    uint32_t expectedH)
{
    std::wstring path = TestMediaDir() + L"\\" + filename;
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        // Skip only if test media wasn't generated (test runner generates them beforehand)
        std::string msg = "Missing test media file: " + WideToUtf8(path);
        ::videsk::test::Fail(__FILE__, __LINE__, msg);
    }

    VideoDecoder dec;
    std::string err;
    ASSERT_TRUE(dec.Open(d3d, path, true, false, err));
    ASSERT_TRUE(dec.IsHardwareAccelerated());
    ASSERT_EQ(dec.Metadata().width, expectedW);
    ASSERT_EQ(dec.Metadata().height, expectedH);

    auto tex = CreateRenderTargetTex(d3d, 1280, 720);
    ASSERT_TRUE(tex != nullptr);

    dec.Play();
    bool gotFrame = false;
    ULONGLONG deadline = GetTickCount64() + 3000;
    while (GetTickCount64() < deadline) {
        int64_t pts = -1;
        if (dec.HasNewFrame(pts)) {
            if (dec.TransferFrameToTexture(d3d, tex.Get(), 1280, 720, ScalingMode::Fill)) {
                gotFrame = true;
                break;
            }
        }
        Sleep(10);
    }
    ASSERT_TRUE(gotFrame);
    ASSERT_TRUE(VerifyTextureHasNonBlackPixels(d3d, tex.Get(), 1280, 720));
    dec.Close();
}

} // namespace

TEST_CASE(D3DDevice_PrefersLowPowerIntegratedGpu) {
    D3DVideoDevice d3d;
    ASSERT_TRUE(d3d.Initialize(true, true));
    ASSERT_TRUE(d3d.DxgiManager() != nullptr);
    std::string gpuUtf8 = WideToUtf8(d3d.GpuName());
    // On hybrid Intel + NVIDIA laptop, minimum-power preference must NOT pick NVIDIA dGPU
    ASSERT_TRUE(gpuUtf8.find("NVIDIA") == std::string::npos);
    d3d.Shutdown();
}

TEST_CASE(VideoDecoder_DecodesAllFormatsAndResolutions) {
    D3DVideoDevice d3d;
    ASSERT_TRUE(d3d.Initialize(true, true));

    RunFormatDecodeCheck(d3d, L"test_1080p_60_h264.mp4", 1920, 1080);
    RunFormatDecodeCheck(d3d, L"test_4k_30_h264.mp4", 3840, 2160);
    RunFormatDecodeCheck(d3d, L"test_1080p_30_vp9.webm", 1920, 1080);
    RunFormatDecodeCheck(d3d, L"test_1080p_30_h264.mkv", 1920, 1080);
    RunFormatDecodeCheck(d3d, L"test_portrait_9x16.mp4", 1080, 1920);
    RunFormatDecodeCheck(d3d, L"test_ultrawide_21x9.mp4", 2560, 1080);

    d3d.Shutdown();
}

TEST_CASE(VideoDecoder_PauseStopsNewFramesAndReleasesResources) {
    D3DVideoDevice d3d;
    ASSERT_TRUE(d3d.Initialize(true, true));
    std::wstring path = TestMediaDir() + L"\\test_1080p_60_h264.mp4";
    auto tex = CreateRenderTargetTex(d3d, 1920, 1080);

    VideoDecoder dec;
    std::string err;
    ASSERT_TRUE(dec.Open(d3d, path, true, false, err));
    dec.Play();

    bool firstFrame = false;
    ULONGLONG deadline = GetTickCount64() + 3000;
    while (GetTickCount64() < deadline) {
        int64_t pts = -1;
        if (dec.HasNewFrame(pts)) {
            dec.TransferFrameToTexture(d3d, tex.Get(), 1920, 1080, ScalingMode::Fill);
            firstFrame = true;
            break;
        }
        Sleep(10);
    }
    ASSERT_TRUE(firstFrame);

    dec.Pause();
    Sleep(100);
    int64_t ptsDummy = -1;
    // Drain any single buffered tick right at pause boundary
    if (dec.HasNewFrame(ptsDummy)) {
        dec.TransferFrameToTexture(d3d, tex.Get(), 1920, 1080, ScalingMode::Fill);
    }

    int extraFramesWhilePaused = 0;
    for (int i = 0; i < 20; ++i) {
        Sleep(20);
        if (dec.HasNewFrame(ptsDummy)) {
            ++extraFramesWhilePaused;
        }
    }
    ASSERT_EQ(extraFramesWhilePaused, 0);

    // Resume and verify new frames arrive again
    dec.Play();
    bool resumedFrame = false;
    deadline = GetTickCount64() + 2000;
    while (GetTickCount64() < deadline) {
        int64_t pts = -1;
        if (dec.HasNewFrame(pts)) {
            resumedFrame = true;
            break;
        }
        Sleep(10);
    }
    ASSERT_TRUE(resumedFrame);
    dec.Close();

    // Open/close cycle leak check
    PROCESS_MEMORY_COUNTERS_EX pmcStart{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmcStart), sizeof(pmcStart));
    for (int i = 0; i < 5; ++i) {
        VideoDecoder cycle;
        ASSERT_TRUE(cycle.Open(d3d, path, true, false, err));
        cycle.Play();
        Sleep(80);
        cycle.Close();
    }
    PROCESS_MEMORY_COUNTERS_EX pmcEnd{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmcEnd), sizeof(pmcEnd));
    // Must not balloon by tens of MB across 5 open/close cycles
    const int64_t deltaMb = (static_cast<int64_t>(pmcEnd.PrivateUsage) - static_cast<int64_t>(pmcStart.PrivateUsage)) / (1024 * 1024);
    ASSERT_TRUE(deltaMb < 25);

    d3d.Shutdown();
}
