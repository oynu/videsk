#pragma once
#include <string>

namespace videsk {

enum class LogLevel {
    Info,
    Warn,
    Error
};

void InitLogger(const std::wstring& logPath = {});
void LogMessage(LogLevel level, const std::string& msg);
void LogInfo(const std::string& msg);
void LogWarn(const std::string& msg);
void LogError(const std::string& msg);

std::string WideToUtf8(const std::wstring& w);
std::wstring Utf8ToWide(const std::string& s);

} // namespace videsk
