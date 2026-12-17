#include "services/NotificationListenerService.h"
#include "models/XSOverlayMessage.h"
#include "utils/Utf8Utils.h"

#include <windows.h>
#include <winevt.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Notifications.h>
#include <winrt/Windows.UI.Notifications.Management.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <format>
#include <thread>
#include <unordered_set>

namespace xsnotify::services {

namespace win_notif = winrt::Windows::UI::Notifications;
namespace win_notif_mgmt = winrt::Windows::UI::Notifications::Management;

namespace {

constexpr size_t kMaxLogEntries = 500;
constexpr const wchar_t* kPushNotificationChannel = L"Microsoft-Windows-PushNotification-Platform/Operational";
constexpr const wchar_t* kToastDeliveredQuery = L"*[System[(EventID=3153)]]";

bool IsWhitespaceOrEmpty(std::string_view s) {
    return std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isspace(c) != 0; });
}

void ExtractNotificationFields(
    win_notif::UserNotification const& notif,
    std::string& outAppId,
    std::string& outAppName,
    std::string& outTitle,
    std::string& outContent
) {
    outAppId = "Unknown App";
    outAppName = "Unknown App";

    try {
        if (auto appInfo = notif.AppInfo()) {
            std::string id = utils::WideToUtf8(appInfo.AppUserModelId());
            if (!id.empty()) {
                outAppId = id;
                outAppName = id;
            }
            if (auto displayInfo = appInfo.DisplayInfo()) {
                std::string displayName = utils::WideToUtf8(displayInfo.DisplayName());
                if (!IsWhitespaceOrEmpty(displayName)) {
                    outAppName = std::move(displayName);
                }
            }
        }
    } catch (...) {
        // Fall back to defaults
    }

    try {
        auto inner = notif.Notification();
        if (!inner) return;
        auto visual = inner.Visual();
        if (!visual) return;

        win_notif::NotificationBinding binding = visual.GetBinding(win_notif::KnownNotificationBindings::ToastGeneric());
        if (!binding) {
            auto bindings = visual.Bindings();
            if (bindings && bindings.Size() > 0) {
                binding = bindings.GetAt(0);
            }
        }

        if (binding) {
            auto textElements = binding.GetTextElements();
            uint32_t count = textElements.Size();
            if (count > 0) {
                outTitle = utils::WideToUtf8(textElements.GetAt(0).Text());
            }
            if (count > 1) {
                for (uint32_t i = 1; i < count; ++i) {
                    if (i > 1) outContent.push_back('\n');
                    outContent.append(utils::WideToUtf8(textElements.GetAt(i).Text()));
                }
            }
        }
    } catch (...) {
        // Fall back to empty title/content
    }
}

} // namespace

struct NotificationListenerService::Impl {
    win_notif_mgmt::UserNotificationListener listener{nullptr};
    winrt::event_token notificationChangedToken{};
    bool hasWinRtToken = false;

    EVT_HANDLE evtSub = nullptr;
    HANDLE wakeEvent = nullptr;
    HANDLE stopEvent = nullptr;
    std::jthread workerThread;

    std::unordered_set<uint32_t> processedIds;
    std::mutex processedMutex;

    NotificationListenerService* owner = nullptr;

    static DWORD WINAPI EvtCallback(EVT_SUBSCRIBE_NOTIFY_ACTION action, PVOID context, EVT_HANDLE eventHandle) {
        auto* self = static_cast<Impl*>(context);
        if (!self) return 0;

        if (action == EvtSubscribeActionDeliver) {
            if (self->wakeEvent) {
                SetEvent(self->wakeEvent);
            }
        } else if (action == EvtSubscribeActionError) {
            DWORD err = static_cast<DWORD>(reinterpret_cast<uintptr_t>(eventHandle));
            if (self->owner) {
                self->owner->Log(std::format("[EVENT WARN] Windows Event Log subscription error ({}).", err));
            }
        }
        return 0;
    }

