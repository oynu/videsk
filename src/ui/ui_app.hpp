#pragma once
#include "common/ipc.hpp"
#include <string>

namespace videsk {

enum class UiLaunchMode {
    Normal,
    PickVideo,
    Settings
};

int RunUi(UiLaunchMode mode, const std::wstring& customPipeName = {});

} // namespace videsk
