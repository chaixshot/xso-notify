#include "ui/SteamVRDashboardUI.h"
#include "models/XSOverlayMessage.h"
#include "services/SteamVRManager.h"
#include "utils/Utf8Utils.h"

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <shellapi.h>
#include <wincodec.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>

namespace xsnotify::ui {

namespace {

constexpr const char* kDashboardOverlayKey = "hamer.xsnotify.dashboard";
constexpr const char* kDashboardOverlayName = "XS Notify";

ImVec4 Rgba(uint8_t r, uint8_t g, uint8_t b, float a = 1.0f) {
    return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a);
}

ImGuiMouseButton MapVrMouseButton(uint32_t vrButton) {
    switch (vrButton) {
    case vr::VRMouseButton_Right:
        return ImGuiMouseButton_Right;
    case vr::VRMouseButton_Middle:
        return ImGuiMouseButton_Middle;
    case vr::VRMouseButton_Left:
    default:
        return ImGuiMouseButton_Left;
    }
}

} // namespace

SteamVRDashboardUI::SteamVRDashboardUI(
    services::SettingsManager& settingsManager,
    services::XSOverlayService& xsOverlayService,
    services::NotificationListenerService& listenerService,
    std::function<void()> onExitRequested
)
    : m_settingsManager(settingsManager),
      m_xsOverlayService(xsOverlayService),
      m_listenerService(listenerService),
      m_onExitRequested(std::move(onExitRequested)) {
    LoadEditableSettings();
}

SteamVRDashboardUI::~SteamVRDashboardUI() {
    Shutdown();
}

void SteamVRDashboardUI::LoadEditableSettings() {
    m_editSettings = m_settingsManager.GetSettings();
    std::snprintf(m_hostBuf, sizeof(m_hostBuf), "%s", m_editSettings.host.c_str());
}

bool SteamVRDashboardUI::Initialize() {
    if (m_vrInitialized) return true;

    vr::EVRInitError vrErr = vr::VRInitError_None;
    vr::VR_Init(&vrErr, vr::VRApplication_Overlay);
    if (vrErr != vr::VRInitError_None || !vr::VROverlay()) {
        return false;
    }

    m_vrInitialized = true;

    if (!InitD3D11()) {
        Shutdown();
        return false;
    }

    if (!InitImGui()) {
        Shutdown();
        return false;
    }

    LoadLogoTexture();

    vr::EVROverlayError overlayErr = vr::VROverlay()->CreateDashboardOverlay(
        kDashboardOverlayKey,
        kDashboardOverlayName,
        &m_overlayHandle,
        &m_thumbnailHandle
    );
    if (overlayErr != vr::VROverlayError_None || m_overlayHandle == vr::k_ulOverlayHandleInvalid) {
        m_listenerService.AppendExternalLog(std::format("[STEAMVR ERROR] CreateDashboardOverlay failed ({}).", static_cast<int>(overlayErr)));
        Shutdown();
        return false;
    }

    vr::VROverlay()->SetOverlayWidthInMeters(m_overlayHandle, 2.2f);
    vr::VROverlay()->SetOverlayInputMethod(m_overlayHandle, vr::VROverlayInputMethod_Mouse);
    vr::VROverlay()->SetOverlayFlag(m_overlayHandle, vr::VROverlayFlags_SendVRDiscreteScrollEvents, true);

    vr::HmdVector2_t mouseScale{
        static_cast<float>(kOverlayWidth),
        static_cast<float>(kOverlayHeight)
    };
    vr::VROverlay()->SetOverlayMouseScale(m_overlayHandle, &mouseScale);

    // Load thumbnail icon for SteamVR dashboard bar
    std::filesystem::path iconPath = utils::GetExeDirectory() / L"assets" / L"128x128.png";
    if (std::filesystem::exists(iconPath) && m_thumbnailHandle != vr::k_ulOverlayHandleInvalid) {
        std::string iconPathUtf8 = utils::WideToUtf8(iconPath.wstring());
        vr::VROverlay()->SetOverlayFromFile(m_thumbnailHandle, iconPathUtf8.c_str());
    }

    // Register auto-launch manifest with active SteamVR session
    services::SteamVRManager::UpdateAutoLaunch(m_editSettings.startWithSteamVR, true);

    m_overlayVisible = vr::VROverlay()->IsOverlayVisible(m_overlayHandle);
    m_dirtyFrames = 4;
    // Submit initial overlay texture immediately so opening the dashboard has zero blank frame
    {
        bool prevVisible = m_overlayVisible;
        m_overlayVisible = true;
        RenderIfNeeded();
        m_overlayVisible = prevVisible;
    }
    m_listenerService.AppendExternalLog("[STEAMVR OK] SteamVR dashboard overlay initialized.");
    return true;
}

