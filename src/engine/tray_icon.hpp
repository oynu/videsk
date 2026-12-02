#pragma once
#include "common/win_headers.hpp"
#include <functional>
#include <string>

namespace videsk {

class TrayIcon {
public:
    enum class Action {
        OpenUi,
        ChangeWallpaper,
        OpenSettings,
        TogglePause,
        Quit
    };

    using ActionCallback = std::function<void(Action)>;

    TrayIcon() = default;
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    bool Initialize(HWND hwnd, ActionCallback cb);
    void Shutdown();

    void UpdateTooltip(const std::wstring& statusText, bool hasVideo, bool isPaused);
    bool HandleWindowMessage(UINT msg, WPARAM wParam, LPARAM lParam, LRESULT& outResult);

private:
    void AddIcon();
    void ShowContextMenu();

    HWND hwnd_ = nullptr;
    ActionCallback callback_;
    UINT taskbarCreatedMsg_ = 0;
    HICON icon_ = nullptr;
    bool added_ = false;
    std::wstring statusText_ = L"Idle";
    bool hasVideo_ = false;
    bool isPaused_ = false;
};

} // namespace videsk
