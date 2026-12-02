#include "common/logger.hpp"
#include "common/win_headers.hpp"

#include <cstdio>
#include <ctime>
#include <mutex>

namespace videsk {

namespace {
std::mutex g_logMutex;
std::wstring g_logPath;
constexpr DWORD kMaxLogBytes = 512 * 1024;

std::wstring DefaultLogPath() {
    wchar_t* appData = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData)) && appData) {
        dir = std::wstring(appData) + L"\\Videsk";
        CoTaskMemFree(appData);
    } else {
        wchar_t buf[MAX_PATH]{};
        GetTempPathW(MAX_PATH, buf);
        dir = std::wstring(buf) + L"Videsk";
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\videsk.log";
}

void RotateIfNeeded(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        return;
    }
    if (fad.nFileSizeHigh == 0 && fad.nFileSizeLow < kMaxLogBytes) {
        return;
    }
    std::wstring oldPath = path + L".old";
    MoveFileExW(path.c_str(), oldPath.c_str(), MOVEFILE_REPLACE_EXISTING);
}
} // namespace

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

void InitLogger(const std::wstring& logPath) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    g_logPath = logPath.empty() ? DefaultLogPath() : logPath;
}

void LogMessage(LogLevel level, const std::string& msg) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logPath.empty()) {
        g_logPath = DefaultLogPath();
    }
    RotateIfNeeded(g_logPath);

    FILE* f = _wfopen(g_logPath.c_str(), L"ab");
    if (!f) return;

    SYSTEMTIME st{};
    GetLocalTime(&st);
    const char* lvl = "INFO";
    if (level == LogLevel::Warn) lvl = "WARN";
    else if (level == LogLevel::Error) lvl = "ERR ";

    std::fprintf(f, "%04u-%02u-%02u %02u:%02u:%02u.%03u [%s] [pid:%lu] %s\r\n",
                 st.wYear, st.wMonth, st.wDay,
                 st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                 lvl, static_cast<unsigned long>(GetCurrentProcessId()),
                 msg.c_str());
    std::fclose(f);
}

void LogInfo(const std::string& msg) { LogMessage(LogLevel::Info, msg); }
void LogWarn(const std::string& msg) { LogMessage(LogLevel::Warn, msg); }
void LogError(const std::string& msg) { LogMessage(LogLevel::Error, msg); }

} // namespace videsk
