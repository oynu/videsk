#include "common/startup.hpp"

namespace videsk {

namespace {
constexpr const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kRunValueName = L"Videsk";
} // namespace

std::wstring GetCurrentExePath() {
    wchar_t buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::wstring(buf, len);
}

bool SetStartWithWindows(bool enabled, const std::wstring& exePath) {
    HKEY hKey = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0,
                              KEY_SET_VALUE | KEY_QUERY_VALUE, nullptr, &hKey, nullptr);
    if (rc != ERROR_SUCCESS) {
        return false;
    }

    bool ok = false;
    if (enabled) {
        std::wstring path = exePath.empty() ? GetCurrentExePath() : exePath;
        std::wstring cmd = L"\"" + path + L"\" --engine --startup";
        const DWORD bytes = static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t));
        ok = RegSetValueExW(hKey, kRunValueName, 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(cmd.c_str()), bytes) == ERROR_SUCCESS;
    } else {
        LONG delRc = RegDeleteValueW(hKey, kRunValueName);
        ok = (delRc == ERROR_SUCCESS || delRc == ERROR_FILE_NOT_FOUND);
    }

    RegCloseKey(hKey);
    return ok;
}

bool IsStartWithWindowsEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD cb = 0;
    LONG rc = RegQueryValueExW(hKey, kRunValueName, nullptr, &type, nullptr, &cb);
    RegCloseKey(hKey);
    return rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && cb > sizeof(wchar_t);
}

SingleInstanceMutex::SingleInstanceMutex(const wchar_t* mutexName) {
    handle_ = CreateMutexW(nullptr, TRUE, mutexName);
    if (handle_ && GetLastError() == ERROR_ALREADY_EXISTS) {
        alreadyRunning_ = true;
    }
}

SingleInstanceMutex::~SingleInstanceMutex() {
    Release();
}

void SingleInstanceMutex::Release() {
    if (handle_) {
        if (!alreadyRunning_) {
            ReleaseMutex(handle_);
        }
        CloseHandle(handle_);
        handle_ = nullptr;
    }
}

} // namespace videsk
