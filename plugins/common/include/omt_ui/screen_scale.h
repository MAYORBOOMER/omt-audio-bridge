// SPDX-License-Identifier: MIT
// How much the window may grow with the display scale without leaving the screen.
#pragma once

#include <algorithm>

namespace omtui {

/// The monitor that shows a window, in the same pixels as the window's size.
struct ScreenArea {
    const void* monitor = nullptr;  // which one; only to compare
    int width = 0, height = 0;      // work area (without the taskbar); 0 = unknown, no limit
    int windowX = 0, windowY = 0;   // where the window is
    bool moving = false;            // the user is dragging it now
};

/// Height that the DAW's own window needs around the plugin, at 100 %
/// (measured in REAPER: 154 px at 150 %).
constexpr double kHostFrameHeight = 104;

/// Scale to use when the DAW asks for `hostScale`: the largest one, up to that,
/// with which a window of width x height (its size at 100 %) fits in the work
/// area. The limit never takes it below 100 %.
constexpr double fittingScale(double hostScale, int width, int height, int areaWidth, int areaHeight) {
    if (hostScale <= 1 || areaWidth <= 0 || areaHeight <= 0) return hostScale;
    const double byHeight = (areaHeight - kHostFrameHeight * hostScale) / height;
    const double byWidth = static_cast<double>(areaWidth) / width;
    return std::max(1.0, std::min({hostScale, byHeight, byWidth}));
}

}  // namespace omtui
