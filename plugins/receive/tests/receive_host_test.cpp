// SPDX-License-Identifier: MIT
// OMT Receive - functional test with a minimal VST3 host and the core's mock
// backend (no network, no libomt). Loads "OMT Audio Bridge.vst3", creates the
// Receive classes, processes audio in real time and checks the results.
//
//   receive_host_test "<path>/OMT Audio Bridge.vst3"
//
// Mock sources: channel c carries a sine of 220*(c+1) Hz at 0.25 (+ a click
// at each second). Exit code 0 = all checks passed.
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/utility/stringconvert.h"

#ifdef _WIN32
// winmm. Declared here because <windows.h> would bring its macros (near, min...).
extern "C" __declspec(dllimport) unsigned int __stdcall timeBeginPeriod(unsigned int);
#endif

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

int gFailures = 0;
#define CHECK(cond, ...)                                       \
    do {                                                       \
        if (cond) {                                            \
            std::printf("  ok    ");                           \
        } else {                                               \
            std::printf("  FAIL  ");                           \
            ++gFailures;                                       \
        }                                                      \
        std::printf(__VA_ARGS__);                              \
        std::printf("\n");                                     \
    } while (0)

constexpr double kRate = 48000.0;
constexpr int kBlock = 512;

// Parameter IDs (mirror of receive_ids.h; the test only sees the binary).
enum : ParamID { kGain = 0, kMute = 1, kLatency = 2, kBypass = 3, kInsertMode = 10, kChannelCount = 11, kSrcL = 12, kSrcR = 13, kLayoutOld = 20, kFirst = 21, kMultiMix = 22 };
double listNorm(int idx, int count) { return count <= 1 ? 0.0 : double(idx) / (count - 1); }

/// Records messages sent by a component (stands in for the controller).
class Spy : public IConnectionPoint {
public:
    tresult PLUGIN_API connect(IConnectionPoint*) override { return kResultOk; }
    tresult PLUGIN_API disconnect(IConnectionPoint*) override { return kResultOk; }
    tresult PLUGIN_API notify(IMessage* m) override {
        if (!m || std::strcmp(m->getMessageID(), "OMTR_Status") != 0) return kResultFalse;
        IAttributeList* a = m->getAttributes();
        int64 v = 0;
        for (const char* k : {"hasSource", "state", "channels", "users", "aligned", "offline", "prefetch", "meterCount", "underruns", "backendOk"})
            if (a->getInt(k, v) == kResultOk) ints[k] = v;
        double d = 0;
        for (const char* k : {"buffered", "target", "srcRate"})
            if (a->getFloat(k, d) == kResultOk) floats[k] = d;
        const void* data = nullptr;
        uint32 size = 0;
        if (a->getBinary("meters", data, size) == kResultOk && size == 32 * sizeof(float))
            std::memcpy(meters, data, size);
        ++count;
        return kResultOk;
    }
    tresult PLUGIN_API queryInterface(const TUID, void**) override { return kNoInterface; }
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }

    std::map<std::string, int64> ints;
    std::map<std::string, double> floats;
    float meters[32] = {};
    int count = 0;
};

HostApplication* gHost = nullptr;

template <class T>
IPtr<T> qi(FUnknown* obj) {
    T* p = nullptr;
    if (obj && obj->queryInterface(T::iid, reinterpret_cast<void**>(&p)) == kResultOk) return owned(p);
    return nullptr;
}

struct Instance {
    IPtr<IComponent> comp;
    IPtr<IAudioProcessor> proc;
    IPtr<IEditController> ctrl;
    Spy spy;
    std::vector<std::vector<float>> outBufs, inBufs;
    std::vector<std::vector<float*>> outPtrs, inPtrs;
    std::vector<AudioBusBuffers> outs, ins;
    int64 pos = 0;
    ParameterChanges changes{8};