void SteamVRDashboardUI::Shutdown() {
    if (m_imguiInitialized) {
        ImGui_ImplDX11_Shutdown();
        ImGui::DestroyContext();
        m_imguiInitialized = false;
        m_uiFont = nullptr;
        m_monoFont = nullptr;
    }

    m_logoSrv.Reset();
    m_rtv.Reset();
    m_renderTex.Reset();
    m_context.Reset();
    m_device.Reset();

    if (m_vrInitialized) {
        if (vr::VROverlay() && m_overlayHandle != vr::k_ulOverlayHandleInvalid) {
            vr::VROverlay()->DestroyOverlay(m_overlayHandle);
        }
        m_overlayHandle = vr::k_ulOverlayHandleInvalid;
        m_thumbnailHandle = vr::k_ulOverlayHandleInvalid;
        vr::VR_Shutdown();
        m_vrInitialized = false;
    }
    m_overlayVisible = false;
}

bool SteamVRDashboardUI::InitD3D11() {
    UINT createFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL featureLevels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0
    };
    D3D_FEATURE_LEVEL chosenLevel{};

    HRESULT hr = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        createFlags,
        featureLevels,
        ARRAYSIZE(featureLevels),
        D3D11_SDK_VERSION,
        m_device.GetAddressOf(),
        &chosenLevel,
        m_context.GetAddressOf()
    );
    if (FAILED(hr)) {
        return false;
    }

    D3D11_TEXTURE2D_DESC texDesc{};
    texDesc.Width = kOverlayWidth;
    texDesc.Height = kOverlayHeight;
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

    hr = m_device->CreateTexture2D(&texDesc, nullptr, m_renderTex.GetAddressOf());
    if (FAILED(hr)) return false;

    hr = m_device->CreateRenderTargetView(m_renderTex.Get(), nullptr, m_rtv.GetAddressOf());
    return SUCCEEDED(hr);
}

bool SteamVRDashboardUI::InitImGui() {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = ImVec2(static_cast<float>(kOverlayWidth), static_cast<float>(kOverlayHeight));
    io.MouseDrawCursor = false; // SteamVR draws the controller laser cursor

    const char* segoePath = "C:\\Windows\\Fonts\\segoeui.ttf";
    const char* consolasPath = "C:\\Windows\\Fonts\\consola.ttf";
    if (std::filesystem::exists(segoePath)) {
        m_uiFont = io.Fonts->AddFontFromFileTTF(segoePath, 21.0f);
    } else {
        ImFontConfig cfg;
        cfg.SizePixels = 18.0f;
        m_uiFont = io.Fonts->AddFontDefault(&cfg);
    }
    if (std::filesystem::exists(consolasPath)) {
        m_monoFont = io.Fonts->AddFontFromFileTTF(consolasPath, 17.0f);
    } else {
        m_monoFont = m_uiFont;
    }

    ApplyThemeStyle();

    if (!ImGui_ImplDX11_Init(m_device.Get(), m_context.Get())) {
        ImGui::DestroyContext();
        return false;
    }

    m_imguiInitialized = true;
    return true;
}

bool SteamVRDashboardUI::LoadLogoTexture() {
    std::filesystem::path pngPath = utils::GetExeDirectory() / L"assets" / L"128x128.png";
    if (!std::filesystem::exists(pngPath)) return false;

    Microsoft::WRL::ComPtr<IWICImagingFactory> wicFactory;
    HRESULT hr = CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(wicFactory.GetAddressOf())
    );
    if (FAILED(hr)) return false;

    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    hr = wicFactory->CreateDecoderFromFilename(
        pngPath.c_str(),
        nullptr,
        GENERIC_READ,
        WICDecodeMetadataCacheOnLoad,
        decoder.GetAddressOf()
    );
    if (FAILED(hr)) return false;

    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, frame.GetAddressOf());
    if (FAILED(hr)) return false;

    Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
    hr = wicFactory->CreateFormatConverter(converter.GetAddressOf());
    if (FAILED(hr)) return false;

    hr = converter->Initialize(
        frame.Get(),
        GUID_WICPixelFormat32bppRGBA,
        WICBitmapDitherTypeNone,
        nullptr,
        0.0,
        WICBitmapPaletteTypeCustom
    );
    if (FAILED(hr)) return false;

    UINT width = 0, height = 0;
    converter->GetSize(&width, &height);
    if (width == 0 || height == 0) return false;

    std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4);
    hr = converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(pixels.size()), pixels.data());
    if (FAILED(hr)) return false;

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem = pixels.data();
    initData.SysMemPitch = width * 4;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> logoTex;
    hr = m_device->CreateTexture2D(&desc, &initData, logoTex.GetAddressOf());
    if (FAILED(hr)) return false;

    hr = m_device->CreateShaderResourceView(logoTex.Get(), nullptr, m_logoSrv.GetAddressOf());
    return SUCCEEDED(hr);
}

