#include "common/monitors.hpp"

#include <algorithm>
#include <limits>
#include <map>

namespace videsk {

namespace {

std::map<std::wstring, std::wstring> QueryMonitorFriendlyNames() {
    std::map<std::wstring, std::wstring> result;
    UINT32 numPaths = 0;
    UINT32 numModes = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &numPaths, &numModes) != ERROR_SUCCESS || numPaths == 0) {
        return result;
    }

    std::vector<DISPLAYCONFIG_PATH_INFO> paths(numPaths);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(numModes);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &numPaths, paths.data(), &numModes, modes.data(), nullptr) != ERROR_SUCCESS) {
        return result;
    }

    for (UINT32 i = 0; i < numPaths; ++i) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME srcName{};
        srcName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        srcName.header.size = sizeof(srcName);
        srcName.header.adapterId = paths[i].sourceInfo.adapterId;
        srcName.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&srcName.header) != ERROR_SUCCESS) {
            continue;
        }

        DISPLAYCONFIG_TARGET_DEVICE_NAME tgtName{};
        tgtName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        tgtName.header.size = sizeof(tgtName);
        tgtName.header.adapterId = paths[i].targetInfo.adapterId;
        tgtName.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&tgtName.header) == ERROR_SUCCESS &&
            tgtName.monitorFriendlyDeviceName[0] != L'\0') {
            result[srcName.viewGdiDeviceName] = tgtName.monitorFriendlyDeviceName;
        }
    }
    return result;
}

struct EnumCtx {
    std::vector<MonitorInfo>* list;
    const std::map<std::wstring, std::wstring>* names;
};

BOOL CALLBACK EnumMonitorProc(HMONITOR hMon, HDC, LPRECT, LPARAM lParam) {
    auto* ctx = reinterpret_cast<EnumCtx*>(lParam);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, &mi)) {
        return TRUE;
    }

    MonitorInfo info;
    info.deviceName = mi.szDevice;
    info.physicalBounds = mi.rcMonitor;
    info.width = static_cast<uint32_t>(std::max<LONG>(1, mi.rcMonitor.right - mi.rcMonitor.left));
    info.height = static_cast<uint32_t>(std::max<LONG>(1, mi.rcMonitor.bottom - mi.rcMonitor.top));
    info.isPrimary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;

    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm)) {
        if (dm.dmPelsWidth > 0 && dm.dmPelsHeight > 0) {
            info.width = dm.dmPelsWidth;
            info.height = dm.dmPelsHeight;
            info.physicalBounds.left = dm.dmPosition.x;
            info.physicalBounds.top = dm.dmPosition.y;
            info.physicalBounds.right = dm.dmPosition.x + static_cast<LONG>(dm.dmPelsWidth);
            info.physicalBounds.bottom = dm.dmPosition.y + static_cast<LONG>(dm.dmPelsHeight);
        }
        if (dm.dmDisplayFrequency > 1) {
            info.refreshHz = dm.dmDisplayFrequency;
        }
    }

    auto it = ctx->names->find(info.deviceName);
    if (it != ctx->names->end() && !it->second.empty()) {
        info.friendlyName = it->second;
    } else {
        info.friendlyName = info.isPrimary ? L"Primary Display" : L"External Display";
    }

    ctx->list->push_back(std::move(info));
    return TRUE;
}

} // namespace

std::vector<MonitorInfo> EnumerateMonitors() {
    std::vector<MonitorInfo> list;
    auto names = QueryMonitorFriendlyNames();
    EnumCtx ctx{&list, &names};
    EnumDisplayMonitors(nullptr, nullptr, EnumMonitorProc, reinterpret_cast<LPARAM>(&ctx));
    std::sort(list.begin(), list.end(), [](const MonitorInfo& a, const MonitorInfo& b) {
        if (a.isPrimary != b.isPrimary) return a.isPrimary > b.isPrimary;
        return a.deviceName < b.deviceName;
    });
    return list;
}

VirtualDesktopBounds ComputeVirtualBounds(const std::vector<MonitorInfo>& monitors) {
    if (monitors.empty()) {
        return VirtualDesktopBounds{
            GetSystemMetrics(SM_XVIRTUALSCREEN),
            GetSystemMetrics(SM_YVIRTUALSCREEN),
            std::max(1, GetSystemMetrics(SM_CXVIRTUALSCREEN)),
            std::max(1, GetSystemMetrics(SM_CYVIRTUALSCREEN))
        };
    }

    int32_t minX = std::numeric_limits<int32_t>::max();
    int32_t minY = std::numeric_limits<int32_t>::max();
    int32_t maxX = std::numeric_limits<int32_t>::min();
    int32_t maxY = std::numeric_limits<int32_t>::min();
    for (const auto& m : monitors) {
        minX = std::min<int32_t>(minX, m.physicalBounds.left);
        minY = std::min<int32_t>(minY, m.physicalBounds.top);
        maxX = std::max<int32_t>(maxX, m.physicalBounds.right);
        maxY = std::max<int32_t>(maxY, m.physicalBounds.bottom);
    }
    return VirtualDesktopBounds{
        minX, minY,
        std::max(1, maxX - minX),
        std::max(1, maxY - minY)
    };
}

RECT ToVirtualChildRect(const MonitorInfo& mon, const VirtualDesktopBounds& vbounds) {
    RECT r{};
    r.left = mon.physicalBounds.left - vbounds.left;
    r.top = mon.physicalBounds.top - vbounds.top;
    r.right = r.left + static_cast<LONG>(mon.width);
    r.bottom = r.top + static_cast<LONG>(mon.height);
    return r;
}

std::vector<MonitorInfo> FilterEnabledMonitors(
    const std::vector<MonitorInfo>& all,
    const std::vector<std::wstring>& enabledDevices)
{
    if (all.empty()) return {};
    if (enabledDevices.empty()) return all;

    std::vector<MonitorInfo> filtered;
    for (const auto& m : all) {
        if (std::find(enabledDevices.begin(), enabledDevices.end(), m.deviceName) != enabledDevices.end()) {
            filtered.push_back(m);
        }
    }

    if (!filtered.empty()) {
        return filtered;
    }

    // Disconnected saved monitor(s): fallback safely to primary monitor (or first available)
    for (const auto& m : all) {
        if (m.isPrimary) {
            return {m};
        }
    }
    return {all.front()};
}

} // namespace videsk
