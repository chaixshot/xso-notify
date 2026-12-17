#pragma once

#include "services/SettingsManager.h"
#include "services/XSOverlayService.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace xsnotify::services {

class NotificationListenerService {
public:
    enum class EventMode {
        None,
        WinRtNotificationChanged,
        WindowsEventLog
    };

    NotificationListenerService(XSOverlayService& xsOverlayService, SettingsManager& settingsManager);
    ~NotificationListenerService();

    NotificationListenerService(const NotificationListenerService&) = delete;
    NotificationListenerService& operator=(const NotificationListenerService&) = delete;

    bool Initialize();
    void Start();
    void Stop();

    bool IsRunning() const { return m_isRunning.load(std::memory_order_acquire); }
    bool IsAccessAllowed() const { return m_accessAllowed.load(std::memory_order_acquire); }
    EventMode GetEventMode() const { return m_eventMode.load(std::memory_order_acquire); }

    uint64_t GetLogVersion() const { return m_logVersion.load(std::memory_order_acquire); }
    std::vector<std::string> GetLogSnapshot() const;
    void ClearLogs();
    void AppendExternalLog(const std::string& message);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;

    XSOverlayService& m_xsOverlayService;
    SettingsManager& m_settingsManager;

    std::atomic<bool> m_isRunning{false};
    std::atomic<bool> m_accessAllowed{false};
    std::atomic<EventMode> m_eventMode{EventMode::None};

    mutable std::mutex m_logMutex;
    std::deque<std::string> m_logHistory;
    std::atomic<uint64_t> m_logVersion{0};

    void Log(const std::string& message);
    void ProcessToastNotifications();
    static int CountWords(const std::string& text);
};

} // namespace xsnotify::services
