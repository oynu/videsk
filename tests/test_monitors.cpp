#include "test_framework.hpp"
#include "common/monitors.hpp"

using namespace videsk;

TEST_CASE(Monitors_VirtualBoundsWithNegativeLeftDisplay) {
    MonitorInfo leftMon;
    leftMon.deviceName = L"\\\\.\\DISPLAY2";
    leftMon.physicalBounds = {-2560, 0, 0, 1440};
    leftMon.width = 2560;
    leftMon.height = 1440;
    leftMon.isPrimary = false;

    MonitorInfo primary;
    primary.deviceName = L"\\\\.\\DISPLAY1";
    primary.physicalBounds = {0, 0, 1920, 1200};
    primary.width = 1920;
    primary.height = 1200;
    primary.isPrimary = true;

    std::vector<MonitorInfo> mons = {primary, leftMon};
    auto vb = ComputeVirtualBounds(mons);
    ASSERT_EQ(vb.left, -2560);
    ASSERT_EQ(vb.top, 0);
    ASSERT_EQ(vb.width, 4480);
    ASSERT_EQ(vb.height, 1440);

    RECT rLeft = ToVirtualChildRect(leftMon, vb);
    ASSERT_EQ(rLeft.left, 0);
    ASSERT_EQ(rLeft.top, 0);
    ASSERT_EQ(rLeft.right, 2560);
    ASSERT_EQ(rLeft.bottom, 1440);

    RECT rPrim = ToVirtualChildRect(primary, vb);
    ASSERT_EQ(rPrim.left, 2560);
    ASSERT_EQ(rPrim.top, 0);
    ASSERT_EQ(rPrim.right, 4480);
    ASSERT_EQ(rPrim.bottom, 1200);
}

TEST_CASE(Monitors_DisconnectedFallbackToPrimary) {
    MonitorInfo primary;
    primary.deviceName = L"\\\\.\\DISPLAY1";
    primary.isPrimary = true;

    MonitorInfo secondary;
    secondary.deviceName = L"\\\\.\\DISPLAY2";
    secondary.isPrimary = false;

    std::vector<MonitorInfo> all = {primary, secondary};

    // Empty means all
    auto f1 = FilterEnabledMonitors(all, {});
    ASSERT_EQ(f1.size(), static_cast<size_t>(2));

    // Only disconnected monitor saved -> falls back to primary
    auto f2 = FilterEnabledMonitors(all, {L"\\\\.\\DISPLAY99"});
    ASSERT_EQ(f2.size(), static_cast<size_t>(1));
    ASSERT_EQ(f2[0].deviceName, L"\\\\.\\DISPLAY1");

    // Specific secondary monitor selected
    auto f3 = FilterEnabledMonitors(all, {L"\\\\.\\DISPLAY2"});
    ASSERT_EQ(f3.size(), static_cast<size_t>(1));
    ASSERT_EQ(f3[0].deviceName, L"\\\\.\\DISPLAY2");
}

TEST_CASE(Monitors_LivePhysicalResolutionDetected) {
    auto mons = EnumerateMonitors();
    ASSERT_TRUE(!mons.empty());
    ASSERT_TRUE(mons[0].width >= 800 && mons[0].height >= 600);
    ASSERT_TRUE(mons[0].refreshHz >= 30);
}