    bool SubscribeWindowsEventLog() {
        if (evtSub) {
            EvtClose(evtSub);
            evtSub = nullptr;
        }
        evtSub = EvtSubscribe(
            nullptr,
            nullptr,
            kPushNotificationChannel,
            kToastDeliveredQuery,
            nullptr,
            this,
            &Impl::EvtCallback,
            EvtSubscribeToFutureEvents
        );
        return evtSub != nullptr;
    }

    void CloseHandles() {
        if (hasWinRtToken && listener) {
            try {
                listener.NotificationChanged(notificationChangedToken);
            } catch (...) {}
            hasWinRtToken = false;
            notificationChangedToken = {};
        }
        if (evtSub) {
            EvtClose(evtSub);
            evtSub = nullptr;
        }
        if (wakeEvent) {
            CloseHandle(wakeEvent);
            wakeEvent = nullptr;
        }
        if (stopEvent) {
            CloseHandle(stopEvent);
            stopEvent = nullptr;
        }
    }
};

NotificationListenerService::NotificationListenerService(
    XSOverlayService& xsOverlayService,
    SettingsManager& settingsManager
)
    : m_impl(std::make_unique<Impl>()),
      m_xsOverlayService(xsOverlayService),
      m_settingsManager(settingsManager) {
    m_impl->owner = this;
}

NotificationListenerService::~NotificationListenerService() {
    Stop();
}

bool NotificationListenerService::Initialize() {
    Log("[INIT] Initializing UserNotificationListener...");
    m_accessAllowed.store(false, std::memory_order_release);

    try {
        m_impl->listener = win_notif_mgmt::UserNotificationListener::Current();
        if (!m_impl->listener) {
            Log("[INIT ERROR] UserNotificationListener::Current() returned null.");
            return false;
        }

        auto accessStatus = m_impl->listener.RequestAccessAsync().get();
        Log(std::format("[INIT] Windows Notification access status: {}", static_cast<int>(accessStatus)));

        if (accessStatus == win_notif_mgmt::UserNotificationListenerAccessStatus::Allowed) {
            m_accessAllowed.store(true, std::memory_order_release);
            Log("[INIT OK] Notification listener access ALLOWED.");
            return true;
        }

        Log(std::format("[INIT DENIED] Notification listener access DENIED: {}", static_cast<int>(accessStatus)));
        return false;
    } catch (winrt::hresult_error const& ex) {
        Log(std::format("[INIT ERROR] WinRT HRESULT 0x{:08X}: {}", static_cast<uint32_t>(ex.code()), utils::WideToUtf8(ex.message())));
        return false;
    } catch (...) {
        Log("[INIT ERROR] Unknown exception during initialization.");
        return false;
    }
}

