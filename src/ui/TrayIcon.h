#pragma once

#include <windows.h>
#include <functional>
#include <string>

namespace xsnotify::ui {

class TrayIcon {
public:
    struct Callbacks {
        std::function<void()> onOpenDashboard;
        std::function<void()> onExit;
        std::function<bool()> isSteamVRConnected;
    };

    TrayIcon() = default;
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    bool Create(HINSTANCE hInstance, Callbacks callbacks);
    void Destroy();
    void SetTooltip(const std::wstring& tooltip);

    HWND GetHwnd() const { return m_hwnd; }

private:
    HWND m_hwnd = nullptr;
    HICON m_icon = nullptr;
    UINT m_taskbarCreatedMsg = 0;
    bool m_added = false;
    Callbacks m_callbacks;

    void AddTrayIcon();
    void RemoveTrayIcon();
    void ShowContextMenu();

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
};

} // namespace xsnotify::ui
