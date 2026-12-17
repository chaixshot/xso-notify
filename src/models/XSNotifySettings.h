#pragma once

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace xsnotify::models {

struct XSNotifySettings {
    int port = 42069;
    std::string host = "127.0.0.1";
    bool dynamicTimeout = true;
    float defaultTimeout = 5.0f;
    float readingSpeed = 238.0f;
    float minTimeout = 2.0f;
    float maxTimeout = 120.0f;
    bool isWhitelist = false;
    std::vector<std::string> appList;
    bool startWithSteamVR = true;
};

inline void to_json(nlohmann::json& j, const XSNotifySettings& s) {
    j = nlohmann::json{
        {"port", s.port},
        {"host", s.host},
        {"dynamicTimeout", s.dynamicTimeout},
        {"defaultTimeout", s.defaultTimeout},
        {"readingSpeed", s.readingSpeed},
        {"minTimeout", s.minTimeout},
        {"maxTimeout", s.maxTimeout},
        {"isWhitelist", s.isWhitelist},
        {"appList", s.appList},
        {"startWithSteamVR", s.startWithSteamVR}
    };
}

inline void from_json(const nlohmann::json& j, XSNotifySettings& s) {
    if (j.contains("port") && j["port"].is_number_integer()) s.port = j["port"].get<int>();
    if (j.contains("host") && j["host"].is_string()) s.host = j["host"].get<std::string>();
    if (j.contains("dynamicTimeout") && j["dynamicTimeout"].is_boolean()) s.dynamicTimeout = j["dynamicTimeout"].get<bool>();
    if (j.contains("defaultTimeout") && j["defaultTimeout"].is_number()) s.defaultTimeout = j["defaultTimeout"].get<float>();
    if (j.contains("readingSpeed") && j["readingSpeed"].is_number()) s.readingSpeed = j["readingSpeed"].get<float>();
    if (j.contains("minTimeout") && j["minTimeout"].is_number()) s.minTimeout = j["minTimeout"].get<float>();
    if (j.contains("maxTimeout") && j["maxTimeout"].is_number()) s.maxTimeout = j["maxTimeout"].get<float>();
    if (j.contains("isWhitelist") && j["isWhitelist"].is_boolean()) s.isWhitelist = j["isWhitelist"].get<bool>();
    if (j.contains("appList") && j["appList"].is_array()) {
        s.appList.clear();
        for (const auto& item : j["appList"]) {
            if (item.is_string()) s.appList.push_back(item.get<std::string>());
        }
    }
    if (j.contains("startWithSteamVR") && j["startWithSteamVR"].is_boolean()) s.startWithSteamVR = j["startWithSteamVR"].get<bool>();
}

} // namespace xsnotify::models
