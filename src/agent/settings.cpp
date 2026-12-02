#include "gesture/agent/settings.hpp"

#include <Windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdint>
#include <vector>

namespace gesture::agent {
namespace {

constexpr wchar_t kSettingsKey[] = L"Software\\PtpGesture\\Settings";
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kStartupApprovedRunKey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
constexpr wchar_t kRunValueName[] = L"PtpGestureAgent";
constexpr wchar_t kInstallDirectoryName[] = L"PtpGestureAgent";
constexpr wchar_t kExecutableName[] = L"gesture_agent.exe";
constexpr wchar_t kBackgroundArgument[] = L"--background";

bool readDword(HKEY key, const wchar_t* name, bool fallback) {
    DWORD value = 0;
    DWORD type = 0;
    DWORD size = sizeof(value);
    if (RegQueryValueExW(
            key,
            name,
            nullptr,
            &type,
            reinterpret_cast<BYTE*>(&value),
            &size) != ERROR_SUCCESS ||
        type != REG_DWORD) {
        return fallback;
    }
    return value != 0;
}

void writeDword(HKEY key, const wchar_t* name, bool value) {
    const DWORD data = value ? 1U : 0U;
    RegSetValueExW(
        key,
        name,
        0,
        REG_DWORD,
        reinterpret_cast<const BYTE*>(&data),
        sizeof(data));
}

std::wstring quoted(const std::wstring& path, const wchar_t* arguments) {
    return L"\"" + path + L"\" " + arguments;
}

std::wstring localAppDataPath() {
    std::wstring path(32768, L'\0');
    const auto length = GetEnvironmentVariableW(
        L"LOCALAPPDATA",
        path.data(),
        static_cast<DWORD>(path.size()));
    if (length == 0 || length >= path.size()) {
        return {};
    }
    path.resize(length);
    return path;
}

std::wstring installedExecutablePath() {
    const auto localAppData = localAppDataPath();
    if (localAppData.empty()) {
        return {};
    }
    return localAppData +
        L"\\" +
        kInstallDirectoryName +
        L"\\" +
        kExecutableName;
}

bool samePath(const std::wstring& left, const std::wstring& right) {
    return !left.empty() &&
        !right.empty() &&
        CompareStringOrdinal(
            left.c_str(),
            static_cast<int>(left.size()),
            right.c_str(),
            static_cast<int>(right.size()),
            TRUE) == CSTR_EQUAL;
}

bool ensureInstalledCopy(const std::wstring& target) {
    const auto source = currentExecutablePath();
    if (source.empty() || target.empty()) {
        return false;
    }
    if (samePath(source, target)) {
        return true;
    }

    const auto slash = target.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return false;
    }
    const auto directory = target.substr(0, slash);
    if (!CreateDirectoryW(directory.c_str(), nullptr) &&
        GetLastError() != ERROR_ALREADY_EXISTS) {
        return false;
    }
    return CopyFileW(source.c_str(), target.c_str(), FALSE) != FALSE;
}

bool blockedByWindowsStartupSettings() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            kStartupApprovedRunKey,
            0,
            KEY_QUERY_VALUE,
            &key) != ERROR_SUCCESS) {
        return false;
    }

    DWORD type = 0;
    DWORD size = 0;
    auto result = RegQueryValueExW(
        key,
        kRunValueName,
        nullptr,
        &type,
        nullptr,
        &size);
    if (result != ERROR_SUCCESS || type != REG_BINARY || size < 4) {
        RegCloseKey(key);
        return false;
    }

    std::vector<BYTE> data(size);
    result = RegQueryValueExW(
        key,
        kRunValueName,
        nullptr,
        &type,
        data.data(),
        &size);
    RegCloseKey(key);

    // Windows stores 0x03 as the disabled state for task-manager start items.
    return result == ERROR_SUCCESS && type == REG_BINARY &&
        size >= 4 && (data.front() & 0x01U) != 0;
}

void clearWindowsStartupOverride() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            kStartupApprovedRunKey,
            0,
            KEY_SET_VALUE,
            &key) == ERROR_SUCCESS) {
        RegDeleteValueW(key, kRunValueName);
        RegCloseKey(key);
    }
}

