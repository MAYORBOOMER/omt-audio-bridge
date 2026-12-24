// SPDX-License-Identifier: MIT
// Windows: every key reaches the text field that is being typed in.
//
// A plugin's window lives inside the DAW's message loop, and the DAW sees each
// key before the field does. Two things went wrong there:
//   - Audacity: a key that is one of its shortcuts ("u") is discarded by its
//     keyboard hook (WH_KEYBOARD), so no message is ever delivered.
//   - REAPER: accents did not work. A program that looks up the character of a
//     key (ToUnicode/ToAscii) before TranslateMessage() uses up the pending
//     dead key, and "´" + "a" ends as "a".
// So, only while a field of ours has the keyboard, two hooks of this thread run
// before the DAW's (the newest hook is called first). They hand the typing keys
// straight to the field and the DAW does not see them. Function keys, Alt and
// Ctrl combinations that do not edit text still go to the DAW, and without a
// field in use there are no hooks at all: its shortcuts work as always.
#include "platform.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace omtui::platform {

namespace {

struct Typing {
    HWND window = nullptr;  // the plugin's window (parent of the field)
    HWND field = nullptr;   // VSTGUI's EDIT control
    HHOOK keyboard = nullptr, messages = nullptr;
    bool delivering = false;
};
thread_local Typing gTyping;  // hooks and focus belong to a thread

bool down(int key) { return (GetKeyState(key) & 0x8000) != 0; }

/// The field has the keyboard, and no menu (e.g. its Copy/Paste menu) is open.
bool fieldHasKeyboard() {
    if (!gTyping.field || GetFocus() != gTyping.field) return false;
    GUITHREADINFO info = {};
    info.cbSize = sizeof(info);
    return !GetGUIThreadInfo(GetCurrentThreadId(), &info) ||
           (info.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE | GUI_INMOVESIZE)) == 0;
}

/// Keys for the text. The others stay with the DAW.
bool isTypingKey(WPARAM key) {
    if (key >= VK_F1 && key <= VK_F24) return false;
    if (key >= VK_BROWSER_BACK && key <= VK_LAUNCH_APP2) return false;  // media keys
    switch (key) {
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
        case VK_MENU: case VK_LMENU: case VK_RMENU:
        case VK_LWIN: case VK_RWIN: case VK_APPS:
        case VK_SNAPSHOT: case VK_PAUSE: case VK_CANCEL: case VK_SCROLL: case VK_NUMLOCK: return false;
        default: break;
    }
    if (down(VK_LWIN) || down(VK_RWIN)) return false;
    if (down(VK_RMENU)) return true;  // AltGr: @ # { } and some dead keys
    if (down(VK_MENU)) return false;
    if (down(VK_CONTROL)) {
        switch (key) {
            case 'A': case 'C': case 'V': case 'X': case 'Y': case 'Z':
            case VK_INSERT: case VK_DELETE: case VK_BACK:
            case VK_LEFT: case VK_RIGHT: case VK_HOME: case VK_END:
            case VK_SHIFT: return true;
            default: return false;
        }
    }
    return true;
}

/// Older hooks (the DAW's) are not called for our keys: they could discard them.
LRESULT CALLBACK keyboardHook(int code, WPARAM key, LPARAM info) {
    if (code >= 0 && fieldHasKeyboard() && isTypingKey(key)) return 0;
    return CallNextHookEx(nullptr, code, key, info);
}

/// What the DAW's loop would do with a key, but for the field only. Any of
/// these calls may end the edition (Enter, Escape) and destroy the field.
void deliver(const MSG& msg) {
    gTyping.delivering = true;
    if (msg.message == WM_KEYDOWN) TranslateMessage(&msg);  // dead keys and layouts: Windows does it
    DispatchMessageW(&msg);
    // Its characters, now: the DAW's loop does not need to know about them.
    MSG c;
    while (msg.message == WM_KEYDOWN && gTyping.field == msg.hwnd && PeekMessageW(&c, msg.hwnd, WM_CHAR, WM_DEADCHAR, PM_REMOVE))
        DispatchMessageW(&c);
    gTyping.delivering = false;
}

LRESULT CALLBACK messageHook(int code, WPARAM removed, LPARAM data) {
    auto* msg = reinterpret_cast<MSG*>(data);
    if (code == HC_ACTION && gTyping.delivering && msg->hwnd == gTyping.field) return 0;  // from deliver()
    if (code == HC_ACTION && (removed & PM_REMOVE) && !gTyping.delivering && msg->hwnd && msg->hwnd == gTyping.field && fieldHasKeyboard()) {
        const bool key = msg->message == WM_KEYDOWN || msg->message == WM_KEYUP;
        const bool character = msg->message == WM_CHAR || msg->message == WM_DEADCHAR;
        if (character || (key && isTypingKey(msg->wParam))) {
            const MSG mine = *msg;
            msg->message = WM_NULL;  // nothing left for the DAW
            msg->wParam = 0;
            msg->lParam = 0;
            deliver(mine);
            return 0;
        }
    }
    return CallNextHookEx(nullptr, code, removed, data);
}

void unhook() {
    if (gTyping.keyboard) UnhookWindowsHookEx(gTyping.keyboard);
    if (gTyping.messages) UnhookWindowsHookEx(gTyping.messages);
    gTyping.keyboard = gTyping.messages = nullptr;
    gTyping.window = gTyping.field = nullptr;
}

}  // namespace

void typingStarted(void* window) {
    unhook();
    const HWND field = GetFocus();  // VSTGUI gives the focus to the field when it creates it
    if (!field || GetParent(field) != static_cast<HWND>(window)) return;
    gTyping.window = static_cast<HWND>(window);
    gTyping.field = field;
    const DWORD thread = GetCurrentThreadId();
    gTyping.keyboard = SetWindowsHookExW(WH_KEYBOARD, keyboardHook, nullptr, thread);
    gTyping.messages = SetWindowsHookExW(WH_GETMESSAGE, messageHook, nullptr, thread);
}

void typingEnded(void* window) {
    if (gTyping.window == static_cast<HWND>(window)) unhook();
}

}  // namespace omtui::platform
