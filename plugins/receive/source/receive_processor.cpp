// SPDX-License-Identifier: MIT
#include "receive_processor.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "public.sdk/source/vst/utility/stringconvert.h"
#include "receive_state.h"

namespace omtreceive {

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

std::u16string u16(const std::string& s) { return StringConvert::convert(s); }

std::string busName(int firstSourceChannel /*0-based*/, int width) {
    if (firstSourceChannel >= kMaxSourceChannels) return "OMT (unused)";
    const int a = firstSourceChannel + 1;
    if (width == 1 || a == kMaxSourceChannels) return "OMT " + std::to_string(a);
    return "OMT " + std::to_string(a) + "-" + std::to_string(a + 1);
}

std::string readStringAttr(IAttributeList* attrs, IAttributeList::AttrID id) {
    if (!attrs) return {};
    std::vector<TChar> buf(2048, 0);
    if (attrs->getString(id, buf.data(), static_cast<uint32>(buf.size() * sizeof(TChar))) != kResultOk) return {};
    buf.back() = 0;
    return StringConvert::convert(buf.data());
}

}  // namespace

// ---------------------------------------------------------------------------
ReceiveProcessor::ReceiveProcessor(Variant variant) : variant_(variant) {
    setControllerClass(variant == Variant::Insert ? kInsertControllerUID : kMultiControllerUID);
    processContextRequirements = ProcessContextRequirements(
        IProcessContextRequirements::kNeedContinousTimeSamples | IProcessContextRequirements::kNeedTransportState);
    for (auto& m : meters_) m.store(0.0f, std::memory_order_relaxed);
}

ReceiveProcessor::~ReceiveProcessor() {
    live_.store(nullptr);
    std::lock_guard<std::mutex> lock(configMutex_);
    retired_.clear();
    current_.reset();
}

FUnknown* ReceiveProcessor::createInsert(void*) {
    return static_cast<IAudioProcessor*>(new ReceiveProcessor(Variant::Insert));
}
FUnknown* ReceiveProcessor::createMulti(void*) {
    return static_cast<IAudioProcessor*>(new ReceiveProcessor(Variant::Multi));
}

std::atomic<double>* ReceiveProcessor::mirror(ParamID id) {
    switch (id) {
        case kParamGain: return &gain_;
        case kParamMute: return &mute_;
        case kParamLatency: return &latency_;
        case kParamBypass: return variant_ == Variant::Insert ? &bypass_ : nullptr;
        case kParamInsertMode: return &insertMode_;
        case kParamChannelCount: return &channelCount_;
        case kParamSourceLeft: return &sourceLeft_;
        case kParamSourceRight: return &sourceRight_;
        case kParamFirstChannel: return variant_ == Variant::Multi ? &firstChannel_ : nullptr;
        case kParamMultiMix: return variant_ == Variant::Multi ? &multiMix_ : nullptr;
        default: return nullptr;
    }
}

// ------------------------------------------------------------- lifecycle ---
tresult PLUGIN_API ReceiveProcessor::initialize(FUnknown* context) {
    const tresult r = AudioEffect::initialize(context);
    if (r != kResultOk) return r;
    if (variant_ == Variant::Insert) {
        addAudioInput(reinterpret_cast<const TChar*>(u"Track In"), SpeakerArr::kStereo);
        addAudioOutput(reinterpret_cast<const TChar*>(u"Track Out"), SpeakerArr::kStereo);
    } else {
        // Instruments are expected to have an event input; it is not used.
        addEventInput(reinterpret_cast<const TChar*>(u"Event In (unused)"), 1);
        // Fixed: 16 stereo buses (32 channels), created once and never removed
        // (changing the bus count made REAPER stay at 2 outputs, chat4_reaper_1).
        for (int b = 0; b < kMultiBuses; ++b)
            addAudioOutput(reinterpret_cast<const TChar*>(u"OMT"), SpeakerArr::kStereo, b == 0 ? kMain : kAux,
                           b == 0 ? BusInfo::kDefaultActive : 0);
        renameOutputBuses();
    }
    return kResultOk;
}

