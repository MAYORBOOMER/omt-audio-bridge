// SPDX-License-Identifier: MIT
#include "send_processor.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <type_traits>

#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "public.sdk/source/vst/utility/stringconvert.h"
#include "send_state.h"

namespace omtsend {

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

constexpr ParamID kAllParams[] = {kParamGain,  kParamMute,         kParamBypass,   kParamMode,
                                  kParamCount, kParamFirstChannel, kParamBusLayout};

bool readStringAttr(IAttributeList* attrs, IAttributeList::AttrID id, std::string& out) {
    if (!attrs) return false;
    std::vector<TChar> buf(2048, 0);
    if (attrs->getString(id, buf.data(), static_cast<uint32>(buf.size() * sizeof(TChar))) != kResultOk) return false;
    buf.back() = 0;
    out = StringConvert::convert(buf.data());
    return true;
}
void setStringAttr(IAttributeList* attrs, IAttributeList::AttrID id, const std::string& s) {
    attrs->setString(id, reinterpret_cast<const TChar*>(StringConvert::convert(s).c_str()));
}

/// The n lowest speaker bits: mono, stereo, 5.1 and 7.1 for 1/2/6/8, and what
/// REAPER uses for any track width.
SpeakerArrangement arrangementFor(int channels) {
    if (channels <= 1) return SpeakerArr::kMono;
    return (SpeakerArrangement{1} << channels) - 1;
}

template <class T>
T** channelPtrs(const AudioBusBuffers& b);
template <>
float** channelPtrs<float>(const AudioBusBuffers& b) { return b.channelBuffers32; }
template <>
double** channelPtrs<double>(const AudioBusBuffers& b) { return b.channelBuffers64; }

}  // namespace

// --------------------------------------------------------------- registry ---
/// Active OMT Send instances of this module, in order of activation.
struct SendProcessor::Registry {
    std::mutex m;
    std::vector<SendProcessor*> list;
};

SendProcessor::Registry& SendProcessor::registry() {
    static Registry* r = new Registry;  // leaked on purpose (safe at module unload)
    return *r;
}

SendProcessor::Desired SendProcessor::desiredLocked() const {
    Desired d;
    d.shared = listIndexFromNorm(mode_.load(), 2) == 1;
    d.name = wantedName(d.shared, ownName_, groupName_, trackName_);
    d.first = d.shared ? listIndexFromNorm(first_.load(), kMaxCh) : 0;
    const int countIndex = listIndexFromNorm(count_.load(), kCountEntries);
    const int track = trackChannels();
    d.count = sentChannels(countIndex, track, d.first);
    d.monoMix = countIndex == 1 && track >= 2;
    return d;
}

