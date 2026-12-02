#pragma once
#include "common/scaling.hpp"
#include "common/win_headers.hpp"
#include "engine/d3d_device.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>

namespace videsk {

struct VideoMetadata {
    uint32_t width = 0;
    uint32_t height = 0;
    double fps = 0.0;
    double durationSec = 0.0;
    std::string codecName;
    uint64_t fileSizeBytes = 0;
    bool valid = false;
};

VideoMetadata ProbeVideoMetadata(const std::wstring& filePath);
std::wstring FilePathToFileUri(const std::wstring& filePath);

class VideoDecoder {
public:
    VideoDecoder() = default;
    ~VideoDecoder();

    VideoDecoder(const VideoDecoder&) = delete;
    VideoDecoder& operator=(const VideoDecoder&) = delete;

    bool Open(
        D3DVideoDevice& d3d,
        const std::wstring& filePath,
        bool hardwareAcceleration,
        bool audioEnabled,
        std::string& outError);

    void Close();

    void Play();
    void Pause();
    void SetAudioEnabled(bool enabled);

    bool IsOpen() const { return mediaEngine_ != nullptr; }
    bool HasNewFrame(int64_t& outPts);
    bool TransferFrameToTexture(
        D3DVideoDevice& d3d,
        ID3D11Texture2D* targetTex,
        uint32_t targetW,
        uint32_t targetH,
        ScalingMode scaling,
        bool forceClear = false);

    const VideoMetadata& Metadata() const { return meta_; }
    bool IsHardwareAccelerated() const { return hardwareAccel_; }
    bool HasError() const { return errorFlag_.load(); }

private:
    class NotifyCallback;

    void OnMediaEngineEvent(DWORD event, DWORD_PTR param1, DWORD param2);

    ComPtr<IMFMediaEngine> mediaEngine_;
    NotifyCallback* callback_ = nullptr;
    VideoMetadata meta_{};
    bool hardwareAccel_ = false;
    int64_t lastPts_ = -1;

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    bool metadataReady_ = false;
    bool canPlay_ = false;
    std::atomic<bool> errorFlag_{false};
    int errorCode_ = 0;
};

} // namespace videsk
