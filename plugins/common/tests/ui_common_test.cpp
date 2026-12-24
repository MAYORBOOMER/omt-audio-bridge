// SPDX-License-Identifier: MIT
// Test of plugins/common: translations, language choice, settings file, typed
// values and mouse on the widgets (no window).   ui_common_test <empty-folder>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

#include "omt_ui/editor_base.h"
#include "omt_ui/strings.h"
#include "omt_ui/widgets.h"
#include "vstgui/lib/platform/iplatformfont.h"

#ifdef _WIN32
// VSTGUI's image code needs COM, as a DAW's main thread has. Declared by hand
// to keep the macros of windows.h out of this file.
extern "C" __declspec(dllimport) long __stdcall CoInitializeEx(void*, unsigned long);
#endif

void* moduleHandle = nullptr;
extern bool InitModule();
extern bool DeinitModule();

using namespace omtui;
namespace fs = std::filesystem;

namespace {
int gFailures = 0;
void check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    gFailures += !ok;
}

std::set<std::string> placeholders(const std::string& s) {
    std::set<std::string> out;
    for (size_t i = 0; i + 2 < s.size(); ++i)
        if (s[i] == '{' && s[i + 2] == '}') out.insert(s.substr(i, 3));
    return out;
}

void setFolder(const std::string& folder) {
#ifdef _WIN32
    _putenv_s("APPDATA", folder.c_str());
#else
    setenv("XDG_CONFIG_HOME", folder.c_str(), 1);
    setenv("HOME", folder.c_str(), 1);
#endif
}

std::string readAll(const fs::path& p) {
    std::ifstream f(p);
    return {std::istreambuf_iterator<char>(f), {}};
}

struct Listener : VSTGUI::IControlListener {
    int begins = 0, ends = 0, changes = 0;
    std::string text;
    void valueChanged(VSTGUI::CControl* c) override {
        ++changes;
        if (auto* e = dynamic_cast<VSTGUI::CTextEdit*>(c)) text = e->getText().getString();
    }
    void controlBeginEdit(VSTGUI::CControl*) override { ++begins; }
    void controlEndEdit(VSTGUI::CControl*) override { ++ends; }
};
}  // namespace

