#pragma once

namespace xsnotify::services {

class SteamVRManager {
public:
    static constexpr const char* AppKey = "hamer.xsnotify";

    // Writes app.vrmanifest next to the executable and updates SteamVR auto-launch.
    // If vrAlreadyInitialized is true, reuses the active OpenVR context without VR_Init/VR_Shutdown.
    static bool UpdateAutoLaunch(bool startWithSteamVR, bool vrAlreadyInitialized);
};

} // namespace xsnotify::services
