#include "engine/video_decoder.hpp"
#include "common/logger.hpp"

#include <atomic>
#include <propvarutil.h>

namespace videsk {

namespace {

std::string CodecNameFromSubtype(const GUID& sub) {
    if (IsEqualGUID(sub, MFVideoFormat_H264) || IsEqualGUID(sub, MFVideoFormat_H264_ES)) return "H.264";
    if (IsEqualGUID(sub, MFVideoFormat_HEVC) || IsEqualGUID(sub, MFVideoFormat_HEVC_ES)) return "HEVC";
    if (IsEqualGUID(sub, MFVideoFormat_VP90)) return "VP9";
    if (IsEqualGUID(sub, MFVideoFormat_VP80)) return "VP8";
    if (IsEqualGUID(sub, MFVideoFormat_AV1)) return "AV1";
    if (IsEqualGUID(sub, MFVideoFormat_MPEG2)) return "MPEG-2";
    if (IsEqualGUID(sub, MFVideoFormat_WMV3)) return "WMV3";
    if (IsEqualGUID(sub, MFVideoFormat_WVC1)) return "VC-1";
    return "Video";
}

} // namespace

std::wstring FilePathToFileUri(const std::wstring& filePath) {
    if (filePath.empty()) return {};
    if (filePath.rfind(L"file://", 0) == 0) return filePath;

    wchar_t uri[2048]{};
    DWORD len = ARRAYSIZE(uri);
    if (SUCCEEDED(UrlCreateFromPathW(filePath.c_str(), uri, &len, 0))) {
        return std::wstring(uri);
    }
    return filePath;
}

VideoMetadata ProbeVideoMetadata(const std::wstring& filePath) {
    VideoMetadata meta{};
    if (filePath.empty()) return meta;

    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(filePath.c_str(), GetFileExInfoStandard, &fad)) {
        return meta;
    }
    meta.fileSizeBytes = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;

    std::wstring uri = FilePathToFileUri(filePath);
    ComPtr<IMFAttributes> probeAttrs;
    if (SUCCEEDED(MFCreateAttributes(&probeAttrs, 2)) && probeAttrs) {
        probeAttrs->SetUINT32(MF_SOURCE_READER_DISABLE_DXVA, TRUE);
        probeAttrs->SetUINT32(MF_READWRITE_DISABLE_CONVERTERS, TRUE);
    }

    ComPtr<IMFSourceReader> reader;
    HRESULT hr = MFCreateSourceReaderFromURL(uri.c_str(), probeAttrs.Get(), &reader);
    if (FAILED(hr) || !reader) {
        hr = MFCreateSourceReaderFromURL(filePath.c_str(), probeAttrs.Get(), &reader);
        if (FAILED(hr) || !reader) {
            return meta;
        }
    }

    ComPtr<IMFMediaType> nativeType;
    if (SUCCEEDED(reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &nativeType)) && nativeType) {
        UINT32 w = 0, h = 0;
        if (SUCCEEDED(MFGetAttributeSize(nativeType.Get(), MF_MT_FRAME_SIZE, &w, &h))) {
            meta.width = w;
            meta.height = h;
        }
        UINT32 num = 0, den = 0;
        if (SUCCEEDED(MFGetAttributeRatio(nativeType.Get(), MF_MT_FRAME_RATE, &num, &den)) && den > 0) {
            meta.fps = static_cast<double>(num) / static_cast<double>(den);
        }
        GUID subtype{};
        if (SUCCEEDED(nativeType->GetGUID(MF_MT_SUBTYPE, &subtype))) {
            meta.codecName = CodecNameFromSubtype(subtype);
        }
    }

    PROPVARIANT var{};
    PropVariantInit(&var);
    if (SUCCEEDED(reader->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &var))) {
        if (var.vt == VT_UI8) {
            meta.durationSec = static_cast<double>(var.uhVal.QuadPart) / 10000000.0;
        } else if (var.vt == VT_I8) {
            meta.durationSec = static_cast<double>(var.hVal.QuadPart) / 10000000.0;
        }
    }
    PropVariantClear(&var);

    meta.valid = (meta.width > 0 && meta.height > 0);
    return meta;
}