std::wstring expectedAutoStartCommand() {
    const auto path = installedExecutablePath();
    return path.empty()
        ? std::wstring{}
        : quoted(path, kBackgroundArgument);
}

} // namespace

AgentSettings loadSettings() {
    AgentSettings settings{};
    HKEY key = nullptr;
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            kSettingsKey,
            0,
            KEY_QUERY_VALUE,
            &key) == ERROR_SUCCESS) {
        settings.enabled = readDword(key, L"Enabled", true);
        settings.pageSlide = readDword(key, L"PageSlide", true);
        settings.windowOverview = readDword(key, L"WindowOverview", true);
        RegCloseKey(key);
    }
    settings.autoStart = isAutoStartEnabled();
    return settings;
}

void saveSettings(const AgentSettings& settings) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(
            HKEY_CURRENT_USER,
            kSettingsKey,
            0,
            0,
            REG_OPTION_NON_VOLATILE,
            KEY_SET_VALUE,
            nullptr,
            &key,
            nullptr) != ERROR_SUCCESS) {
        return;
    }
    writeDword(key, L"Enabled", settings.enabled);
    writeDword(key, L"PageSlide", settings.pageSlide);
    writeDword(key, L"WindowOverview", settings.windowOverview);
    RegCloseKey(key);

    (void)setAutoStartEnabled(settings.autoStart);
}

bool isAutoStartEnabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            kRunKey,
            0,
            KEY_QUERY_VALUE,
            &key) != ERROR_SUCCESS) {
        return false;
    }

    DWORD type = 0;
    DWORD size = 0;
    auto result = RegQueryValueExW(
        key,
        kRunValueName,
        nullptr,
        &type,
        nullptr,
        &size);
    if (result != ERROR_SUCCESS || type != REG_SZ || size == 0) {
        RegCloseKey(key);
        return false;
    }

    std::wstring command(size / sizeof(wchar_t), L'\0');
    result = RegQueryValueExW(
        key,
        kRunValueName,
        nullptr,
        &type,
        reinterpret_cast<BYTE*>(command.data()),
        &size);
    RegCloseKey(key);
    if (result != ERROR_SUCCESS || type != REG_SZ) {
        return false;
    }
    command.resize(std::min<std::size_t>(
        command.size(),
        size / sizeof(wchar_t)));
    while (!command.empty() && command.back() == L'\0') {
        command.pop_back();
    }
    return command == expectedAutoStartCommand() &&
        !blockedByWindowsStartupSettings();
}

bool setAutoStartEnabled(bool enabled) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(
            HKEY_CURRENT_USER,
            kRunKey,
            0,
            nullptr,
            REG_OPTION_NON_VOLATILE,
            KEY_SET_VALUE,
            nullptr,
            &key,
            nullptr) != ERROR_SUCCESS) {
        return false;
    }

    if (enabled) {
        const auto path = installedExecutablePath();
        if (!ensureInstalledCopy(path)) {
            RegCloseKey(key);
            return false;
        }
        const auto command = quoted(path, kBackgroundArgument);
        const auto result = RegSetValueExW(
            key,
            kRunValueName,
            0,
            REG_SZ,
            reinterpret_cast<const BYTE*>(command.c_str()),
            static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(key);
        if (result != ERROR_SUCCESS) {
            return false;
        }
        clearWindowsStartupOverride();
        return isAutoStartEnabled();
    } else {
        RegDeleteValueW(key, kRunValueName);
        RegCloseKey(key);
        clearWindowsStartupOverride();
        return !isAutoStartEnabled();
    }
}

std::wstring currentExecutablePath() {
    std::wstring path(32768, L'\0');
    auto size = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(
            GetCurrentProcess(),
            0,
            path.data(),
            &size)) {
        return {};
    }
    path.resize(size);
    return path;
}

void openWindowsTouchpadSettings() {
    ShellExecuteW(
        nullptr,
        L"open",
        L"ms-settings:devices-touchpad",
        nullptr,
        nullptr,
        SW_SHOWNORMAL);
}

} // namespace gesture::agent
