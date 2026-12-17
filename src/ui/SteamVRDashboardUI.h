#pragma once

#include "models/XSNotifySettings.h"
#include "services/NotificationListenerService.h"
#include "services/SettingsManager.h"
#include "services/XSOverlayService.h"

#include <d3d11.h>
#include <openvr.h>
#include <wrl/client.h>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct ImFont;

namespace xsnotify::ui {

class SteamVRDashboardUI {
public:
    static constexpr uint32_t kOverlayWidth = 1200;
    static constexpr uint32_t kOverlayHeight = 760;

    SteamVRDashboardUI(
        services::SettingsManager& settingsManager,
        services::XSOverlayService& xsOverlayService,
        services::NotificationListenerService& listenerService,
        std::function<void()> onExitRequested
    );
    ~SteamVRDashboardUI();

    SteamVRDashboardUI(const SteamVRDashboardUI&) = delete;
    SteamVRDashboardUI& operator=(const SteamVRDashboardUI&) = delete;

    // Attempts to initialize OpenVR (VRApplication_Overlay), D3D11, and dashboard overlay.
    bool Initialize();
    void Shutdown();

    bool IsConnected() const { return m_vrInitialized; }
    bool IsOverlayVisible() const;
    void ShowDashboard();

    // Polls OpenVR system and overlay events. Returns false if SteamVR requested quit.
    bool PollEvents();

    // Renders UI to the offscreen D3D11 texture and submits to SteamVR ONLY when visible and needed.
    void RenderIfNeeded();

private:
    enum class Tab {
        Settings,
        Whitelist,
        Console,
        About
    };

    enum class KeyboardTarget {
        None,
        Host,
        Port,
        DefaultTimeout,
        ReadingSpeed,
        MinTimeout,
        MaxTimeout,
        AddApp
    };

    services::SettingsManager& m_settingsManager;
    services::XSOverlayService& m_xsOverlayService;
    services::NotificationListenerService& m_listenerService;
    std::function<void()> m_onExitRequested;

    bool m_vrInitialized = false;
    bool m_overlayVisible = false;
    vr::VROverlayHandle_t m_overlayHandle = vr::k_ulOverlayHandleInvalid;
    vr::VROverlayHandle_t m_thumbnailHandle = vr::k_ulOverlayHandleInvalid;

    // D3D11 offscreen rendering resources (no desktop swapchain)
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_context;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_renderTex;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_rtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_logoSrv;

    bool m_imguiInitialized = false;
    ImFont* m_uiFont = nullptr;
    ImFont* m_monoFont = nullptr;

    // UI state
    Tab m_activeTab = Tab::Settings;
    models::XSNotifySettings m_editSettings;
    char m_hostBuf[128]{};
    char m_newAppBuf[256]{};
    int m_selectedAppIndex = -1;
    bool m_autoScrollLogs = true;

    // Cached logs for zero-allocation steady-state rendering
    uint64_t m_cachedLogVersion = UINT64_MAX;
    std::vector<std::string> m_cachedLogs;

    // Dirty rendering tracking
    int m_dirtyFrames = 4;
    uint64_t m_lastRenderTickMs = 0;
    uint64_t m_savedBannerUntilMs = 0;
    std::string m_savedBannerText;
    KeyboardTarget m_keyboardTarget = KeyboardTarget::None;

    bool InitD3D11();
    bool InitImGui();
    bool LoadLogoTexture();
    void ApplyThemeStyle();
    void LoadEditableSettings();
    void OpenVRKeyboard(KeyboardTarget target, const char* description, const std::string& initialText);
    void ApplyKeyboardResult(const std::string& text);

    void DrawSidebar();
    void DrawSettingsTab();
    void DrawWhitelistTab();
    void DrawConsoleTab();
    void DrawAboutTab();

    static bool ToggleSwitch(const char* label, bool* v);
};

} // namespace xsnotify::ui
