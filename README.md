# XS Notify

[![Latest Release](https://img.shields.io/github/release-date/Erallie/xs-notify?display_date=published_at&style=for-the-badge&label=Latest%20Release)](https://github.com/Erallie/xs-notify/releases/latest)
![Latest Downloads](https://img.shields.io/github/downloads/Erallie/xs-notify/latest/total?sort=semver&style=for-the-badge&label=Latest%20Downloads)
![All-time Downloads](https://img.shields.io/github/downloads/Erallie/xs-notify/total?style=for-the-badge&label=All-time%20Downloads)

---

Forked from [XSOverlay Notifier](https://github.com/bluskript/xsoverlay-notifier).

**XS Notify** is a lightweight native C++ application that runs alongside [XSOverlay](https://store.steampowered.com/app/1173510/XSOverlay/) and forwards Windows desktop toast notifications to VR. Its configuration UI renders **only inside the SteamVR Dashboard** (no desktop UI window), and Windows notifications are received **via OS events** rather than a polling loop.

> ### IMPORTANT NOTE
> In order for XS Notify to relay notifications to XSOverlay, the notification toast *must* be delivered on your system. If toasts are suppressed (for example, by Focus Assist / Do Not Disturb in fullscreen), the notification will not be pushed to XSOverlay.

## Key Features
- **Native C++20**: Zero .NET/WinUI3 runtime overhead, <1 MB executable.
- **SteamVR Dashboard-Only UI**: Direct3D 11 + Dear ImGui rendered exclusively to a SteamVR Dashboard overlay (`hamer.xsnotify.dashboard`), with zero GPU/render work while the dashboard is closed and SteamVR virtual keyboard support for text inputs.
- **Event-Driven Notification Listener**: Uses WinRT `UserNotificationListener::NotificationChanged` (when packaged) or `EvtSubscribe` on `Microsoft-Windows-PushNotification-Platform/Operational` (unpackaged), waking on OS events with 0% idle CPU.
- **Whitelist / Blacklist**: Include or exclude specific apps by Package ID or display name.
- **Dynamic Display Timeout**: Automatically scales notification duration based on word count and reading speed (WPM).
- **SteamVR Auto-Launch & System Tray**: Registers `app.vrmanifest` for automatic launch with SteamVR and provides a minimal Win32 tray icon to open the dashboard or exit.

## Building from Source (Windows)

### Prerequisites
- Visual Studio 2022 / 2026 with **Desktop development with C++** (MSVC v143+)
- Windows 10/11 SDK (10.0.19041.0 or newer, with C++/WinRT headers)
- CMake 3.24+ and Ninja (included with Visual Studio)

### Build Commands
Simply double-click or run `build.bat` from the repository root:
```bat
build.bat
```
Or configure and build manually from a Visual Studio Developer Command Prompt (`x64`):
```bat
cmake --preset msvc-x64-release
cmake --build --preset release
```
The built `xso-notify.exe`, `openvr_api.dll`, and `assets/` will be in `build/release/`.

## Configuration
Settings are stored in `%APPDATA%\xs-notify\config.json` and remain compatible with existing configurations.
