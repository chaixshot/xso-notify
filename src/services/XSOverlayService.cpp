#include "services/XSOverlayService.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <algorithm>
#include <cctype>
#include <mutex>
#include <nlohmann/json.hpp>

namespace xsnotify::services {

namespace {

bool EqualsIgnoreCaseAscii(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::string TrimAscii(std::string_view s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return std::string(s.substr(start, end - start));
}

} // namespace

struct XSOverlayService::Impl {
    bool wsaInitialized = false;
    SOCKET sock = INVALID_SOCKET;
    int addressFamily = AF_INET;
    sockaddr_storage targetAddr{};
    int targetAddrLen = 0;
    std::string host = "127.0.0.1";
    int port = 42069;
    bool endpointDirty = true;
    std::mutex mutex;

    Impl() {
        WSADATA wsaData{};
        if (WSAStartup(MAKEWORD(2, 2), &wsaData) == 0) {
            wsaInitialized = true;
        }
    }

    ~Impl() {
        if (sock != INVALID_SOCKET) {
            closesocket(sock);
            sock = INVALID_SOCKET;
        }
        if (wsaInitialized) {
            WSACleanup();
            wsaInitialized = false;
        }
    }

    bool EnsureSocketLocked() {
        if (!wsaInitialized) return false;
        if (!endpointDirty && sock != INVALID_SOCKET && targetAddrLen > 0) {
            return true;
        }

        if (sock != INVALID_SOCKET) {
            closesocket(sock);
            sock = INVALID_SOCKET;
        }
        targetAddrLen = 0;

        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_DGRAM;
        hints.ai_protocol = IPPROTO_UDP;

        std::string portStr = std::to_string(port);
        addrinfo* res = nullptr;
        if (getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res) != 0 || !res) {
            return false;
        }

        bool ok = false;
        for (addrinfo* ptr = res; ptr != nullptr; ptr = ptr->ai_next) {
            SOCKET s = socket(ptr->ai_family, ptr->ai_socktype, ptr->ai_protocol);
            if (s == INVALID_SOCKET) continue;

            // Non-blocking UDP socket so sending never stalls notification processing
            u_long nonBlocking = 1;
            ioctlsocket(s, FIONBIO, &nonBlocking);

            sock = s;
            addressFamily = ptr->ai_family;
            std::memcpy(&targetAddr, ptr->ai_addr, ptr->ai_addrlen);
            targetAddrLen = static_cast<int>(ptr->ai_addrlen);
            endpointDirty = false;
            ok = true;
            break;
        }

        freeaddrinfo(res);
        return ok;
    }
};

XSOverlayService::XSOverlayService() : m_impl(std::make_unique<Impl>()) {}
XSOverlayService::~XSOverlayService() = default;

void XSOverlayService::Configure(std::string_view host, int port) {
    std::string normalizedHost = TrimAscii(host);
    if (normalizedHost.empty() || EqualsIgnoreCaseAscii(normalizedHost, "localhost")) {
        normalizedHost = "127.0.0.1";
    }
    int normalizedPort = (port <= 0 || port > 65535) ? 42069 : port;

    std::lock_guard lock(m_impl->mutex);
    if (m_impl->host != normalizedHost || m_impl->port != normalizedPort) {
        m_impl->host = std::move(normalizedHost);
        m_impl->port = normalizedPort;
        m_impl->endpointDirty = true;
    }
}

bool XSOverlayService::SendNotification(const models::XSOverlayMessage& message) {
    std::string payload = nlohmann::json(message).dump();

    std::lock_guard lock(m_impl->mutex);
    if (!m_impl->EnsureSocketLocked()) {
        return false;
    }

    int sent = sendto(
        m_impl->sock,
        payload.data(),
        static_cast<int>(payload.size()),
        0,
        reinterpret_cast<const sockaddr*>(&m_impl->targetAddr),
        m_impl->targetAddrLen
    );
    return sent != SOCKET_ERROR;
}

} // namespace xsnotify::services
