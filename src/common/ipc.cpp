#include "common/ipc.hpp"
#include "common/logger.hpp"

namespace videsk {

namespace {

json::Value StatusToJsonValue(const EngineStatus& st) {
    json::Object obj;
    obj["engineRunning"] = json::Value(st.engineRunning);
    obj["wallpaperActive"] = json::Value(st.wallpaperActive);
    obj["playing"] = json::Value(st.playing);
    obj["paused"] = json::Value(st.paused);
    obj["pauseReasonsMask"] = json::Value(st.pauseReasonsMask);
    obj["pauseReasonText"] = json::Value(st.pauseReasonText);
    obj["videoPath"] = json::Value(WideToUtf8(st.videoPath));
    obj["videoWidth"] = json::Value(st.videoWidth);
    obj["videoHeight"] = json::Value(st.videoHeight);
    obj["videoFps"] = json::Value(st.videoFps);
    obj["durationSec"] = json::Value(st.durationSec);
    obj["codecName"] = json::Value(st.codecName);
    obj["hardwareDecoding"] = json::Value(st.hardwareDecoding);
    obj["gpuName"] = json::Value(WideToUtf8(st.gpuName));
    obj["workingSetKb"] = json::Value(st.workingSetKb);
    obj["privateBytesKb"] = json::Value(st.privateBytesKb);
    obj["gpuVramKb"] = json::Value(st.gpuVramKb);
    obj["cpuPercent"] = json::Value(st.cpuPercent);
    obj["activeMonitorCount"] = json::Value(st.activeMonitorCount);
    obj["lastError"] = json::Value(st.lastError);
    obj["config"] = ConfigToJsonValue(st.config);
    return json::Value(std::move(obj));
}

bool JsonValueToStatus(const json::Value& val, EngineStatus& st) {
    if (!val.IsObject()) return false;
    if (const auto* v = val.Get("engineRunning")) st.engineRunning = v->AsBool(false);
    if (const auto* v = val.Get("wallpaperActive")) st.wallpaperActive = v->AsBool(false);
    if (const auto* v = val.Get("playing")) st.playing = v->AsBool(false);
    if (const auto* v = val.Get("paused")) st.paused = v->AsBool(false);
    if (const auto* v = val.Get("pauseReasonsMask")) st.pauseReasonsMask = v->AsUInt32(0);
    if (const auto* v = val.Get("pauseReasonText")) st.pauseReasonText = v->AsString("Idle");
    if (const auto* v = val.Get("videoPath")) st.videoPath = Utf8ToWide(v->AsString());
    if (const auto* v = val.Get("videoWidth")) st.videoWidth = v->AsUInt32(0);
    if (const auto* v = val.Get("videoHeight")) st.videoHeight = v->AsUInt32(0);
    if (const auto* v = val.Get("videoFps")) st.videoFps = v->AsDouble(0.0);
    if (const auto* v = val.Get("durationSec")) st.durationSec = v->AsDouble(0.0);
    if (const auto* v = val.Get("codecName")) st.codecName = v->AsString();
    if (const auto* v = val.Get("hardwareDecoding")) st.hardwareDecoding = v->AsBool(false);
    if (const auto* v = val.Get("gpuName")) st.gpuName = Utf8ToWide(v->AsString());
    if (const auto* v = val.Get("workingSetKb")) st.workingSetKb = v->AsUInt64(0);
    if (const auto* v = val.Get("privateBytesKb")) st.privateBytesKb = v->AsUInt64(0);
    if (const auto* v = val.Get("gpuVramKb")) st.gpuVramKb = v->AsUInt64(0);
    if (const auto* v = val.Get("cpuPercent")) st.cpuPercent = v->AsDouble(0.0);
    if (const auto* v = val.Get("activeMonitorCount")) st.activeMonitorCount = v->AsUInt32(0);
    if (const auto* v = val.Get("lastError")) st.lastError = v->AsString();
    if (const auto* v = val.Get("config")) JsonValueToConfig(*v, st.config);
    return true;
}

std::string SerializeRequest(const IpcRequest& req) {
    json::Object obj;
    obj["command"] = json::Value(req.command);
    obj["config"] = ConfigToJsonValue(req.config);
    obj["param"] = json::Value(req.param);
    return json::Dump(json::Value(std::move(obj)), 0);
}

bool DeserializeRequest(const std::string& s, IpcRequest& req) {
    json::Value root;
    if (!json::Parse(s, root) || !root.IsObject()) return false;
    if (const auto* v = root.Get("command")) req.command = v->AsString();
    if (const auto* v = root.Get("config")) JsonValueToConfig(*v, req.config);
    if (const auto* v = root.Get("param")) req.param = v->AsString();
    return !req.command.empty();
}

std::string SerializeResponse(const IpcResponse& resp) {
    json::Object obj;
    obj["ok"] = json::Value(resp.ok);
    obj["error"] = json::Value(resp.error);
    obj["status"] = StatusToJsonValue(resp.status);
    return json::Dump(json::Value(std::move(obj)), 0);
}

bool DeserializeResponse(const std::string& s, IpcResponse& resp) {
    json::Value root;
    if (!json::Parse(s, root) || !root.IsObject()) return false;
    if (const auto* v = root.Get("ok")) resp.ok = v->AsBool(false);
    if (const auto* v = root.Get("error")) resp.error = v->AsString();
    if (const auto* v = root.Get("status")) JsonValueToStatus(*v, resp.status);
    return true;
}

bool WriteAllSync(HANDLE h, const void* data, DWORD len) {
    const uint8_t* ptr = static_cast<const uint8_t*>(data);
    DWORD total = 0;
    while (total < len) {
        DWORD chunk = 0;
        if (!WriteFile(h, ptr + total, len - total, &chunk, nullptr) || chunk == 0) {
            return false;
        }
        total += chunk;
    }
    return true;
}

bool ReadAllSync(HANDLE h, void* data, DWORD len) {
    uint8_t* ptr = static_cast<uint8_t*>(data);
    DWORD total = 0;
    while (total < len) {
        DWORD chunk = 0;
        if (!ReadFile(h, ptr + total, len - total, &chunk, nullptr) || chunk == 0) {
            return false;
        }
        total += chunk;
    }
    return true;
}

bool WriteFramedSync(HANDLE h, const std::string& payload) {
    uint32_t len = static_cast<uint32_t>(payload.size());
    if (!WriteAllSync(h, &len, sizeof(len))) return false;
    if (len > 0 && !WriteAllSync(h, payload.data(), len)) return false;
    FlushFileBuffers(h);
    return true;
}

bool ReadFramedSync(HANDLE h, std::string& outPayload) {
    uint32_t len = 0;
    if (!ReadAllSync(h, &len, sizeof(len))) return false;
    if (len > 4 * 1024 * 1024) return false;
    outPayload.assign(len, '\0');
    if (len > 0 && !ReadAllSync(h, outPayload.data(), len)) return false;
    return true;
}

bool WriteAllOv(HANDLE h, const void* data, DWORD len, HANDLE stopEvent) {
    const uint8_t* ptr = static_cast<const uint8_t*>(data);
    DWORD total = 0;
    while (total < len) {
        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        DWORD chunk = 0;
        BOOL ok = WriteFile(h, ptr + total, len - total, &chunk, &ov);
        if (!ok) {
            if (GetLastError() != ERROR_IO_PENDING) {
                CloseHandle(ov.hEvent);
                return false;
            }
            HANDLE waits[2] = {stopEvent, ov.hEvent};
            DWORD w = WaitForMultipleObjects(2, waits, FALSE, 5000);
            if (w != WAIT_OBJECT_0 + 1) {
                CancelIo(h);
                CloseHandle(ov.hEvent);
                return false;
            }
            if (!GetOverlappedResult(h, &ov, &chunk, FALSE)) {
                CloseHandle(ov.hEvent);
                return false;
            }
        }
        CloseHandle(ov.hEvent);
        if (chunk == 0) return false;
        total += chunk;
    }
    return true;
}

bool ReadAllOv(HANDLE h, void* data, DWORD len, HANDLE stopEvent) {
    uint8_t* ptr = static_cast<uint8_t*>(data);
    DWORD total = 0;
    while (total < len) {
        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        DWORD chunk = 0;
        BOOL ok = ReadFile(h, ptr + total, len - total, &chunk, &ov);
        if (!ok) {
            if (GetLastError() != ERROR_IO_PENDING) {
                CloseHandle(ov.hEvent);
                return false;
            }
            HANDLE waits[2] = {stopEvent, ov.hEvent};
            DWORD w = WaitForMultipleObjects(2, waits, FALSE, 5000);
            if (w != WAIT_OBJECT_0 + 1) {
                CancelIo(h);
                CloseHandle(ov.hEvent);
                return false;
            }
            if (!GetOverlappedResult(h, &ov, &chunk, FALSE)) {
                CloseHandle(ov.hEvent);
                return false;
            }
        }
        CloseHandle(ov.hEvent);
        if (chunk == 0) return false;
        total += chunk;
    }
    return true;
}

bool WriteFramedOv(HANDLE h, const std::string& payload, HANDLE stopEvent) {
    uint32_t len = static_cast<uint32_t>(payload.size());
    if (!WriteAllOv(h, &len, sizeof(len), stopEvent)) return false;
    if (len > 0 && !WriteAllOv(h, payload.data(), len, stopEvent)) return false;
    FlushFileBuffers(h);
    return true;
}

bool ReadFramedOv(HANDLE h, std::string& outPayload, HANDLE stopEvent) {
    uint32_t len = 0;
    if (!ReadAllOv(h, &len, sizeof(len), stopEvent)) return false;
    if (len > 4 * 1024 * 1024) return false;
    outPayload.assign(len, '\0');
    if (len > 0 && !ReadAllOv(h, outPayload.data(), len, stopEvent)) return false;
    return true;
}

} // namespace

std::string SerializeStatusJson(const EngineStatus& st) {
    return json::Dump(StatusToJsonValue(st), 2);
}

bool DeserializeStatusJson(const std::string& jsonStr, EngineStatus& outStatus) {
    json::Value root;
    if (!json::Parse(jsonStr, root)) return false;
    return JsonValueToStatus(root, outStatus);
}

IpcServer::~IpcServer() {
    Stop();
}

bool IpcServer::Start(Handler handler, const std::wstring& pipeName) {
    Stop();
    handler_ = std::move(handler);
    pipeName_ = pipeName;
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stopEvent_) return false;
    running_ = true;
    thread_ = std::thread(&IpcServer::ThreadMain, this);
    return true;
}