int main(int argc, char** argv) {
    const fs::path base = argc > 1 ? fs::path(argv[1]) : fs::path("ui_common_test_settings");
    fs::remove_all(base);
    fs::create_directories(base);
    setFolder(base.string());
#ifdef _WIN32
    CoInitializeEx(nullptr, 2 /* COINIT_APARTMENTTHREADED */);
#endif
    InitModule();

    std::printf("Translations:\n");
    for (const Language& l : languages()) {
        int missing = 0, wrong = 0;
        for (int k = 0; k < static_cast<int>(Str::kCount); ++k) {
            const char* en = rawText("en", static_cast<Str>(k));
            const char* t = rawText(l.code, static_cast<Str>(k));
            if (!t) {
                ++missing;
                std::printf("        %s: \"%s\" is not translated\n", l.code, keyName(static_cast<Str>(k)));
            } else if (placeholders(t) != placeholders(en)) {
                ++wrong;
                std::printf("        %s: \"%s\" has other {n}\n", l.code, keyName(static_cast<Str>(k)));
            }
        }
        check(wrong == 0, std::string(l.nativeName) + ": same {0}, {1}... as English");
        check(missing == 0, std::string(l.nativeName) + ": complete (" + std::to_string(static_cast<int>(Str::kCount)) + " texts)");
    }
    setLanguagePreference("en", false);
    check(tr(Str::tx_warn_name_used, {"A{1}", "B"}) == "\"A{1}\" is already used by another OMT Send. This one is sent as \"B\".",
          "arguments are inserted as they are");

    std::printf("Notices fit in one line (656 px, 13 px font):\n");
    for (const Language& l : languages()) {
        setLanguagePreference(l.code, false);
        const auto font = fontField();
        std::string longest;
        double most = 0;
        for (int k = 0; k < static_cast<int>(Str::kCount); ++k) {
            const std::string name = keyName(static_cast<Str>(k));
            if (name.find("_warn_") == std::string::npos && name.find("_note_") == std::string::npos) continue;
            const VSTGUI::UTF8String text(tr(static_cast<Str>(k), {"Guitarra 1", "Guitarra 1 2"}).c_str());
            const double w = font->getPlatformFont()->getPainter()->getStringWidth(nullptr, text.getPlatformString(), true);
            if (w > most) most = w, longest = name;
        }
        check(most > 100 && most <= 656, std::string(l.nativeName) + ": longest is " + longest + ", " + std::to_string(std::lround(most)) + " px");
    }

    std::printf("Language choice:\n");
    check(resolveLanguage("auto", "es-CL") == "es" && resolveLanguage("auto", "es_ES.UTF-8") == "es" && resolveLanguage("auto", "ES") == "es", "es-* is Spanish");
    check(resolveLanguage("auto", "en-US") == "en" && resolveLanguage("auto", "fr-FR") == "en" && resolveLanguage("auto", "") == "en" &&
              resolveLanguage("auto", "est-EE") == "en", "any other is English");
    check(resolveLanguage("en", "es-CL") == "en" && resolveLanguage("es", "en-US") == "es", "the user's choice wins");

    std::printf("Settings file:\n");
#if defined(__APPLE__)
    const fs::path file = base / "Library" / "Application Support" / "OMT Audio Bridge" / "settings.ini";
#else
    const fs::path file = base / "OMT Audio Bridge" / "settings.ini";
#endif
    reloadLanguagePreference();
    check(languagePreference() == "auto" && !fs::exists(file), "no file: Auto, and nothing is written");
    setLanguagePreference("en");
    const unsigned g = languageGeneration();
    setLanguagePreference("es");
    check(languageGeneration() != g && std::string(tr(Str::rx_source)) == "Fuente", "a change is seen by every open editor");
    check(readAll(file).find("language=es") != std::string::npos, "saved in " + file.filename().string());
    { std::ofstream f(file); f << "other=1\nlanguage=en\n"; }
    reloadLanguagePreference();
    check(languagePreference() == "en", "read again");
    setLanguagePreference("es");
    check(readAll(file) == "other=1\nlanguage=es\n", "other settings are kept");
    { std::ofstream f(file); f << "language=klingon\n"; }
    reloadLanguagePreference();
    check(languagePreference() == "auto", "unknown language: Auto");

    std::printf("Typed values:\n");
    const ValueFormat db{-60, 12, 1, "dB", true}, ms{5, 500, 0, "ms"};
    auto typed = [](const ValueFormat& f, const char* t, double expected) {
        double n = -1;
        return f.parse(t, n) && std::fabs(f.min + n * (f.max - f.min) - expected) < 1e-9;
    };
    double n = 0;
    check(typed(db, "-6", -6) && typed(db, "-6,5", -6.5) && typed(db, " +3.25 dB", 3.25) && typed(db, "\xE2\x88\x92" "9 DB", -9), "dB: -6   -6,5   +3.25 dB   (typographic minus) 9 DB");
    check(typed(db, "-inf", -60) && typed(db, "99", 12) && typed(db, "-200", -60) && typed(ms, "0", 5), "-inf and out of range");
    check(!db.parse("", n) && !db.parse("abc", n) && !db.parse("-", n) && !db.parse("3 ms", n) && !db.parse("1.2.3", n), "anything else is ignored");
    check(db.text(60.0 / 72) == "0.0 dB" && db.text(0) == "-inf dB" && ms.text(35.0 / 495) == "40 ms", "shown as 0.0 dB, -inf dB, 40 ms");

    std::printf("Widgets:\n");
    {
        using namespace VSTGUI;
        const Theme* theme = &themeFor(0);
        Listener l;
        auto slider = makeOwned<ThemedSlider>(CRect(0, 0, 200, 20), &l, 1, &theme);
        slider->setDefaultValue(0.25f);
        slider->setValue(0.8f);
        MouseDownEvent twice(CPoint(150, 10), MouseButton::Left);
        twice.clickCount = 2;
        slider->onMouseDownEvent(twice);
        check(slider->getValue() == 0.25f && twice.consumed && l.begins == 1 && l.ends == 1 && l.changes == 1, "slider: double click = default, one gesture");
        slider->setValue(0.8f);
        MouseDownEvent alt(CPoint(150, 10), MouseButton::Left);
        alt.clickCount = 1;
        alt.modifiers.add(ModifierKey::Alt);
        slider->onMouseDownEvent(alt);
        check(slider->getValue() == 0.25f && l.begins == l.ends, "slider: Alt+click = default");

        auto menu = makeOwned<ThemedMenu>(CRect(10, 10, 110, 38), &l, 2, &theme);
        check(menu->hitTest(CPoint(104, 24)) && menu->getMouseEnabled(), "menu: the arrow is inside the click area");
        auto badge = authorBadge();
        check(badge && badge->getWidth() == 84 && badge->getHeight() == 84 && badge->getBestPlatformBitmapForScaleFactor(2)->getSize().x == 168,
              "author's badge: 84 px, with images for HiDPI");
        auto logo = omtLogo();
        check(logo && logo->getWidth() == LogoView::kLogoWidth && logo->getHeight() == LogoView::kLogoHeight &&
                  logo->getBestPlatformBitmapForScaleFactor(2)->getSize().x == 2 * LogoView::kLogoWidth &&
                  logo->getBestPlatformBitmapForScaleFactor(4)->getSize().y == 4 * LogoView::kLogoHeight,
              "OMT logo: 30 x 37 px, with images for HiDPI");
    }

    std::printf("Scale that fits in the monitor:\n");
    {
        // Work area: the monitor less a taskbar of 48 px at 100 %.
        struct Case { int width, height; double host, min, max; };
        for (const Case& c : {Case{1920, 1080, 1.0, 1.0, 1.0}, Case{1920, 1080, 1.25, 1.25, 1.25}, Case{1920, 1080, 1.5, 1.2, 1.27},
                              Case{2560, 1440, 2.0, 1.6, 1.7}, Case{3840, 2160, 1.5, 1.5, 1.5}, Case{1366, 768, 1.0, 1.0, 1.0},
                              Case{1366, 768, 1.25, 1.0, 1.0}, Case{1080, 1920, 1.5, 1.42, 1.4211}}) {
            const int area = c.height - static_cast<int>(48 * c.host);
            const double s = fittingScale(c.host, kWidth, kHeight, c.width, area);
            const bool fits = s == 1.0 || (kHeight * s + kHostFrameHeight * c.host <= area + 0.01 && kWidth * s <= c.width + 0.01);
            char what[120];
            std::snprintf(what, sizeof(what), "%d x %d at %.0f %%: %.1f %%, %.0f x %.0f px", c.width, c.height, c.host * 100, s * 100, kWidth * s, kHeight * s);
            check(s >= c.min && s <= c.max && fits, what);
        }
        check(fittingScale(1.5, kWidth, kHeight, 0, 0) == 1.5, "unknown monitor: no limit");
        check(fittingScale(0.75, kWidth, kHeight, 1920, 1032) == 0.75, "a DAW that asks for less than 100 % gets it");
    }

    DeinitModule();
    std::printf(gFailures ? "\n%d CHECK(S) FAILED\n" : "\nALL CHECKS PASSED\n", gFailures);
    return gFailures ? 1 : 0;
}