tresult PLUGIN_API ReceiveProcessor::terminate() {
    // Mandatory (core report): release every handle before the DAW may unload
    // the module, so network threads stop while our code is still loaded.
    live_.store(nullptr);
    {
        std::lock_guard<std::mutex> lock(configMutex_);
        retired_.clear();
        current_.reset();
        appliedLatencyMs_ = -1.0;
    }
    return AudioEffect::terminate();
}

tresult PLUGIN_API ReceiveProcessor::setActive(TBool state) {
    if (state) {
        currentGain_ = mute_.load() >= 0.5 ? 0.0f : gainLinearFromNorm(gain_.load());
        meterHold_.fill(0.0f);
        applyLatency();
    }
    purgeRetired(false);
    return AudioEffect::setActive(state);
}

tresult PLUGIN_API ReceiveProcessor::setupProcessing(ProcessSetup& setup) {
    const tresult r = AudioEffect::setupProcessing(setup);
    if (r != kResultOk) return r;
    sampleRate_ = setup.sampleRate > 0 ? setup.sampleRate : 48000.0;
    maxBlock_ = std::max<int32>(setup.maxSamplesPerBlock, 1);
    chunk_ = std::clamp(maxBlock_, 64, omtaudio::kMaxBlockSize);
    // One buffer per source channel: stereo mix and Multi read all 32 at once.
    scratch_.assign(static_cast<size_t>(chunk_) * kMaxSourceChannels, 0.0f);
    mixScratch_.assign(static_cast<size_t>(chunk_) * 2, 0.0f);
    processMode_.store(setup.processMode);
    std::lock_guard<std::mutex> lock(configMutex_);
    if (current_) current_->prepare(sampleRate_, maxBlock_);
    return kResultOk;
}

tresult PLUGIN_API ReceiveProcessor::setProcessing(TBool state) {
    processing_.store(state != 0);
    return kResultOk;
}

tresult PLUGIN_API ReceiveProcessor::canProcessSampleSize(int32 symbolicSampleSize) {
    return symbolicSampleSize == kSample32 ? kResultTrue : kResultFalse;
}

tresult PLUGIN_API ReceiveProcessor::setBusArrangements(SpeakerArrangement* inputs, int32 numIns,
                                                        SpeakerArrangement* outputs, int32 numOuts) {
    if (variant_ == Variant::Insert) {
        if (numIns != 1 || numOuts != 1 || !inputs || !outputs) return kResultFalse;
        // Plain mono or stereo only (not e.g. kStereoCLfe, which also has 2 channels).
        if (inputs[0] != outputs[0] || (outputs[0] != SpeakerArr::kMono && outputs[0] != SpeakerArr::kStereo))
            return kResultFalse;
        return AudioEffect::setBusArrangements(inputs, numIns, outputs, numOuts);
    }
    // Multi: only the fixed layout, 16 stereo outputs.
    if (numIns != 0 || numOuts != kMultiBuses || !outputs) return kResultFalse;
    for (int32 i = 0; i < numOuts; ++i)
        if (outputs[i] != SpeakerArr::kStereo) return kResultFalse;
    return AudioEffect::setBusArrangements(inputs, numIns, outputs, numOuts);
}

void ReceiveProcessor::renameOutputBuses() {
    // Only the names change (the controller then calls restartComponent with
    // kIoTitlesChanged). The buses themselves, their arrangement and which
    // ones the host activated stay as they are.
    if (variant_ != Variant::Multi) return;
    const int first = listIndexFromNorm(firstChannel_.load(), kMaxSourceChannels);
    const int mix = listIndexFromNorm(multiMix_.load(), kNumMultiMix);
    for (int b = 0; b < kMultiBuses && b < static_cast<int>(audioOutputs.size()); ++b) {
        Bus* bus = audioOutputs.at(static_cast<size_t>(b)).get();
        if (!bus) continue;
        const std::string name = (b == 0 && mix != kMultiMixOff) ? std::string("OMT Mix (all ch)")
                                                                 : busName(first + b * kMultiBusWidth, kMultiBusWidth);
        const auto n = u16(name);
        bus->setName(n);
    }
}