void SteamVRDashboardUI::ApplyThemeStyle() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowPadding = ImVec2(0.0f, 0.0f);
    style.FramePadding = ImVec2(12.0f, 8.0f);
    style.CellPadding = ImVec2(8.0f, 6.0f);
    style.ItemSpacing = ImVec2(12.0f, 10.0f);
    style.ScrollbarSize = 14.0f;
    style.WindowRounding = 0.0f;
    style.ChildRounding = 10.0f;
    style.FrameRounding = 6.0f;
    style.GrabRounding = 6.0f;
    style.ScrollbarRounding = 8.0f;
    style.ChildBorderSize = 1.0f;
    style.FrameBorderSize = 1.0f;

    ImVec4* colors = style.Colors;
    colors[ImGuiCol_Text] = Rgba(241, 245, 249);
    colors[ImGuiCol_TextDisabled] = Rgba(148, 163, 184);
    colors[ImGuiCol_WindowBg] = Rgba(20, 22, 27);
    colors[ImGuiCol_ChildBg] = Rgba(28, 32, 41);
    colors[ImGuiCol_Border] = Rgba(48, 54, 68);
    colors[ImGuiCol_FrameBg] = Rgba(36, 41, 52);
    colors[ImGuiCol_FrameBgHovered] = Rgba(48, 55, 70);
    colors[ImGuiCol_FrameBgActive] = Rgba(59, 68, 86);
    colors[ImGuiCol_Button] = Rgba(44, 50, 64);
    colors[ImGuiCol_ButtonHovered] = Rgba(59, 68, 86);
    colors[ImGuiCol_ButtonActive] = Rgba(37, 99, 235);
    colors[ImGuiCol_Header] = Rgba(59, 130, 246, 0.30f);
    colors[ImGuiCol_HeaderHovered] = Rgba(59, 130, 246, 0.45f);
    colors[ImGuiCol_HeaderActive] = Rgba(59, 130, 246, 0.65f);
    colors[ImGuiCol_ScrollbarBg] = Rgba(22, 25, 32);
    colors[ImGuiCol_ScrollbarGrab] = Rgba(71, 85, 105);
    colors[ImGuiCol_ScrollbarGrabHovered] = Rgba(100, 116, 139);
    colors[ImGuiCol_ScrollbarGrabActive] = Rgba(148, 163, 184);
    colors[ImGuiCol_Separator] = Rgba(48, 54, 68);
}

bool SteamVRDashboardUI::IsOverlayVisible() const {
    return m_vrInitialized && m_overlayVisible;
}

void SteamVRDashboardUI::ShowDashboard() {
    if (m_vrInitialized && vr::VROverlay()) {
        vr::VROverlay()->ShowDashboard(kDashboardOverlayKey);
    }
}

bool SteamVRDashboardUI::PollEvents() {
    if (!m_vrInitialized) return true;

    // 1. Poll global VR events (quit / runtime shutdown)
    if (vr::VRSystem()) {
        vr::VREvent_t sysEv{};
        while (vr::VRSystem()->PollNextEvent(&sysEv, sizeof(sysEv))) {
            if (sysEv.eventType == vr::VREvent_Quit) {
                vr::VRSystem()->AcknowledgeQuit_Exiting();
                return false;
            }
        }
    }

    if (!vr::VROverlay() || m_overlayHandle == vr::k_ulOverlayHandleInvalid) {
        return true;
    }

    // 2. Poll overlay-specific input and visibility events
    ImGuiIO& io = ImGui::GetIO();
    vr::VREvent_t ev{};
    while (vr::VROverlay()->PollNextOverlayEvent(m_overlayHandle, &ev, sizeof(ev))) {
        switch (ev.eventType) {
        case vr::VREvent_OverlayShown:
            m_overlayVisible = true;
            m_dirtyFrames = 4;
            break;

        case vr::VREvent_OverlayHidden:
            m_overlayVisible = false;
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            break;

        case vr::VREvent_MouseMove: {
            float x = ev.data.mouse.x;
            float y = static_cast<float>(kOverlayHeight) - ev.data.mouse.y;
            io.AddMousePosEvent(x, y);
            m_dirtyFrames = std::max(m_dirtyFrames, 3);
            break;
        }

        case vr::VREvent_MouseButtonDown:
            io.AddMouseButtonEvent(MapVrMouseButton(ev.data.mouse.button), true);
            m_dirtyFrames = std::max(m_dirtyFrames, 3);
            break;

        case vr::VREvent_MouseButtonUp:
            io.AddMouseButtonEvent(MapVrMouseButton(ev.data.mouse.button), false);
            m_dirtyFrames = std::max(m_dirtyFrames, 3);
            break;

        case vr::VREvent_ScrollDiscrete:
        case vr::VREvent_ScrollSmooth:
            io.AddMouseWheelEvent(ev.data.scroll.xdelta, ev.data.scroll.ydelta);
            m_dirtyFrames = std::max(m_dirtyFrames, 3);
            break;

        case vr::VREvent_KeyboardCharInput:
            for (char c : ev.data.keyboard.cNewInput) {
                if (c == '\0') break;
                if (c == '\b') {
                    io.AddKeyEvent(ImGuiKey_Backspace, true);
                    io.AddKeyEvent(ImGuiKey_Backspace, false);
                } else {
                    io.AddInputCharacter(static_cast<unsigned char>(c));
                }
            }
            m_dirtyFrames = std::max(m_dirtyFrames, 3);
            break;

        case vr::VREvent_KeyboardDone: {
            char buf[512]{};
            vr::VROverlay()->GetKeyboardText(buf, sizeof(buf));
            ApplyKeyboardResult(buf);
            m_keyboardTarget = KeyboardTarget::None;
            m_dirtyFrames = std::max(m_dirtyFrames, 4);
            break;
        }

        case vr::VREvent_KeyboardClosed:
            m_keyboardTarget = KeyboardTarget::None;
            m_dirtyFrames = std::max(m_dirtyFrames, 2);
            break;

        default:
            break;
        }
    }

    // Keep visibility accurate even if shown/hidden externally
    bool currentlyVisible = vr::VROverlay()->IsOverlayVisible(m_overlayHandle);
    if (currentlyVisible != m_overlayVisible) {
        m_overlayVisible = currentlyVisible;
        if (m_overlayVisible) m_dirtyFrames = 4;
    }

    return true;
}

