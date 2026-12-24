// SPDX-License-Identifier: MIT
// OMT Receive - processor, controller and editor together, without a window
// (mock backend): OMT routing shown to the user, and the display scale.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include "omtaudio/mock.h"
#include "omtaudio/omtaudio.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "receive_controller.h"
#include "receive_editor.h"
#include "receive_ids.h"
#include "receive_processor.h"
#include "vstgui/lib/cframe.h"
#include "vstgui/lib/controls/ctextlabel.h"

#ifdef _WIN32
extern "C" __declspec(dllimport) long __stdcall CoInitializeEx(void*, unsigned long);
#endif

void* moduleHandle = nullptr;  // used by the SDK's module init (no real module here)
extern bool InitModule();
extern bool DeinitModule();

using namespace Steinberg;
using namespace Steinberg::Vst;
using namespace omtreceive;

namespace {

int gFailures = 0;
void check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    gFailures += !ok;
}

/// Some label of the window contains `text`.
bool shows(ReceiveEditor* editor, const std::string& text) {
    bool found = false;
    editor->getFrame()->forEachChild([&](VSTGUI::CView* v) {
        if (auto* l = dynamic_cast<VSTGUI::CTextLabel*>(v)) found = found || l->getText().getString().find(text) != std::string::npos;
    });
    return found;
}

bool waitFor(ReceiveEditor* editor, const std::string& text) {
    for (int i = 0; i < 100; ++i) {
        editor->updateNow();
        if (shows(editor, text)) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return false;
}

/// The editor on a simulated monitor. No limit until a size is given.
class TestEditor : public ReceiveEditor {
public:
    using ReceiveEditor::ReceiveEditor;
    omtui::ScreenArea screen;

protected:
    omtui::ScreenArea screenArea(void*) const override { return screen; }
};

/// The host's window: records the size that the plugin asks for.
class PlugFrame : public IPlugFrame {
public:
    ViewRect asked;
    int calls = 0;
    tresult PLUGIN_API resizeView(IPlugView* view, ViewRect* r) override {
        asked = *r;
        ++calls;
        return view->onSize(r);
    }
    tresult PLUGIN_API queryInterface(const TUID, void**) override { return kNoInterface; }
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }
};

}  // namespace