// ----------------------------------------------------------------- state ---
tresult PLUGIN_API ReceiveProcessor::setState(IBStream* stream) {
    ReceiveState st;
    if (!st.read(stream)) return kResultFalse;
    for (const auto& [id, value] : st.params)
        if (auto* m = mirror(id)) m->store(value);
    renameOutputBuses();
    setSource(st.source);
    applyLatency();
    return kResultOk;
}

tresult PLUGIN_API ReceiveProcessor::getState(IBStream* stream) {
    ReceiveState st;
    st.variant = variant_;
    for (ParamID id : paramsFor(variant_))
        if (auto* m = mirror(id)) st.params.emplace_back(id, m->load());
    {
        std::lock_guard<std::mutex> lock(configMutex_);
        st.source = source_;
    }
    return st.write(stream) ? kResultOk : kResultFalse;
}

// ----------------------------------------------------- receiver handles ---
void ReceiveProcessor::setSource(const std::string& source) {
    std::shared_ptr<omtaudio::ReceiverHandle> old;
    {
        std::lock_guard<std::mutex> lock(configMutex_);
        if (source == source_ && (source.empty() || current_)) return;
        source_ = source;
        std::shared_ptr<omtaudio::ReceiverHandle> next;
        if (!source.empty()) {
            next = omtaudio::ReceiverHandle::acquire(source);  // never nullptr
            next->prepare(sampleRate_, maxBlock_);
            next->setTargetLatencyMs(latencyMsFromNorm(latency_.load()));
            appliedLatencyMs_ = latencyMsFromNorm(latency_.load());
        }
        old = std::move(current_);
        current_ = std::move(next);
        live_.store(current_.get(), std::memory_order_seq_cst);
        if (old) {
            // A process() call that loaded the old pointer is still running only
            // if inProcess_ is set now; it ends by incrementing processCount_.
            const uint64_t required = processCount_.load(std::memory_order_seq_cst) + 1;
            retired_.emplace_back(std::move(old), required);
        }
    }
    purgeRetired(false);
}

void ReceiveProcessor::purgeRetired(bool force) {
    std::vector<std::shared_ptr<omtaudio::ReceiverHandle>> toRelease;
    {
        std::lock_guard<std::mutex> lock(configMutex_);
        const bool idle = !inProcess_.load(std::memory_order_seq_cst);
        const uint64_t count = processCount_.load(std::memory_order_seq_cst);
        for (auto it = retired_.begin(); it != retired_.end();) {
            if (force || idle || count >= it->second) {
                toRelease.push_back(std::move(it->first));
                it = retired_.erase(it);
            } else {
                ++it;
            }
        }
    }
    toRelease.clear();  // destructors (may join threads) run outside the lock
}

void ReceiveProcessor::applyLatency() {
    std::lock_guard<std::mutex> lock(configMutex_);
    const double ms = latencyMsFromNorm(latency_.load());
    if (current_ && std::abs(ms - appliedLatencyMs_) > 1e-6) {
        current_->setTargetLatencyMs(ms);
        appliedLatencyMs_ = ms;
    }
}

