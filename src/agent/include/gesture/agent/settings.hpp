#pragma once

#include <string>

namespace gesture::agent {

struct AgentSettings {
    bool enabled{true};
    bool pageSlide{true};
    bool windowOverview{true};
    bool autoStart{};
};

[[nodiscard]] AgentSettings loadSettings();
void saveSettings(const AgentSettings& settings);

[[nodiscard]] bool isAutoStartEnabled();
[[nodiscard]] bool setAutoStartEnabled(bool enabled);

[[nodiscard]] std::wstring currentExecutablePath();
void openWindowsTouchpadSettings();

} // namespace gesture::agent