/// Gives every instance its source name and channel range.
///  1. Shared sources get their name.
///  2. Independent sources get theirs if it is free (first come, first served).
///  3. The rest get "Name 2", "Name 3"... Two sources with one name would
///     otherwise overwrite each other's channels in the core. When the name
///     becomes free (track deleted, undo), the waiting instance takes it.
/// "The same name" means the same omtaudio::sourceNameKey(): "Mix 2.0" and
/// "Mix 2-0", or "Batería" and "BATERÍA", are one source on the network.
void SendProcessor::resolveLocked(Registry& r) {
    const size_t n = r.list.size();
    auto keyOf = [](const std::string& s) { return omtaudio::sourceNameKey(s); };
    std::vector<Desired> want(n);
    std::vector<std::string> name(n), key(n), currentKey(n);
    std::set<std::string> taken;  // keys
    for (size_t i = 0; i < n; ++i) {
        want[i] = r.list[i]->desiredLocked();
        key[i] = keyOf(want[i].name);
        currentKey[i] = keyOf(r.list[i]->actualName_);
    }
    // The core opens one source per spelling, so everybody in a shared source
    // must use the same one: the spelling already in use while some track still
    // has it, else the one of the first track.
    std::map<std::string, std::string> spelling;
    for (size_t i = 0; i < n; ++i)
        if (want[i].shared && r.list[i]->actualName_ == want[i].name) spelling.emplace(key[i], want[i].name);
    for (size_t i = 0; i < n; ++i)
        if (want[i].shared) {
            name[i] = spelling.emplace(key[i], want[i].name).first->second;
            taken.insert(key[i]);
        }
    // An instance that already has its name keeps it.
    for (size_t i = 0; i < n; ++i)
        if (!want[i].shared && currentKey[i] == key[i] && taken.insert(key[i]).second) name[i] = want[i].name;
    for (size_t i = 0; i < n; ++i)
        if (name[i].empty() && taken.insert(key[i]).second) name[i] = want[i].name;
    auto suffixed = [&](size_t i, int k) {
        const std::string suffix = " " + std::to_string(k);
        return cleanName(want[i].name, kMaxNameBytes - static_cast<int>(suffix.size())) + suffix;
    };
    for (size_t i = 0; i < n; ++i)  // keep the current suffix, so other tracks do not get renamed
        for (int k = 2; name[i].empty() && !currentKey[i].empty() && k <= 100; ++k)
            if (std::string c = suffixed(i, k); keyOf(c) == currentKey[i] && taken.insert(currentKey[i]).second) name[i] = c;
    for (size_t i = 0; i < n; ++i)
        for (int k = 2; name[i].empty(); ++k)
            if (std::string c = suffixed(i, k); taken.insert(keyOf(c)).second) name[i] = c;

    // Close every source that changes its name before opening new ones: the
    // same name must not be announced twice, not even for a moment.
    for (size_t i = 0; i < n; ++i) {
        SendProcessor& p = *r.list[i];
        p.actualName_ = name[i];
        if (p.route_ && p.route_->name != name[i]) p.publishLocked(nullptr);
    }
    for (size_t i = 0; i < n; ++i) {
        SendProcessor& p = *r.list[i];
        const Desired& d = want[i];
        if (p.route_ && p.route_->first == d.first && p.route_->count == d.count && p.route_->monoMix == d.monoMix)
            continue;
        auto next = std::make_unique<Route>();
        next->name = name[i];
        next->first = d.first;
        next->count = d.count;
        next->monoMix = d.monoMix;
        if (p.route_) {
            next->handle = p.route_->handle;
            next->handle->setTotalChannels(d.first + d.count);
        } else {
            next->handle = omtaudio::SenderHandle::acquire(name[i], d.first + d.count);  // never nullptr
            next->handle->prepare(p.sampleRate_, p.maxBlock_);
        }
        p.publishLocked(std::move(next));
    }
}

void SendProcessor::publishLocked(std::unique_ptr<Route> next) {
    std::unique_ptr<Route> old = std::move(route_);
    route_ = std::move(next);
    live_.store(route_.get(), std::memory_order_seq_cst);
    if (old) {
        // A process() call that read the old pointer can only be running if
        // inProcess_ is set now; it ends by incrementing processCount_. Wait for
        // it here (it takes well under a block) so the old source really closes.
        const uint64_t required = processCount_.load(std::memory_order_seq_cst) + 1;
        const auto limit = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
        while (inProcess_.load(std::memory_order_seq_cst) && processCount_.load(std::memory_order_seq_cst) < required &&
               std::chrono::steady_clock::now() < limit)
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        retired_.emplace_back(std::move(old), required);
    }
    purgeRetiredLocked(false);
}

void SendProcessor::purgeRetiredLocked(bool force) {
    const bool idle = !inProcess_.load(std::memory_order_seq_cst);
    const uint64_t count = processCount_.load(std::memory_order_seq_cst);
    std::erase_if(retired_, [&](const auto& r) { return force || idle || count >= r.second; });
}

void SendProcessor::reconfigure() {
    Registry& r = registry();
    std::lock_guard<std::mutex> lock(r.m);
    if (registered_) resolveLocked(r);
}

void SendProcessor::leaveRegistry() {
    Registry& r = registry();
    std::lock_guard<std::mutex> lock(r.m);
    publishLocked(nullptr);
    purgeRetiredLocked(true);  // the host no longer calls process() here
    actualName_.clear();
    if (!registered_) return;
    registered_ = false;
    std::erase(r.list, this);
    resolveLocked(r);  // someone may be waiting for this name
}

// -------------------------------------------------------------- lifecycle ---
SendProcessor::SendProcessor() {
    setControllerClass(kControllerUID);
    processContextRequirements = ProcessContextRequirements(
        IProcessContextRequirements::kNeedContinousTimeSamples | IProcessContextRequirements::kNeedTransportState);
    for (auto& m : meters_) m.store(0.0f, std::memory_order_relaxed);
}

