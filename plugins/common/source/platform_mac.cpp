// SPDX-License-Identifier: MIT
// macOS (phase 2, not compiled yet). Links CoreFoundation.
#include "platform.h"

#include <CoreFoundation/CoreFoundation.h>

#include <cstdlib>

namespace omtui::platform {

std::string systemLanguage() {
    std::string tag;
    if (CFArrayRef list = CFLocaleCopyPreferredLanguages()) {
        if (CFArrayGetCount(list) > 0) {
            char buf[64] = {};
            auto first = static_cast<CFStringRef>(CFArrayGetValueAtIndex(list, 0));
            if (CFStringGetCString(first, buf, sizeof(buf), kCFStringEncodingUTF8)) tag = buf;
        }
        CFRelease(list);
    }
    return tag;
}

std::filesystem::path settingsFolder() {
    const char* home = std::getenv("HOME");
    if (!home || !*home) return {};
    return std::filesystem::path(home) / "Library" / "Application Support" / "OMT Audio Bridge";
}

ScreenArea screenArea(void*) { return {}; }

void typingStarted(void*) {}
void typingEnded(void*) {}

}  // namespace omtui::platform
