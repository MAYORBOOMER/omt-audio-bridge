// SPDX-License-Identifier: MIT
#include "platform.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace omtui::platform {

std::string systemLanguage() {
    // The language of Windows itself, not the regional format (GetUserDefaultLCID).
    wchar_t name[LOCALE_NAME_MAX_LENGTH] = {};
    const LCID lcid = MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT);
    if (LCIDToLocaleName(lcid, name, LOCALE_NAME_MAX_LENGTH, 0) <= 0) return {};
    std::string tag;
    for (const wchar_t* p = name; *p; ++p) tag += *p < 128 ? static_cast<char>(*p) : '?';
    return tag;
}

std::filesystem::path settingsFolder() {
    wchar_t buf[32768] = {};
    const DWORD n = GetEnvironmentVariableW(L"APPDATA", buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
    if (n == 0 || n >= sizeof(buf) / sizeof(buf[0])) return {};
    return std::filesystem::path(buf) / L"OMT Audio Bridge";
}

ScreenArea screenArea(void* window) {
    HWND top = window ? GetAncestor(static_cast<HWND>(window), GA_ROOT) : GetActiveWindow();  // the DAW's window
    if (!top) top = GetForegroundWindow();
    ScreenArea area;
    MONITORINFO info = {};
    info.cbSize = sizeof(info);
    const HMONITOR monitor = MonitorFromWindow(top, MONITOR_DEFAULTTONEAREST);
    if (!monitor || !GetMonitorInfoW(monitor, &info)) return area;
    area.monitor = monitor;
    area.width = info.rcWork.right - info.rcWork.left;
    area.height = info.rcWork.bottom - info.rcWork.top;
    RECT r = {};
    if (top && GetWindowRect(top, &r)) {
        area.windowX = r.left;
        area.windowY = r.top;
    }
    GUITHREADINFO thread = {};
    thread.cbSize = sizeof(thread);
    area.moving = top && GetGUIThreadInfo(GetWindowThreadProcessId(top, nullptr), &thread) && (thread.flags & GUI_INMOVESIZE);
    return area;
}

}  // namespace omtui::platform
