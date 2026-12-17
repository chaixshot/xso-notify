#pragma once

#include <nlohmann/json.hpp>
#include <string>

namespace xsnotify::models {

struct XSOverlayMessage {
    int messageType = 1;
    int index = 0;
    float timeout = 5.0f;
    float height = 175.0f;
    float opacity = 1.0f;
    float volume = 0.7f;
    std::string audioPath = "default";
    std::string title;
    std::string content;
    bool useBase64Icon = false;
    std::string icon = "default";
    std::string sourceApp;
};

inline void to_json(nlohmann::json& j, const XSOverlayMessage& m) {
    j = nlohmann::json{
        {"messageType", m.messageType},
        {"index", m.index},
        {"timeout", m.timeout},
        {"height", m.height},
        {"opacity", m.opacity},
        {"volume", m.volume},
        {"audioPath", m.audioPath},
        {"title", m.title},
        {"content", m.content},
        {"useBase64Icon", m.useBase64Icon},
        {"icon", m.icon},
        {"sourceApp", m.sourceApp}
    };
}

} // namespace xsnotify::models
