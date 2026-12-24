// SPDX-License-Identifier: MIT
// Renders the OMT Receive editors offscreen to PNG files (no host window), with
// a simulated status, for documentation and visual checks, in both themes and
// languages. Fails if a text does not fit in its place.
//   receive_snapshot <output-folder>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "base/source/fobject.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "receive_controller.h"
#include "receive_editor.h"
#include "receive_ids.h"
#include "vstgui/lib/cbitmap.h"
#include "vstgui/lib/cdrawcontext.h"
#include "vstgui/lib/cframe.h"
#include "vstgui/lib/coffscreencontext.h"
#include "vstgui/lib/platform/platformfactory.h"

#ifdef _WIN32
// VSTGUI's image code needs COM, as a DAW's main thread has. Declared by hand
// to keep the macros of windows.h out of this file.
extern "C" __declspec(dllimport) long __stdcall CoInitializeEx(void*, unsigned long);
#endif

void* moduleHandle = nullptr;  // used by the SDK's module init (no real module here)
extern bool InitModule();
extern bool DeinitModule();

using namespace Steinberg;
using namespace Steinberg::Vst;
using namespace omtreceive;

namespace {

enum class Scene { Normal, Offline, Prefetch, StereoMix, Renamed, Routed };

void fakeStatus(ReceiveController* c, Scene scene, int meterCount, int active) {
    const bool offline = scene == Scene::Offline;
    auto* msg = new HostMessage;
    msg->setMessageID(kMsgStatus);
    IAttributeList* a = msg->getAttributes();
    a->setInt("hasSource", 1);
    a->setString("source", reinterpret_cast<const TChar*>(u"MOCK (Tone 8ch 48k)"));
    if (scene == Scene::Renamed) a->setString("openedAs", reinterpret_cast<const TChar*>(u"mock (TONE 8ch 48k)"));
    if (scene == Scene::Routed) {
        a->setString("source", reinterpret_cast<const TChar*>(u"ESTUDIO-PC (Matrix 1)"));
        a->setString("openedAs", reinterpret_cast<const TChar*>(u"estudio-pc (matrix 1)"));  // redirectedTo goes first
        a->setString("redirectedTo", reinterpret_cast<const TChar*>(u"ESTUDIO-PC (Voz)"));
    }
    a->setInt("state", 2);
    a->setInt("channels", 8);
    a->setFloat("srcRate", 48000);
    a->setFloat("hostRate", 48000);
    a->setFloat("target", 40);
    a->setFloat("buffered", 46.3);
    a->setFloat("drift", 2.1);
    a->setInt("underruns", 0);
    a->setInt("resyncs", 1);
    a->setInt("users", 3);
    a->setInt("aligned", 1);
    a->setInt("jumps", 2);
    a->setInt("backendOk", 1);
    a->setString("backend", reinterpret_cast<const TChar*>(u"mock (in-process test sources)"));
    a->setString("backendErr", reinterpret_cast<const TChar*>(u""));
    a->setInt("offline", offline ? 1 : 0);
    a->setInt("prefetch", scene == Scene::Prefetch ? 1 : 0);
    a->setFloat("effectiveTarget", scene == Scene::Prefetch ? 341 : 40);  // the "in use" text must fit too
    a->setInt("processing", 1);
    float meters[32] = {};
    for (int i = 0; i < active && i < 32; ++i) meters[i] = 0.25f + 0.08f * float(i % 3);
    if (scene == Scene::StereoMix) meters[0] = meters[1] = 0.95f;  // the sum of 8 channels is hot
    a->setBinary("meters", meters, sizeof(meters));
    a->setInt("meterCount", meterCount);
    c->notify(msg);
    msg->release();
}

bool snapshot(Variant v, const std::string& path, Scene scene, int theme, const char* language) {
    omtui::setLanguagePreference(language, false);
    auto* c = new ReceiveController(v);
    c->initialize(nullptr);
    c->setTheme(theme);
    c->selectSource(scene == Scene::Routed ? "ESTUDIO-PC (Matrix 1)" : "MOCK (Tone 8ch 48k)");
    if (v == Variant::Insert) {
        c->setParamNormalized(kParamInsertMode, 1.0);
        c->setParamNormalized(kParamGain, gainNormFromDb(-3.0));
        if (scene == Scene::StereoMix) c->setParamNormalized(kParamChannelCount, listNormFromIndex(kChannelsMixPairs, kNumChannelModes));
        fakeStatus(c, scene, 2, 2);
    } else {
        if (scene == Scene::StereoMix) c->setParamNormalized(kParamMultiMix, listNormFromIndex(kMultiMixPairs, kNumMultiMix));
        fakeStatus(c, scene, 32, scene == Scene::StereoMix ? 14 : 8);
    }
    auto* editor = new ReceiveEditor(c);
    bool ok = editor->createFrame(), fits = true;
    if (ok) {
        omtui::setLanguagePreference(language, false);  // createFrame() read the user's settings
        editor->updateNow();
        for (const auto& t : editor->textsThatDoNotFit()) {
            std::printf("DOES NOT FIT [%s]: %s\n", language, t.c_str());
            fits = false;
        }
        VSTGUI::CFrame* frame = editor->getFrame();
        const VSTGUI::CRect r = frame->getViewSize();
        auto bitmap = VSTGUI::renderBitmapOffscreen(VSTGUI::CPoint(r.getWidth(), r.getHeight()), 1.0,
                                                    [&](VSTGUI::CDrawContext& ctx) { frame->drawRect(&ctx, r); });
        ok = false;
        if (bitmap && bitmap->getPlatformBitmap()) {
            auto png = VSTGUI::getPlatformFactory().createBitmapMemoryPNGRepresentation(bitmap->getPlatformBitmap());
            if (FILE* f = std::fopen(path.c_str(), "wb")) {
                ok = std::fwrite(png.data(), 1, png.size(), f) == png.size() && png.size() > 0;
                std::fclose(f);
            }
        }
        editor->close();
    }
    editor->release();
    c->terminate();
    c->release();
    std::printf("%s %s\n", ok ? "wrote" : "FAILED", path.c_str());
    return ok && fits;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : ".";
#ifdef _WIN32
    _putenv_s("OMTAUDIO_BACKEND", "mock");
#else
    setenv("OMTAUDIO_BACKEND", "mock", 1);
#endif
#ifdef _WIN32
    CoInitializeEx(nullptr, 2 /* COINIT_APARTMENTTHREADED */);
#endif
    InitModule();
    bool ok = true;
    for (int theme = 0; theme < 2; ++theme) {
        for (const char* language : {"en", "es"}) {
            const std::string suffix = std::string(language == std::string("en") ? "" : "_es") + (theme == 0 ? ".png" : "_light.png");
            ok = snapshot(Variant::Insert, dir + "/omt_receive_insert" + suffix, Scene::Normal, theme, language) && ok;
            ok = snapshot(Variant::Multi, dir + "/omt_receive_multi" + suffix, Scene::Offline, theme, language) && ok;
            // Round 3: prefetch note (insert) and stereo mix (Multi). Also checks that the texts fit.
            ok = snapshot(Variant::Insert, dir + "/omt_receive_insert_prefetch" + suffix, Scene::Prefetch, theme, language) && ok;
            ok = snapshot(Variant::Insert, dir + "/omt_receive_insert_renamed" + suffix, Scene::Renamed, theme, language) && ok;
            ok = snapshot(Variant::Insert, dir + "/omt_receive_insert_routed" + suffix, Scene::Routed, theme, language) && ok;
            ok = snapshot(Variant::Multi, dir + "/omt_receive_multi_mix" + suffix, Scene::StereoMix, theme, language) && ok;
        }
    }
    DeinitModule();
    return ok ? 0 : 1;
}
