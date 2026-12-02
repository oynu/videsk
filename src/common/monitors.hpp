#pragma once
#include "common/win_headers.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace videsk {

struct MonitorInfo {
    std::wstring deviceName;   // e.g. "\\\\.\\DISPLAY1"
    std::wstring friendlyName; // e.g. "Internal Display" or "Display 1"
    RECT physicalBounds{};     // Virtual-screen physical pixel coordinates
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t refreshHz = 60;
    bool isPrimary = false;
};

struct VirtualDesktopBounds {
    int32_t left = 0;
    int32_t top = 0;
    int32_t width = 0;
    int32_t height = 0;
};

std::vector<MonitorInfo> EnumerateMonitors();
VirtualDesktopBounds ComputeVirtualBounds(const std::vector<MonitorInfo>& monitors);
RECT ToVirtualChildRect(const MonitorInfo& mon, const VirtualDesktopBounds& vbounds);
std::vector<MonitorInfo> FilterEnabledMonitors(
    const std::vector<MonitorInfo>& all,
    const std::vector<std::wstring>& enabledDevices);

} // namespace videsk