void NotificationListenerService::Start() {
    Log("[START] Starting event-driven notification bridge...");
    if (m_isRunning.load(std::memory_order_acquire)) {
        Log("[START WARN] Bridge is already running.");
        return;
    }
    if (!m_impl->listener) {
        Log("[START ERROR] UserNotificationListener is null. Cannot start.");
        return;
    }

    // Snapshot pre-existing notifications so they are not pushed to XSOverlay
    try {
        auto initialNotifs = m_impl->listener.GetNotificationsAsync(win_notif::NotificationKinds::Toast).get();
        std::lock_guard lock(m_impl->processedMutex);
        m_impl->processedIds.clear();
        for (auto const& notif : initialNotifs) {
            m_impl->processedIds.insert(notif.Id());
        }
        Log(std::format("[INIT] Baseline cached {} pre-existing notifications. Listening for NEW notifications.", initialNotifs.Size()));
    } catch (winrt::hresult_error const& ex) {
        Log(std::format("[INIT WARN] Failed to cache baseline notifications (0x{:08X}).", static_cast<uint32_t>(ex.code())));
    }

    m_impl->stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_impl->wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!m_impl->stopEvent || !m_impl->wakeEvent) {
        Log("[START ERROR] Failed to create synchronization events.");
        m_impl->CloseHandles();
        return;
    }

    // 1. Prefer native WinRT NotificationChanged event if running with package identity
    bool subscribed = false;
    try {
        m_impl->notificationChangedToken = m_impl->listener.NotificationChanged(
            [this](win_notif_mgmt::UserNotificationListener const&, win_notif::UserNotificationChangedEventArgs const& args) {
                if (!m_isRunning.load(std::memory_order_acquire)) return;
                if (args.ChangeKind() == win_notif::UserNotificationChangedKind::Removed) {
                    std::lock_guard lock(m_impl->processedMutex);
                    m_impl->processedIds.erase(args.UserNotificationId());
                    return;
                }
                if (m_impl->wakeEvent) {
                    SetEvent(m_impl->wakeEvent);
                }
            }
        );
        m_impl->hasWinRtToken = true;
        m_eventMode.store(EventMode::WinRtNotificationChanged, std::memory_order_release);
        subscribed = true;
        Log("[START OK] Subscribed via WinRT UserNotificationListener::NotificationChanged.");
    } catch (winrt::hresult_error const& ex) {
        Log(std::format("[EVENT INFO] WinRT NotificationChanged unavailable unpackaged (0x{:08X}); subscribing via Windows Event Log...", static_cast<uint32_t>(ex.code())));
    }

    // 2. Event-driven Windows Event Log subscription for unpackaged desktop execution
    if (!subscribed) {
        if (m_impl->SubscribeWindowsEventLog()) {
            m_eventMode.store(EventMode::WindowsEventLog, std::memory_order_release);
            subscribed = true;
            Log("[START OK] Subscribed to PushNotification-Platform toast events (zero-polling).");
        } else {
            DWORD err = GetLastError();
            Log(std::format("[START ERROR] EvtSubscribe failed with Win32 error {}.", err));
            m_impl->CloseHandles();
            return;
        }
    }

    m_isRunning.store(true, std::memory_order_release);

    m_impl->workerThread = std::jthread([this](std::stop_token) {
        HANDLE handles[2] = {m_impl->stopEvent, m_impl->wakeEvent};
        while (m_isRunning.load(std::memory_order_acquire)) {
            DWORD waitResult = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
            if (waitResult == WAIT_OBJECT_0) {
                // Stop requested
                break;
            }
            if (waitResult == WAIT_OBJECT_0 + 1) {
                // Brief coalesce window to batch simultaneous toast deliveries while staying instant
                if (WaitForSingleObject(m_impl->stopEvent, 15) == WAIT_OBJECT_0) {
                    break;
                }
                ProcessToastNotifications();
            } else {
                break;
            }
        }
    });

    Log("[READY] Ready.");
}

void NotificationListenerService::Stop() {
    if (!m_isRunning.exchange(false, std::memory_order_acq_rel)) {
        m_impl->CloseHandles();
        m_eventMode.store(EventMode::None, std::memory_order_release);
        return;
    }

    Log("[STOP] Stopping notification bridge...");

    if (m_impl->stopEvent) {
        SetEvent(m_impl->stopEvent);
    }
    if (m_impl->workerThread.joinable()) {
        m_impl->workerThread.join();
    }

    m_impl->CloseHandles();
    m_eventMode.store(EventMode::None, std::memory_order_release);
    Log("[STOP OK] Notification bridge stopped.");
}

