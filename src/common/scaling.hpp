#pragma once
#include "common/win_headers.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace videsk {

enum class ScalingMode {
    Fill = 0,
    Fit = 1,
    Stretch = 2
};

struct ScalingResult {
    MFVideoNormalizedRect srcNorm{0.0f, 0.0f, 1.0f, 1.0f};
    RECT dstRect{0, 0, 0, 0};
    bool needsClear = false;
};

inline ScalingResult ComputeScaling(
    uint32_t videoW, uint32_t videoH,
    uint32_t targetW, uint32_t targetH,
    ScalingMode mode)
{
    ScalingResult out{};
    const uint32_t vw = std::max<uint32_t>(1, videoW);
    const uint32_t vh = std::max<uint32_t>(1, videoH);
    const uint32_t tw = std::max<uint32_t>(1, targetW);
    const uint32_t th = std::max<uint32_t>(1, targetH);

    out.srcNorm = {0.0f, 0.0f, 1.0f, 1.0f};
    out.dstRect = {0, 0, static_cast<LONG>(tw), static_cast<LONG>(th)};
    out.needsClear = false;

    if (mode == ScalingMode::Stretch) {
        return out;
    }

    const double videoAspect = static_cast<double>(vw) / static_cast<double>(vh);
    const double targetAspect = static_cast<double>(tw) / static_cast<double>(th);

    if (std::abs(videoAspect - targetAspect) < 1e-6) {
        return out;
    }

    if (mode == ScalingMode::Fill) {
        if (videoAspect > targetAspect) {
            const float keep = static_cast<float>(targetAspect / videoAspect);
            const float margin = (1.0f - keep) * 0.5f;
            out.srcNorm = {margin, 0.0f, 1.0f - margin, 1.0f};
        } else {
            const float keep = static_cast<float>(videoAspect / targetAspect);
            const float margin = (1.0f - keep) * 0.5f;
            out.srcNorm = {0.0f, margin, 1.0f, 1.0f - margin};
        }
        return out;
    }

    // ScalingMode::Fit
    if (videoAspect > targetAspect) {
        const LONG drawH = std::max<LONG>(1, static_cast<LONG>(std::llround(static_cast<double>(tw) / videoAspect)));
        const LONG top = (static_cast<LONG>(th) - drawH) / 2;
        out.dstRect = {0, top, static_cast<LONG>(tw), top + drawH};
    } else {
        const LONG drawW = std::max<LONG>(1, static_cast<LONG>(std::llround(static_cast<double>(th) * videoAspect)));
        const LONG left = (static_cast<LONG>(tw) - drawW) / 2;
        out.dstRect = {left, 0, left + drawW, static_cast<LONG>(th)};
    }
    out.needsClear = true;
    return out;
}

} // namespace videsk
