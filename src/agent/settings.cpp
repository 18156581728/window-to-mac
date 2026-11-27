#include "gesture/agent/settings.hpp"

#include <Windows.h>
#include <shellapi.h>

#include <array>
#include <cstdint>

namespace gesture::agent {
namespace {

constexpr wchar_t kSettingsKey[] = L"Software\\PtpGesture\\Settings";
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValueName[] = L"PtpGestureAgent";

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

    setAutoStartEnabled(settings.autoStart);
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
    const auto result = RegQueryValueExW(
        key,
        kRunValueName,
        nullptr,
        nullptr,
        nullptr,
        nullptr);
    RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

void setAutoStartEnabled(bool enabled) {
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
        return;
    }

    if (enabled) {
        const auto command = quoted(currentExecutablePath(), L"--background");
        RegSetValueExW(
            key,
            kRunValueName,
            0,
            REG_SZ,
            reinterpret_cast<const BYTE*>(command.c_str()),
            static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(key, kRunValueName);
    }
    RegCloseKey(key);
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
