#include "ui/TrayIcon.h"
#include "resource.h"

#include <shellapi.h>

namespace xsnotify::ui {

namespace {
constexpr UINT WM_TRAYICON = WM_APP + 1;
constexpr UINT ID_TRAY_OPEN_DASHBOARD = 1001;
constexpr UINT ID_TRAY_EXIT = 1002;
constexpr const wchar_t* kTrayWindowClass = L"XSNotifyTrayWindowClass";
} // namespace

TrayIcon::~TrayIcon() {
    Destroy();
}

bool TrayIcon::Create(HINSTANCE hInstance, Callbacks callbacks) {
    m_callbacks = std::move(callbacks);
    m_taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &TrayIcon::WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = kTrayWindowClass;
    RegisterClassExW(&wc);

    // Hidden top-level message window (never shown on desktop)
    m_hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW,
        kTrayWindowClass,
        L"XS Notify",
        WS_OVERLAPPED,
        0, 0, 0, 0,
        nullptr,
        nullptr,
        hInstance,
        this
    );
    if (!m_hwnd) return false;

    m_icon = static_cast<HICON>(LoadImageW(
        hInstance,
        MAKEINTRESOURCEW(IDI_APP_ICON),
        IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON),
        GetSystemMetrics(SM_CYSMICON),
        LR_DEFAULTCOLOR
    ));
    if (!m_icon) {
        m_icon = LoadIconW(nullptr, IDI_APPLICATION);
    }

    AddTrayIcon();
    return true;
}

void TrayIcon::Destroy() {
    RemoveTrayIcon();
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    if (m_icon) {
        DestroyIcon(m_icon);
        m_icon = nullptr;
    }
}

void TrayIcon::AddTrayIcon() {
    if (!m_hwnd) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = m_hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon = m_icon;
    wcsncpy_s(nid.szTip, L"XS Notify (SteamVR Dashboard)", _TRUNCATE);

    m_added = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
    if (m_added) {
        nid.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nid);
    }
}

void TrayIcon::RemoveTrayIcon() {
    if (!m_added || !m_hwnd) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = m_hwnd;
    nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    m_added = false;
}

void TrayIcon::SetTooltip(const std::wstring& tooltip) {
    if (!m_added || !m_hwnd) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = m_hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_TIP;
    wcsncpy_s(nid.szTip, tooltip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void TrayIcon::ShowContextMenu() {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    bool steamVrConnected = m_callbacks.isSteamVRConnected ? m_callbacks.isSteamVRConnected() : false;

    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"XS Notify (SteamVR Dashboard)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(
        menu,
        MF_STRING | (steamVrConnected ? MF_ENABLED : MF_GRAYED),
        ID_TRAY_OPEN_DASHBOARD,
        steamVrConnected ? L"Open in SteamVR Dashboard" : L"Waiting for SteamVR..."
    );
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT, L"Exit");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(m_hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, m_hwnd, nullptr);
    PostMessageW(m_hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

LRESULT CALLBACK TrayIcon::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    TrayIcon* self = reinterpret_cast<TrayIcon*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<TrayIcon*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    if (self) {
        if (self->m_taskbarCreatedMsg != 0 && msg == self->m_taskbarCreatedMsg) {
            self->AddTrayIcon();
            return 0;
        }
        if (msg == WM_TRAYICON) {
            const UINT eventId = LOWORD(lParam);
            if (eventId == WM_RBUTTONUP || eventId == WM_CONTEXTMENU || eventId == WM_LBUTTONUP) {
                self->ShowContextMenu();
            }
            return 0;
        }
        if (msg == WM_COMMAND) {
            switch (LOWORD(wParam)) {
            case ID_TRAY_OPEN_DASHBOARD:
                if (self->m_callbacks.onOpenDashboard) self->m_callbacks.onOpenDashboard();
                return 0;
            case ID_TRAY_EXIT:
                if (self->m_callbacks.onExit) self->m_callbacks.onExit();
                return 0;
            default:
                break;
            }
        }
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace xsnotify::ui
