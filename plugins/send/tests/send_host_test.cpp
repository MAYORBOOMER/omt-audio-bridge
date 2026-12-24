// SPDX-License-Identifier: MIT
// OMT Send - functional test with a minimal VST3 host and the core's mock
// backend (no network, no libomt). Loads "OMT Audio Bridge.vst3", sends with
// OMT Send and receives with OMT Receive Multi from the same module.
//
//   omt_send_host_test "<path>/OMT Audio Bridge.vst3"
//
// Exit code 0 = all checks passed.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstchannelcontextinfo.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/utility/stringconvert.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

int gFailures = 0;
#define CHECK(cond, ...)                          \
    do {                                          \
        const bool ok_ = (cond);                  \
        std::printf(ok_ ? "  ok    " : "  FAIL  "); \
        if (!ok_) ++gFailures;                    \
        std::printf(__VA_ARGS__);                 \
        std::printf("\n");                        \
    } while (0)

constexpr double kRate = 48000.0;
constexpr int kBlock = 512;
constexpr double kPi = 3.14159265358979323846;

// Mirror of send_ids.h (the test only sees the binary).
enum : ParamID { kGain = 0, kMute = 1, kBypass = 3, kMode = 10, kCount = 11, kFirst = 12, kLayout = 20 };
double listNorm(int idx, int count) { return double(idx) / (count - 1); }
double firstNorm(int ch1) { return listNorm(ch1 - 1, 32); }
double gainNorm(double db) { return (db + 60.0) / 72.0; }

HostApplication* gHost = nullptr;

template <class T>
IPtr<T> qi(FUnknown* obj) {
    T* p = nullptr;
    if (obj && obj->queryInterface(T::iid, reinterpret_cast<void**>(&p)) == kResultOk) return owned(p);
    return nullptr;
}

std::string str(IAttributeList* a, const char* key) {
    TChar buf[512] = {};
    return a->getString(key, buf, sizeof(buf)) == kResultOk ? StringConvert::convert(buf) : std::string();
}

/// Sits between processor and controller: records status, forwards messages.
class Relay : public IConnectionPoint {
public:
    IPtr<IConnectionPoint> target;
    std::map<std::string, int64> ints;
    std::map<std::string, std::string> strings;
    float meters[32] = {};
    unsigned char map[32] = {};

    tresult PLUGIN_API connect(IConnectionPoint*) override { return kResultOk; }
    tresult PLUGIN_API disconnect(IConnectionPoint*) override { return kResultOk; }
    tresult PLUGIN_API notify(IMessage* m) override {
        IAttributeList* a = m->getAttributes();
        for (const char* k : {"hasRoute", "available", "channels", "trackChannels", "first", "count", "connections", "frames",
                              "overruns", "contributors", "aligned", "offline", "running", "jumps"}) {
            int64 v = 0;
            if (a->getInt(k, v) == kResultOk) ints[k] = v;
        }
        for (const char* k : {"wanted", "name", "address", "openedAs"}) strings[k] = str(a, k);
        const void* d = nullptr;
        uint32 n = 0;
        if (a->getBinary("meters", d, n) == kResultOk && n == sizeof(meters)) std::memcpy(meters, d, n);
        if (a->getBinary("map", d, n) == kResultOk && n == sizeof(map)) std::memcpy(map, d, n);
        return target ? target->notify(m) : kResultOk;
    }
    tresult PLUGIN_API queryInterface(const TUID, void**) override { return kNoInterface; }
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }
};

/// Fills channel `ch` of a block that starts at host position `pos`.
using Generator = std::function<double(int ch, int64 pos)>;

struct Instance {
    IPtr<IComponent> comp;
    IPtr<IAudioProcessor> proc;
    IPtr<IEditController> ctrl;
    Relay relay;
    int sampleSize = kSample32, mode = kRealtime;
    bool inPlace = false;
    std::vector<std::vector<float>> in32, out32;
    std::vector<std::vector<double>> in64, out64;
    std::vector<std::vector<void*>> inPtrs, outPtrs;
    std::vector<AudioBusBuffers> ins, outs;
    int64 pos = 0;
    ParameterChanges changes{8};

    ~Instance() { destroy(); }