SendProcessor::~SendProcessor() { leaveRegistry(); }

FUnknown* SendProcessor::create(void*) { return static_cast<IAudioProcessor*>(new SendProcessor); }

tresult PLUGIN_API SendProcessor::initialize(FUnknown* context) {
    const tresult r = AudioEffect::initialize(context);
    if (r != kResultOk) return r;
    addAudioInput(reinterpret_cast<const TChar*>(u"Track In"), SpeakerArr::kStereo);
    addAudioOutput(reinterpret_cast<const TChar*>(u"Track Out"), SpeakerArr::kStereo);
    return kResultOk;
}

tresult PLUGIN_API SendProcessor::terminate() {
    // Mandatory (core report): release the handles before the DAW may unload
    // the module, so the network threads stop while our code is still loaded.
    leaveRegistry();
    return AudioEffect::terminate();
}

tresult PLUGIN_API SendProcessor::setActive(TBool state) {
    if (state) {
        chunk_ = std::clamp(maxBlock_, 64, omtaudio::kMaxBlockSize);
        scratchCh_ = std::clamp(trackChannels(), 2, kMaxCh);
        scratch_.assign(static_cast<size_t>(chunk_) * static_cast<size_t>(scratchCh_), 0.0f);
        currentGain_ = mute_.load() >= 0.5 || bypass_.load() >= 0.5 ? 0.0f : gainLinearFromNorm(gain_.load());
        meterHold_.fill(0.0f);
        // The source is created on the first activation, not in initialize():
        // plugin scanners must not announce sources. It then stays open until
        // terminate(), so receivers do not lose it when the DAW toggles this.
        Registry& r = registry();
        std::lock_guard<std::mutex> lock(r.m);
        if (!registered_) {
            registered_ = true;
            r.list.push_back(this);
        }
        resolveLocked(r);
    }
    return AudioEffect::setActive(state);
}

tresult PLUGIN_API SendProcessor::setupProcessing(ProcessSetup& setup) {
    const tresult r = AudioEffect::setupProcessing(setup);
    if (r != kResultOk) return r;
    std::lock_guard<std::mutex> lock(registry().m);
    sampleRate_ = setup.sampleRate > 0 ? setup.sampleRate : 48000.0;
    maxBlock_ = std::max<int32>(setup.maxSamplesPerBlock, 1);
    offline_.store(setup.processMode == kOffline);
    if (route_) route_->handle->prepare(sampleRate_, maxBlock_);
    return kResultOk;
}

uint32 PLUGIN_API SendProcessor::getTailSamples() { return offline_.load() ? kNoTail : kInfiniteTail; }

tresult PLUGIN_API SendProcessor::canProcessSampleSize(int32 symbolicSampleSize) {
    return symbolicSampleSize == kSample32 || symbolicSampleSize == kSample64 ? kResultTrue : kResultFalse;
}

// ------------------------------------------------------------------ buses ---
int SendProcessor::trackChannels() const {
    int ch = 0;
    for (const auto& b : audioInputs)
        if (auto* bus = FCast<AudioBus>(b.get())) ch += SpeakerArr::getChannelCount(bus->getArrangement());
    return std::max(ch, 1);
}

tresult PLUGIN_API SendProcessor::setBusArrangements(SpeakerArrangement* inputs, int32 numIns,
                                                     SpeakerArrangement* outputs, int32 numOuts) {
    const BusLayout& layout = kBusLayouts[listIndexFromNorm(layout_.load(), kNumBusLayouts)];
    if (!inputs || !outputs || numIns != layout.buses || numOuts != layout.buses) return kResultFalse;
    for (int32 i = 0; i < numIns; ++i) {
        const int ch = SpeakerArr::getChannelCount(inputs[i]);
        if (inputs[i] != outputs[i] || ch < 1 || ch > kMaxCh) return kResultFalse;
        if (layout.width > 0 && ch != layout.width) return kResultFalse;
    }
    if (AudioEffect::setBusArrangements(inputs, numIns, outputs, numOuts) != kResultTrue) return kResultFalse;
    reconfigure();  // "all track channels" follows the width
    return kResultTrue;
}