void SteamVRDashboardUI::OpenVRKeyboard(KeyboardTarget target, const char* description, const std::string& initialText) {
    if (!m_vrInitialized || !vr::VROverlay()) return;
    m_keyboardTarget = target;
    vr::VROverlay()->ShowKeyboardForOverlay(
        m_overlayHandle,
        vr::k_EGamepadTextInputModeNormal,
        vr::k_EGamepadTextInputLineModeSingleLine,
        0,
        description,
        256,
        initialText.c_str(),
        0
    );
}

void SteamVRDashboardUI::ApplyKeyboardResult(const std::string& text) {
    try {
        switch (m_keyboardTarget) {
        case KeyboardTarget::Host:
            std::snprintf(m_hostBuf, sizeof(m_hostBuf), "%s", text.c_str());
            m_editSettings.host = m_hostBuf;
            break;
        case KeyboardTarget::Port:
            if (!text.empty()) m_editSettings.port = std::clamp(std::stoi(text), 1, 65535);
            break;
        case KeyboardTarget::DefaultTimeout:
            if (!text.empty()) m_editSettings.defaultTimeout = std::clamp(std::stof(text), 0.5f, 600.0f);
            break;
        case KeyboardTarget::ReadingSpeed:
            if (!text.empty()) m_editSettings.readingSpeed = std::clamp(std::stof(text), 10.0f, 2000.0f);
            break;
        case KeyboardTarget::MinTimeout:
            if (!text.empty()) m_editSettings.minTimeout = std::clamp(std::stof(text), 0.5f, 600.0f);
            break;
        case KeyboardTarget::MaxTimeout:
            if (!text.empty()) m_editSettings.maxTimeout = std::clamp(std::stof(text), 0.5f, 600.0f);
            break;
        case KeyboardTarget::AddApp:
            std::snprintf(m_newAppBuf, sizeof(m_newAppBuf), "%s", text.c_str());
            break;
        case KeyboardTarget::None:
        default:
            break;
        }
    } catch (...) {
        // Ignore malformed numeric keyboard input
    }
}

void SteamVRDashboardUI::RenderIfNeeded() {
    if (!m_vrInitialized || !m_imguiInitialized || !m_overlayVisible) {
        return;
    }

    uint64_t nowMs = GetTickCount64();

    // Refresh logs if version changed
    uint64_t logVer = m_listenerService.GetLogVersion();
    if (logVer != m_cachedLogVersion) {
        m_cachedLogVersion = logVer;
        m_cachedLogs = m_listenerService.GetLogSnapshot();
        if (m_activeTab == Tab::Console) {
            m_dirtyFrames = std::max(m_dirtyFrames, 2);
        }
    }

    // Keep banner updates fresh until timer expires
    if (m_savedBannerUntilMs > 0 && nowMs >= m_savedBannerUntilMs) {
        m_savedBannerUntilMs = 0;
        m_savedBannerText.clear();
        m_dirtyFrames = std::max(m_dirtyFrames, 2);
    }

    if (m_dirtyFrames <= 0) {
        return;
    }

    vr::VROverlay()->WaitFrameSync(50);

    ImGuiIO& io = ImGui::GetIO();
    float dt = (m_lastRenderTickMs == 0)
        ? (1.0f / 60.0f)
        : std::clamp(static_cast<float>(nowMs - m_lastRenderTickMs) / 1000.0f, 1.0f / 144.0f, 0.25f);
    io.DeltaTime = dt;
    m_lastRenderTickMs = nowMs;

    ImGui_ImplDX11_NewFrame();
    ImGui::NewFrame();

    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(static_cast<float>(kOverlayWidth), static_cast<float>(kOverlayHeight)));
    ImGui::Begin(
        "XSNotifyDashboardRoot",
        nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings
    );

    // Layout: left sidebar (260px) + right content pane
    ImGui::BeginChild("SidebarPane", ImVec2(260.0f, 0.0f), ImGuiChildFlags_None);
    DrawSidebar();
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 0.0f);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, Rgba(20, 22, 27));
    ImGui::BeginChild("MainContentPane", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(28.0f, 24.0f));
    ImGui::BeginChild("ContentInner", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AlwaysUseWindowPadding);
    switch (m_activeTab) {
    case Tab::Settings:
        DrawSettingsTab();
        break;
    case Tab::Whitelist:
        DrawWhitelistTab();
        break;
    case Tab::Console:
        DrawConsoleTab();
        break;
    case Tab::About:
        DrawAboutTab();
        break;
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::End();
    ImGui::Render();

    const float clearColor[4] = {0.078f, 0.086f, 0.106f, 1.0f};
    D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(kOverlayWidth), static_cast<float>(kOverlayHeight), 0.0f, 1.0f};
    m_context->OMSetRenderTargets(1, m_rtv.GetAddressOf(), nullptr);
    m_context->RSSetViewports(1, &vp);
    m_context->ClearRenderTargetView(m_rtv.Get(), clearColor);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    m_context->Flush();

    vr::Texture_t vrTex{};
    vrTex.handle = m_renderTex.Get();
    vrTex.eType = vr::TextureType_DirectX;
    vrTex.eColorSpace = vr::ColorSpace_Auto;
    vr::VROverlay()->SetOverlayTexture(m_overlayHandle, &vrTex);

    --m_dirtyFrames;
}