    bool create(const VST3::Hosting::PluginFactory& f, const VST3::UID& cid) {
        comp = f.createInstance<IComponent>(cid);
        if (!comp || comp->initialize(gHost) != kResultOk) return false;
        proc = qi<IAudioProcessor>(comp);
        TUID id;
        comp->getControllerClassId(id);
        ctrl = f.createInstance<IEditController>(VST3::UID::fromTUID(id));
        if (!ctrl || ctrl->initialize(gHost) != kResultOk) return false;
        relay.target = qi<IConnectionPoint>(ctrl);
        qi<IConnectionPoint>(comp)->connect(&relay);
        qi<IConnectionPoint>(ctrl)->connect(qi<IConnectionPoint>(comp));
        return true;
    }
    void message(const char* id, const std::map<std::string, std::string>& strings) {
        IPtr<IMessage> msg = owned(new HostMessage);
        msg->setMessageID(id);
        for (auto& [k, v] : strings)
            msg->getAttributes()->setString(k.c_str(), reinterpret_cast<const TChar*>(StringConvert::convert(v).c_str()));
        qi<IConnectionPoint>(comp)->notify(msg);
    }
    void receive(const std::string& source) { message("OMTR_SetSource", {{"source", source}}); }
    void ownName(const std::string& s) { message("OMTS_Names", {{"own", s}}); }
    void groupName(const std::string& s) { message("OMTS_Names", {{"group", s}}); }
    /// What a DAW does: tells the controller the name of the track.
    void trackName(const std::string& s) {
        auto listener = qi<ChannelContext::IInfoListener>(ctrl);
        IPtr<IAttributeList> a = HostAttributeList::make();
        a->setString(ChannelContext::kChannelNameKey, reinterpret_cast<const TChar*>(StringConvert::convert(s).c_str()));
        listener->setChannelContextInfos(a);
    }
    Relay& poll() { message("OMTS_Poll", {}); return relay; }

    /// Controller and processor, as a DAW does for a user edit.
    void setParam(ParamID id, double v) {
        int32 idx = 0, pidx = 0;
        if (auto* q = changes.addParameterData(id, idx)) q->addPoint(0, v, pidx);
        ctrl->setParamNormalized(id, v);
    }

    void start(int maxBlock = kBlock) {
        ProcessSetup setup{mode, sampleSize, maxBlock, kRate};
        proc->setupProcessing(setup);
        auto prep = [&](BusDirection dir, auto& b32, auto& b64, auto& ptrs, auto& abb) {
            b32.clear(); b64.clear(); ptrs.clear(); abb.clear();
            const int n = comp->getBusCount(kAudio, dir);
            for (int b = 0; b < n; ++b) {
                comp->activateBus(kAudio, dir, b, true);
                SpeakerArrangement arr = 0;
                proc->getBusArrangement(dir, b, arr);
                const int ch = SpeakerArr::getChannelCount(arr);
                ptrs.emplace_back();
                for (int c = 0; c < ch; ++c) {
                    b32.emplace_back(maxBlock, 0.0f);
                    b64.emplace_back(maxBlock, 0.0);
                    // vector moves keep the heap buffers, so these stay valid
                    ptrs.back().push_back(sampleSize == kSample32 ? (void*)b32.back().data() : (void*)b64.back().data());
                }
            }
            for (int b = 0; b < n; ++b) {
                AudioBusBuffers x{};
                x.numChannels = int32(ptrs[b].size());
                x.channelBuffers32 = reinterpret_cast<float**>(ptrs[b].data());
                abb.push_back(x);
            }
        };
        prep(kInput, in32, in64, inPtrs, ins);
        prep(kOutput, out32, out64, outPtrs, outs);
        if (inPlace)
            for (size_t b = 0; b < outPtrs.size(); ++b)
                for (size_t c = 0; c < outPtrs[b].size(); ++c) outPtrs[b][c] = inPtrs[b][c];
        comp->setActive(true);
        proc->setProcessing(true);
    }
    void stop() {
        proc->setProcessing(false);
        comp->setActive(false);
    }
    void process(int n, const Generator& gen = {}) {
        for (size_t c = 0; c < in32.size(); ++c)
            for (int i = 0; i < n; ++i) {
                const double v = gen ? gen(int(c), pos + i) : 0.0;
                if (sampleSize == kSample32) in32[c][i] = float(v);
                else in64[c][i] = v;
            }
        ProcessContext ctx{};
        ctx.state = ProcessContext::kPlaying | ProcessContext::kContTimeValid;
        ctx.sampleRate = kRate;
        ctx.projectTimeSamples = ctx.continousTimeSamples = pos;
        ProcessData d{};
        d.processMode = mode;
        d.symbolicSampleSize = sampleSize;
        d.numSamples = n;
        d.numInputs = int32(ins.size());
        d.numOutputs = int32(outs.size());
        d.inputs = ins.empty() ? nullptr : ins.data();
        d.outputs = outs.data();
        d.processContext = &ctx;
        d.inputParameterChanges = &changes;
        proc->process(d);
        changes.clearQueue();
        pos += n;
    }
    void destroy() {
        if (!comp) return;
        qi<IConnectionPoint>(ctrl)->disconnect(qi<IConnectionPoint>(comp));
        qi<IConnectionPoint>(comp)->disconnect(&relay);
        relay.target = nullptr;
        ctrl->terminate();
        ctrl = nullptr;
        comp->terminate();
        proc = nullptr;
        comp = nullptr;
    }
};

