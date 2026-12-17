#include "services/SteamVRManager.h"
#include "utils/Utf8Utils.h"

#include <openvr.h>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>

namespace xsnotify::services {

bool SteamVRManager::UpdateAutoLaunch(bool startWithSteamVR, bool vrAlreadyInitialized) {
    try {
        std::filesystem::path baseDir = utils::GetExeDirectory();
        std::filesystem::path manifestPath = baseDir / L"app.vrmanifest";

        nlohmann::json manifest = {
            {"applications", nlohmann::json::array({
                {
                    {"app_key", AppKey},
                    {"launch_type", "binary"},
                    {"binary_path_windows", "xso-notify.exe"},
                    {"is_dashboard_overlay", true},
                    {"strings", {
                        {"en_us", {
                            {"name", "XS Notify"},
                            {"description", "Pushes Windows desktop notifications to XSOverlay in VR"}
                        }}
                    }}
                }
            })}
        };

        {
            std::ofstream out(manifestPath, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) return false;
            out << manifest.dump(2);
        }

        std::string manifestPathUtf8 = utils::WideToUtf8(manifestPath.wstring());

        bool ownInit = false;
        if (!vrAlreadyInitialized || !vr::VRApplications()) {
            vr::EVRInitError err = vr::VRInitError_None;
            vr::VR_Init(&err, vr::VRApplication_Background);
            if (err != vr::VRInitError_None) {
                return false;
            }
            ownInit = true;
        }

        bool success = false;
        if (vr::IVRApplications* apps = vr::VRApplications()) {
            vr::EVRApplicationError appErr = apps->AddApplicationManifest(manifestPathUtf8.c_str(), false);
            if (appErr == vr::VRApplicationError_None) {
                appErr = apps->SetApplicationAutoLaunch(AppKey, startWithSteamVR);
                success = (appErr == vr::VRApplicationError_None);
            }
        }

        if (ownInit) {
            vr::VR_Shutdown();
        }
        return success;
    } catch (...) {
        return false;
    }
}

} // namespace xsnotify::services