// -------------------------------------------------------------- messages ---
tresult PLUGIN_API ReceiveProcessor::notify(IMessage* message) {
    if (!message) return kInvalidArgument;
    const char* id = message->getMessageID();
    if (!id) return kResultFalse;
    IAttributeList* attrs = message->getAttributes();

    if (std::strcmp(id, kMsgSetSource) == 0) {
        setSource(readStringAttr(attrs, "source"));
        return kResultOk;
    }
    if (std::strcmp(id, kMsgConfig) == 0) {
        double v = 0;
        bool namesChanged = false;
        if (attrs && attrs->getFloat("latency", v) == kResultOk) latency_.store(clamp01(v));
        // "layout" (old controllers) is ignored: the Multi buses are fixed.
        if (variant_ == Variant::Multi && attrs && attrs->getFloat("first", v) == kResultOk && v != firstChannel_.load()) {
            firstChannel_.store(clamp01(v));
            namesChanged = true;
        }
        if (variant_ == Variant::Multi && attrs && attrs->getFloat("mix", v) == kResultOk && v != multiMix_.load()) {
            multiMix_.store(clamp01(v));
            namesChanged = true;
        }
        if (namesChanged) renameOutputBuses();  // the controller then calls restartComponent(kIoTitlesChanged)
        applyLatency();
        return kResultOk;
    }
    if (std::strcmp(id, kMsgPoll) == 0) {
        purgeRetired(false);
        applyLatency();
        sendStatus();
        return kResultOk;
    }
    return AudioEffect::notify(message);
}

void ReceiveProcessor::sendStatus() {
    IPtr<IMessage> msg = owned(allocateMessage());
    if (!msg) return;
    msg->setMessageID(kMsgStatus);
    IAttributeList* a = msg->getAttributes();
    if (!a) return;

    omtaudio::ReceiverStatus st;
    std::string source;
    bool has = false;
    {
        std::lock_guard<std::mutex> lock(configMutex_);
        source = source_;
        if (current_) {
            st = current_->status();
            has = true;
        }
    }
    const omtaudio::BackendInfo backend = omtaudio::backendInfo();
    const int mode = processMode_.load();

    a->setInt("hasSource", has ? 1 : 0);
    a->setString("source", reinterpret_cast<const TChar*>(u16(source).c_str()));
    a->setInt("state", static_cast<int64>(st.state));
    a->setInt("channels", st.numChannels);
    a->setFloat("srcRate", st.sourceSampleRate);
    a->setFloat("hostRate", sampleRate_);
    a->setFloat("target", st.targetLatencyMs);
    a->setString("openedAs", reinterpret_cast<const TChar*>(u16(st.openedAs).c_str()));
    a->setString("redirectedTo", reinterpret_cast<const TChar*>(u16(st.redirectedTo).c_str()));
    a->setFloat("effectiveTarget", st.effectiveTargetMs);  // max(requested, host block + 15 ms), core round 3
    a->setFloat("buffered", st.bufferedMs);
    a->setFloat("drift", st.driftPpm);
    a->setInt("underruns", static_cast<int64>(st.underruns));
    a->setInt("resyncs", static_cast<int64>(st.resyncs));
    a->setInt("frames", static_cast<int64>(st.framesReceived));
    a->setInt("users", st.users);
    a->setInt("aligned", st.hostTimeAligned ? 1 : 0);
    a->setInt("jumps", static_cast<int64>(st.timelineJumps));
    a->setInt("backendOk", backend.available ? 1 : 0);
    a->setString("backend", reinterpret_cast<const TChar*>(u16(backend.description).c_str()));
    a->setString("backendErr", reinterpret_cast<const TChar*>(u16(backend.error).c_str()));
    // Only a real offline render (faster than real time) is a problem for a
    // live stream. kPrefetch is REAPER's anticipative FX on a track that is not
    // monitored: audio is fine, only the latency is larger -> informative note.
    // `mode` follows ProcessData::processMode of the last block, so it is live.
    a->setInt("offline", mode == kOffline ? 1 : 0);
    a->setInt("prefetch", mode == kPrefetch ? 1 : 0);
    a->setInt("processing", processing_.load() ? 1 : 0);

    float meters[kMaxSourceChannels];
    for (int i = 0; i < kMaxSourceChannels; ++i) meters[i] = meters_[static_cast<size_t>(i)].load(std::memory_order_relaxed);
    a->setBinary("meters", meters, sizeof(meters));
    a->setInt("meterCount", meterCount_.load());
    sendMessage(msg);
}