/// Amplitude of a tone near `freq`, averaged over 0.1 s segments (Goertzel with
/// a Hann window). Searches +-0.55 % because the receiver may play up to 0.5 %
/// faster or slower while it adjusts its buffer after connecting.
double tone(const std::vector<float>& x, double freq) {
    constexpr int kSeg = 4800;
    static const std::vector<double> window = [] {
        std::vector<double> w(kSeg);
        for (int i = 0; i < kSeg; ++i) w[size_t(i)] = 1 - std::cos(2 * kPi * i / kSeg);
        return w;
    }();
    double sum = 0;
    int segments = 0;
    for (size_t at = 0; at + kSeg <= x.size(); at += kSeg, ++segments) {
        double best = 0;
        for (int ppm = -5500; ppm <= 5500; ppm += 500) {
            const double w = 2 * kPi * freq * (1 + ppm * 1e-6) / kRate, c = 2 * std::cos(w);
            double s1 = 0, s2 = 0;
            for (size_t i = 0; i < kSeg; ++i) { const double s = x[at + i] * window[i] + c * s1 - s2; s2 = s1; s1 = s; }
            const double re = s1 - s2 * std::cos(w), im = s2 * std::sin(w);
            best = std::max(best, 2 * std::sqrt(re * re + im * im) / kSeg);
        }
        sum += best;
    }
    return segments ? sum / segments : 0;
}
/// Positions (fractions of a sample) of the clicks added to a 0.25 tone.
std::vector<double> clicks(const std::vector<float>& x) {
    std::vector<double> at;
    for (size_t i = 2; i + 2 < x.size(); ++i) {
        if (x[i] < 0.4f || x[i] < x[i - 1] || x[i] <= x[i + 1]) continue;
        const double l = x[i - 1], m = x[i], r = x[i + 1];
        at.push_back(double(i) + 0.5 * (l - r) / (l - 2 * m + r));  // parabola through the peak
    }
    return at;
}
double peak(const std::vector<float>& x) {
    double p = 0;
    for (float v : x) p = std::max(p, double(std::fabs(v)));
    return p;
}
Generator sines(double base, double step, double amp = 0.25) {
    return [=](int c, int64 p) { return amp * std::sin(2 * kPi * (base + step * c) * double(p % 48000) / kRate); };
}

/// Runs `cycle` once per block in real time.
void realtime(double seconds, const std::function<void(int)>& cycle) {
    const auto t0 = std::chrono::steady_clock::now();
    const int total = int(seconds * kRate / kBlock);
    for (int i = 0; i < total; ++i) {
        cycle(i);
        std::this_thread::sleep_until(t0 + std::chrono::microseconds(int64_t((i + 1) * kBlock * 1e6 / kRate)));
    }
}

/// Receives a source with OMT Receive Multi and keeps the last `keep` seconds.
struct Recorder {
    Instance rx;
    std::vector<std::vector<float>> ch{32};
    void open(const VST3::Hosting::PluginFactory& f, const VST3::UID& id, const std::string& source) {
        rx.create(f, id);
        rx.receive(source);
        rx.start();
    }
    void pull(bool record) {
        rx.process(kBlock);
        if (record)
            for (size_t c = 0; c < 32; ++c) ch[c].insert(ch[c].end(), rx.out32[c].begin(), rx.out32[c].end());
    }
    void clear() { for (auto& c : ch) c.clear(); }
};

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: %s <OMT Audio Bridge.vst3>\n", argv[0]);
        return 2;
    }
