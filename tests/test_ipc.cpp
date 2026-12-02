#include "test_framework.hpp"
#include "common/ipc.hpp"

using namespace videsk;

TEST_CASE(Ipc_NamedPipeRoundTripAndShutdown) {
    const std::wstring testPipe = L"\\\\.\\pipe\\VideskTestPipe_" + std::to_wstring(GetCurrentProcessId());
    IpcServer server;
    bool started = server.Start([](const IpcRequest& req) {
        IpcResponse resp;
        resp.ok = true;
        resp.status.engineRunning = true;
        resp.status.pauseReasonText = "Playing";
        resp.status.videoPath = req.config.videoPath;
        resp.status.config = req.config;
        return resp;
    }, testPipe);
    ASSERT_TRUE(started);

    ASSERT_TRUE(IpcClient::Ping(testPipe, 1000));

    IpcRequest req;
    req.command = "APPLY";
    req.config.videoPath = L"C:\\test\\loop.mp4";
    req.config.scaling = ScalingMode::Fit;

    IpcResponse resp;
    ASSERT_TRUE(IpcClient::Send(req, resp, testPipe, 1000));
    ASSERT_TRUE(resp.ok);
    ASSERT_TRUE(resp.status.engineRunning);
    ASSERT_EQ(resp.status.videoPath, L"C:\\test\\loop.mp4");
    ASSERT_EQ(resp.status.config.scaling, ScalingMode::Fit);

    server.Stop();
    ASSERT_FALSE(IpcClient::Ping(testPipe, 150));
}
