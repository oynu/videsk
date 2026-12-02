#pragma once
#include "common/win_headers.hpp"
#include <string>

namespace videsk {

std::wstring GetCurrentExePath();
bool SetStartWithWindows(bool enabled, const std::wstring& exePath = {});
bool IsStartWithWindowsEnabled();

class SingleInstanceMutex {
public:
    explicit SingleInstanceMutex(const wchar_t* mutexName);
    ~SingleInstanceMutex();

    SingleInstanceMutex(const SingleInstanceMutex&) = delete;
    SingleInstanceMutex& operator=(const SingleInstanceMutex&) = delete;

    bool AlreadyRunning() const { return alreadyRunning_; }
    bool IsValid() const { return handle_ != nullptr; }
    void Release();

private:
    HANDLE handle_ = nullptr;
    bool alreadyRunning_ = false;
};

} // namespace videsk
