// SPDX-License-Identifier: MIT
// OMT Receive - editor colour themes (dark / light), after the designs in
// "D:\PROYECTO OMT VST\INTERFAZ VISUAL". All colours live here.
#pragma once

#include "vstgui/lib/ccolor.h"

namespace omtreceive {

struct Theme {
    bool dark;
    // window
    VSTGUI::CColor bgTop, bgBottom;          // frame background gradient
    VSTGUI::CColor card, cardBorder;         // outer rounded card + header divider
    VSTGUI::CColor inner, innerBorder;       // content panel (light: white card)
    // text
    VSTGUI::CColor title, label, text, dim;
    // fields (menus, text edit)
    VSTGUI::CColor field, fieldBorder, fieldText, chevron;
    // slider
    VSTGUI::CColor track, accentA, accentB;  // fill gradient left -> right
    bool sliderHandle;                       // light: thin track + round handle
    VSTGUI::CColor handleA, handleB, handleBorder;
    // button
    VSTGUI::CColor buttonTop, buttonBottom, buttonBorder, buttonText;
    // status box by state: neutral / good / pending / bad
    VSTGUI::CColor statusFill, statusBorder;
    VSTGUI::CColor goodFill, goodBorder, goodText;
    VSTGUI::CColor pendingText, badText;
    // warning banner
    VSTGUI::CColor warnFill, warnBorder, warnText;
    // meters
    VSTGUI::CColor meterBack, meterBorder, meterSlot, meterGrid, meterLabel;
    VSTGUI::CColor meterGreen, meterYellow, meterRed;
    bool meterSegments;                      // LED-style segments
    // logo
    VSTGUI::CColor logoA, logoB;
};

inline const Theme& themeFor(int index) {
    using VSTGUI::CColor;
    static const Theme kDark{
        true,
        CColor(27, 51, 70), CColor(12, 24, 34),
        CColor(22, 40, 56, 235), CColor(58, 86, 106),
        CColor(0, 0, 0, 0), CColor(0, 0, 0, 0),
        CColor(236, 242, 247), CColor(220, 230, 238), CColor(214, 225, 233), CColor(150, 170, 185),
        CColor(14, 30, 43), CColor(62, 88, 108), CColor(226, 235, 242), CColor(170, 190, 205),
        CColor(12, 26, 38), CColor(40, 132, 232), CColor(120, 210, 245),
        false,
        CColor(255, 255, 255), CColor(200, 220, 240), CColor(70, 110, 150),
        CColor(66, 98, 122), CColor(46, 72, 94), CColor(88, 122, 148), CColor(232, 240, 246),
        CColor(28, 50, 68), CColor(62, 92, 114),
        CColor(28, 50, 68), CColor(62, 92, 114), CColor(112, 214, 140),
        CColor(240, 200, 90), CColor(255, 130, 100),
        CColor(196, 88, 52), CColor(226, 120, 80), CColor(255, 244, 236),
        CColor(18, 36, 52), CColor(54, 82, 102), CColor(10, 22, 32), CColor(38, 60, 78), CColor(186, 204, 218),
        CColor(96, 210, 120), CColor(238, 214, 90), CColor(240, 90, 70),
        false,
        CColor(130, 200, 250), CColor(24, 110, 200),
    };
    static const Theme kLight{
        false,
        CColor(240, 244, 248), CColor(226, 232, 239),
        CColor(244, 247, 250), CColor(196, 207, 218),
        CColor(255, 255, 255), CColor(220, 227, 234),
        CColor(22, 48, 72), CColor(30, 42, 54), CColor(30, 42, 54), CColor(96, 110, 124),
        CColor(255, 255, 255), CColor(190, 202, 214), CColor(30, 42, 54), CColor(90, 104, 118),
        CColor(220, 227, 234), CColor(24, 116, 214), CColor(86, 176, 240),
        true,
        CColor(110, 180, 240), CColor(40, 120, 210), CColor(30, 96, 176),
        CColor(82, 172, 242), CColor(30, 126, 216), CColor(28, 110, 196), CColor(255, 255, 255),
        CColor(248, 250, 252), CColor(214, 222, 230),
        CColor(236, 248, 240), CColor(166, 218, 184), CColor(30, 138, 64),
        CColor(176, 120, 10), CColor(196, 60, 40),
        CColor(255, 246, 222), CColor(242, 204, 112), CColor(194, 86, 26),
        CColor(246, 248, 251), CColor(220, 227, 234), CColor(221, 227, 234), CColor(226, 231, 236), CColor(100, 112, 126),
        CColor(80, 196, 112), CColor(244, 196, 70), CColor(236, 96, 80),
        true,
        CColor(110, 190, 245), CColor(16, 96, 190),
    };
    return index == 1 ? kLight : kDark;
}

}  // namespace omtreceive
