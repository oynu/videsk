#pragma once
#include "common/ipc.hpp"
#include <string>

namespace videsk {

int RunEngine(bool fromStartup, const std::wstring& customPipeName = {});
bool EnsureEngineRunning(const std::wstring& pipeName = kDefaultIpcPipeName);

} // namespace videsk
