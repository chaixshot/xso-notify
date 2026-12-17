#pragma once

#include "models/XSOverlayMessage.h"
#include <memory>
#include <string>
#include <string_view>

namespace xsnotify::services {

class XSOverlayService {
public:
    XSOverlayService();
    ~XSOverlayService();

    XSOverlayService(const XSOverlayService&) = delete;
    XSOverlayService& operator=(const XSOverlayService&) = delete;

    void Configure(std::string_view host, int port);
    bool SendNotification(const models::XSOverlayMessage& message);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace xsnotify::services