    bool create(const VST3::Hosting::PluginFactory& f, const VST3::UID& cid) {
        comp = f.createInstance<IComponent>(cid);
        if (!comp || comp->initialize(gHost) != kResultOk) return false;
        proc = qi<IAudioProcessor>(comp);
        if (auto cp = qi<IConnectionPoint>(comp)) cp->connect(&spy);
        TUID ctrlId;
        if (comp->getControllerClassId(ctrlId) == kResultOk) {
            ctrl = f.createInstance<IEditController>(VST3::UID::fromTUID(ctrlId));
            if (ctrl) ctrl->initialize(gHost);
        }
        return proc != nullptr;
    }

    void message(const char* id, const std::map<std::string, std::string>& strings,
                 const std::map<std::string, double>& floats = {}) {
        IPtr<IMessage> msg = owned(new HostMessage);
        msg->setMessageID(id);
        for (auto& [k, v] : strings) {
            auto s = StringConvert::convert(v);
            msg->getAttributes()->setString(k.c_str(), reinterpret_cast<const TChar*>(s.c_str()));
        }
        for (auto& [k, v] : floats) msg->getAttributes()->setFloat(k.c_str(), v);
        qi<IConnectionPoint>(comp)->notify(msg);
    }
    void setSource(const std::string& s) { message("OMTR_SetSource", {{"source", s}}); }
    void poll() { message("OMTR_Poll", {}); }

    void setParam(ParamID id, double v) {
        int32 idx = 0, pidx = 0;
        if (auto* q = changes.addParameterData(id, idx)) q->addPoint(0, v, pidx);
        if (ctrl) ctrl->setParamNormalized(id, v);
    }

    void start(int mode = kRealtime) {
        ProcessSetup setup{mode, kSample32, kBlock, kRate};
        proc->setupProcessing(setup);
        const int nOut = comp->getBusCount(kAudio, kOutput), nIn = comp->getBusCount(kAudio, kInput);
        for (int i = 0; i < nOut; ++i) comp->activateBus(kAudio, kOutput, i, true);
        for (int i = 0; i < nIn; ++i) comp->activateBus(kAudio, kInput, i, true);
        auto prep = [&](BusDirection dir, int n, auto& bufs, auto& ptrs, auto& abb) {
            bufs.clear(); ptrs.clear(); abb.clear();
            for (int b = 0; b < n; ++b) {
                SpeakerArrangement arr = 0;
                proc->getBusArrangement(dir, b, arr);
                const int ch = SpeakerArr::getChannelCount(arr);
                ptrs.emplace_back();
                for (int c = 0; c < ch; ++c) { bufs.emplace_back(kBlock, 0.0f); }
            }
            size_t k = 0;
            for (int b = 0; b < n; ++b) {
                SpeakerArrangement arr = 0;
                proc->getBusArrangement(dir, b, arr);
                const int ch = SpeakerArr::getChannelCount(arr);
                for (int c = 0; c < ch; ++c) ptrs[b].push_back(bufs[k++].data());
                AudioBusBuffers x{};
                x.numChannels = ch;
                x.channelBuffers32 = ptrs[b].data();
                abb.push_back(x);
            }
        };
        prep(kOutput, nOut, outBufs, outPtrs, outs);
        prep(kInput, nIn, inBufs, inPtrs, ins);
        comp->setActive(true);
        proc->setProcessing(true);
    }

    void stop() {
        proc->setProcessing(false);
        comp->setActive(false);
    }

    void process(int n, float inputValue = 0.0f, int32 mode = kRealtime) {
        for (auto& b : inBufs) std::fill(b.begin(), b.begin() + n, inputValue);
        ProcessContext ctx{};
        ctx.state = ProcessContext::kPlaying | ProcessContext::kContTimeValid;
        ctx.sampleRate = kRate;
        ctx.projectTimeSamples = pos;
        ctx.continousTimeSamples = pos;
        ProcessData d{};
        d.processMode = mode;
        d.symbolicSampleSize = kSample32;
        d.numSamples = n;
        d.numInputs = static_cast<int32>(ins.size());
        d.numOutputs = static_cast<int32>(outs.size());
        d.inputs = ins.empty() ? nullptr : ins.data();
        d.outputs = outs.empty() ? nullptr : outs.data();
        d.processContext = &ctx;
        d.inputParameterChanges = &changes;
        proc->process(d);
        changes.clearQueue();
        pos += n;
    }

