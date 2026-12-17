#pragma once

#include "models/XSNotifySettings.h"
#include <filesystem>
#include <mutex>

namespace xsnotify::services {

class SettingsManager {
public:
    SettingsManager();

    models::XSNotifySettings GetSettings() const;
    models::XSNotifySettings LoadSettings();
    bool SaveSettings(const models::XSNotifySettings& settings);

    std::filesystem::path GetConfigPath() const { return m_configPath; }

private:
    std::filesystem::path m_configDir;
    std::filesystem::path m_configPath;
    mutable std::mutex m_mutex;
    models::XSNotifySettings m_settings;
};

} // namespace xsnotify::services
