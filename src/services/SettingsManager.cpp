#include "services/SettingsManager.h"
#include "utils/Utf8Utils.h"

#include <fstream>
#include <nlohmann/json.hpp>

namespace xsnotify::services {

SettingsManager::SettingsManager() {
    m_configDir = utils::GetAppDataConfigDir();
    m_configPath = m_configDir / L"config.json";
    m_settings = LoadSettings();
}

models::XSNotifySettings SettingsManager::GetSettings() const {
    std::lock_guard lock(m_mutex);
    return m_settings;
}

models::XSNotifySettings SettingsManager::LoadSettings() {
    try {
        if (std::filesystem::exists(m_configPath)) {
            std::ifstream file(m_configPath, std::ios::binary);
            if (file.is_open()) {
                nlohmann::json j;
                file >> j;
                auto loaded = j.get<models::XSNotifySettings>();
                std::lock_guard lock(m_mutex);
                m_settings = loaded;
                return loaded;
            }
        }
    } catch (...) {
        // Fall back to defaults and rewrite config if corrupted
    }

    models::XSNotifySettings defaults;
    SaveSettings(defaults);
    return defaults;
}

bool SettingsManager::SaveSettings(const models::XSNotifySettings& settings) {
    try {
        std::filesystem::create_directories(m_configDir);
        nlohmann::json j = settings;
        std::ofstream file(m_configPath, std::ios::binary | std::ios::trunc);
        if (!file.is_open()) return false;
        file << j.dump(2);
        file.flush();

        std::lock_guard lock(m_mutex);
        m_settings = settings;
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace xsnotify::services
