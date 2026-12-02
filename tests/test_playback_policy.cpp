#include "test_framework.hpp"
#include "engine/playback_policy.hpp"

using namespace videsk;

TEST_CASE(Policy_NoVideoAlwaysIdle) {
    AppConfig cfg;
    SystemStateSnapshot snap;
    auto d = EvaluatePlaybackPolicy(cfg, false, false, snap);
    ASSERT_FALSE(d.shouldPlay);
    ASSERT_EQ(d.activeReasons, PauseNone);
    ASSERT_EQ(d.reasonSummary, std::string("Idle"));
}

TEST_CASE(Policy_ManualPauseOverridesDesktopResume) {
    AppConfig cfg;
    SystemStateSnapshot snap;
    auto d = EvaluatePlaybackPolicy(cfg, true, true, snap);
    ASSERT_FALSE(d.shouldPlay);
    ASSERT_TRUE((d.activeReasons & PauseManual) != 0);
}

TEST_CASE(Policy_FullscreenPausesAndResumes) {
    AppConfig cfg;
    cfg.pauseOnFullscreen = true;
    SystemStateSnapshot snap;
    snap.fullscreenActive = true;
    auto d1 = EvaluatePlaybackPolicy(cfg, true, false, snap);
    ASSERT_FALSE(d1.shouldPlay);
    ASSERT_TRUE((d1.activeReasons & PauseFullscreenApp) != 0);

    snap.fullscreenActive = false;
    auto d2 = EvaluatePlaybackPolicy(cfg, true, false, snap);
    ASSERT_TRUE(d2.shouldPlay);
    ASSERT_EQ(d2.activeReasons, PauseNone);
}

TEST_CASE(Policy_DisplayOffSuspendAndLock) {
    AppConfig cfg;
    cfg.pauseOnDisplayOff = true;
    SystemStateSnapshot snap;

    snap.displayOff = true;
    ASSERT_FALSE(EvaluatePlaybackPolicy(cfg, true, false, snap).shouldPlay);

    snap.displayOff = false;
    snap.systemSuspended = true;
    ASSERT_FALSE(EvaluatePlaybackPolicy(cfg, true, false, snap).shouldPlay);

    snap.systemSuspended = false;
    snap.sessionLocked = true;
    ASSERT_FALSE(EvaluatePlaybackPolicy(cfg, true, false, snap).shouldPlay);

    snap.sessionLocked = false;
    ASSERT_TRUE(EvaluatePlaybackPolicy(cfg, true, false, snap).shouldPlay);
}

TEST_CASE(Policy_InactivityTimeoutThreshold) {
    AppConfig cfg;
    cfg.pauseOnInactivity = true;
    cfg.inactivityTimeoutSec = 120;
    SystemStateSnapshot snap;

    snap.idleSeconds = 119;
    ASSERT_TRUE(EvaluatePlaybackPolicy(cfg, true, false, snap).shouldPlay);

    snap.idleSeconds = 120;
    auto d = EvaluatePlaybackPolicy(cfg, true, false, snap);
    ASSERT_FALSE(d.shouldPlay);
    ASSERT_TRUE((d.activeReasons & PauseUserInactive) != 0);

    snap.idleSeconds = 0;
    ASSERT_TRUE(EvaluatePlaybackPolicy(cfg, true, false, snap).shouldPlay);
}

TEST_CASE(Policy_BatteryModes) {
    AppConfig cfg;
    SystemStateSnapshot snap;
    snap.onBattery = true;

    cfg.batteryMode = BatteryMode::Optimize;
    auto dOpt = EvaluatePlaybackPolicy(cfg, true, false, snap);
    ASSERT_TRUE(dOpt.shouldPlay);
    ASSERT_NEAR(dOpt.targetMaxFps, 30.0, 1e-5);

    snap.osEnergySaver = true;
    auto dSaver = EvaluatePlaybackPolicy(cfg, true, false, snap);
    ASSERT_FALSE(dSaver.shouldPlay);
    ASSERT_TRUE((dSaver.activeReasons & PauseBatterySaver) != 0);

    snap.osEnergySaver = false;
    cfg.batteryMode = BatteryMode::PauseOnBattery;
    auto dPause = EvaluatePlaybackPolicy(cfg, true, false, snap);
    ASSERT_FALSE(dPause.shouldPlay);

    cfg.batteryMode = BatteryMode::Normal;
    auto dNorm = EvaluatePlaybackPolicy(cfg, true, false, snap);
    ASSERT_TRUE(dNorm.shouldPlay);
    ASSERT_NEAR(dNorm.targetMaxFps, 0.0, 1e-5);
}