class VideoDecoder::NotifyCallback final : public IMFMediaEngineNotify {
public:
    explicit NotifyCallback(VideoDecoder* owner) : owner_(owner) {}

    void Detach() {
        std::lock_guard<std::mutex> lock(ownerMutex_);
        owner_ = nullptr;
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMFMediaEngineNotify)) {
            *ppv = static_cast<IMFMediaEngineNotify*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    STDMETHODIMP_(ULONG) AddRef() override {
        return static_cast<ULONG>(refCount_.fetch_add(1, std::memory_order_relaxed) + 1);
    }

    STDMETHODIMP_(ULONG) Release() override {
        ULONG c = static_cast<ULONG>(refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1);
        if (c == 0) delete this;
        return c;
    }

    STDMETHODIMP EventNotify(DWORD event, DWORD_PTR param1, DWORD param2) override {
        std::lock_guard<std::mutex> lock(ownerMutex_);
        if (owner_) {
            owner_->OnMediaEngineEvent(event, param1, param2);
        }
        return S_OK;
    }

private:
    ~NotifyCallback() = default;
    std::atomic<LONG> refCount_{1};
    std::mutex ownerMutex_;
    VideoDecoder* owner_ = nullptr;
};

VideoDecoder::~VideoDecoder() {
    Close();
}

void VideoDecoder::OnMediaEngineEvent(DWORD event, DWORD_PTR param1, DWORD param2) {
    if (event == MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            metadataReady_ = true;
        }
        cv_.notify_all();
    } else if (event == MF_MEDIA_ENGINE_EVENT_CANPLAY || event == MF_MEDIA_ENGINE_EVENT_CANPLAYTHROUGH) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            metadataReady_ = true;
            canPlay_ = true;
        }
        cv_.notify_all();
    } else if (event == MF_MEDIA_ENGINE_EVENT_ERROR) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            errorCode_ = static_cast<int>(param1);
            errorFlag_ = true;
        }
        cv_.notify_all();
    }
}

bool VideoDecoder::Open(
    D3DVideoDevice& d3d,
    const std::wstring& filePath,
    bool hardwareAcceleration,
    bool audioEnabled,
    std::string& outError)
{
    Close();
    outError.clear();

    if (filePath.empty() || GetFileAttributesW(filePath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        outError = "Video file not found";
        return false;
    }
    if (!d3d.IsInitialized()) {
        outError = "D3D11 device not initialized";
        return false;
    }

    meta_ = ProbeVideoMetadata(filePath);

    ComPtr<IMFMediaEngineClassFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&factory));
    if (FAILED(hr) || !factory) {
        outError = "Failed to create MFMediaEngineClassFactory";
        return false;
    }

    ComPtr<IMFAttributes> attrs;
    hr = MFCreateAttributes(&attrs, 4);
    if (FAILED(hr) || !attrs) {
        outError = "Failed to create MF attributes";
        return false;
    }

    callback_ = new NotifyCallback(this);
    attrs->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, callback_);
    attrs->SetUINT32(MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, DXGI_FORMAT_B8G8R8A8_UNORM);

    hardwareAccel_ = false;
    if (hardwareAcceleration && d3d.DxgiManager()) {
        if (SUCCEEDED(attrs->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, d3d.DxgiManager()))) {
            hardwareAccel_ = true;
        }
    }

    const DWORD createFlags = hardwareAccel_ ? 0 : MF_MEDIA_ENGINE_WAITFORSTABLE_STATE;
    hr = factory->CreateInstance(createFlags, attrs.Get(), &mediaEngine_);
    if (FAILED(hr) || !mediaEngine_) {
        Close();
        outError = "Failed to create IMFMediaEngine instance";
        return false;
    }

    mediaEngine_->SetLoop(TRUE);
    mediaEngine_->SetAutoPlay(FALSE);
    mediaEngine_->SetMuted(audioEnabled ? FALSE : TRUE);
    mediaEngine_->SetVolume(audioEnabled ? 1.0 : 0.0);
    mediaEngine_->SetPreload(MF_MEDIA_ENGINE_PRELOAD_METADATA);

    std::wstring uri = FilePathToFileUri(filePath);
    BSTR bstr = SysAllocString(uri.c_str());
    hr = mediaEngine_->SetSource(bstr);
    SysFreeString(bstr);
    if (FAILED(hr)) {
        Close();
        outError = "IMFMediaEngine::SetSource failed";
        return false;
    }

    {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait_for(lock, std::chrono::milliseconds(6000), [&] {
            return metadataReady_ || errorFlag_.load();
        });
    }

    if (errorFlag_.load()) {
        int code = errorCode_;
        Close();
        outError = "Media Foundation decode error (code " + std::to_string(code) + ")";
        return false;
    }
    if (!metadataReady_) {
        Close();
        outError = "Timed out loading video metadata";
        return false;
    }

    DWORD nw = 0, nh = 0;
    if (SUCCEEDED(mediaEngine_->GetNativeVideoSize(&nw, &nh)) && nw > 0 && nh > 0) {
        meta_.width = nw;
        meta_.height = nh;
        meta_.valid = true;
    }
    if (meta_.durationSec <= 0.0) {
        double dur = mediaEngine_->GetDuration();
        if (dur > 0.0 && std::isfinite(dur)) {
            meta_.durationSec = dur;
        }
    }
    if (!meta_.valid) {
        Close();
        outError = "File has no valid video stream";
        return false;
    }

    lastPts_ = -1;
    LogInfo("Opened video: " + WideToUtf8(filePath) + " (" +
            std::to_string(meta_.width) + "x" + std::to_string(meta_.height) +
            ", codec=" + meta_.codecName +
            ", hw=" + std::string(hardwareAccel_ ? "true" : "false") + ")");
    return true;
}