// ----------------------------------------------------------------- audio ---
void ReceiveProcessor::readParameterChanges(IParameterChanges* changes) {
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

void ReceiveProcessor::updateMeter(int index, const float* samples, int n) {
    if (index < 0 || index >= kMaxSourceChannels) return;
    float peak = 0.0f;
    if (samples)
        for (int i = 0; i < n; ++i) peak = std::max(peak, std::fabs(samples[i]));
    // ~300 ms fall time, independent of block size.
    const float decay = static_cast<float>(std::exp(-static_cast<double>(n) / (sampleRate_ * 0.3)));
    float& hold = meterHold_[static_cast<size_t>(index)];
    hold = std::max(peak, hold * decay);
    meters_[static_cast<size_t>(index)].store(hold, std::memory_order_relaxed);
}

tresult PLUGIN_API ReceiveProcessor::process(ProcessData& data) {
    readParameterChanges(data.inputParameterChanges);
    processMode_.store(data.processMode, std::memory_order_relaxed);  // live: kRealtime / kPrefetch / kOffline
    if (data.numSamples <= 0 || chunk_ <= 0) return kResultOk;

    inProcess_.store(true, std::memory_order_seq_cst);
    omtaudio::ReceiverHandle* rx = live_.load(std::memory_order_seq_cst);
    const omtaudio::HostTime t = omtaudio::hostTimeFromVst3(data.processContext);

    for (int offset = 0; offset < data.numSamples; offset += chunk_) {
        const int n = std::min(chunk_, data.numSamples - offset);
        omtaudio::HostTime tc = t;
        if (tc.valid) tc.samples += offset;
        if (variant_ == Variant::Insert)
            processInsert(data, rx, tc, offset, n);
        else
            processMulti(data, rx, tc, offset, n);
    }

    processCount_.fetch_add(1, std::memory_order_seq_cst);
    inProcess_.store(false, std::memory_order_seq_cst);
    return kResultOk;
}

void ReceiveProcessor::readAllChannels(omtaudio::ReceiverHandle* rx, const omtaudio::HostTime& t, int n) {
    // One read() per block for every channel (required by host-time alignment:
    // a second read at the same host time would open a new epoch in the core).
    float* ptrs[kMaxSourceChannels];
    for (int c = 0; c < kMaxSourceChannels; ++c) ptrs[c] = scratch_.data() + static_cast<size_t>(c) * chunk_;
    if (rx)
        rx->read(0, kMaxSourceChannels, ptrs, n, sampleRate_, t);
    else
        for (int c = 0; c < kMaxSourceChannels; ++c) std::fill(ptrs[c], ptrs[c] + n, 0.0f);
}

void ReceiveProcessor::mixAllChannels(bool pairs, int n, float* L, float* R) const {
    // Stereo mix of every source channel at unity: no hidden attenuation, the
    // gain control and the peak meters show when the sum gets too hot.
    std::fill(L, L + n, 0.0f);
    std::fill(R, R + n, 0.0f);
    for (int c = 0; c < kMaxSourceChannels; ++c) {
        const float* x = scratch_.data() + static_cast<size_t>(c) * chunk_;
        if (pairs) {
            float* d = (c % 2 == 0) ? L : R;  // channels 1, 3, 5... left; 2, 4, 6... right
            for (int s = 0; s < n; ++s) d[s] += x[s];
        } else {
            for (int s = 0; s < n; ++s) {
                L[s] += x[s];
                R[s] += x[s];
            }
        }
    }
}

void ReceiveProcessor::processInsert(ProcessData& data, omtaudio::ReceiverHandle* rx,
                                     const omtaudio::HostTime& t, int offset, int n) {
    const float target = mute_.load(std::memory_order_relaxed) >= 0.5 ? 0.0f
                                                                       : gainLinearFromNorm(gain_.load(std::memory_order_relaxed));
    const float g0 = currentGain_;
    const float dg = (target - g0) / static_cast<float>(n);
    currentGain_ = target;

    const bool mixTrack = listIndexFromNorm(insertMode_.load(std::memory_order_relaxed), 2) == 1;
    const int mode = listIndexFromNorm(channelCount_.load(std::memory_order_relaxed), kNumChannelModes);
    const bool mixAll = mode == kChannelsMixPairs || mode == kChannelsMixCenter;

    float* sL = nullptr;
    float* sR = nullptr;
    int count = 2;  // meters
    if (mixAll) {
        readAllChannels(rx, t, n);
        sL = mixScratch_.data();
        sR = mixScratch_.data() + chunk_;
        mixAllChannels(mode == kChannelsMixPairs, n, sL, sR);
    } else {
        count = mode == kChannelsStereo ? 2 : 1;
        const int left = listIndexFromNorm(sourceLeft_.load(std::memory_order_relaxed), kMaxSourceChannels);
        const int right = count == 2 ? listIndexFromNorm(sourceRight_.load(std::memory_order_relaxed), kMaxSourceChannels) : left;
        sL = scratch_.data();
        sR = scratch_.data() + chunk_;
        if (rx) {
            const int lo = std::min(left, right), hi = std::max(left, right);
            float* ptrs[kMaxSourceChannels] = {};
            ptrs[left - lo] = sL;
            if (right != left) ptrs[right - lo] = sR;
            rx->read(lo, hi - lo + 1, ptrs, n, sampleRate_, t);  // one read per block (host-time alignment)
        } else {
            std::fill(sL, sL + n, 0.0f);
        }
        if (right == left) sR = sL;
    }

    // Meters: received channels (or the mix) after gain, not the track audio.
    const float gm = std::max(g0, target);
    for (int c = 0; c < count; ++c) {
        const float* src = c == 0 ? sL : sR;
        float peak = 0.0f;
        for (int s = 0; s < n; ++s) peak = std::max(peak, std::fabs(src[s]));
        peak *= gm;
        const float decay = static_cast<float>(std::exp(-static_cast<double>(n) / (sampleRate_ * 0.3)));
        float& hold = meterHold_[static_cast<size_t>(c)];
        hold = std::max(peak, hold * decay);
        meters_[static_cast<size_t>(c)].store(hold, std::memory_order_relaxed);
    }
    meterCount_.store(count, std::memory_order_relaxed);

    if (data.numOutputs < 1) return;
    AudioBusBuffers& out = data.outputs[0];
    out.silenceFlags = 0;
    const int nOut = out.numChannels;
    if (nOut == 1 && sR != sL) {
        // Mono track: 2 chosen channels are averaged (as before); a stereo mix
        // of all channels is summed at unity (pairs: L + R = every channel;
        // centre: L already holds every channel).
        if (mode == kChannelsStereo)
            for (int i = 0; i < n; ++i) sL[i] = 0.5f * (sL[i] + sR[i]);
        else if (mode == kChannelsMixPairs)
            for (int i = 0; i < n; ++i) sL[i] += sR[i];
    }

    const AudioBusBuffers* in = data.numInputs > 0 ? &data.inputs[0] : nullptr;
    if (bypass_.load(std::memory_order_relaxed) >= 0.5) {
        // Host bypass: the track passes unchanged. The source is still read
        // above so this instance stays aligned and the meters keep working.
        for (int ch = 0; ch < nOut; ++ch) {
            float* o = out.channelBuffers32 ? out.channelBuffers32[ch] : nullptr;
            if (!o) continue;
            o += offset;
            const float* i = nullptr;
            if (in && in->channelBuffers32 && ch < in->numChannels && in->channelBuffers32[ch])
                i = in->channelBuffers32[ch] + offset;
            if (!i) std::fill(o, o + n, 0.0f);
            else if (i != o) std::copy(i, i + n, o);
        }
        return;
    }
    for (int ch = 0; ch < nOut; ++ch) {
        float* o = out.channelBuffers32 ? out.channelBuffers32[ch] : nullptr;
        if (!o) continue;
        o += offset;
        const float* src = (nOut == 1 || ch == 0) ? sL : sR;
        const float* i = nullptr;
        if (mixTrack && in && in->channelBuffers32 && in->numChannels > 0) {
            const int ic = std::min(ch, in->numChannels - 1);
            if (in->channelBuffers32[ic]) i = in->channelBuffers32[ic] + offset;
        }
        float g = g0;
        if (i) {
            for (int s = 0; s < n; ++s) { g += dg; o[s] = i[s] + g * src[s]; }
        } else {
            for (int s = 0; s < n; ++s) { g += dg; o[s] = g * src[s]; }
        }
    }
}

void ReceiveProcessor::processMulti(ProcessData& data, omtaudio::ReceiverHandle* rx,
                                    const omtaudio::HostTime& t, int offset, int n) {
    const float target = mute_.load(std::memory_order_relaxed) >= 0.5 ? 0.0f
                                                                       : gainLinearFromNorm(gain_.load(std::memory_order_relaxed));
    const float g0 = currentGain_;
    const float dg = (target - g0) / static_cast<float>(n);
    currentGain_ = target;

    const int first = listIndexFromNorm(firstChannel_.load(std::memory_order_relaxed), kMaxSourceChannels);
    const int mixMode = listIndexFromNorm(multiMix_.load(std::memory_order_relaxed), kNumMultiMix);

    // Every source channel in one read; then each output is copied from it.
    readAllChannels(rx, t, n);
    float* mixL = mixScratch_.data();
    float* mixR = mixScratch_.data() + chunk_;
    if (mixMode != kMultiMixOff) mixAllChannels(mixMode == kMultiMixPairs, n, mixL, mixR);

    // Some hosts hand the same buffer to several inactive buses: write each
    // buffer once (bus 1, the main output, first).
    const float* written[kMultiBuses * kMultiBusWidth] = {};
    int numWritten = 0;
    bool fed[kMaxSourceChannels] = {};

    for (int32 b = 0; b < data.numOutputs && b < kMultiBuses; ++b) {
        AudioBusBuffers& bus = data.outputs[b];
        bus.silenceFlags = 0;
        if (!bus.channelBuffers32) continue;
        for (int32 c = 0; c < bus.numChannels && c < kMultiBusWidth; ++c) {
            float* o = bus.channelBuffers32[c];
            if (!o) continue;
            o += offset;
            bool seen = false;
            for (int k = 0; k < numWritten && !seen; ++k) seen = written[k] == o;
            if (seen) continue;
            written[numWritten++] = o;

            const int pos = b * kMultiBusWidth + c;  // output position = meter index
            const float* src = nullptr;
            if (b == 0 && mixMode != kMultiMixOff)
                src = c == 0 ? mixL : mixR;
            else if (first + pos < kMaxSourceChannels)
                src = scratch_.data() + static_cast<size_t>(first + pos) * chunk_;
            if (!src) {
                std::fill(o, o + n, 0.0f);
                continue;
            }
            float g = g0;
            for (int s = 0; s < n; ++s) { g += dg; o[s] = g * src[s]; }
            updateMeter(pos, o, n);
            fed[pos] = true;
        }
    }
    // Positions without audio (inactive bus, channel beyond the source) fall.
    for (int pos = 0; pos < kMaxSourceChannels; ++pos)
        if (!fed[pos]) updateMeter(pos, nullptr, n);
    meterCount_.store(kMaxSourceChannels, std::memory_order_relaxed);
}

}  // namespace omtreceive
