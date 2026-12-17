#include "services/NotificationListenerService.h"
#include "services/SettingsManager.h"
#include "services/XSOverlayService.h"
#include "ui/SteamVRDashboardUI.h"
#include "ui/TrayIcon.h"

#include <windows.h>
#include <tlhelp32.h>
#include <winrt/base.h>
#include <atomic>

namespace {

bool IsProcessRunning(const wchar_t* exeName) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool found = false;
    if (Process32FirstW(snap, &entry)) {
        do {
            if (_wcsicmp(entry.szExeFile, exeName) == 0) {
                found = true;
                break;
            }
        } while (Process32NextW(snap, &entry));
    }
    CloseHandle(snap);
    return found;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    // Initialize WinRT / COM multi-threaded apartment for UserNotificationListener and WIC
    winrt::init_apartment(winrt::apartment_type::multi_threaded);

    // Ensure single running instance
    HANDLE instanceMutex = CreateMutexW(nullptr, TRUE, L"Local\\XSNotifyNativeSingleInstanceMutex");
    if (instanceMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(instanceMutex);
        return 0;
    }

    xsnotify::services::SettingsManager settingsManager;
    xsnotify::services::XSOverlayService xsOverlayService;
    xsnotify::services::NotificationListenerService listenerService(xsOverlayService, settingsManager);

    const auto initialSettings = settingsManager.GetSettings();
    xsOverlayService.Configure(initialSettings.host, initialSettings.port);

    if (listenerService.Initialize()) {
        listenerService.Start();
    }

    std::atomic<bool> running{true};

    xsnotify::ui::SteamVRDashboardUI dashboardUI(
        settingsManager,
        xsOverlayService,
        listenerService,
        [&running]() {
            running.store(false, std::memory_order_release);
            PostQuitMessage(0);
        }
    );

    xsnotify::ui::TrayIcon trayIcon;
    trayIcon.Create(
        hInstance,
        {
            .onOpenDashboard = [&dashboardUI]() { dashboardUI.ShowDashboard(); },
            .onExit = [&running]() {
                running.store(false, std::memory_order_release);
                PostQuitMessage(0);
            },
            .isSteamVRConnected = [&dashboardUI]() { return dashboardUI.IsConnected(); }
        }
    );

    uint64_t nextSteamVrRetryMs = 0;

    while (running.load(std::memory_order_acquire)) {
        // Drain Win32 tray messages
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                running.store(false, std::memory_order_release);
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!running.load(std::memory_order_acquire)) break;

        // Connect to SteamVR lazily when vrserver.exe is running (no desktop window shown)
        if (!dashboardUI.IsConnected()) {
            uint64_t nowMs = GetTickCount64();
            if (nowMs >= nextSteamVrRetryMs) {
                if (IsProcessRunning(L"vrserver.exe") && dashboardUI.Initialize()) {
                    trayIcon.SetTooltip(L"XS Notify - Active (SteamVR Connected)");
                } else {
                    nextSteamVrRetryMs = nowMs + 3000;
                    trayIcon.SetTooltip(L"XS Notify - Waiting for SteamVR");
                }
            }
        }

        if (dashboardUI.IsConnected()) {
            if (!dashboardUI.PollEvents()) {
                // SteamVR requested application exit (VREvent_Quit)
                break;
            }

            if (dashboardUI.IsOverlayVisible()) {
                dashboardUI.RenderIfNeeded();
                // Low-overhead pacing when dashboard is open (~16ms max wait, wakes instantly on Win32 msg)
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 16, QS_ALLINPUT);
            } else {
                // Dashboard closed: 0 GPU work, sleep up to 100ms waking immediately on Win32 tray messages
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 100, QS_ALLINPUT);
            }
        } else {
            // Waiting for SteamVR: sleep up to 500ms waking immediately on Win32 tray messages
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 500, QS_ALLINPUT);
        }
    }

    listenerService.Stop();
    dashboardUI.Shutdown();
    trayIcon.Destroy();

    if (instanceMutex) {
        CloseHandle(instanceMutex);
    }
    return 0;
}