void SendProcessor::rebuildBuses() {
    const BusLayout& layout = kBusLayouts[listIndexFromNorm(layout_.load(), kNumBusLayouts)];
    if (layout.width == 0 && audioInputs.size() == 1) return;  // keep what the DAW set
    const SpeakerArrangement arr = arrangementFor(layout.width == 0 ? 2 : layout.width);
    audioInputs.clear();
    audioOutputs.clear();
    for (int b = 0; b < layout.buses; ++b) {
        const std::string range =
            layout.buses > 1 ? " " + std::to_string(b * layout.width + 1) + "-" + std::to_string((b + 1) * layout.width) : "";
        const auto in = StringConvert::convert("Track In" + range), out = StringConvert::convert("Track Out" + range);
        const BusType type = b == 0 ? kMain : kAux;
        addAudioInput(reinterpret_cast<const TChar*>(in.c_str()), arr, type, BusInfo::kDefaultActive);
        addAudioOutput(reinterpret_cast<const TChar*>(out.c_str()), arr, type, BusInfo::kDefaultActive);
    }
}

// ------------------------------------------------------------------ state ---
std::atomic<double>* SendProcessor::mirror(ParamID id) {
    switch (id) {
        case kParamGain: return &gain_;
        case kParamMute: return &mute_;
        case kParamBypass: return &bypass_;
        case kParamMode: return &mode_;
        case kParamCount: return &count_;
        case kParamFirstChannel: return &first_;
        case kParamBusLayout: return &layout_;
        default: return nullptr;
    }
}

tresult PLUGIN_API SendProcessor::setState(IBStream* stream) {
    SendState st;
    if (!st.read(stream)) return kResultFalse;
    const double oldLayout = layout_.load();
    for (const auto& [id, value] : st.params)
        if (auto* m = mirror(id)) m->store(value);
    if (oldLayout != layout_.load()) rebuildBuses();
    {
        std::lock_guard<std::mutex> lock(registry().m);
        ownName_ = st.ownName;
        groupName_ = st.groupName;
        trackName_ = st.trackName;
    }
    reconfigure();
    return kResultOk;
}

tresult PLUGIN_API SendProcessor::getState(IBStream* stream) {
    SendState st;
    for (ParamID id : kAllParams) st.params.emplace_back(id, mirror(id)->load());
    {
        std::lock_guard<std::mutex> lock(registry().m);
        st.ownName = ownName_;
        st.groupName = groupName_;
        st.trackName = trackName_;
    }
    return st.write(stream) ? kResultOk : kResultFalse;
}

// --------------------------------------------------------------- messages ---
tresult PLUGIN_API SendProcessor::notify(IMessage* message) {
    if (!message) return kInvalidArgument;
    const char* id = message->getMessageID();
    if (!id) return kResultFalse;
    IAttributeList* a = message->getAttributes();

    if (std::strcmp(id, kMsgConfig) == 0) {
        double v = 0;
        if (a && a->getFloat("mode", v) == kResultOk) mode_.store(clamp01(v));
        if (a && a->getFloat("count", v) == kResultOk) count_.store(clamp01(v));
        if (a && a->getFloat("first", v) == kResultOk) first_.store(clamp01(v));
        if (a && a->getFloat("layout", v) == kResultOk && v != layout_.load()) {
            layout_.store(clamp01(v));
            rebuildBuses();  // the controller then calls restartComponent
        }
        reconfigure();
        return kResultOk;
    }
    if (std::strcmp(id, kMsgNames) == 0 || std::strcmp(id, kMsgTrack) == 0) {
        {
            std::lock_guard<std::mutex> lock(registry().m);
            readStringAttr(a, "own", ownName_);
            readStringAttr(a, "group", groupName_);
            readStringAttr(a, "track", trackName_);
        }
        reconfigure();
        return kResultOk;
    }
    if (std::strcmp(id, kMsgPoll) == 0) {
        sendStatus();
        return kResultOk;
    }
    return AudioEffect::notify(message);
}

