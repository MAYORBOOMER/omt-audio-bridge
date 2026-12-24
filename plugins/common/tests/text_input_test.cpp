// SPDX-License-Identifier: MIT
// Windows: typing in a text field inside a DAW that takes keys away. The "DAW"
// is this program: it owns the message loop and misbehaves like the real ones.
//   text_input_test              keys are posted only to this program's window
//   text_input_test --real-keys  also through the keyboard hooks, with simulated
//                                key presses (do not touch the PC meanwhile)
#include <cstdio>
#include <cstring>
#include <string>

#include "platform.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

using namespace omtui::platform;

namespace {

int gFailures = 0;
void check(bool ok, const char* what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    gFailures += !ok;
}

HWND gField = nullptr;
std::wstring gSeen;       // keys that reached the DAW's loop
bool gLookUp = false;     // REAPER: looks up the character of each key
bool gShortcuts = false;  // Audacity: its keyboard hook discards "u"
int gShortcutUses = 0;

LRESULT CALLBACK dawHook(int code, WPARAM key, LPARAM info) {
    if (code >= 0 && gShortcuts && key == 'U') {
        if (code == HC_ACTION && !(info & 0x80000000)) ++gShortcutUses;
        return 1;
    }
    return CallNextHookEx(nullptr, code, key, info);
}

void pump(int ms = 0) {
    const ULONGLONG end = GetTickCount64() + static_cast<ULONGLONG>(ms);
    do {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message == WM_KEYDOWN) {
                gSeen += static_cast<wchar_t>(m.wParam);
                if (gLookUp) {
                    BYTE state[256] = {};
                    wchar_t text[8] = {};
                    GetKeyboardState(state);
                    ToUnicode(static_cast<UINT>(m.wParam), (m.lParam >> 16) & 0xFF, state, text, 8, 0);
                }
            }
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        if (ms) Sleep(5);
    } while (GetTickCount64() < end);
}

void post(UINT vk) {
    const LPARAM scan = static_cast<LPARAM>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)) << 16;
    PostMessageW(gField, WM_KEYDOWN, vk, scan | 1);
    PostMessageW(gField, WM_KEYUP, vk, scan | 0xC0000001);
    pump();
}

void press(WORD vk) {
    INPUT in[2] = {};
    in[0].type = in[1].type = INPUT_KEYBOARD;
    in[0].ki.wVk = in[1].ki.wVk = vk;
    in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
    pump(60);
}

std::wstring text() {
    wchar_t buf[256] = {};
    GetWindowTextW(gField, buf, 256);
    return buf;
}
void clear() {
    SetWindowTextW(gField, L"");
    gSeen.clear();
}

/// The key of this keyboard layout that waits for a vowel (´ ` ^ ¨ ~), or 0.
UINT deadKey() {
    for (UINT vk = 0xBA; vk <= 0xE2; ++vk) {
        BYTE state[256] = {};
        wchar_t out[8] = {};
        const UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
        if (ToUnicode(vk, scan, state, out, 8, 0) >= 0) continue;
        const int n = ToUnicode('A', MapVirtualKeyW('A', MAPVK_VK_TO_VSC), state, out, 8, 0);
        if (n == 1 && out[0] != L'a') return vk;
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    const bool real = argc > 1 && std::strcmp(argv[1], "--real-keys") == 0;
    WNDCLASSW c = {};
    c.lpfnWndProc = DefWindowProcW;
    c.hInstance = GetModuleHandleW(nullptr);
    c.lpszClassName = L"OMTTextInputTest";
    RegisterClassW(&c);
    const HWND window = CreateWindowW(c.lpszClassName, L"OMT text input test", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 50, 50, 300, 120, nullptr,
                                      nullptr, c.hInstance, nullptr);
    gField = CreateWindowW(L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 10, 10, 250, 24, window, nullptr, c.hInstance, nullptr);
    const HHOOK daw = SetWindowsHookExW(WH_KEYBOARD, dawHook, nullptr, GetCurrentThreadId());
    if (real) SetForegroundWindow(window);
    SetFocus(gField);
    pump(200);
    if (GetFocus() != gField) {
        std::printf("SKIPPED: the window did not get the keyboard\n");
        return 0;
    }

    std::printf("Letters:\n");
    typingStarted(window);
    for (UINT k : {'V', 'O', 'Z'}) post(k);
    post(VK_SPACE);
    post('1');
    check(text() == L"voz 1" || text() == L"VOZ 1", "typed once and in order");
    check(gSeen.empty(), "the DAW does not see them");
    post(VK_BACK);
    check(text().size() == 4, "Backspace");
    clear();
    post(VK_F5);
    check(gSeen == std::wstring(1, wchar_t(VK_F5)), "F5 is still for the DAW");
    PostMessageW(gField, WM_CHAR, 0xE1, 1);
    pump();
    check(text() == L"\u00E1", "a character sent by another program arrives");

    std::printf("Accents, in a DAW that looks up each key:\n");
    const UINT dead = deadKey();
    if (!dead) {
        std::printf("  skip  this keyboard layout has no dead keys\n");
    } else {
        gLookUp = true;
        clear();
        post(dead);
        post('A');
        const std::wstring t = text();
        check(t.size() == 1 && t[0] > 127, "dead key + a = one accented letter");
        typingEnded(window);
        clear();
        post(dead);
        post('A');
        std::printf("  info  without the fix: %u character(s), %s\n", static_cast<unsigned>(text().size()), text() == t ? "correct" : "wrong");
        gLookUp = false;
        typingStarted(window);
    }

    std::printf("When not typing:\n");
    typingEnded(window);
    clear();
    post('U');
    check(gSeen == L"U", "the DAW sees every key again");
    clear();

    if (real) {
        std::printf("A shortcut of the DAW, real key presses:\n");
        gShortcuts = true;
        press('U');
        check(text().empty() && gShortcutUses == 1, "without the fix the DAW takes the u");
        typingStarted(window);
        press('U');
        press('V');
        check((text() == L"uv" || text() == L"UV") && gShortcutUses == 1, "typing: the u goes to the field and is not a shortcut");
        typingEnded(window);
        clear();
        press('U');
        check(text().empty() && gShortcutUses == 2, "after typing it is a shortcut again");
    }

    std::printf("The window closes while typing:\n");
    typingStarted(window);
    DestroyWindow(window);
    pump(20);
    typingEnded(window);
    check(true, "nothing breaks");
    UnhookWindowsHookEx(daw);
    std::printf(gFailures ? "\n%d CHECK(S) FAILED\n" : "\nALL CHECKS PASSED\n", gFailures);
    return gFailures ? 1 : 0;
}
