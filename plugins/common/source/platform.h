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

}  // namespace omtui::platform