void NotificationListenerService::ProcessToastNotifications() {
    if (!m_impl->listener || !m_isRunning.load(std::memory_order_acquire)) return;

    try {
        auto activeNotifs = m_impl->listener.GetNotificationsAsync(win_notif::NotificationKinds::Toast).get();
        std::unordered_set<uint32_t> currentIds;
        currentIds.reserve(activeNotifs.Size());

        struct PendingToast {
            uint32_t id;
            std::string appId;
            std::string appName;
            std::string title;
            std::string content;
        };
        std::vector<PendingToast> newToasts;

        {
            std::lock_guard lock(m_impl->processedMutex);
            for (auto const& notif : activeNotifs) {
                uint32_t id = notif.Id();
                currentIds.insert(id);
                if (!m_impl->processedIds.contains(id)) {
                    m_impl->processedIds.insert(id);

                    PendingToast item;
                    item.id = id;
                    ExtractNotificationFields(notif, item.appId, item.appName, item.title, item.content);
                    newToasts.push_back(std::move(item));
                }
            }

            // Prune cleared notifications
            std::erase_if(m_impl->processedIds, [&currentIds](uint32_t id) {
                return !currentIds.contains(id);
            });
        }

        if (newToasts.empty()) return;

        auto settings = m_settingsManager.GetSettings();
        m_xsOverlayService.Configure(settings.host, settings.port);

        for (const auto& toast : newToasts) {
            Log(std::format("[NEW NOTIFICATION] App='{}', Title='{}', Content='{}'", toast.appName, toast.title, toast.content));

            if (IsWhitespaceOrEmpty(toast.title) && IsWhitespaceOrEmpty(toast.content)) {
                continue;
            }

            bool inList = std::find(settings.appList.begin(), settings.appList.end(), toast.appId) != settings.appList.end() ||
                          std::find(settings.appList.begin(), settings.appList.end(), toast.appName) != settings.appList.end();

            if (settings.isWhitelist && !inList) {
                Log(std::format("[FILTERED] Skipping '{}' (Not in Whitelist).", toast.appName));
                continue;
            }
            if (!settings.isWhitelist && inList) {
                Log(std::format("[FILTERED] Skipping '{}' (Blacklisted).", toast.appName));
                continue;
            }

            float timeout = settings.defaultTimeout;
            if (settings.dynamicTimeout) {
                int wordCount = CountWords(toast.title) + CountWords(toast.content);
                if (wordCount > 0 && settings.readingSpeed > 0.0f) {
                    float calculated = (static_cast<float>(wordCount) / settings.readingSpeed) * 60.0f;
                    timeout = std::clamp(calculated, settings.minTimeout, settings.maxTimeout);
                }
            }

            models::XSOverlayMessage msg;
            msg.messageType = 1;
            msg.index = 0;
            msg.timeout = timeout;
            msg.height = 175.0f;
            msg.opacity = 1.0f;
            msg.volume = 0.7f;
            msg.audioPath = "default";
            msg.title = toast.title;
            msg.content = toast.content;
            msg.useBase64Icon = false;
            msg.icon = "default";
            msg.sourceApp = toast.appName;

            if (m_xsOverlayService.SendNotification(msg)) {
                Log(std::format("[PUSH SUCCESS] Pushed notification from '{}' to XSOverlay ({:.1f}s)", toast.appName, timeout));
            } else {
                Log(std::format("[PUSH ERROR] Failed to send UDP packet for '{}' to {}:{}", toast.appName, settings.host, settings.port));
            }
        }
    } catch (winrt::hresult_error const& ex) {
        Log(std::format("[PROCESS ERROR] WinRT HRESULT 0x{:08X}: {}", static_cast<uint32_t>(ex.code()), utils::WideToUtf8(ex.message())));
    } catch (...) {
        Log("[PROCESS ERROR] Unexpected error processing notifications.");
    }
}

int NotificationListenerService::CountWords(const std::string& text) {
    int count = 0;
    bool inWord = false;
    for (unsigned char c : text) {
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            inWord = false;
        } else if (!inWord) {
            inWord = true;
            ++count;
        }
    }
    return count;
}

std::vector<std::string> NotificationListenerService::GetLogSnapshot() const {
    std::lock_guard lock(m_logMutex);
    return {m_logHistory.begin(), m_logHistory.end()};
}

void NotificationListenerService::ClearLogs() {
    std::lock_guard lock(m_logMutex);
    m_logHistory.clear();
    m_logVersion.fetch_add(1, std::memory_order_release);
}

void NotificationListenerService::AppendExternalLog(const std::string& message) {
    Log(message);
}

void NotificationListenerService::Log(const std::string& message) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    std::string entry = std::format("[{:02}:{:02}:{:02}] {}", st.wHour, st.wMinute, st.wSecond, message);

    {
        std::lock_guard lock(m_logMutex);
        if (m_logHistory.size() >= kMaxLogEntries) {
            m_logHistory.pop_front();
        }
        m_logHistory.push_back(std::move(entry));
        m_logVersion.fetch_add(1, std::memory_order_release);
    }
}

} // namespace xsnotify::services
