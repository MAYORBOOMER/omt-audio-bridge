// SPDX-License-Identifier: MIT
// Renders the OMT Send editor offscreen to PNG files, with a simulated status,
// for documentation and visual checks, in both
// themes and languages. Fails if a text does not fit in its place.
//   omt_send_snapshot <output-folder>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/utility/stringconvert.h"
#include "send_controller.h"
#include "send_editor.h"
#include "send_ids.h"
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
using namespace omtsend;

namespace {

struct Scene {
    const char* file;
    bool shared;
    const char *own, *group, *track, *name, *address;
    int channels, trackChannels, first, count, connections, contributors;
    bool overlap, offline;
};

void fakeStatus(SendController* c, const Scene& s) {
    IPtr<IMessage> msg = owned(new HostMessage);
    msg->setMessageID(kMsgStatus);
    IAttributeList* a = msg->getAttributes();
    auto str = [a](const char* k, const std::string& v) {
        a->setString(k, reinterpret_cast<const TChar*>(StringConvert::convert(v).c_str()));
    };
    for (const char* k : {"hasRoute", "available", "aligned", "backendOk", "running"}) a->setInt(k, 1);
    str("wanted", s.name);
    str("name", s.name);
    str("address", s.address);
    str("backend", "libomt");
    str("backendErr", "");
    a->setInt("channels", s.channels);
    a->setInt("trackChannels", s.trackChannels);
    a->setInt("first", s.first);
    a->setInt("count", s.count);
    a->setInt("connections", s.connections);
    a->setInt("contributors", s.contributors);
    a->setInt("frames", 1284220);
    a->setInt("offline", s.offline);
    a->setFloat("hostRate", 48000);
    a->setFloat("outRate", 48000);
    unsigned char map[kMaxCh] = {};
    float meters[kMaxCh] = {};
    for (int i = 0; i < s.channels; ++i) map[i] = s.shared ? kChOther : kChFree;
    for (int i = 0; i < s.count; ++i) {
        map[s.first + i] = s.overlap && i == 0 ? kChOverlap : kChMine;
        meters[i] = 0.55f - 0.09f * float((i * 5) % 4);
    }
    a->setBinary("map", map, sizeof(map));
    a->setBinary("meters", meters, sizeof(meters));
    c->notify(msg);
}

bool snapshot(const Scene& s, const std::string& path, int theme, const char* language) {
    omtui::setLanguagePreference(language, false);
    auto* c = new SendController;
    c->initialize(nullptr);
    c->setTheme(theme);
    c->setParamNormalized(kParamMode, s.shared ? 1.0 : 0.0);
    if (*(s.shared ? s.group : s.own)) c->setCustomName(s.shared ? s.group : s.own);
    c->setParamNormalized(kParamFirstChannel, listNormFromIndex(s.first, kMaxCh));
    {
        IPtr<IAttributeList> info = HostAttributeList::make();
        info->setString(ChannelContext::kChannelNameKey,
                        reinterpret_cast<const TChar*>(StringConvert::convert(s.track).c_str()));
        c->setChannelContextInfos(info);
    }
    fakeStatus(c, s);
    auto* editor = new SendEditor(c);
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
                ok = !png.empty() && std::fwrite(png.data(), 1, png.size(), f) == png.size();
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
    CoInitializeEx(nullptr, 2 /* COINIT_APARTMENTTHREADED */);
#endif
    InitModule();
    const Scene scenes[] = {
        {"omt_send_track", false, "", "", "Voz", "Voz", "ESTUDIO-PC (Voz)", 2, 2, 0, 2, 2, 1, false, false},
        {"omt_send_shared", true, "", "Multipista", "Bajo", "Multipista", "ESTUDIO-PC (Multipista)", 8, 2, 2, 2, 3, 4, false, false},
        {"omt_send_overlap", true, "", "Multipista", "Bajo", "Multipista", "ESTUDIO-PC (Multipista)", 8, 2, 2, 2, 2, 4, true, false},
        {"omt_send_master32", false, "Mezcla", "", "Master", "Mezcla", "ESTUDIO-PC (Mezcla)", 32, 32, 0, 32, 0, 1, false, true},
    };
    bool ok = true;
    for (const Scene& s : scenes)
        for (int theme = 0; theme < 2; ++theme)
            for (const char* language : {"en", "es"})
                ok = snapshot(s, dir + "/" + s.file + (language == std::string("en") ? "" : "_es") + (theme == 0 ? ".png" : "_light.png"), theme, language) && ok;
    DeinitModule();
    return ok ? 0 : 1;
}
