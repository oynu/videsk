#include "engine/tray_icon.hpp"
#include "resource.h"

namespace videsk {

namespace {
constexpr UINT kTrayCallbackMsg = WM_APP + 101;
constexpr UINT kTrayIconId = 1;

enum MenuCmdId : UINT {
    CmdTogglePause = 2001,
    CmdOpenUi = 2002,
    CmdChangeWallpaper = 2003,
    CmdSettings = 2004,
    CmdQuit = 2005
};

void EnableDarkContextMenus() {
    static bool initialized = false;
    if (initialized) return;
    initialized = true;

    HMODULE uxtheme = LoadLibraryW(L"uxtheme.dll");
    if (!uxtheme) return;
    using SetPreferredAppModeFn = int(WINAPI*)(int);
    using FlushMenuThemesFn = void(WINAPI*)();
    auto setMode = reinterpret_cast<SetPreferredAppModeFn>(reinterpret_cast<void*>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(135))));
    auto flushMenus = reinterpret_cast<FlushMenuThemesFn>(reinterpret_cast<void*>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(136))));
    if (setMode) setMode(2); // ForceDark
    if (flushMenus) flushMenus();
}
} // namespace

TrayIcon::~TrayIcon() {
    Shutdown();
}

bool TrayIcon::Initialize(HWND hwnd, ActionCallback cb) {
    Shutdown();
    hwnd_ = hwnd;
    callback_ = std::move(cb);
    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");

    icon_ = static_cast<HICON>(LoadImageW(
        GetModuleHandleW(nullptr),
        MAKEINTRESOURCEW(IDI_VIDESK_ICON),
        IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON),
        GetSystemMetrics(SM_CYSMICON),
        LR_DEFAULTCOLOR));
    if (!icon_) {
        icon_ = LoadIconW(nullptr, IDI_APPLICATION);
    }

    EnableDarkContextMenus();
    AddIcon();
    return added_;
}

void TrayIcon::AddIcon() {
    if (!hwnd_) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = kTrayCallbackMsg;
    nid.hIcon = icon_;
    wcsncpy_s(nid.szTip, (L"Videsk · " + statusText_).c_str(), _TRUNCATE);

    if (Shell_NotifyIconW(NIM_ADD, &nid)) {
        nid.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nid);
        added_ = true;
    }
}

void TrayIcon::Shutdown() {
    if (added_ && hwnd_) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = hwnd_;
        nid.uID = kTrayIconId;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        added_ = false;
    }
    if (icon_) {
        DestroyIcon(icon_);
        icon_ = nullptr;
    }
    hwnd_ = nullptr;
}

void TrayIcon::UpdateTooltip(const std::wstring& statusText, bool hasVideo, bool isPaused) {
    statusText_ = statusText;
    hasVideo_ = hasVideo;
    isPaused_ = isPaused;
    if (!added_ || !hwnd_) return;

    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_TIP | NIF_SHOWTIP;
    wcsncpy_s(nid.szTip, (L"Videsk · " + statusText_).c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void TrayIcon::ShowContextMenu() {
    if (!hwnd_) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    std::wstring header = L"Videsk · " + statusText_;
    AppendMenuW(menu, MF_STRING | MF_DISABLED | MF_GRAYED, 0, header.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    if (hasVideo_) {
        AppendMenuW(menu, MF_STRING, CmdTogglePause,
                    isPaused_ ? L"Resume Wallpaper" : L"Pause Wallpaper");
    }
    AppendMenuW(menu, MF_STRING, CmdOpenUi, L"Open Videsk");
    AppendMenuW(menu, MF_STRING, CmdChangeWallpaper, L"Change Wallpaper...");
    AppendMenuW(menu, MF_STRING, CmdSettings, L"Settings");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, CmdQuit, L"Quit Videsk");

    SetMenuDefaultItem(menu, CmdOpenUi, FALSE);

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    UINT cmd = TrackPopupMenuEx(
        menu,
        TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
        pt.x, pt.y, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);

    if (!callback_) return;
    switch (cmd) {
        case CmdTogglePause: callback_(Action::TogglePause); break;
        case CmdOpenUi: callback_(Action::OpenUi); break;
        case CmdChangeWallpaper: callback_(Action::ChangeWallpaper); break;
        case CmdSettings: callback_(Action::OpenSettings); break;
        case CmdQuit: callback_(Action::Quit); break;
        default: break;
    }
}

bool TrayIcon::HandleWindowMessage(UINT msg, WPARAM wParam, LPARAM lParam, LRESULT& outResult) {
    if (taskbarCreatedMsg_ != 0 && msg == taskbarCreatedMsg_) {
        added_ = false;
        AddIcon();
        outResult = 0;
        return true;
    }
    if (msg == kTrayCallbackMsg) {
        UINT ev = LOWORD(lParam);
        if (ev == WM_LBUTTONUP || ev == NIN_SELECT || ev == NIN_KEYSELECT) {
            if (callback_) callback_(Action::OpenUi);
        } else if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) {
            ShowContextMenu();
        }
        outResult = 0;
        return true;
    }
    return false;
}

} // namespace videsk
