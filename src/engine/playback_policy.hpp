#pragma once
#include "common/config.hpp"
#include <cstdint>
#include <string>

namespace videsk {

enum PauseReason : uint32_t {
    PauseNone           = 0,
    PauseManual         = 1u << 0,
    PauseFullscreenApp  = 1u << 1,
    PauseDisplayOff     = 1u << 2,
    PauseSystemSuspend  = 1u << 3,
    PauseSessionLocked  = 1u << 4,
    PauseUserInactive   = 1u << 5,
    PauseBatterySaver   = 1u << 6,
    PauseMaximizedApp   = 1u << 7
};

struct SystemStateSnapshot {
    bool fullscreenActive = false;
    bool maximizedActive = false;
    bool displayOff = false;
    bool systemSuspended = false;
    bool sessionLocked = false;
    uint32_t idleSeconds = 0;
    bool onBattery = false;
    bool osEnergySaver = false;
};

struct PlaybackDecision {
    bool shouldPlay = false;
    uint32_t activeReasons = PauseNone;
    double targetMaxFps = 0.0; // 0.0 = native video cadence
    std::string reasonSummary = "Idle";
};

PlaybackDecision EvaluatePlaybackPolicy(
    const AppConfig& cfg,
    bool hasVideo,
    bool manualPaused,
    const SystemStateSnapshot& snap);

std::string FormatPauseReasonSummary(uint32_t reasonsMask, bool hasVideo, bool shouldPlay);

} // namespace videsk
