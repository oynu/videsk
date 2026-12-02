#include "engine/playback_policy.hpp"

namespace videsk {

std::string FormatPauseReasonSummary(uint32_t reasonsMask, bool hasVideo, bool shouldPlay) {
    if (!hasVideo) return "Idle";
    if (shouldPlay) return "Playing";
    if (reasonsMask & PauseSystemSuspend) return "Paused · Sleep";
    if (reasonsMask & PauseDisplayOff) return "Paused · Display Off";
    if (reasonsMask & PauseSessionLocked) return "Paused · Locked";
    if (reasonsMask & PauseManual) return "Paused · Manual";
    if (reasonsMask & PauseFullscreenApp) return "Paused · Fullscreen";
    if (reasonsMask & PauseMaximizedApp) return "Paused · Maximized";
    if (reasonsMask & PauseUserInactive) return "Paused · Inactive";
    if (reasonsMask & PauseBatterySaver) return "Paused · Battery";
    return "Paused";
}

PlaybackDecision EvaluatePlaybackPolicy(
    const AppConfig& cfg,
    bool hasVideo,
    bool manualPaused,
    const SystemStateSnapshot& snap)
{
    PlaybackDecision d{};
    if (!hasVideo) {
        d.shouldPlay = false;
        d.activeReasons = PauseNone;
        d.reasonSummary = "Idle";
        return d;
    }

    uint32_t reasons = PauseNone;
    if (manualPaused) {
        reasons |= PauseManual;
    }
    if (cfg.pauseOnFullscreen && snap.fullscreenActive) {
        reasons |= PauseFullscreenApp;
    }
    if (cfg.pauseOnMaximized && snap.maximizedActive) {
        reasons |= PauseMaximizedApp;
    }
    if (cfg.pauseOnDisplayOff) {
        if (snap.displayOff) reasons |= PauseDisplayOff;
        if (snap.systemSuspended) reasons |= PauseSystemSuspend;
        if (snap.sessionLocked) reasons |= PauseSessionLocked;
    }
    if (cfg.pauseOnInactivity && snap.idleSeconds >= cfg.inactivityTimeoutSec) {
        reasons |= PauseUserInactive;
    }

    if (snap.onBattery) {
        if (cfg.batteryMode == BatteryMode::PauseOnBattery) {
            reasons |= PauseBatterySaver;
        } else if (cfg.batteryMode == BatteryMode::Optimize) {
            if (snap.osEnergySaver) {
                reasons |= PauseBatterySaver;
            } else {
                d.targetMaxFps = 30.0;
            }
        }
    }

    d.activeReasons = reasons;
    d.shouldPlay = (reasons == PauseNone);
    d.reasonSummary = FormatPauseReasonSummary(reasons, true, d.shouldPlay);
    return d;
}

} // namespace videsk