#ifdef _WIN32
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
    VST3::UID sendId, multiId;
    bool found = false;
    for (const auto& ci : factory.classInfos()) {
        if (ci.category() != kVstAudioEffectClass) continue;
        if (ci.name() == "OMT Send") { sendId = ci.ID(); found = ci.subCategoriesString() == "Fx|Network"; }
        if (ci.name() == "OMT Receive Multi") multiId = ci.ID();
    }
    CHECK(found, "factory exposes OMT Send (Fx|Network)");
    if (!found) return 1;

    // ---------------------------------------------------------- pass-through
    std::printf("Pass-through is bit-exact:\n");
    {
        std::mt19937 rng(1);
        std::uniform_real_distribution<double> dist(-1.5, 1.5);  // doubles that do not fit a float
        for (int size : {int(kSample32), int(kSample64)}) {
            Instance probe;
            probe.create(factory, sendId);
            CHECK(probe.proc->canProcessSampleSize(size) == kResultTrue, "%d bit samples accepted", size == kSample32 ? 32 : 64);
            for (bool inPlace : {false, true})
                for (int mode : {int(kRealtime), int(kOffline)}) {
                    Instance t;
                    t.create(factory, sendId);
                    t.sampleSize = size;
                    t.inPlace = inPlace;
                    t.mode = mode;
                    t.start();
                    size_t diff = 0;
                    std::vector<double> sent(kBlock * 2);
                    for (int i = 0; i < 60; ++i) {
                        // gain, mute, bypass and mono mix must not touch the track
                        if (i == 10) t.setParam(kGain, gainNorm(-9));
                        if (i == 20) t.setParam(kMute, 1);
                        if (i == 30) { t.setParam(kMute, 0); t.setParam(kBypass, 1); }
                        if (i == 40) { t.setParam(kBypass, 0); t.setParam(kCount, listNorm(1, 33)); }
                        const int n = i % 3 == 0 ? kBlock : 37 + i;
                        const int64 p0 = t.pos;
                        t.process(n, [&](int c, int64 p) { return sent[size_t(c * kBlock + (p - p0))] = dist(rng); });
                        for (int c = 0; c < 2; ++c)
                            for (int k = 0; k < n; ++k) {
                                const double v = sent[size_t(c * kBlock + k)];
                                if (size == kSample32) diff += ((float*)t.outPtrs[0][c])[k] != float(v);
                                else diff += ((double*)t.outPtrs[0][c])[k] != v;
                            }
                    }
                    CHECK(diff == 0, "%d bit, %s, %s: %zu different samples", size == kSample32 ? 32 : 64,
                          inPlace ? "in place" : "separate buffers", mode == kOffline ? "offline" : "realtime", diff);
                }
        }
    }

    // ------------------------------------------------------------- lifecycle
    std::printf("Lifecycle and master mix with 32 channels:\n");
    {
        Instance m;
        CHECK(m.create(factory, sendId), "instance created");
        CHECK(m.poll().ints["hasRoute"] == 0, "no source announced before the DAW activates the plugin");
        SpeakerArrangement a32 = 0xFFFFFFFFull, a33 = 0x1FFFFFFFFull, a2 = SpeakerArr::kStereo;
        CHECK(m.proc->setBusArrangements(&a33, 1, &a33, 1) != kResultTrue, "33 channels rejected");
        CHECK(m.proc->setBusArrangements(&a2, 1, &a32, 1) != kResultTrue, "different input and output rejected");
        CHECK(m.proc->setBusArrangements(&a32, 1, &a32, 1) == kResultTrue, "32 channels accepted");
        m.ownName("Mezcla");
        m.start();
        Recorder r;
        r.open(factory, multiId, "MOCK (Mezcla)");
        const auto gen = sines(200, 50);
        realtime(2.5, [&](int i) { m.process(kBlock, gen); r.pull(i > 130); });
        int good = 0;
        for (int c = 0; c < 32; ++c) good += std::fabs(tone(r.ch[size_t(c)], 200 + 50 * c) - 0.25) < 0.01 && peak(r.ch[size_t(c)]) < 0.26;
        CHECK(good == 32, "%d of 32 channels received with their own tone at 0.25", good);
        Relay& s = m.poll();
        CHECK(s.strings["address"] == "MOCK (Mezcla)" && s.ints["channels"] == 32, "status: %s, %lld ch", s.strings["address"].c_str(), (long long)s.ints["channels"]);
        CHECK(s.ints["connections"] == 1, "status: %lld receiver connected", (long long)s.ints["connections"]);
        CHECK(s.ints["running"] == 1 && s.ints["aligned"] == 1 && s.ints["overruns"] == 0, "status: running, aligned by host time, nothing dropped");
        CHECK(s.meters[0] > 0.2f && s.meters[31] > 0.2f, "meters: ch 1 %.2f, ch 32 %.2f", s.meters[0], s.meters[31]);
        // the same 32 channels on 2 buses of 16
        m.stop();
        m.setParam(kLayout, 1.0);
        CHECK(m.comp->getBusCount(kAudio, kInput) == 2 && m.comp->getBusCount(kAudio, kOutput) == 2, "layout 2 x 16: two buses");
        m.start();
        r.clear();
        realtime(1.5, [&](int i) { m.process(kBlock, gen); r.pull(i > 70); });
        good = 0;
        for (int c = 0; c < 32; ++c) good += std::fabs(tone(r.ch[size_t(c)], 200 + 50 * c) - 0.25) < 0.01;
        CHECK(good == 32 && m.out32[31] == m.in32[31], "2 x 16: %d of 32 channels received, track unchanged", good);
    }

    // ---------------------------------------------------------------- shared
    std::printf("Shared source \"Multipista\" (track 1 -> ch 1-2, track 2 -> ch 3-4, mono track 3 -> ch 5):\n");
    {
        Instance a, b, c;
        for (Instance* t : {&a, &b, &c}) {
            t->create(factory, sendId);
            t->setParam(kMode, 1);
            t->groupName("Multipista");
        }
        b.setParam(kFirst, firstNorm(3));
        c.setParam(kFirst, firstNorm(5));
        c.setParam(kCount, listNorm(1, 33));  // mono mix
        a.pos = 4800;                         // track 1 rendered 100 ms ahead
        for (Instance* t : {&a, &b, &c}) t->start();
        Recorder r;
        r.open(factory, multiId, "MOCK (Multipista)");
        // tone + a click at each second of the host timeline
        auto withClick = [](double f) {
            return [f](int ch, int64 p) { return p % 48000 == 0 ? 0.9 : 0.25 * std::sin(2 * kPi * (f + 100 * ch) * double(p % 48000) / kRate); };
        };
        realtime(3.5, [&](int i) {
            a.process(kBlock, withClick(300));
            b.process(kBlock / 2, withClick(500));
            b.process(kBlock / 2, withClick(500));
            c.process(kBlock, sines(700, 0));  // L = R
            r.pull(i > 130);
        });
        CHECK(std::fabs(tone(r.ch[0], 300) - 0.25) < 0.01 && std::fabs(tone(r.ch[1], 400) - 0.25) < 0.01, "ch 1-2 = track 1 (%.3f / %.3f)", tone(r.ch[0], 300), tone(r.ch[1], 400));
        CHECK(std::fabs(tone(r.ch[2], 500) - 0.25) < 0.01 && std::fabs(tone(r.ch[3], 600) - 0.25) < 0.01, "ch 3-4 = track 2 (%.3f / %.3f)", tone(r.ch[2], 500), tone(r.ch[3], 600));
        CHECK(std::fabs(tone(r.ch[4], 700) - 0.25) < 0.01, "ch 5 = track 3, L+R at the same level (%.3f)", tone(r.ch[4], 700));
        CHECK(tone(r.ch[0], 500) < 0.005 && tone(r.ch[2], 300) < 0.005 && peak(r.ch[5]) == 0, "no leakage between tracks, ch 6 silent");
        const auto ka = clicks(r.ch[0]), kb = clicks(r.ch[2]);
        double apart = ka.empty() || ka.size() != kb.size() ? 1e9 : 0;
        for (size_t i = 0; i < ka.size() && i < kb.size(); ++i) apart = std::max(apart, std::fabs(ka[i] - kb[i]));
        CHECK(apart < 0.1, "track 1 (100 ms ahead, block 512) and track 2 (block 256): %zu clicks, %.3f samples apart at most", ka.size(), apart);
        Relay& s = a.poll();
        CHECK(s.ints["contributors"] == 3 && s.ints["channels"] == 5, "status: %lld tracks, %lld channels", (long long)s.ints["contributors"], (long long)s.ints["channels"]);
        const unsigned char want[8] = {1, 1, 2, 2, 2, 0, 0, 0};
        CHECK(std::memcmp(s.map, want, 8) == 0, "channel map: 2 mine, 3 of other tracks, rest free");
        b.setParam(kFirst, firstNorm(2));
        CHECK(a.poll().map[1] == 3 && b.poll().map[1] == 3 && a.relay.map[0] == 1, "overlap on ch 2 detected by both tracks");
        b.setParam(kFirst, firstNorm(3));
        CHECK(a.poll().map[1] == 1, "overlap cleared");

        std::printf("Level and mute only affect what is sent:\n");
        a.setParam(kGain, gainNorm(-6));
        b.setParam(kMute, 1);
        r.clear();
        realtime(1.5, [&](int i) {
            a.process(kBlock, sines(300, 100));
            b.process(kBlock, sines(500, 100));
            c.process(kBlock, sines(700, 0));
            r.pull(i > 80);
        });
        CHECK(std::fabs(tone(r.ch[0], 300) - 0.25 * std::pow(10, -0.3)) < 0.005, "track 1 at -6 dB: %.3f", tone(r.ch[0], 300));
        CHECK(peak(r.ch[2]) == 0 && peak(r.ch[3]) == 0, "track 2 muted: ch 3-4 silent");
        CHECK(std::fabs(tone(r.ch[4], 700) - 0.25) < 0.01, "track 3 keeps playing");

        std::printf("Offline render:\n");
        a.stop();
        a.mode = kOffline;
        a.start();
        b.stop();
        c.stop();
        const int64 before = a.poll().ints["frames"];
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        const int64 settled = a.poll().ints["frames"];
        for (int i = 0; i < 500; ++i) a.process(kBlock, sines(300, 100));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        a.poll();
        CHECK(a.relay.ints["offline"] == 1 && a.relay.ints["frames"] == settled && settled >= before, "sending paused, status reports it");
        CHECK(a.proc->getTailSamples() == kNoTail, "no infinite tail offline");

        // Prefetch (tracks processed ahead of time, REAPER's anticipative FX) is not offline.
        a.stop();
        a.mode = kPrefetch;
        a.start();
        realtime(0.6, [&](int) { a.process(kBlock, sines(300, 100)); });
        a.poll();
        CHECK(a.relay.ints["offline"] == 0 && a.relay.ints["frames"] > settled + 30, "prefetch: keeps sending (%lld frames), no offline warning",
              (long long)(a.relay.ints["frames"] - settled));
    }

    // ----------------------------------------------------------------- names
    std::printf("Independent sources and names:\n");
    {
        auto a = std::make_unique<Instance>();
        Instance b, c;
        a->create(factory, sendId);
        b.create(factory, sendId);
        a->trackName("Voz");
        b.trackName("Bajo eléctrico");
        a->start();
        b.start();
        CHECK(a->poll().strings["name"] == "Voz" && b.poll().strings["name"] == "Bajo eléctrico", "named after their tracks: \"%s\", \"%s\"",
              a->relay.strings["name"].c_str(), b.relay.strings["name"].c_str());
        Recorder ra, rb;
        ra.open(factory, multiId, "MOCK (Voz)");
        rb.open(factory, multiId, "MOCK (Bajo eléctrico)");
        realtime(1.8, [&](int i) {
            a->process(kBlock, sines(300, 100));
            b.process(kBlock, sines(500, 100));
            ra.pull(i > 100);
            rb.pull(i > 100);
        });
        CHECK(std::fabs(tone(ra.ch[0], 300) - 0.25) < 0.01 && tone(ra.ch[0], 500) < 0.005, "\"Voz\" carries only its track");
        CHECK(std::fabs(tone(rb.ch[0], 500) - 0.25) < 0.01 && tone(rb.ch[0], 300) < 0.005, "\"Bajo eléctrico\" carries only its track");

        // duplicated track: same state, same name
        MemoryStream st;
        a->comp->getState(&st);
        c.create(factory, sendId);
        st.seek(0, IBStream::kIBSeekSet, nullptr);
        c.comp->setState(&st);
        st.seek(0, IBStream::kIBSeekSet, nullptr);
        c.ctrl->setComponentState(&st);
        c.start();
        CHECK(c.poll().strings["name"] == "Voz 2" && c.relay.strings["wanted"] == "Voz" && c.relay.ints["contributors"] == 1,
              "duplicate gets its own source \"%s\"", c.relay.strings["name"].c_str());
        CHECK(a->poll().strings["name"] == "Voz", "the original keeps \"Voz\"");
        c.trackName("Coro");
        CHECK(c.poll().strings["name"] == "Coro", "renaming the track renames the source: \"%s\"", c.relay.strings["name"].c_str());
        c.trackName("Voz");
        a.reset();
        CHECK(c.poll().strings["name"] == "Voz", "when the original is removed the name is taken over");
        b.setParam(kMode, 1);
        b.groupName("Voz");
        CHECK(b.poll().strings["name"] == "Voz" && c.poll().strings["name"] == "Voz 2" && b.relay.ints["contributors"] == 1,
              "a shared source never mixes with an independent one of the same name");
        b.groupName(std::string(80, 'x') + "\n");
        CHECK(b.poll().strings["name"].size() == 45, "long names are limited to 45 bytes");
    }

    // --------------------------------------- names that are the same source
    std::printf("Spellings of one name (case, accents, dot):\n");
    {
        const std::string nfc = "Bater\xC3\xAD" "a", nfd = "Bateri\xCC\x81" "a", upper = "BATER\xC3\x8D" "A";
        const std::pair<std::string, std::string> pairs[] = {{"Mix 2.0", "Mix 2-0"}, {nfc, upper}, {nfc, nfd}, {"Voz", "VOZ"}};
        for (const auto& [one, two] : pairs) {
            Instance a, b;
            a.create(factory, sendId);
            b.create(factory, sendId);
            a.ownName(one);
            b.ownName(two);
            a.start();
            b.start();
            std::string first = one, second = two + " 2";
            std::replace(first.begin(), first.end(), '.', '-');
            CHECK(a.poll().strings["name"] == first && b.poll().strings["name"] == second && a.relay.ints["contributors"] == 1 &&
                      b.relay.ints["contributors"] == 1,
                  "independent \"%s\" and \"%s\": \"%s\" and \"%s\"", one.c_str(), two.c_str(), a.relay.strings["name"].c_str(),
                  b.relay.strings["name"].c_str());
            b.poll();
            a.destroy();
            CHECK(b.poll().strings["name"].size() == second.size() - 2, "  the first one goes: the second takes \"%s\"", b.relay.strings["name"].c_str());

            Instance c, d;
            for (Instance* t : {&c, &d}) {
                t->create(factory, sendId);
                t->setParam(kMode, 1);
                t->groupName(t == &c ? one : two);
            }
            d.setParam(kFirst, firstNorm(3));
            c.start();
            d.start();
            CHECK(c.poll().ints["contributors"] == 2 && d.poll().ints["contributors"] == 2 && c.relay.ints["channels"] == 4 &&
                      c.relay.strings["name"] == d.relay.strings["name"] && c.relay.strings["name"] == first && c.relay.map[2] == 2,
                  "  shared: one source \"%s\" with 2 tracks and 4 channels", c.relay.strings["name"].c_str());
            CHECK(b.poll().strings["name"] == second, "  the independent one steps aside: \"%s\"", b.relay.strings["name"].c_str());
        }
        Instance a;
        a.create(factory, sendId);
        a.ownName("Mix 2.0");
        a.start();
        for (int i = 0; i < 100 && a.poll().strings["address"].empty(); ++i)  // known once the source is open
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(a.relay.strings["name"] == a.relay.strings["wanted"] && "MOCK (" + a.relay.strings["name"] + ")" == a.relay.strings["address"],
              "a dot alone is not a repeated name; shown as announced: \"%s\"", a.relay.strings["address"].c_str());
        Instance e, f;
        for (Instance* t : {&e, &f}) { t->create(factory, sendId); t->setParam(kMode, 1); t->groupName("Grupo"); t->start(); }
        e.groupName("GRUPO");
        CHECK(e.poll().strings["name"] == "Grupo" && f.poll().ints["contributors"] == 2, "a new spelling waits while another track has the old one");
        f.groupName("GRUPO");
        CHECK(e.poll().strings["name"] == "GRUPO" && f.poll().ints["contributors"] == 2, "when all the tracks have it, the source changes");
    }
    std::printf("Audio of two spellings, received with a third one:\n");
    {
        Instance a, b;
        for (Instance* t : {&a, &b}) {
            t->create(factory, sendId);
            t->setParam(kMode, 1);
            t->groupName(t == &a ? "Bater\xC3\xAD" "a 1.0" : "bater\xC3\xAD" "a 1-0");
        }
        b.setParam(kFirst, firstNorm(3));
        a.start();
        b.start();
        Recorder r;
        r.open(factory, multiId, "MOCK (BATER\xC3\x8D" "A 1.0)");
        realtime(3.5, [&](int i) {
            a.process(kBlock, sines(300, 100));
            b.process(kBlock, sines(500, 100));
            r.pull(i > 250);
        });
        CHECK(std::fabs(tone(r.ch[0], 300) - 0.25) < 0.01 && std::fabs(tone(r.ch[2], 500) - 0.25) < 0.01, "ch 1 and 3 from each track (%.3f / %.3f)",
              tone(r.ch[0], 300), tone(r.ch[2], 500));
        r.rx.message("OMTR_Poll", {});
        CHECK(r.rx.relay.strings["openedAs"] == "MOCK (Bater\xC3\xAD" "a 1-0)", "OMT Receive reports the address it opened: \"%s\"",
              r.rx.relay.strings["openedAs"].c_str());
    }

    // ----------------------------------------------------------------- state
    std::printf("State save / restore:\n");
    {
        Instance a, b;
        a.create(factory, sendId);
        a.setParam(kMode, 1);
        a.setParam(kFirst, firstNorm(7));
        a.setParam(kCount, listNorm(4, 33));
        a.setParam(kGain, gainNorm(-3));
        a.setParam(kLayout, listNorm(5, 11));  // 8 channels
        a.groupName("Batería");
        a.start();
        a.process(kBlock);
        MemoryStream s1, s2;
        CHECK(a.comp->getState(&s1) == kResultOk, "getState (%lld bytes)", (long long)s1.getSize());
        a.destroy();
        b.create(factory, sendId);
        s1.seek(0, IBStream::kIBSeekSet, nullptr);
        CHECK(b.comp->setState(&s1) == kResultOk, "setState");
        s1.seek(0, IBStream::kIBSeekSet, nullptr);
        CHECK(b.ctrl->setComponentState(&s1) == kResultOk && std::fabs(b.ctrl->getParamNormalized(kFirst) - firstNorm(7)) < 1e-9, "controller restored");
        b.comp->getState(&s2);
        CHECK(s1.getSize() == s2.getSize() && std::memcmp(s1.getData(), s2.getData(), size_t(s1.getSize())) == 0, "round trip is identical");
        b.start();
        Relay& s = b.poll();
        CHECK(s.strings["name"] == "Batería" && s.ints["first"] == 6 && s.ints["count"] == 4 && s.ints["trackChannels"] == 8,
              "restored: \"%s\", ch 7-10, plugin with 8 channels", s.strings["name"].c_str());
    }

    // --------------------------------------------- changes while audio runs
    std::printf("Changes while the audio threads run:\n");
    {
        Instance a, b;
        a.create(factory, sendId);
        b.create(factory, sendId);
        a.start();
        b.start();
        std::atomic<bool> run{true};
        auto loop = [&run](Instance& t, double f) {
            auto next = std::chrono::steady_clock::now();
            const auto gen = sines(f, 100);
            while (run.load()) {
                t.process(kBlock, gen);
                next += std::chrono::microseconds(int64_t(kBlock * 1e6 / kRate));
                std::this_thread::sleep_until(next);
            }
        };
        std::thread ta([&] { loop(a, 300); }), tb([&] { loop(b, 500); });
        // ctrl->setParamNormalized only: the queue belongs to the audio thread
        for (int i = 0; i < 60; ++i) {
            a.ownName(i % 3 == 0 ? "Uno" : "Dos");
            b.ownName(i % 2 == 0 ? "Uno" : "Tres");
            b.ctrl->setParamNormalized(kMode, i % 5 == 0 ? 1.0 : 0.0);
            a.ctrl->setParamNormalized(kFirst, firstNorm(1 + i % 8));
            a.ctrl->setParamNormalized(kCount, listNorm(i % 4, 33));
            if (i % 4 == 0) { a.poll(); b.poll(); }
            std::this_thread::sleep_for(std::chrono::milliseconds(12));
        }
        b.ctrl->setParamNormalized(kMode, 1.0);
        b.ctrl->setParamNormalized(kFirst, firstNorm(1));
        b.groupName("Final");
        Recorder r;
        r.open(factory, multiId, "MOCK (Final)");
        realtime(1.8, [&](int i) { r.pull(i > 100); });
        run.store(false);
        ta.join();
        tb.join();
        CHECK(std::fabs(tone(r.ch[0], 500) - 0.25) < 0.02, "60 rounds of changes, final source is correct (%.3f)", tone(r.ch[0], 500));
        CHECK(b.poll().ints["contributors"] == 1, "no handle left behind");

        std::printf("terminate() closes the source:\n");
        b.destroy();
        a.destroy();
        Instance again;
        again.create(factory, sendId);
        again.setParam(kMode, 1);
        again.groupName("Final");
        again.start();
        CHECK(again.poll().ints["contributors"] == 1 && again.relay.ints["frames"] == 0, "same name again: a new source, nobody else in it");
    }

    delete gHost;
    if (gFailures) std::printf("\n%d CHECK(S) FAILED\n", gFailures);
    else std::printf("\nALL CHECKS PASSED\n");
    return gFailures ? 1 : 0;
}
