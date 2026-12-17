#pragma once

#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <string>
#include <string_view>

namespace xsnotify::utils {

inline std::string WideToUtf8(std::wstring_view wstr) {
    if (wstr.empty()) return {};
    int sizeNeeded = WideCharToMultiByte(CP_UTF8, 0, wstr.data(), static_cast<int>(wstr.size()), nullptr, 0, nullptr, nullptr);
    if (sizeNeeded <= 0) return {};
    std::string result(static_cast<size_t>(sizeNeeded), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr.data(), static_cast<int>(wstr.size()), result.data(), sizeNeeded, nullptr, nullptr);
    return result;
}

inline std::wstring Utf8ToWide(std::string_view str) {
    if (str.empty()) return {};
    int sizeNeeded = MultiByteToWideChar(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), nullptr, 0);
    if (sizeNeeded <= 0) return {};
    std::wstring result(static_cast<size_t>(sizeNeeded), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), result.data(), sizeNeeded);
    return result;
}

inline std::filesystem::path GetExeDirectory() {
    wchar_t buffer[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (len == 0) return std::filesystem::current_path();
    std::wstring pathStr(buffer, len);
    return std::filesystem::path(pathStr).parent_path();
}

inline std::filesystem::path GetAppDataConfigDir() {
    PWSTR appDataPath = nullptr;
    std::filesystem::path baseDir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appDataPath)) && appDataPath) {
        baseDir = std::filesystem::path(appDataPath);
        CoTaskMemFree(appDataPath);
    } else {
        baseDir = GetExeDirectory();
    }
    return baseDir / L"xs-notify";
}

} // namespace xsnotify::utils
