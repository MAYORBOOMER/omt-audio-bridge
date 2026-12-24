// SPDX-License-Identifier: MIT
#include "receive_controller.h"

#include <atomic>
#include <cstdio>
#include <cstring>

#include "base/source/fstreamer.h"
#include "base/source/fstring.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "public.sdk/source/vst/utility/stringconvert.h"
#include "receive_editor.h"
#include "receive_state.h"

namespace omtreceive {

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

const TChar* t16(const char16_t* s) { return reinterpret_cast<const TChar*>(s); }

std::string readStringAttr(IAttributeList* attrs, IAttributeList::AttrID id) {
    if (!attrs) return {};
    std::vector<TChar> buf(2048, 0);
    if (attrs->getString(id, buf.data(), static_cast<uint32>(buf.size() * sizeof(TChar))) != kResultOk) return {};
    buf.back() = 0;
    return StringConvert::convert(buf.data());
}

void setDefault(Parameter* p, ParamID id) {
    if (!p) return;
    p->getInfo().defaultNormalizedValue = defaultNorm(id);
    p->setNormalized(defaultNorm(id));
}

StringListParameter* channelList(const char16_t* title, ParamID id, int32 flags) {
    auto* p = new StringListParameter(t16(title), id, nullptr, flags | ParameterInfo::kIsList);
    for (int c = 1; c <= kMaxSourceChannels; ++c) {
        const auto s = StringConvert::convert(std::to_string(c));
        p->appendString(reinterpret_cast<const TChar*>(s.c_str()));
    }
    return p;
}

}  // namespace

namespace {
std::atomic<int> gLastTheme{0};  // dark by default
constexpr int32 kUiMagic = 0x55544D4F;  // "OMTU"
}  // namespace

ReceiveController::ReceiveController(Variant variant) : variant_(variant), theme_(gLastTheme.load()) {}

void ReceiveController::setTheme(int theme) {
    theme = theme == 1 ? 1 : 0;
    if (theme == theme_) return;
    theme_ = theme;
    gLastTheme.store(theme);
    markDirty();
}

tresult PLUGIN_API ReceiveController::setState(IBStream* state) {
    if (!state) return kResultFalse;
    IBStreamer s(state, kLittleEndian);
    int32 magic = 0, version = 0, theme = 0;
    if (!s.readInt32(magic) || magic != kUiMagic || !s.readInt32(version) || !s.readInt32(theme)) return kResultOk;
    theme_ = theme == 1 ? 1 : 0;
    return kResultOk;
}

tresult PLUGIN_API ReceiveController::getState(IBStream* state) {
    if (!state) return kResultFalse;
    IBStreamer s(state, kLittleEndian);
    return s.writeInt32(kUiMagic) && s.writeInt32(1) && s.writeInt32(theme_) ? kResultOk : kResultFalse;
}

FUnknown* ReceiveController::createInsert(void*) {
    return static_cast<IEditController*>(new ReceiveController(Variant::Insert));
}
FUnknown* ReceiveController::createMulti(void*) {
    return static_cast<IEditController*>(new ReceiveController(Variant::Multi));
}