void VideoDecoder::Close() {
    if (callback_) {
        callback_->Detach();
        callback_->Release();
        callback_ = nullptr;
    }
    if (mediaEngine_) {
        mediaEngine_->Pause();
        mediaEngine_->Shutdown();
        mediaEngine_.Reset();
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        metadataReady_ = false;
        canPlay_ = false;
        errorCode_ = 0;
    }
    errorFlag_ = false;
    lastPts_ = -1;
    hardwareAccel_ = false;
    meta_ = {};
}

void VideoDecoder::Play() {
    if (mediaEngine_) {
        mediaEngine_->Play();
    }
}

void VideoDecoder::Pause() {
    if (mediaEngine_) {
        mediaEngine_->Pause();
    }
}

void VideoDecoder::SetAudioEnabled(bool enabled) {
    if (mediaEngine_) {
        mediaEngine_->SetMuted(enabled ? FALSE : TRUE);
        mediaEngine_->SetVolume(enabled ? 1.0 : 0.0);
    }
}

bool VideoDecoder::HasNewFrame(int64_t& outPts) {
    if (!mediaEngine_) return false;
    LONGLONG pts = 0;
    HRESULT hr = mediaEngine_->OnVideoStreamTick(&pts);
    if (hr == S_OK && pts != lastPts_) {
        outPts = pts;
        return true;
    }
    return false;
}

bool VideoDecoder::TransferFrameToTexture(
    D3DVideoDevice& d3d,
    ID3D11Texture2D* targetTex,
    uint32_t targetW,
    uint32_t targetH,
    ScalingMode scaling,
    bool forceClear)
{
    if (!mediaEngine_ || !targetTex || !d3d.Device() || !d3d.Context()) {
        return false;
    }

    ScalingResult sr = ComputeScaling(meta_.width, meta_.height, targetW, targetH, scaling);
    if (sr.needsClear || forceClear) {
        ComPtr<ID3D11RenderTargetView> rtv;
        if (SUCCEEDED(d3d.Device()->CreateRenderTargetView(targetTex, nullptr, &rtv)) && rtv) {
            const float clearColor[4] = {0.0f, 0.0f, 0.0f, 1.0f};
            d3d.Context()->ClearRenderTargetView(rtv.Get(), clearColor);
        }
    }

    MFARGB border{0, 0, 0, 255};
    HRESULT hr = mediaEngine_->TransferVideoFrame(targetTex, &sr.srcNorm, &sr.dstRect, &border);
    if (SUCCEEDED(hr)) {
        LONGLONG pts = 0;
        if (mediaEngine_->OnVideoStreamTick(&pts) == S_OK) {
            lastPts_ = pts;
        }
        return true;
    }
    return false;
}

} // namespace videsk