void SteamVRDashboardUI::DrawSidebar() {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, Rgba(27, 30, 38));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f, 22.0f));
    ImGui::BeginChild("SidebarInner", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AlwaysUseWindowPadding);

    // Header
    if (m_logoSrv) {
        ImGui::Image(reinterpret_cast<ImTextureID>(m_logoSrv.Get()), ImVec2(36.0f, 36.0f));
        ImGui::SameLine(0.0f, 12.0f);
    }
    ImGui::BeginGroup();
    ImGui::TextUnformatted("XS Notify");
    ImGui::PushStyleColor(ImGuiCol_Text, Rgba(148, 163, 184));
    ImGui::TextUnformatted("SteamVR Dashboard");
    ImGui::PopStyleColor();
    ImGui::EndGroup();

    ImGui::Dummy(ImVec2(0.0f, 8.0f));

    // Status pill
    const bool running = m_listenerService.IsRunning();
    const bool allowed = m_listenerService.IsAccessAllowed();
    ImVec4 statusColor = running ? Rgba(34, 197, 94) : (allowed ? Rgba(245, 158, 11) : Rgba(239, 68, 68));
    const char* statusLabel = running ? "Listener: Active (Event)" : (allowed ? "Listener: Idle" : "Listener: Access Denied");
    ImGui::PushStyleColor(ImGuiCol_Text, statusColor);
    ImGui::Text("  %s", statusLabel);
    ImGui::PopStyleColor();

    ImGui::Dummy(ImVec2(0.0f, 12.0f));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0.0f, 8.0f));

    auto navButton = [this](const char* label, Tab tab) {
        bool selected = (m_activeTab == tab);
        if (selected) {
            ImGui::PushStyleColor(ImGuiCol_Button, Rgba(59, 130, 246));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Rgba(96, 165, 250));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, Rgba(37, 99, 235));
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Rgba(44, 50, 64));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, Rgba(59, 68, 86));
        }
        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
        if (ImGui::Button(label, ImVec2(-1.0f, 42.0f))) {
            m_activeTab = tab;
            m_dirtyFrames = std::max(m_dirtyFrames, 3);
        }
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(3);
    };

    navButton("  Settings", Tab::Settings);
    navButton("  Whitelist / Blacklist", Tab::Whitelist);
    navButton("  Console Logs", Tab::Console);
    navButton("  About", Tab::About);

    // Bottom action buttons
    float availY = ImGui::GetContentRegionAvail().y;
    if (availY > 110.0f) {
        ImGui::Dummy(ImVec2(0.0f, availY - 110.0f));
    }
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0.0f, 6.0f));

    if (ImGui::Button("Send Test Toast", ImVec2(-1.0f, 38.0f))) {
        auto s = m_settingsManager.GetSettings();
        m_xsOverlayService.Configure(s.host, s.port);
        models::XSOverlayMessage msg;
        msg.timeout = s.defaultTimeout;
        msg.title = "XS Notify Test";
        msg.content = "SteamVR Dashboard test notification.";
        msg.sourceApp = "XS Notify";
        bool ok = m_xsOverlayService.SendNotification(msg);
        m_listenerService.AppendExternalLog(ok ? "[TEST] Sent test notification to XSOverlay." : "[TEST ERROR] Failed to send test notification.");
        m_savedBannerText = ok ? "Test notification sent!" : "Failed to send test packet";
        m_savedBannerUntilMs = GetTickCount64() + 2500;
        m_dirtyFrames = std::max(m_dirtyFrames, 3);
    }

    ImGui::PushStyleColor(ImGuiCol_Button, Rgba(127, 29, 29, 0.7f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Rgba(185, 28, 28, 0.9f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Rgba(153, 27, 27));
    if (ImGui::Button("Exit XS Notify", ImVec2(-1.0f, 38.0f))) {
        if (m_onExitRequested) m_onExitRequested();
    }
    ImGui::PopStyleColor(3);

    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

bool SteamVRDashboardUI::ToggleSwitch(const char* label, bool* v) {
    ImGui::PushID(label);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* drawList = ImGui::GetWindowDrawList();

    const float height = 26.0f;
    const float width = 48.0f;
    const float radius = height * 0.5f;

    bool clicked = ImGui::InvisibleButton("##toggle", ImVec2(width, height));
    if (clicked) {
        *v = !*v;
    }

    ImU32 bgCol = *v
        ? (ImGui::IsItemHovered() ? IM_COL32(96, 165, 250, 255) : IM_COL32(59, 130, 246, 255))
        : (ImGui::IsItemHovered() ? IM_COL32(71, 85, 105, 255) : IM_COL32(51, 65, 85, 255));

    drawList->AddRectFilled(p, ImVec2(p.x + width, p.y + height), bgCol, radius);
    float knobX = *v ? (p.x + width - radius) : (p.x + radius);
    drawList->AddCircleFilled(ImVec2(knobX, p.y + radius), radius - 3.5f, IM_COL32(255, 255, 255, 255));

    ImGui::PopID();
    return clicked;
}

void SteamVRDashboardUI::DrawSettingsTab() {
    ImGui::TextUnformatted("Settings");
    if (!m_savedBannerText.empty()) {
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, Rgba(34, 197, 94));
        ImGui::Text("  - %s", m_savedBannerText.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::Dummy(ImVec2(0.0f, 8.0f));

    constexpr ImGuiChildFlags kCardFlags =
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding;

    // General Settings Card
    ImGui::PushStyleColor(ImGuiCol_Text, Rgba(148, 163, 184));
    ImGui::TextUnformatted("GENERAL SETTINGS");
    ImGui::PopStyleColor();

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f, 14.0f));
    ImGui::BeginChild("GeneralCard", ImVec2(-1.0f, 0.0f), kCardFlags);
    float cardRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    ImGui::BeginGroup();
    {
        ImGui::TextUnformatted("Dynamic Timeout");
        ImGui::PushStyleColor(ImGuiCol_Text, Rgba(148, 163, 184));
        ImGui::TextUnformatted("Adjust display duration based on text length.");
        ImGui::PopStyleColor();
    }
    ImGui::EndGroup();
    ImGui::SameLine(cardRight - 48.0f);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 8.0f);
    if (ToggleSwitch("DynamicTimeout", &m_editSettings.dynamicTimeout)) {
        m_dirtyFrames = std::max(m_dirtyFrames, 3);
    }

    ImGui::Separator();

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("XSOverlay Host");
    ImGui::SameLine(cardRight - 220.0f);
    ImGui::SetNextItemWidth(220.0f);
    if (ImGui::InputText("##Host", m_hostBuf, sizeof(m_hostBuf))) {
        m_editSettings.host = m_hostBuf;
        m_dirtyFrames = std::max(m_dirtyFrames, 2);
    }
    if (ImGui::IsItemActivated()) {
        OpenVRKeyboard(KeyboardTarget::Host, "XSOverlay Host", m_hostBuf);
    }

    ImGui::Separator();

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("XSOverlay Port");
    ImGui::SameLine(cardRight - 220.0f);
    ImGui::SetNextItemWidth(220.0f);
    if (ImGui::InputInt("##Port", &m_editSettings.port, 1, 10)) {
        m_editSettings.port = std::clamp(m_editSettings.port, 1, 65535);
        m_dirtyFrames = std::max(m_dirtyFrames, 2);
    }
    if (ImGui::IsItemActivated()) {
        OpenVRKeyboard(KeyboardTarget::Port, "XSOverlay Port", std::to_string(m_editSettings.port));
    }
    ImGui::EndChild();

    ImGui::Dummy(ImVec2(0.0f, 8.0f));

    // Timeout & Reading Speed Card
    ImGui::PushStyleColor(ImGuiCol_Text, Rgba(148, 163, 184));
    ImGui::TextUnformatted("TIMEOUT & READING SPEED");
    ImGui::PopStyleColor();

    ImGui::BeginChild("TimeoutCard", ImVec2(-1.0f, 0.0f), kCardFlags);
    float timeoutRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    auto floatRow = [this, timeoutRight](const char* title, const char* id, float* val, float minV, float maxV, KeyboardTarget kb) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(title);
        ImGui::SameLine(timeoutRight - 220.0f);
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::InputFloat(id, val, 0.5f, 5.0f, "%.1f")) {
            *val = std::clamp(*val, minV, maxV);
            m_dirtyFrames = std::max(m_dirtyFrames, 2);
        }
        if (ImGui::IsItemActivated()) {
            OpenVRKeyboard(kb, title, std::format("{:.1f}", *val));
        }
    };

    floatRow("Default Timeout (seconds)", "##DefTimeout", &m_editSettings.defaultTimeout, 0.5f, 600.0f, KeyboardTarget::DefaultTimeout);
    ImGui::Separator();
    floatRow("Reading Speed (WPM)", "##ReadSpeed", &m_editSettings.readingSpeed, 10.0f, 2000.0f, KeyboardTarget::ReadingSpeed);
    ImGui::Separator();
    floatRow("Minimum Timeout (seconds)", "##MinTimeout", &m_editSettings.minTimeout, 0.5f, 600.0f, KeyboardTarget::MinTimeout);
    ImGui::Separator();
    floatRow("Maximum Timeout (seconds)", "##MaxTimeout", &m_editSettings.maxTimeout, 0.5f, 600.0f, KeyboardTarget::MaxTimeout);
    ImGui::EndChild();

    ImGui::Dummy(ImVec2(0.0f, 8.0f));

    // SteamVR Startup Card
    ImGui::PushStyleColor(ImGuiCol_Text, Rgba(148, 163, 184));
    ImGui::TextUnformatted("STEAMVR");
    ImGui::PopStyleColor();

    ImGui::BeginChild("SteamVRCard", ImVec2(-1.0f, 0.0f), kCardFlags);
    float vrRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    ImGui::BeginGroup();
    ImGui::TextUnformatted("Start with SteamVR");
    ImGui::PushStyleColor(ImGuiCol_Text, Rgba(148, 163, 184));
    ImGui::TextUnformatted("Automatically launch XS Notify when SteamVR starts.");
    ImGui::PopStyleColor();
    ImGui::EndGroup();
    ImGui::SameLine(vrRight - 48.0f);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 8.0f);
    if (ToggleSwitch("StartWithSteamVR", &m_editSettings.startWithSteamVR)) {
        m_dirtyFrames = std::max(m_dirtyFrames, 3);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    ImGui::Dummy(ImVec2(0.0f, 8.0f));

    ImGui::PushStyleColor(ImGuiCol_Button, Rgba(59, 130, 246));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Rgba(96, 165, 250));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Rgba(37, 99, 235));
    if (ImGui::Button("Save Settings", ImVec2(170.0f, 40.0f))) {
        m_editSettings.host = m_hostBuf;
        if (m_editSettings.minTimeout > m_editSettings.maxTimeout) {
            std::swap(m_editSettings.minTimeout, m_editSettings.maxTimeout);
        }
        m_settingsManager.SaveSettings(m_editSettings);
        m_xsOverlayService.Configure(m_editSettings.host, m_editSettings.port);
        services::SteamVRManager::UpdateAutoLaunch(m_editSettings.startWithSteamVR, true);
        m_listenerService.AppendExternalLog("[SETTINGS] Saved configuration.");
        m_savedBannerText = "Settings saved!";
        m_savedBannerUntilMs = GetTickCount64() + 2500;
        m_dirtyFrames = std::max(m_dirtyFrames, 3);
    }
    ImGui::PopStyleColor(3);
}