tresult PLUGIN_API ReceiveController::initialize(FUnknown* context) {
    const tresult r = EditControllerEx1::initialize(context);
    if (r != kResultOk) return r;

    auto* gain = new RangeParameter(t16(u"Gain"), kParamGain, t16(u"dB"), kGainMinDb, kGainMaxDb, 0.0, 0,
                                    ParameterInfo::kCanAutomate);
    gain->setPrecision(1);
    parameters.addParameter(gain);
    setDefault(gain, kParamGain);

    auto* mute = new StringListParameter(t16(u"Mute"), kParamMute, nullptr,
                                         ParameterInfo::kCanAutomate | ParameterInfo::kIsList);
    mute->appendString(t16(u"Off"));
    mute->appendString(t16(u"On"));
    parameters.addParameter(mute);

    auto* latency = new RangeParameter(t16(u"Latency target"), kParamLatency, t16(u"ms"), kLatencyMinMs,
                                       kLatencyMaxMs, kLatencyDefaultMs, 0, 0);
    latency->setPrecision(0);
    parameters.addParameter(latency);
    setDefault(latency, kParamLatency);

    if (variant_ == Variant::Insert) {
        auto* bypass = new StringListParameter(t16(u"Bypass"), kParamBypass, nullptr,
                                               ParameterInfo::kCanAutomate | ParameterInfo::kIsBypass |
                                                   ParameterInfo::kIsList);
        bypass->appendString(t16(u"Off"));
        bypass->appendString(t16(u"On"));
        parameters.addParameter(bypass);

        auto* mode = new StringListParameter(t16(u"Insert mode"), kParamInsertMode, nullptr,
                                             ParameterInfo::kCanAutomate | ParameterInfo::kIsList);
        mode->appendString(t16(u"Replace track"));
        mode->appendString(t16(u"Mix with track"));
        parameters.addParameter(mode);

        auto* count = new StringListParameter(t16(u"Channels"), kParamChannelCount, nullptr, ParameterInfo::kIsList);
        count->appendString(t16(u"1 (mono)"));
        count->appendString(t16(u"2 (stereo)"));
        // New values go at the end of the list (state version 2 re-maps old projects).
        count->appendString(t16(u"Stereo mix (all ch): pairs"));
        count->appendString(t16(u"Stereo mix (all ch): center"));
        parameters.addParameter(count);
        setDefault(count, kParamChannelCount);

        auto* left = channelList(u"Source channel L", kParamSourceLeft, 0);
        parameters.addParameter(left);
        setDefault(left, kParamSourceLeft);
        auto* right = channelList(u"Source channel R", kParamSourceRight, 0);
        parameters.addParameter(right);
        setDefault(right, kParamSourceRight);
    } else {
        // Fixed 16 x stereo buses: there is no "Output layout" (ID 20 stays reserved).
        parameters.addParameter(channelList(u"First source channel", kParamFirstChannel, 0));
        auto* mix = new StringListParameter(t16(u"Stereo mix"), kParamMultiMix, nullptr, ParameterInfo::kIsList);
        mix->appendString(t16(u"Off"));
        mix->appendString(t16(u"Bus 1: all ch, pairs"));
        mix->appendString(t16(u"Bus 1: all ch, center"));
        parameters.addParameter(mix);
    }
    return kResultOk;
}

tresult PLUGIN_API ReceiveController::getParamStringByValue(ParamID tag, ParamValue valueNormalized,
                                                            String128 string) {
    if (tag == kParamGain && gainLinearFromNorm(valueNormalized) == 0.0f) {
        UString(string, 128).fromAscii("-inf");
        return kResultTrue;
    }
    return EditControllerEx1::getParamStringByValue(tag, valueNormalized, string);
}

tresult PLUGIN_API ReceiveController::setComponentState(IBStream* stream) {
    ReceiveState st;
    if (!st.read(stream)) return kResultFalse;
    const double oldFirst = getParamNormalized(kParamFirstChannel);
    const double oldMix = getParamNormalized(kParamMultiMix);
    loadingState_ = true;
    for (const auto& [id, value] : st.params)
        if (getParameterObject(id)) EditControllerEx1::setParamNormalized(id, value);
    loadingState_ = false;
    source_ = st.source;
    // The buses never change; only their names may (the processor already
    // renamed them in its setState).
    if (variant_ == Variant::Multi && componentHandler &&
        (oldFirst != getParamNormalized(kParamFirstChannel) || oldMix != getParamNormalized(kParamMultiMix)))
        componentHandler->restartComponent(kIoTitlesChanged);
    return kResultOk;
}

tresult PLUGIN_API ReceiveController::setParamNormalized(ParamID tag, ParamValue value) {
    const ParamValue before = getParamNormalized(tag);
    const tresult r = EditControllerEx1::setParamNormalized(tag, value);
    if (r != kResultOk || loadingState_ || before == getParamNormalized(tag)) return r;
    // These settings are applied by the processor outside the audio thread
    // (connection latency, bus names), so they also travel as a message.
    if (tag == kParamLatency || tag == kParamFirstChannel || tag == kParamMultiMix) sendConfig();
    if (variant_ == Variant::Multi && componentHandler && (tag == kParamFirstChannel || tag == kParamMultiMix))
        componentHandler->restartComponent(kIoTitlesChanged);  // names only, never kIoChanged
    return r;
}

void ReceiveController::editParameter(ParamID id, double normalized, bool gesture) {
    if (gesture) beginEdit(id);
    setParamNormalized(id, normalized);
    performEdit(id, getParamNormalized(id));
    if (gesture) endEdit(id);
}