void IpcServer::Stop() {
    if (!running_.exchange(false)) {
        if (stopEvent_) {
            CloseHandle(stopEvent_);
            stopEvent_ = nullptr;
        }
        return;
    }
    if (stopEvent_) {
        SetEvent(stopEvent_);
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    if (stopEvent_) {
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
}

void IpcServer::ThreadMain() {
    while (running_) {
        HANDLE hPipe = CreateNamedPipeW(
            pipeName_.c_str(),
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
            PIPE_UNLIMITED_INSTANCES,
            64 * 1024,
            64 * 1024,
            0,
            nullptr);

        if (hPipe == INVALID_HANDLE_VALUE) {
            Sleep(50);
            continue;
        }

        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        BOOL connected = ConnectNamedPipe(hPipe, &ov);
        if (!connected) {
            DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                HANDLE waits[2] = {stopEvent_, ov.hEvent};
                DWORD waitRes = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (waitRes == WAIT_OBJECT_0 || !running_) {
                    CancelIo(hPipe);
                    CloseHandle(ov.hEvent);
                    CloseHandle(hPipe);
                    break;
                }
                DWORD dummy = 0;
                connected = GetOverlappedResult(hPipe, &ov, &dummy, FALSE);
            } else if (err == ERROR_PIPE_CONNECTED) {
                connected = TRUE;
            }
        }
        CloseHandle(ov.hEvent);

        if (!running_) {
            DisconnectNamedPipe(hPipe);
            CloseHandle(hPipe);
            break;
        }

        if (connected) {
            std::string rawReq;
            if (ReadFramedOv(hPipe, rawReq, stopEvent_)) {
                IpcRequest req;
                IpcResponse resp;
                if (DeserializeRequest(rawReq, req) && handler_) {
                    resp = handler_(req);
                } else {
                    resp.ok = false;
                    resp.error = "Invalid IPC request";
                }
                WriteFramedOv(hPipe, SerializeResponse(resp), stopEvent_);
            }
        }

        DisconnectNamedPipe(hPipe);
        CloseHandle(hPipe);
    }
}

bool IpcClient::Send(
    const IpcRequest& req,
    IpcResponse& outResp,
    const std::wstring& pipeName,
    uint32_t timeoutMs)
{
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    HANDLE hPipe = INVALID_HANDLE_VALUE;

    while (true) {
        hPipe = CreateFileW(
            pipeName.c_str(),
            GENERIC_READ | GENERIC_WRITE,
            0,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr);
        if (hPipe != INVALID_HANDLE_VALUE) {
            break;
        }
        DWORD err = GetLastError();
        if (err != ERROR_PIPE_BUSY) {
            if (GetTickCount64() >= deadline) return false;
            Sleep(25);
            continue;
        }
        ULONGLONG now = GetTickCount64();
        if (now >= deadline) return false;
        DWORD waitMs = static_cast<DWORD>(std::min<ULONGLONG>(100, deadline - now));
        WaitNamedPipeW(pipeName.c_str(), waitMs);
    }

    bool ok = false;
    std::string payload = SerializeRequest(req);
    if (WriteFramedSync(hPipe, payload)) {
        std::string rawResp;
        if (ReadFramedSync(hPipe, rawResp)) {
            ok = DeserializeResponse(rawResp, outResp);
        }
    }

    CloseHandle(hPipe);
    return ok;
}

bool IpcClient::Ping(const std::wstring& pipeName, uint32_t timeoutMs) {
    IpcRequest req;
    req.command = "PING";
    IpcResponse resp;
    return Send(req, resp, pipeName, timeoutMs) && resp.ok;
}

} // namespace videsk
