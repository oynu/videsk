#include "common/config.hpp"
#include "common/ipc.hpp"
#include "common/logger.hpp"
#include "common/startup.hpp"
#include "common/win_headers.hpp"
#include "engine/engine_app.hpp"
#include "ui/ui_app.hpp"

#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

namespace {

void PrintStdout(const std::string& s) {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!hOut || hOut == INVALID_HANDLE_VALUE || GetFileType(hOut) == FILE_TYPE_UNKNOWN) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            hOut = GetStdHandle(STD_OUTPUT_HANDLE);
        }
    }
    if (hOut && hOut != INVALID_HANDLE_VALUE) {
        std::string line = s + "\n";
        DWORD written = 0;
        WriteFile(hOut, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    videsk::InitLogger();

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> args;
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            args.emplace_back(argv[i]);
        }
        LocalFree(argv);
    }

    bool engineMode = false;
    bool fromStartup = false;
    bool pickMode = false;
    bool settingsMode = false;
    std::wstring pipeName = videsk::kDefaultIpcPipeName;
    std::wstring cliAction;
    std::wstring cliArg1;
    std::wstring cliScaling;

    for (size_t i = 0; i < args.size(); ++i) {
        const auto& a = args[i];
        if (a == L"--engine") engineMode = true;
        else if (a == L"--startup") fromStartup = true;
        else if (a == L"--pick") pickMode = true;
        else if (a == L"--settings") settingsMode = true;
        else if (a == L"--pipe" && i + 1 < args.size()) pipeName = args[++i];
        else if (a == L"--status") cliAction = L"status";
        else if (a == L"--pause") cliAction = L"pause";
        else if (a == L"--resume") cliAction = L"resume";
        else if (a == L"--stop") cliAction = L"stop";
        else if (a == L"--quit") cliAction = L"quit";
        else if (a == L"--apply" && i + 1 < args.size()) {
            cliAction = L"apply";
            cliArg1 = args[++i];
        } else if (a == L"--scaling" && i + 1 < args.size()) {
            cliScaling = args[++i];
        } else if (a == L"--simulate-power" && i + 1 < args.size()) {
            cliAction = L"simulate_power";
            cliArg1 = args[++i];
        } else if (a == L"--config-set" && i + 1 < args.size()) {
            cliAction = L"config_set";
            cliArg1 = args[++i];
        }
    }

    if (engineMode) {
        return videsk::RunEngine(fromStartup, pipeName);
    }

    if (!cliAction.empty()) {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        videsk::IpcRequest req;
        videsk::IpcResponse resp;

        if (cliAction == L"status") {
            req.command = "GET_STATUS";
            if (videsk::IpcClient::Send(req, resp, pipeName, 1000)) {
                PrintStdout(videsk::SerializeStatusJson(resp.status));
                CoUninitialize();
                return resp.ok ? 0 : 1;
            }
            videsk::EngineStatus offline;
            offline.engineRunning = false;
            offline.config = videsk::LoadConfigOrDefault();
            PrintStdout(videsk::SerializeStatusJson(offline));
            CoUninitialize();
            return 2;
        }

        if (cliAction == L"apply") {
            if (!videsk::EnsureEngineRunning(pipeName)) {
                PrintStdout("{\"ok\":false,\"error\":\"Failed to start engine\"}");
                CoUninitialize();
                return 1;
            }
            videsk::AppConfig cfg = videsk::LoadConfigOrDefault();
            cfg.videoPath = cliArg1;
            cfg.wallpaperActive = true;
            if (!cliScaling.empty()) {
                cfg.scaling = videsk::ScalingModeFromString(videsk::WideToUtf8(cliScaling));
            }
            req.command = "APPLY";
            req.config = cfg;
            bool sent = videsk::IpcClient::Send(req, resp, pipeName, 8000);
            PrintStdout(videsk::SerializeStatusJson(resp.status));
            CoUninitialize();
            return (sent && resp.ok) ? 0 : 1;
        }

        if (cliAction == L"pause") req.command = "PAUSE";
        else if (cliAction == L"resume") req.command = "RESUME";
        else if (cliAction == L"stop") req.command = "STOP";
        else if (cliAction == L"quit") req.command = "SHUTDOWN";
        else if (cliAction == L"simulate_power") {
            req.command = "SIMULATE_POWER";
            req.param = videsk::WideToUtf8(cliArg1);
        } else if (cliAction == L"config_set") {
            std::string kv = videsk::WideToUtf8(cliArg1);
            size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                CoUninitialize();
                return 1;
            }
            std::string key = kv.substr(0, eq);
            std::string val = kv.substr(eq + 1);
            videsk::AppConfig cfg = videsk::LoadConfigOrDefault();
            if (key == "scaling") cfg.scaling = videsk::ScalingModeFromString(val);
            else if (key == "pauseOnFullscreen") cfg.pauseOnFullscreen = (val == "true" || val == "1");
            else if (key == "pauseOnDisplayOff") cfg.pauseOnDisplayOff = (val == "true" || val == "1");
            else if (key == "audioEnabled") cfg.audioEnabled = (val == "true" || val == "1");
            else if (key == "batteryMode") cfg.batteryMode = videsk::BatteryModeFromString(val);
            else if (key == "startWithWindows") cfg.startWithWindows = (val == "true" || val == "1");
            req.command = "UPDATE_CONFIG";
            req.config = cfg;
        }

        bool sent = videsk::IpcClient::Send(req, resp, pipeName, 4000);
        if (sent) {
            PrintStdout(videsk::SerializeStatusJson(resp.status));
        } else {
            PrintStdout("{\"ok\":false,\"error\":\"Engine unreachable\"}");
        }
        CoUninitialize();
        return (sent && resp.ok) ? 0 : 1;
    }

    videsk::UiLaunchMode mode = videsk::UiLaunchMode::Normal;
    if (pickMode) mode = videsk::UiLaunchMode::PickVideo;
    else if (settingsMode) mode = videsk::UiLaunchMode::Settings;

    return videsk::RunUi(mode, pipeName);
}