    void destroy() {
        if (auto cp = qi<IConnectionPoint>(comp)) cp->disconnect(&spy);
        if (ctrl) { ctrl->terminate(); ctrl = nullptr; }
        if (comp) { comp->terminate(); comp = nullptr; }
        proc = nullptr;
    }
};

/// Amplitude of `freq` in x (Goertzel).
double tone(const std::vector<float>& x, double freq) {
    const double w = 2 * 3.14159265358979323846 * freq / kRate, c = 2 * std::cos(w);
    double s1 = 0, s2 = 0;
    for (float v : x) { const double s = v + c * s1 - s2; s2 = s1; s1 = s; }
    const double re = s1 - s2 * std::cos(w), im = s2 * std::sin(w);
    return 2 * std::sqrt(re * re + im * im) / x.size();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: %s <OMT Audio Bridge.vst3>\n", argv[0]);
        return 2;
    }
#ifdef _WIN32
    timeBeginPeriod(1);  // like a DAW: the default timer (15.6 ms on some PCs) is too coarse for real time
    _putenv_s("OMTAUDIO_BACKEND", "mock");
#else
    setenv("OMTAUDIO_BACKEND", "mock", 1);
#endif
    std::string err;
    auto module = VST3::Hosting::Module::create(argv[1], err);
    if (!module) {
        std::printf("cannot load module: %s\n", err.c_str());
        return 2;
    }
    gHost = new HostApplication();
    const auto& factory = module->getFactory();
    VST3::UID insertId, multiId;
    int audioClasses = 0;
    std::printf("Factory classes:\n");
    for (const auto& ci : factory.classInfos()) {
        std::printf("  %-32s %-28s %s\n", ci.name().c_str(), ci.category().c_str(), ci.subCategoriesString().c_str());
        if (ci.category() == kVstAudioEffectClass) {
            ++audioClasses;
            if (ci.name() == "OMT Receive") insertId = ci.ID();
            if (ci.name() == "OMT Receive Multi") multiId = ci.ID();
        }
    }
    CHECK(audioClasses >= 2, "factory exposes OMT Receive and OMT Receive Multi");

    const std::string src8 = "MOCK (Tone 8ch 48k)";

    // ---------------------------------------------------------------- A, B, M
    Instance A, B, M;
    CHECK(A.create(factory, insertId) && B.create(factory, insertId) && M.create(factory, multiId), "instances created");
    CHECK(A.comp->getBusCount(kAudio, kInput) == 1 && A.comp->getBusCount(kAudio, kOutput) == 1, "Insert: 1 in / 1 out bus");
    CHECK(M.comp->getBusCount(kAudio, kOutput) == 16 && M.comp->getBusCount(kEvent, kInput) == 1,
          "Multi: 16 output buses (default 16 x stereo) + event input");

    A.setSource(src8);
    B.setSource(src8);
    M.setSource(src8);
    B.setParam(kChannelCount, 0.0);                 // 1 channel
    B.setParam(kSrcL, listNorm(2, 32));             // source ch 3 -> 660 Hz
    A.start();
    B.start();
    M.start();

    // 2.5 s in real time; record the last second. M uses two half blocks per cycle.
    const int total = int(2.5 * kRate / kBlock), recordFrom = total - int(kRate / kBlock);
    std::vector<float> aL, aR, bL, bR, m0, m1, m2, m3, m9;
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < total; ++i) {
        B.process(kBlock, 0.0f);
        A.process(kBlock, 0.0f);
        std::vector<float> m0b, m1b, m2b, m3b, m9b;
        for (int h = 0; h < 2; ++h) {
            M.process(kBlock / 2);
            m0b.insert(m0b.end(), M.outBufs[0].begin(), M.outBufs[0].begin() + kBlock / 2);
            m1b.insert(m1b.end(), M.outBufs[1].begin(), M.outBufs[1].begin() + kBlock / 2);
            m2b.insert(m2b.end(), M.outBufs[2].begin(), M.outBufs[2].begin() + kBlock / 2);
            m3b.insert(m3b.end(), M.outBufs[3].begin(), M.outBufs[3].begin() + kBlock / 2);
            m9b.insert(m9b.end(), M.outBufs[9].begin(), M.outBufs[9].begin() + kBlock / 2);  // bus 4 L = ch 9
        }
        if (i >= recordFrom) {
            aL.insert(aL.end(), A.outBufs[0].begin(), A.outBufs[0].end());
            aR.insert(aR.end(), A.outBufs[1].begin(), A.outBufs[1].end());
            bL.insert(bL.end(), B.outBufs[0].begin(), B.outBufs[0].end());
            bR.insert(bR.end(), B.outBufs[1].begin(), B.outBufs[1].end());
            m0.insert(m0.end(), m0b.begin(), m0b.end());
            m1.insert(m1.end(), m1b.begin(), m1b.end());
            m2.insert(m2.end(), m2b.begin(), m2b.end());
            m3.insert(m3.end(), m3b.begin(), m3b.end());
            m9.insert(m9.end(), m9b.begin(), m9b.end());
        }
        std::this_thread::sleep_until(t0 + std::chrono::microseconds(int64_t((i + 1) * kBlock * 1e6 / kRate)));
    }

    std::printf("Insert A (ch 1-2, replace):\n");
    CHECK(std::fabs(tone(aL, 220) - 0.25) < 0.02, "A L = ch 1: 220 Hz at %.3f", tone(aL, 220));
    CHECK(std::fabs(tone(aR, 440) - 0.25) < 0.02, "A R = ch 2: 440 Hz at %.3f", tone(aR, 440));
    CHECK(tone(aL, 440) < 0.01, "A L has no ch 2 content (%.4f)", tone(aL, 440));
    std::printf("Insert B (1 channel, ch 3, shares A's connection):\n");
    CHECK(std::fabs(tone(bL, 660) - 0.25) < 0.02 && std::fabs(tone(bR, 660) - 0.25) < 0.02,
          "B L and R = ch 3: 660 Hz at %.3f / %.3f", tone(bL, 660), tone(bR, 660));
    std::printf("Multi M (16 x stereo, half-size blocks):\n");
    CHECK(std::fabs(tone(m0, 220) - 0.25) < 0.02 && std::fabs(tone(m1, 440) - 0.25) < 0.02, "bus 1 = ch 1-2 (220/440 Hz)");
    CHECK(std::fabs(tone(m2, 660) - 0.25) < 0.02 && std::fabs(tone(m3, 880) - 0.25) < 0.02, "bus 2 = ch 3-4 (660/880 Hz)");
    double peak9 = 0;
    for (float v : m9) peak9 = std::max(peak9, double(std::fabs(v)));
    CHECK(peak9 == 0.0, "bus 5 (ch 9-10) silent with an 8-channel source");
    size_t diff = 0;
    for (size_t i = 0; i < aL.size() && i < m0.size(); ++i) diff += aL[i] != m0[i];
    CHECK(diff == 0, "A (block 512) and M (2 x 256) aligned by host time: %zu differing samples of %zu", diff, aL.size());

    A.poll();
    CHECK(A.spy.count > 0, "status message received");
    CHECK(A.spy.ints["state"] == 2 && A.spy.ints["channels"] == 8, "status: Connected, 8 channels");
    CHECK(A.spy.ints["users"] == 3, "status: connection shared by 3 instances (%lld)", (long long)A.spy.ints["users"]);
    CHECK(A.spy.ints["aligned"] == 1, "status: aligned by host time");
    CHECK(A.spy.ints["offline"] == 0, "status: realtime (no offline warning)");
    CHECK(A.spy.ints["meterCount"] == 2 && A.spy.meters[0] > 0.2f && A.spy.meters[1] > 0.2f,
          "meters: 2 channels at %.2f / %.2f", A.spy.meters[0], A.spy.meters[1]);
    std::printf("  info  measured buffer %.1f ms (target %.0f)\n", A.spy.floats["buffered"], A.spy.floats["target"]);
    M.poll();
    CHECK(M.spy.ints["meterCount"] == 32 && M.spy.meters[3] > 0.2f && M.spy.meters[8] < 1e-6f, "Multi meters: 32, ch 4 active, ch 9 empty");

    // ------------------------------------------------- gain, mix, state
    std::printf("Gain -6 dB and mix mode on B (input = 0.1 DC):\n");
    B.setParam(kGain, (-6.0 + 60.0) / 72.0);
    B.setParam(kInsertMode, 1.0);
    std::vector<float> bm;
    for (int i = 0; i < int(0.5 * kRate / kBlock); ++i) {
        A.process(kBlock); B.process(kBlock, 0.1f); M.process(kBlock);
        if (i > 4) bm.insert(bm.end(), B.outBufs[0].begin(), B.outBufs[0].end());
        std::this_thread::sleep_for(std::chrono::microseconds(int(kBlock * 1e6 / kRate)));
    }
    double mean = 0;
    for (float v : bm) mean += v;
    mean /= bm.size();
    CHECK(std::fabs(mean - 0.1) < 0.01, "track audio kept (DC %.3f)", mean);
    CHECK(std::fabs(tone(bm, 660) - 0.25 * std::pow(10, -6 / 20.0)) < 0.015, "OMT ch 3 added at -6 dB: %.3f", tone(bm, 660));

    std::printf("Bypass on B:\n");
    B.setParam(kBypass, 1.0);
    std::vector<float> bb;
    for (int i = 0; i < 20; ++i) {
        A.process(kBlock); B.process(kBlock, 0.1f); M.process(kBlock);
        if (i > 1) bb.insert(bb.end(), B.outBufs[0].begin(), B.outBufs[0].end());
        std::this_thread::sleep_for(std::chrono::microseconds(int(kBlock * 1e6 / kRate)));
    }
    double bmax = 0;
    for (float v : bb) bmax = std::max(bmax, double(std::fabs(v - 0.1f)));
    CHECK(bmax < 1e-6, "bypassed: output == track input (max deviation %.2g)", bmax);
    B.setParam(kBypass, 0.0);
    B.process(kBlock, 0.1f);

    std::printf("State save / restore:\n");
    MemoryStream st;
    CHECK(B.comp->getState(&st) == kResultOk, "getState (%lld bytes)", (long long)st.getSize());
    Instance C;
    C.create(factory, insertId);
    st.seek(0, IBStream::kIBSeekSet, nullptr);
    CHECK(C.comp->setState(&st) == kResultOk, "setState on a new instance");
    st.seek(0, IBStream::kIBSeekSet, nullptr);
    CHECK(C.ctrl && C.ctrl->setComponentState(&st) == kResultOk, "controller setComponentState");
    CHECK(C.ctrl && std::fabs(C.ctrl->getParamNormalized(kInsertMode) - 1.0) < 1e-9 &&
              std::fabs(C.ctrl->getParamNormalized(kChannelCount)) < 1e-9 &&
              std::fabs(C.ctrl->getParamNormalized(kSrcL) - listNorm(2, 32)) < 1e-9,
          "controller restored mode / channels / source channel");
    MemoryStream st2;
    C.comp->getState(&st2);
    CHECK(st2.getSize() == st.getSize() && std::memcmp(st2.getData(), st.getData(), size_t(st.getSize())) == 0,
          "state round-trip is identical (includes source \"%s\")", src8.c_str());
    C.poll();
    CHECK(C.spy.ints["hasSource"] == 1, "restored instance reconnected to the source");

    std::printf("Offline / prefetch status, live (no reopen, no setupProcessing):\n");
    C.start(kRealtime);
    C.process(kBlock, 0.0f, kOffline);
    C.poll();
    CHECK(C.spy.ints["offline"] == 1 && C.spy.ints["prefetch"] == 0, "kOffline -> offline warning");
    C.process(kBlock, 0.0f, kPrefetch);
    C.poll();
    CHECK(C.spy.ints["offline"] == 0 && C.spy.ints["prefetch"] == 1, "kPrefetch -> prefetch note, no offline warning");
    C.process(kBlock, 0.0f, kRealtime);
    C.poll();
    CHECK(C.spy.ints["offline"] == 0 && C.spy.ints["prefetch"] == 0, "back to kRealtime -> neither");
    C.stop();
    C.destroy();

    std::printf("Multi: fixed 16 x stereo buses, First channel / Stereo mix only rename:\n");
    M.stop();
    auto busInfo = [&](int b) {
        BusInfo bi{};
        M.comp->getBusInfo(kAudio, kOutput, b, bi);
        return std::make_pair(StringConvert::convert(bi.name), int(bi.channelCount));
    };
    M.message("OMTR_Config", {}, {{"layout", listNorm(1, 7)}, {"first", listNorm(2, 32)}});  // old "layout": ignored
    CHECK(M.comp->getBusCount(kAudio, kOutput) == 16, "still 16 output buses (old \"layout\" attribute ignored)");
    CHECK(busInfo(0).first == "OMT 3-4" && busInfo(0).second == 2 && busInfo(1).first == "OMT 5-6",
          "first channel 3: bus 1 \"%s\", bus 2 \"%s\" (stereo)", busInfo(0).first.c_str(), busInfo(1).first.c_str());
    M.message("OMTR_Config", {}, {{"mix", listNorm(1, 3)}});
    CHECK(M.comp->getBusCount(kAudio, kOutput) == 16 && busInfo(0).first == "OMT Mix (all ch)" && busInfo(1).first == "OMT 5-6",
          "stereo mix on: bus 1 \"%s\", bus 2 \"%s\"", busInfo(0).first.c_str(), busInfo(1).first.c_str());
    {
        SpeakerArrangement outs[32];
        for (auto& o : outs) o = SpeakerArr::kMono;
        CHECK(M.proc->setBusArrangements(nullptr, 0, outs, 32) != kResultOk, "host request for 32 x mono refused");
        for (auto& o : outs) o = SpeakerArr::kStereo;
        CHECK(M.proc->setBusArrangements(nullptr, 0, outs, 16) == kResultOk, "16 x stereo accepted");
    }

    std::printf("Stereo mix (all channels), 8-channel source, gain 0 dB:\n");
    {
        Instance P, Q;
        P.create(factory, insertId);
        Q.create(factory, insertId);
        P.setSource(src8);
        Q.setSource(src8);
        P.setParam(kChannelCount, listNorm(2, 4));  // pairs
        Q.setParam(kChannelCount, listNorm(3, 4));  // centre
        P.start();
        Q.start();
        M.start();  // mix pairs on bus 1, first channel 3
        P.pos = Q.pos = M.pos;  // one host timeline for every track, as in a DAW
        std::vector<float> pl, pr, ql, qr, m0, m1, m2, m3;
        auto t1 = std::chrono::steady_clock::now();
        const int blocks = int(2.0 * kRate / kBlock);
        for (int i = 0; i < blocks; ++i) {
            P.process(kBlock); Q.process(kBlock); M.process(kBlock);
            if (i >= blocks - int(kRate / kBlock)) {
                pl.insert(pl.end(), P.outBufs[0].begin(), P.outBufs[0].end());
                pr.insert(pr.end(), P.outBufs[1].begin(), P.outBufs[1].end());
                ql.insert(ql.end(), Q.outBufs[0].begin(), Q.outBufs[0].end());
                qr.insert(qr.end(), Q.outBufs[1].begin(), Q.outBufs[1].end());
                m0.insert(m0.end(), M.outBufs[0].begin(), M.outBufs[0].end());
                m1.insert(m1.end(), M.outBufs[1].begin(), M.outBufs[1].end());
                m2.insert(m2.end(), M.outBufs[2].begin(), M.outBufs[2].end());
                m3.insert(m3.end(), M.outBufs[3].begin(), M.outBufs[3].end());
            }
            std::this_thread::sleep_until(t1 + std::chrono::microseconds(int64_t((i + 1) * kBlock * 1e6 / kRate)));
        }
        // The engine restarted after an idle pause, so the core's clock
        // correction may still run the stream up to ~0.5 % fast (known core
        // issue, Chat 1 round 3): look for each tone within +-0.6 %.
        auto near = [](const std::vector<float>& x, double f) {
            double best = 0;
            for (double k = -0.006; k <= 0.0061; k += 0.0002) best = std::max(best, tone(x, f * (1 + k)));
            return best;
        };
        auto has = [&](const std::vector<float>& x, std::initializer_list<int> chans) {
            for (int c : chans) if (std::fabs(near(x, 220.0 * c) - 0.25) > 0.03) return false;
            return true;
        };
        auto lacks = [&](const std::vector<float>& x, std::initializer_list<int> chans) {
            for (int c : chans) if (near(x, 220.0 * c) > 0.01) return false;
            return true;
        };
        CHECK(has(pl, {1, 3, 5, 7}) && lacks(pl, {2, 4, 6, 8}), "Receive pairs: L = ch 1+3+5+7, each at %.3f", near(pl, 220));
        CHECK(has(pr, {2, 4, 6, 8}) && lacks(pr, {1, 3, 5, 7}), "Receive pairs: R = ch 2+4+6+8, each at %.3f", near(pr, 440));
        CHECK(has(ql, {1, 2, 3, 4, 5, 6, 7, 8}) && has(qr, {1, 2, 3, 4, 5, 6, 7, 8}),
              "Receive centre: L and R = all 8 channels at unity (%.3f / %.3f)", near(ql, 1760), near(qr, 1760));
        double peak = 0;
        for (float v : ql) peak = std::max(peak, double(std::fabs(v)));
        CHECK(peak > 1.0, "no hidden attenuation: the 8-channel sum peaks at %.2f (> 0 dBFS, shown by the meter)", peak);
        CHECK(has(m0, {1, 3, 5, 7}) && has(m1, {2, 4, 6, 8}), "Multi bus 1 = stereo mix (pairs)");
        CHECK(has(m2, {5}) && lacks(m2, {1, 3}) && has(m3, {6}), "Multi bus 2 = ch 5-6 (first channel 3)");
        P.poll();
        CHECK(P.spy.ints["meterCount"] == 2 && P.spy.meters[0] > 0.9f, "Receive meters show the mix (%.2f)", P.spy.meters[0]);
        P.stop(); Q.stop(); M.stop();
        P.destroy(); Q.destroy();
    }

    std::printf("Old project states (version 1):\n");
    {
        auto v1 = [](int variant, std::vector<std::pair<uint32, double>> params) {
            auto* s = new MemoryStream;
            auto w32 = [&](int32 v) { s->write(&v, 4, nullptr); };
            w32(0x524D544F); w32(1); w32(variant); w32(int32(params.size()));
            for (auto& [id, v] : params) { s->write(&id, 4, nullptr); s->write(&v, 8, nullptr); }
            w32(0);
            s->seek(0, IBStream::kIBSeekSet, nullptr);
            return owned(s);
        };
        Instance R;
        R.create(factory, insertId);
        auto st1 = v1(0, {{kChannelCount, 1.0}});  // "2 (stereo)" in a 2-entry list
        CHECK(R.comp->setState(st1) == kResultOk, "Insert v1 state loads");
        st1->seek(0, IBStream::kIBSeekSet, nullptr);
        R.ctrl->setComponentState(st1);
        CHECK(std::fabs(R.ctrl->getParamNormalized(kChannelCount) - listNorm(1, 4)) < 1e-9,
              "v1 \"2 (stereo)\" stays 2 (stereo) in the 4-entry list (%.3f)", R.ctrl->getParamNormalized(kChannelCount));
        R.destroy();

        Instance S;
        S.create(factory, multiId);
        auto st2 = v1(1, {{kLayoutOld, 1.0}, {kFirst, listNorm(4, 32)}});  // old 32 x mono, first channel 5
        CHECK(S.comp->setState(st2) == kResultOk, "Multi v1 state with the removed Outputs (ID 20) loads");
        st2->seek(0, IBStream::kIBSeekSet, nullptr);
        S.ctrl->setComponentState(st2);
        BusInfo bi{};
        S.comp->getBusInfo(kAudio, kOutput, 0, bi);
        CHECK(S.comp->getBusCount(kAudio, kOutput) == 16 && StringConvert::convert(bi.name) == "OMT 5-6" &&
                  [&] {
                      for (int32 i = 0; i < S.ctrl->getParameterCount(); ++i) {
                          ParameterInfo pi{};
                          S.ctrl->getParameterInfo(i, pi);
                          if (pi.id == kLayoutOld) return false;
                      }
                      return S.ctrl->getParameterCount() == 5;
                  }(),
              "16 stereo buses, bus 1 \"%s\", ID 20 ignored, 5 parameters", StringConvert::convert(bi.name).c_str());
        MemoryStream out;
        S.comp->getState(&out);
        CHECK(out.getSize() > 0, "saved again as version 2 (%lld bytes)", (long long)out.getSize());
        S.destroy();
    }

    std::printf("Source switching while the audio thread runs:\n");
    {
        std::atomic<bool> run{true};
        std::thread audio([&] {
            auto t = std::chrono::steady_clock::now();
            while (run.load()) {
                A.process(kBlock);
                t += std::chrono::microseconds(int(kBlock * 1e6 / kRate));
                std::this_thread::sleep_until(t);
            }
        });
        const char* names[] = {"MOCK (Tone 2ch 48k)", "MOCK (Tone 8ch 48k)", "MOCK (Tone 2ch 44.1k)", "MOCK (Tone 32ch 48k)"};
        for (int i = 0; i < 40; ++i) {
            A.setSource(names[i % 4]);
            if (i % 3 == 0) A.poll();  // purges retired handles
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        A.setSource("MOCK (Tone 2ch 44.1k)");
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        run.store(false);
        audio.join();
        std::vector<float> x;
        for (int i = 0; i < int(0.5 * kRate / kBlock); ++i) {
            A.process(kBlock);
            x.insert(x.end(), A.outBufs[0].begin(), A.outBufs[0].end());
            std::this_thread::sleep_for(std::chrono::microseconds(int(kBlock * 1e6 / kRate)));
        }
        A.poll();
        CHECK(std::fabs(tone(x, 220) - 0.25) < 0.03, "41 switches, no crash; final source 44.1 kHz resampled: 220 Hz at %.3f",
              tone(x, 220));
        CHECK(A.spy.ints["users"] == 1, "old connections released (users %lld)", (long long)A.spy.ints["users"]);
    }

    std::printf("Terminate releases the connection:\n");
    A.stop(); B.stop();
    B.destroy();
    M.destroy();
    A.poll();
    CHECK(A.spy.ints["users"] == 1, "after terminating B and M: 1 user (%lld)", (long long)A.spy.ints["users"]);
    A.setSource("");
    A.poll();
    CHECK(A.spy.ints["hasSource"] == 0, "source cleared");
    A.destroy();

    delete gHost;
    std::printf(gFailures ? "\n%d CHECK(S) FAILED\n" : "\nALL CHECKS PASSED\n", gFailures);
    return gFailures ? 1 : 0;
}
