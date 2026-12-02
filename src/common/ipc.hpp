#pragma once
#include "common/config.hpp"
#include "common/win_headers.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>

namespace videsk {

inline constexpr const wchar_t* kDefaultIpcPipeName = L"\\\\.\\pipe\\VideskEnginePipe_v1";

struct EngineStatus {
    bool engineRunning = false;
    bool wallpaperActive = false;
    bool playing = false;
    bool paused = false;
    uint32_t pauseReasonsMask = 0;
    std::string pauseReasonText = "Idle";
    std::wstring videoPath;
    uint32_t videoWidth = 0;
    uint32_t videoHeight = 0;
    double videoFps = 0.0;
    double durationSec = 0.0;
    std::string codecName;
    bool hardwareDecoding = false;
    std::wstring gpuName;
    uint64_t workingSetKb = 0;
    uint64_t privateBytesKb = 0;
    uint64_t gpuVramKb = 0;
    double cpuPercent = 0.0;
    uint32_t activeMonitorCount = 0;
    std::string lastError;
    AppConfig config;
};

struct IpcRequest {
    std::string command; // PING, GET_STATUS, APPLY, UPDATE_CONFIG, PAUSE, RESUME, STOP, SHUTDOWN, SIMULATE_POWER
    AppConfig config;
    std::string param;
};

struct IpcResponse {
    bool ok = false;
    std::string error;
    EngineStatus status;
};

std::string SerializeStatusJson(const EngineStatus& st);
bool DeserializeStatusJson(const std::string& jsonStr, EngineStatus& outStatus);

class IpcServer {
public:
    using Handler = std::function<IpcResponse(const IpcRequest&)>;

    IpcServer() = default;
    ~IpcServer();

    IpcServer(const IpcServer&) = delete;
    IpcServer& operator=(const IpcServer&) = delete;

    bool Start(Handler handler, const std::wstring& pipeName = kDefaultIpcPipeName);
    void Stop();

private:
    void ThreadMain();

    std::wstring pipeName_;
    Handler handler_;
    std::atomic<bool> running_{false};
    HANDLE stopEvent_ = nullptr;
    std::thread thread_;
};

class IpcClient {
public:
    static bool Send(
        const IpcRequest& req,
        IpcResponse& outResp,
        const std::wstring& pipeName = kDefaultIpcPipeName,
        uint32_t timeoutMs = 2000);

    static bool Ping(const std::wstring& pipeName = kDefaultIpcPipeName, uint32_t timeoutMs = 300);
};

} // namespace videsk