void SendProcessor::sendStatus() {
    IPtr<IMessage> msg = owned(allocateMessage());
    if (!msg) return;
    msg->setMessageID(kMsgStatus);
    IAttributeList* a = msg->getAttributes();
    if (!a) return;

    omtaudio::SenderStatus st;
    std::string wanted, actual;
    unsigned char map[kMaxCh] = {};
    bool has = false, running = false;
    int first = 0, count = 0;
    {
        Registry& r = registry();
        std::lock_guard<std::mutex> lock(r.m);
        // Settings changed by the host without a message (generic editors).
        if (registered_) resolveLocked(r);
        purgeRetiredLocked(false);
        wanted = desiredLocked().name;
        actual = actualName_;
        if (route_) {
            has = true;
            st = route_->handle->status();
            first = route_->first;
            count = route_->count;
            for (SendProcessor* p : r.list) {
                if (!p->route_ || p->actualName_ != actualName_) continue;
                for (int c = p->route_->first; c < p->route_->first + p->route_->count && c < kMaxCh; ++c)
                    map[c] |= p == this ? kChMine : (map[c] & kChOther ? kChOverlap : kChOther);
            }
        }
        const auto now = std::chrono::steady_clock::now();
        const uint64_t n = processCount_.load();
        if (n != lastSeenCount_) {
            lastSeenCount_ = n;
            lastSeenTime_ = now;
        }
        running = n > 0 && now - lastSeenTime_ < std::chrono::milliseconds(600);
    }
    const omtaudio::BackendInfo backend = omtaudio::backendInfo();
    a->setInt("hasRoute", has ? 1 : 0);
    a->setInt("available", st.available ? 1 : 0);
    setStringAttr(a, "wanted", wanted);
    setStringAttr(a, "name", actual);
    setStringAttr(a, "address", st.address);
    a->setInt("channels", st.numChannels);
    a->setInt("trackChannels", trackChannels());
    a->setInt("first", first);
    a->setInt("count", count);
    a->setFloat("hostRate", sampleRate_);
    a->setFloat("outRate", st.outputSampleRate);
    a->setInt("connections", st.connections);
    a->setInt("frames", static_cast<int64>(st.framesSent));
    a->setInt("overruns", static_cast<int64>(st.overruns));
    a->setInt("contributors", st.contributors);
    a->setInt("aligned", st.hostTimeAligned ? 1 : 0);
    a->setInt("jumps", static_cast<int64>(st.timelineJumps));
    a->setInt("backendOk", backend.available ? 1 : 0);
    setStringAttr(a, "backend", backend.description);
    setStringAttr(a, "backendErr", backend.error);
    a->setInt("offline", offline_.load() ? 1 : 0);
    a->setInt("running", running ? 1 : 0);
    a->setBinary("map", map, sizeof(map));
    float meters[kMaxCh];
    for (size_t i = 0; i < kMaxCh; ++i) meters[i] = running ? meters_[i].load(std::memory_order_relaxed) : 0.0f;
    a->setBinary("meters", meters, sizeof(meters));
    sendMessage(msg);
}

// ------------------------------------------------------------------ audio ---
void SendProcessor::readParameterChanges(IParameterChanges* changes) {
    if (!changes) return;
    const int32 n = changes->getParameterCount();
    for (int32 i = 0; i < n; ++i) {
        IParamValueQueue* q = changes->getParameterData(i);
        if (!q || q->getPointCount() <= 0) continue;
        int32 offset = 0;
        ParamValue value = 0;
        if (q->getPoint(q->getPointCount() - 1, offset, value) != kResultOk) continue;
        if (auto* m = mirror(q->getParameterId())) m->store(value, std::memory_order_relaxed);
    }
}

void SendProcessor::updateMeter(int index, const float* samples, int n) {
    float peak = 0.0f;
    if (samples)
        for (int i = 0; i < n; ++i) peak = std::max(peak, std::fabs(samples[i]));
    // ~300 ms fall time, independent of block size.
    const float decay = static_cast<float>(std::exp(-static_cast<double>(n) / (sampleRate_ * 0.3)));
    float& hold = meterHold_[static_cast<size_t>(index)];
    hold = std::max(peak, hold * decay);
    meters_[static_cast<size_t>(index)].store(hold, std::memory_order_relaxed);
}

