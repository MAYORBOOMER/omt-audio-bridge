// SPDX-License-Identifier: MIT
// The only operating system calls of plugins/common. One implementation file
// per system: platform_win.cpp, platform_mac.cpp, platform_posix.cpp.
#pragma once

#include <filesystem>
#include <string>

namespace omtui::platform {

/// Language of the operating system's interface, e.g. "es-CL". Empty if unknown.
std::string systemLanguage();

/// Folder for the user's settings, without creating it. Empty if unknown.
///   Windows: %APPDATA%\OMT Audio Bridge
///   macOS:   ~/Library/Application Support/OMT Audio Bridge
///   Linux:   $XDG_CONFIG_HOME/OMT Audio Bridge (or ~/.config/...)
std::filesystem::path settingsFolder();

/// A text field of the plugin's window got / lost the keyboard. On Windows, the
/// keys typed meanwhile go straight to it, before the DAW can take them as
/// shortcuts or break the accents (text_input_win.cpp). `window` is the native
/// window that contains the field. Nothing to do on the other systems.
void typingStarted(void* window);
void typingEnded(void* window);

}  // namespace omtui::platform