void ReceiveController::sendConfig() {
    IPtr<IMessage> msg = owned(allocateMessage());
    if (!msg) return;
    msg->setMessageID(kMsgConfig);
    if (auto* a = msg->getAttributes()) {
        a->setFloat("latency", getParamNormalized(kParamLatency));
        if (variant_ == Variant::Multi) {
            a->setFloat("first", getParamNormalized(kParamFirstChannel));
            a->setFloat("mix", getParamNormalized(kParamMultiMix));
        }
    }
    sendMessage(msg);
}

void ReceiveController::selectSource(const std::string& source) {
    if (source == source_) return;
    source_ = source;
    IPtr<IMessage> msg = owned(allocateMessage());
    if (msg) {
        msg->setMessageID(kMsgSetSource);
        const auto s = StringConvert::convert(source);
        if (auto* a = msg->getAttributes()) a->setString("source", reinterpret_cast<const TChar*>(s.c_str()));
        sendMessage(msg);
    }
    markDirty();
}

void ReceiveController::markDirty() {
    // The source is not a parameter, so tell the host the project changed.
    if (FUnknownPtr<IComponentHandler2> h2(componentHandler); h2) h2->setDirty(true);
}

void ReceiveController::requestStatus() {
    IPtr<IMessage> msg = owned(allocateMessage());
    if (!msg) return;
    msg->setMessageID(kMsgPoll);
    sendMessage(msg);
}

tresult PLUGIN_API ReceiveController::notify(IMessage* message) {
    if (!message || !message->getMessageID()) return kInvalidArgument;
    if (std::strcmp(message->getMessageID(), kMsgStatus) != 0) return EditControllerEx1::notify(message);
    IAttributeList* a = message->getAttributes();
    if (!a) return kResultFalse;

    UiStatus s;
    int64 i = 0;
    double d = 0;
    s.valid = true;
    if (a->getInt("hasSource", i) == kResultOk) s.hasSource = i != 0;
    s.source = readStringAttr(a, "source");
    if (a->getInt("state", i) == kResultOk) s.state = static_cast<int>(i);
    if (a->getInt("channels", i) == kResultOk) s.channels = static_cast<int>(i);
    if (a->getFloat("srcRate", d) == kResultOk) s.sourceRate = d;
    if (a->getFloat("hostRate", d) == kResultOk) s.hostRate = d;
    if (a->getFloat("target", d) == kResultOk) s.targetMs = d;
    s.openedAs = readStringAttr(a, "openedAs");
    s.redirectedTo = readStringAttr(a, "redirectedTo");
    if (a->getFloat("effectiveTarget", d) == kResultOk) s.effectiveTargetMs = d;
    if (a->getFloat("buffered", d) == kResultOk) s.bufferedMs = d;
    if (a->getFloat("drift", d) == kResultOk) s.driftPpm = d;
    if (a->getInt("underruns", i) == kResultOk) s.underruns = i;
    if (a->getInt("resyncs", i) == kResultOk) s.resyncs = i;
    if (a->getInt("frames", i) == kResultOk) s.frames = i;
    if (a->getInt("users", i) == kResultOk) s.users = static_cast<int>(i);
    if (a->getInt("aligned", i) == kResultOk) s.hostTimeAligned = i != 0;
    if (a->getInt("jumps", i) == kResultOk) s.jumps = i;
    if (a->getInt("backendOk", i) == kResultOk) s.backendOk = i != 0;
    s.backend = readStringAttr(a, "backend");
    s.backendError = readStringAttr(a, "backendErr");
    if (a->getInt("offline", i) == kResultOk) s.offline = i != 0;
    if (a->getInt("prefetch", i) == kResultOk) s.prefetch = i != 0;
    if (a->getInt("processing", i) == kResultOk) s.processing = i != 0;
    if (a->getInt("meterCount", i) == kResultOk) s.meterCount = static_cast<int>(std::clamp<int64>(i, 0, kMaxSourceChannels));
    const void* data = nullptr;
    uint32 size = 0;
    if (a->getBinary("meters", data, size) == kResultOk && data && size == sizeof(float) * kMaxSourceChannels)
        std::memcpy(s.meters.data(), data, size);
    status_ = std::move(s);
    return kResultOk;
}

IPlugView* PLUGIN_API ReceiveController::createView(FIDString name) {
    if (name && std::strcmp(name, ViewType::kEditor) == 0) return new ReceiveEditor(this);
    return nullptr;
}

}  // namespace omtreceive