template <class T>
void SendProcessor::passThrough(ProcessData& data) {
    const size_t bytes = static_cast<size_t>(data.numSamples) * sizeof(T);
    for (int32 b = 0; b < data.numOutputs; ++b) {
        AudioBusBuffers& out = data.outputs[b];
        const AudioBusBuffers* in = data.inputs && b < data.numInputs ? &data.inputs[b] : nullptr;
        T** o = channelPtrs<T>(out);
        T** i = in ? channelPtrs<T>(*in) : nullptr;
        out.silenceFlags = in && in->numChannels == out.numChannels ? in->silenceFlags : 0;
        if (!o) continue;
        for (int32 c = 0; c < out.numChannels; ++c) {
            if (!o[c]) continue;
            const T* src = i && c < in->numChannels ? i[c] : nullptr;
            if (!src) std::memset(o[c], 0, bytes);
            else if (src != o[c]) std::memmove(o[c], src, bytes);
        }
    }
}

template <class T>
void SendProcessor::sendAudio(ProcessData& data, const Route* route) {
    const T* in[kMaxCh] = {};
    int numIn = 0;
    for (int32 b = 0; b < data.numInputs && data.inputs; ++b) {
        T** p = channelPtrs<T>(data.inputs[b]);
        for (int32 c = 0; c < data.inputs[b].numChannels && numIn < kMaxCh; ++c) in[numIn++] = p ? p[c] : nullptr;
    }
    const bool off = mute_.load(std::memory_order_relaxed) >= 0.5 || bypass_.load(std::memory_order_relaxed) >= 0.5;
    const float target = off ? 0.0f : gainLinearFromNorm(gain_.load(std::memory_order_relaxed));
    const float g0 = currentGain_;
    const float dg = (target - g0) / static_cast<float>(data.numSamples);
    currentGain_ = target;

    const int count = route ? route->count : 0;
    const bool live = route && !offline_.load(std::memory_order_relaxed);
    const omtaudio::HostTime t0 = omtaudio::hostTimeFromVst3(data.processContext);

    for (int offset = 0; offset < data.numSamples; offset += chunk_) {
        const int n = std::min(chunk_, data.numSamples - offset);
        const float* src[kMaxCh] = {};  // nullptr = silence
        if (g0 != 0.0f || target != 0.0f) {
            const float start = g0 + dg * static_cast<float>(offset);
            const bool unity = g0 == 1.0f && target == 1.0f;
            for (int c = 0; c < count && c < numIn; ++c) {
                if (!in[c]) continue;
                const T* x = in[c] + offset;
                const T* y = route->monoMix && numIn > 1 && in[1] ? in[1] + offset : nullptr;
                if constexpr (std::is_same_v<T, float>) {
                    if (unity && !y) {
                        src[c] = x;  // no copy: the core only reads
                        continue;
                    }
                }
                if (c >= scratchCh_) continue;
                float* s = scratch_.data() + static_cast<size_t>(c) * static_cast<size_t>(chunk_);
                if (y)
                    for (int i = 0; i < n; ++i) s[i] = static_cast<float>((x[i] + y[i]) * T(0.5));
                else
                    for (int i = 0; i < n; ++i) s[i] = static_cast<float>(x[i]);
                if (!unity)
                    for (int i = 0; i < n; ++i) s[i] *= start + dg * static_cast<float>(i + 1);
                src[c] = s;
            }
        }
        for (int c = 0; c < kMaxCh; ++c) updateMeter(c, src[c], n);
        if (live) {
            omtaudio::HostTime t = t0;
            if (t.valid) t.samples += offset;
            route->handle->write(route->first, count, src, n, sampleRate_, t);
        }
    }
}

tresult PLUGIN_API SendProcessor::process(ProcessData& data) {
    readParameterChanges(data.inputParameterChanges);
    if (data.numSamples <= 0) return kResultOk;
    offline_.store(data.processMode == kOffline || processSetup.processMode == kOffline, std::memory_order_relaxed);

    inProcess_.store(true, std::memory_order_seq_cst);
    const Route* route = live_.load(std::memory_order_seq_cst);
    // Send first, while the input is certainly untouched (hosts may process in place).
    const bool f64 = data.symbolicSampleSize == kSample64;
    if (chunk_ > 0) {
        if (f64) sendAudio<double>(data, route);
        else sendAudio<float>(data, route);
    }
    if (f64) passThrough<double>(data);
    else passThrough<float>(data);

    processCount_.fetch_add(1, std::memory_order_seq_cst);
    inProcess_.store(false, std::memory_order_seq_cst);
    return kResultOk;
}

}  // namespace omtsend