void SteamVRDashboardUI::DrawWhitelistTab() {
    ImGui::TextUnformatted("Whitelist / Blacklist");
    if (!m_savedBannerText.empty()) {
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, Rgba(34, 197, 94));
        ImGui::Text("  - %s", m_savedBannerText.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::Dummy(ImVec2(0.0f, 8.0f));

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f, 14.0f));
    ImGui::BeginChild(
        "FilterCard",
        ImVec2(-1.0f, 0.0f),
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding
    );
    float filterRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    ImGui::BeginGroup();
    ImGui::TextUnformatted("Use Whitelist Mode");
    ImGui::PushStyleColor(ImGuiCol_Text, Rgba(148, 163, 184));
    ImGui::TextUnformatted("Only allow listed apps (when off, listed apps are blocked).");
    ImGui::PopStyleColor();
    ImGui::EndGroup();
    ImGui::SameLine(filterRight - 48.0f);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 8.0f);
    if (ToggleSwitch("IsWhitelist", &m_editSettings.isWhitelist)) {
        m_dirtyFrames = std::max(m_dirtyFrames, 3);
    }

    ImGui::Separator();
    ImGui::TextUnformatted("App List (Package ID or App Name)");

    ImGui::PushStyleColor(ImGuiCol_ChildBg, Rgba(20, 22, 27));
    ImGui::BeginChild("AppListChild", ImVec2(-1.0f, 340.0f), ImGuiChildFlags_Borders);
    for (int i = 0; i < static_cast<int>(m_editSettings.appList.size()); ++i) {
        bool selected = (m_selectedAppIndex == i);
        if (ImGui::Selectable(m_editSettings.appList[static_cast<size_t>(i)].c_str(), selected, 0, ImVec2(0.0f, 28.0f))) {
            m_selectedAppIndex = i;
            m_dirtyFrames = std::max(m_dirtyFrames, 2);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 300.0f);
    if (ImGui::InputTextWithHint("##NewApp", "e.g. Discord or Zen Browser", m_newAppBuf, sizeof(m_newAppBuf))) {
        m_dirtyFrames = std::max(m_dirtyFrames, 2);
    }
    if (ImGui::IsItemActivated()) {
        OpenVRKeyboard(KeyboardTarget::AddApp, "App Package ID or Display Name", m_newAppBuf);
    }

    ImGui::SameLine();
    if (ImGui::Button("Add App", ImVec2(120.0f, 36.0f))) {
        std::string app = m_newAppBuf;
        // Trim whitespace
        while (!app.empty() && std::isspace(static_cast<unsigned char>(app.front()))) app.erase(app.begin());
        while (!app.empty() && std::isspace(static_cast<unsigned char>(app.back()))) app.pop_back();
        if (!app.empty() &&
            std::find(m_editSettings.appList.begin(), m_editSettings.appList.end(), app) == m_editSettings.appList.end()) {
            m_editSettings.appList.push_back(std::move(app));
            m_newAppBuf[0] = '\0';
            m_dirtyFrames = std::max(m_dirtyFrames, 3);
        }
    }

    ImGui::SameLine();
    if (ImGui::Button("Remove Selected", ImVec2(156.0f, 36.0f))) {
        if (m_selectedAppIndex >= 0 && m_selectedAppIndex < static_cast<int>(m_editSettings.appList.size())) {
            m_editSettings.appList.erase(m_editSettings.appList.begin() + m_selectedAppIndex);
            m_selectedAppIndex = -1;
            m_dirtyFrames = std::max(m_dirtyFrames, 3);
        }
    }

    ImGui::EndChild();
    ImGui::PopStyleVar();

    ImGui::Dummy(ImVec2(0.0f, 10.0f));

    ImGui::PushStyleColor(ImGuiCol_Button, Rgba(59, 130, 246));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Rgba(96, 165, 250));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Rgba(37, 99, 235));
    if (ImGui::Button("Save Changes", ImVec2(170.0f, 40.0f))) {
        m_settingsManager.SaveSettings(m_editSettings);
        m_listenerService.AppendExternalLog("[FILTER] Saved whitelist/blacklist changes.");
        m_savedBannerText = "Filter changes saved!";
        m_savedBannerUntilMs = GetTickCount64() + 2500;
        m_dirtyFrames = std::max(m_dirtyFrames, 3);
    }
    ImGui::PopStyleColor(3);
}