int main() {
#ifdef _WIN32
    _putenv_s("OMTAUDIO_BACKEND", "mock");
    CoInitializeEx(nullptr, 2 /* COINIT_APARTMENTTHREADED */);
#else
    setenv("OMTAUDIO_BACKEND", "mock", 1);
#endif
    InitModule();
    {
        HostApplication host;
        auto processor = owned(new ReceiveProcessor(Variant::Insert));
        auto controller = owned(new ReceiveController(Variant::Insert));
        processor->initialize(&host);
        controller->initialize(&host);
        processor->connect(controller);
        controller->connect(processor);
        auto* editor = new TestEditor(controller);
        editor->createFrame();
        omtui::setLanguagePreference("es", false);

        std::printf("OMT routing:\n");
        omtaudio::mock::setRedirect("MOCK (Matrix 1)", "MOCK (Tone 8ch 48k)");
        controller->selectSource("MOCK (Matrix 1)");
        check(waitFor(editor, "Enrutada a MOCK (Tone 8ch 48k)"), "\"Enrutada a MOCK (Tone 8ch 48k)\"");
        check(controller->source() == "MOCK (Matrix 1)", "the chosen source is still the router's output");
        omtaudio::mock::setRedirect("MOCK (Matrix 1)", "MOCK (Tone 2ch 44.1k)");
        check(waitFor(editor, "Enrutada a MOCK (Tone 2ch 44.1k)"), "follows a change of destination");
        omtui::setLanguagePreference("en", false);
        check(waitFor(editor, "Routed to MOCK (Tone 2ch 44.1k)"), "in English");
        controller->selectSource("MOCK (Tone 8ch 48k)");
        check(waitFor(editor, "Connected") && !shows(editor, "Routed to"), "not shown without routing");

        std::printf("Display scale:\n");
        IPlugViewContentScaleSupport* scale = nullptr;
        editor->queryInterface(IPlugViewContentScaleSupport::iid, reinterpret_cast<void**>(&scale));
#if defined(__APPLE__)
        check(!scale, "not offered on macOS");
#else
        check(scale != nullptr, "the DAW finds IPlugViewContentScaleSupport");
#endif
        if (scale) {
            PlugFrame window;
            static_cast<IPlugView*>(editor)->setFrame(&window);
            ViewRect size;
            for (const double f : {1.25, 1.5, 1.1, 2.0}) {
                const int calls = window.calls;
                scale->setContentScaleFactor(static_cast<float>(f));
                editor->getSize(&size);
                const int w = static_cast<int>(std::lround(omtui::kWidth * f)), h = static_cast<int>(std::lround(omtui::kHeight * f));
                const VSTGUI::CRect r = editor->getFrame()->getViewSize();
                check(size.getWidth() == w && size.getHeight() == h && window.calls == calls + 1 && window.asked.getWidth() == w &&
                          r.getWidth() == w && r.getHeight() == h && std::fabs(editor->getFrame()->getZoom() - f) < 1e-6,
                      std::to_string(std::lround(f * 100)) + " %: " + std::to_string(w) + " x " + std::to_string(h));
            }
            const int calls = window.calls;
            check(scale->setContentScaleFactor(2.0f) == kResultTrue && window.calls == calls, "same scale again: nothing to do");
            check(scale->setContentScaleFactor(0.0f) != kResultTrue && scale->setContentScaleFactor(NAN) != kResultTrue, "impossible values are refused");
            scale->setContentScaleFactor(1.0f);
            editor->getSize(&size);
            check(size.getWidth() == omtui::kWidth && size.getHeight() == omtui::kHeight, "back to 100 %");

            std::printf("Scale limited to the monitor:\n");
            const int kHd = 0, k4k = 0;  // only their addresses matter
            omtui::ScreenArea hd{&kHd, 1920, 1008, 100, 100, false}, uhd{&k4k, 3840, 2088, 2000, 100, false};
            auto height = [&] { editor->getSize(&size); return size.getHeight(); };
            editor->screen = hd;
            scale->setContentScaleFactor(1.5f);
            check(height() == 852 && window.asked.getHeight() == 852 && std::lround(editor->getFrame()->getHeight()) == 852, "1920 x 1080 at 150 %: 852 px high, not 1032");
            int before = window.calls;
            editor->screen = uhd;
            editor->screen.moving = true;
            editor->updateNow();
            check(window.calls == before, "nothing changes while the window is dragged");
            editor->screen.moving = false;
            editor->updateNow();
            check(height() == 1032 && window.calls == before + 1, "dropped on a 4K monitor: grows to 150 %");
            before = window.calls;
            editor->screen = hd;
            editor->screen.windowX = uhd.windowX;
            editor->updateNow();
            check(height() == 1032 && window.calls == before, "between two monitors: its new size does not make it jump back");
            editor->screen = hd;
            editor->updateNow();
            check(height() == 852, "back on the first monitor");
            editor->screen.height = 1080;
            editor->updateNow();
            check(height() > 852, "the taskbar hides: uses the room");
            before = window.calls;
            for (int i = 0; i < 5; ++i) editor->updateNow();
            check(window.calls == before, "and then stays still");
            editor->screen = {};
            static_cast<IPlugView*>(editor)->setFrame(nullptr);
            scale->release();

            // A DAW may give the scale before it opens the window.
            auto* second = new TestEditor(controller);
            second->setContentScaleFactor(1.5f);
            second->getSize(&size);
            second->createFrame();
            check(size.getWidth() == 1140 && second->getFrame()->getWidth() == 1140 && second->getFrame()->getHeight() == 1032, "given before opening: opens at 1140 x 1032");
            second->close();
            second->screen = hd;
            second->setContentScaleFactor(1.5f);
            second->getSize(&size);
            check(size.getHeight() == 852, "getSize() is already limited before opening");
            second->release();
        }
        editor->close();
        editor->release();
        processor->disconnect(controller);
        controller->disconnect(processor);
        controller->terminate();
        processor->terminate();
        omtaudio::mock::clearRedirects();
    }
    DeinitModule();
    std::printf(gFailures ? "\n%d CHECK(S) FAILED\n" : "\nALL CHECKS PASSED\n", gFailures);
    return gFailures ? 1 : 0;
}
