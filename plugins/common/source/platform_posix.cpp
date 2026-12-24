// SPDX-License-Identifier: MIT
// Linux: used to build and test, not a target of the project.
#include "platform.h"

#include <cstdlib>

namespace omtui::platform {

std::string systemLanguage() {
    for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"})
        if (const char* v = std::getenv(name); v && *v) return v;
    return {};
}

std::filesystem::path settingsFolder() {
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) return std::filesystem::path(xdg) / "OMT Audio Bridge";
    if (const char* home = std::getenv("HOME"); home && *home) return std::filesystem::path(home) / ".config" / "OMT Audio Bridge";
    return {};
}

ScreenArea screenArea(void*) { return {}; }

void typingStarted(void*) {}
void typingEnded(void*) {}

}  // namespace omtui::platform