void SteamVRDashboardUI::DrawConsoleTab() {
    float consoleRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    ImGui::TextUnformatted("Console Logs");
    ImGui::SameLine(consoleRight - 280.0f);
    if (ImGui::Checkbox("Auto-scroll", &m_autoScrollLogs)) {
        m_dirtyFrames = std::max(m_dirtyFrames, 2);
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear Logs", ImVec2(130.0f, 34.0f))) {
        m_listenerService.ClearLogs();
        m_cachedLogs.clear();
        m_cachedLogVersion = m_listenerService.GetLogVersion();
        m_dirtyFrames = std::max(m_dirtyFrames, 3);
    }

    ImGui::Dummy(ImVec2(0.0f, 8.0f));

    ImGui::BeginChild("LogsContainer", ImVec2(-1.0f, -1.0f), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    if (m_monoFont) ImGui::PushFont(m_monoFont);
    for (const auto& line : m_cachedLogs) {
        ImGui::TextUnformatted(line.c_str());
    }
    if (m_autoScrollLogs && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 20.0f) {
        ImGui::SetScrollHereY(1.0f);
    }
    if (m_monoFont) ImGui::PopFont();
    ImGui::EndChild();
}

void SteamVRDashboardUI::DrawAboutTab() {
    ImGui::TextUnformatted("About");
    ImGui::Dummy(ImVec2(0.0f, 8.0f));

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f, 20.0f));
    ImGui::BeginChild(
        "AboutCard",
        ImVec2(-1.0f, 0.0f),
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding
    );
    ImGui::BeginGroup();

    if (m_logoSrv) {
        ImGui::Image(reinterpret_cast<ImTextureID>(m_logoSrv.Get()), ImVec2(48.0f, 48.0f));
        ImGui::SameLine(0.0f, 16.0f);
    }
    ImGui::BeginGroup();
    ImGui::TextUnformatted("XS Notify");
    ImGui::PushStyleColor(ImGuiCol_Text, Rgba(148, 163, 184));
    ImGui::Text("Version %s (Native C++ / SteamVR Dashboard)", XSONOTIFY_VERSION);
    ImGui::PopStyleColor();
    ImGui::EndGroup();

    ImGui::Dummy(ImVec2(0.0f, 14.0f));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 780.0f);
    ImGui::TextUnformatted(
        "XS Notify is a lightweight native C++ SteamVR dashboard overlay that listens for Windows "
        "desktop toast notifications via OS events and pushes them to XSOverlay in VR."
    );
    ImGui::PopTextWrapPos();

    ImGui::Dummy(ImVec2(0.0f, 10.0f));
    const auto mode = m_listenerService.GetEventMode();
    const char* modeText = (mode == services::NotificationListenerService::EventMode::WinRtNotificationChanged)
        ? "Event Mode: WinRT UserNotificationListener::NotificationChanged"
        : (mode == services::NotificationListenerService::EventMode::WindowsEventLog)
            ? "Event Mode: Windows PushNotification-Platform Event Subscription"
            : "Event Mode: Inactive";
    ImGui::PushStyleColor(ImGuiCol_Text, Rgba(96, 165, 250));
    ImGui::TextUnformatted(modeText);
    ImGui::PopStyleColor();

    ImGui::Dummy(ImVec2(0.0f, 16.0f));
    if (ImGui::Button("Open GitHub Repository", ImVec2(220.0f, 38.0f))) {
        ShellExecuteW(nullptr, L"open", L"https://github.com/Erallie/xs-notify", nullptr, nullptr, SW_SHOWNORMAL);
    }
    ImGui::SameLine();
    if (ImGui::Button("Open XSOverlay on Steam", ImVec2(230.0f, 38.0f))) {
        ShellExecuteW(nullptr, L"open", L"https://store.steampowered.com/app/1173510/XSOverlay/", nullptr, nullptr, SW_SHOWNORMAL);
    }

    ImGui::EndGroup();
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

} // namespace xsnotify::ui
