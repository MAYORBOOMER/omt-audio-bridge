// SPDX-License-Identifier: MIT
#include "send_controller.h"

#include <atomic>
#include <cstring>
#include <vector>

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "public.sdk/source/vst/utility/stringconvert.h"
#include "send_editor.h"
#include "send_state.h"

namespace omtsend {

using namespace Steinberg;
using namespace Steinberg::Vst;

static_assert(int(kChFree) == int(omtui::kChFree) && int(kChMine) == int(omtui::kChMine) &&
              int(kChOther) == int(omtui::kChOther) && int(kChOverlap) == int(omtui::kChOverlap));

namespace {

std::atomic<int> gLastTheme{0};         // dark by default; new instances use the last one chosen
constexpr int32 kUiMagic = 0x55534D4F;  // "OMSU"

const TChar* t16(const char16_t* s) { return reinterpret_cast<const TChar*>(s); }

std::string readStringAttr(IAttributeList* attrs, IAttributeList::AttrID id) {
    std::vector<TChar> buf(2048, 0);
    if (attrs->getString(id, buf.data(), static_cast<uint32>(buf.size() * sizeof(TChar))) != kResultOk) return {};
    buf.back() = 0;
    return StringConvert::convert(buf.data());
}
void setStringAttr(IAttributeList* attrs, IAttributeList::AttrID id, const std::string& s) {
    attrs->setString(id, reinterpret_cast<const TChar*>(StringConvert::convert(s).c_str()));
}
void append(StringListParameter* p, const std::string& s) {
    p->appendString(reinterpret_cast<const TChar*>(StringConvert::convert(s).c_str()));
}

}  // namespace

SendController::SendController() : theme_(gLastTheme.load()) {}

FUnknown* SendController::create(void*) { return static_cast<IEditController*>(new SendController); }

tresult PLUGIN_API SendController::initialize(FUnknown* context) {
    const tresult r = EditControllerEx1::initialize(context);
    if (r != kResultOk) return r;

    auto* gain = new RangeParameter(t16(u"Send level"), kParamGain, t16(u"dB"), kGainMinDb, kGainMaxDb, 0.0, 0,
                                    ParameterInfo::kCanAutomate);
    gain->setPrecision(1);
    gain->getInfo().defaultNormalizedValue = defaultNorm(kParamGain);
    gain->setNormalized(defaultNorm(kParamGain));
    parameters.addParameter(gain);

    auto list = [this](const char16_t* title, ParamID id, int32 flags) {
        auto* p = new StringListParameter(t16(title), id, nullptr, flags | ParameterInfo::kIsList);
        parameters.addParameter(p);
        return p;
    };
    auto* mute = list(u"Mute send", kParamMute, ParameterInfo::kCanAutomate);
    append(mute, "Off");
    append(mute, "On");
    auto* bypass = list(u"Bypass", kParamBypass, ParameterInfo::kCanAutomate | ParameterInfo::kIsBypass);
    append(bypass, "Off");
    append(bypass, "On");

    auto* mode = list(u"Mode", kParamMode, 0);
    append(mode, "Independent source");
    append(mode, "Shared multichannel source");
    auto* count = list(u"Channels", kParamCount, 0);
    append(count, "All track channels");
    append(count, "1 (mono mix)");
    for (int c = 2; c <= kMaxCh; ++c) append(count, std::to_string(c));
    auto* first = list(u"First channel in source", kParamFirstChannel, 0);
    for (int c = 1; c <= kMaxCh; ++c) append(first, std::to_string(c));
    auto* layout = list(u"Plugin channels", kParamBusLayout, 0);
    for (const BusLayout& l : kBusLayouts) append(layout, l.name);
    return kResultOk;
}

// ------------------------------------------------------------------ state ---
void SendController::setTheme(int theme) {
    theme = theme == 1 ? 1 : 0;
    if (theme == theme_) return;
    theme_ = theme;
    gLastTheme.store(theme);
    markDirty();
}

tresult PLUGIN_API SendController::setState(IBStream* state) {
    if (!state) return kResultFalse;
    IBStreamer s(state, kLittleEndian);
    int32 magic = 0, version = 0, theme = 0;
    if (!s.readInt32(magic) || magic != kUiMagic || !s.readInt32(version) || !s.readInt32(theme)) return kResultOk;
    theme_ = theme == 1 ? 1 : 0;
    return kResultOk;
}

tresult PLUGIN_API SendController::getState(IBStream* state) {
    if (!state) return kResultFalse;
    IBStreamer s(state, kLittleEndian);
    return s.writeInt32(kUiMagic) && s.writeInt32(1) && s.writeInt32(theme_) ? kResultOk : kResultFalse;
}

tresult PLUGIN_API SendController::setComponentState(IBStream* stream) {
    SendState st;
    if (!st.read(stream)) return kResultFalse;
    const double oldLayout = getParamNormalized(kParamBusLayout);
    loadingState_ = true;
    for (const auto& [id, value] : st.params)
        if (getParameterObject(id)) EditControllerEx1::setParamNormalized(id, value);
    loadingState_ = false;
    ownName_ = st.ownName;
    groupName_ = st.groupName;
    // The project holds the track name of when it was saved. A name the host
    // already gave us is newer (e.g. a duplicated track with another name).
    if (!hostTrackKnown_) trackName_ = st.trackName;
    else if (trackName_ != st.trackName) sendTrack();
    if (componentHandler && oldLayout != getParamNormalized(kParamBusLayout)) componentHandler->restartComponent(kIoChanged);
    return kResultOk;
}

// ------------------------------------------------------------- parameters ---
tresult PLUGIN_API SendController::getParamStringByValue(ParamID tag, ParamValue valueNormalized, String128 string) {
    if (tag == kParamGain && gainLinearFromNorm(valueNormalized) == 0.0f) {
        UString(string, 128).fromAscii("-inf");
        return kResultTrue;
    }
    return EditControllerEx1::getParamStringByValue(tag, valueNormalized, string);
}

tresult PLUGIN_API SendController::setParamNormalized(ParamID tag, ParamValue value) {
    const ParamValue before = getParamNormalized(tag);
    const tresult r = EditControllerEx1::setParamNormalized(tag, value);
    if (r != kResultOk || loadingState_ || before == getParamNormalized(tag)) return r;
    // The processor applies these outside the audio thread, so they also
    // travel as a message.
    if (tag == kParamMode || tag == kParamCount || tag == kParamFirstChannel || tag == kParamBusLayout) sendConfig();
    if (tag == kParamBusLayout && componentHandler) componentHandler->restartComponent(kIoChanged);
    return r;
}

void SendController::editParameter(ParamID id, double normalized, bool gesture) {
    if (gesture) beginEdit(id);
    setParamNormalized(id, normalized);
    performEdit(id, getParamNormalized(id));
    if (gesture) endEdit(id);
}

bool SendController::shared() const {
    auto* self = const_cast<SendController*>(this);
    return listIndexFromNorm(self->getParamNormalized(kParamMode), 2) == 1;
}

int SendController::nextFreeChannel() const {
    const int n = std::max(1, status_.count);
    for (int first = 0; first + n <= kMaxCh; ++first) {
        bool free = true;
        for (int c = first; c < first + n && free; ++c) free = (status_.map[static_cast<size_t>(c)] & kChOther) == 0;
        if (free) return first;
    }
    return -1;
}

// ------------------------------------------------------------------ names ---
void SendController::setCustomName(const std::string& name) {
    const std::string clean = cleanName(name, kMaxNameBytes);
    std::string& target = shared() ? groupName_ : ownName_;
    if (clean == target) return;
    target = clean;
    sendNames();
    markDirty();  // names are not parameters
}

std::string SendController::automaticName() const { return wantedName(shared(), {}, {}, trackName_); }

tresult PLUGIN_API SendController::setChannelContextInfos(IAttributeList* list) {
    if (!list) return kInvalidArgument;
    String128 name{};
    if (list->getString(ChannelContext::kChannelNameKey, name, sizeof(name)) != kResultTrue) return kResultTrue;
    name[127] = 0;
    const std::string track = StringConvert::convert(name);
    if (hostTrackKnown_ && track == trackName_) return kResultTrue;
    hostTrackKnown_ = true;
    trackName_ = track;
    sendTrack();
    return kResultTrue;
}

tresult PLUGIN_API SendController::connect(IConnectionPoint* other) {
    const tresult r = EditControllerEx1::connect(other);
    if (r == kResultOk && hostTrackKnown_) sendTrack();  // told before the connection existed
    return r;
}

// --------------------------------------------------------------- messages ---
void SendController::sendConfig() {
    IPtr<IMessage> msg = owned(allocateMessage());
    if (!msg) return;
    msg->setMessageID(kMsgConfig);
    if (auto* a = msg->getAttributes()) {
        a->setFloat("mode", getParamNormalized(kParamMode));
        a->setFloat("count", getParamNormalized(kParamCount));
        a->setFloat("first", getParamNormalized(kParamFirstChannel));
        a->setFloat("layout", getParamNormalized(kParamBusLayout));
    }
    sendMessage(msg);
}

void SendController::sendNames() {
    IPtr<IMessage> msg = owned(allocateMessage());
    if (!msg) return;
    msg->setMessageID(kMsgNames);
    if (auto* a = msg->getAttributes()) {
        setStringAttr(a, "own", ownName_);
        setStringAttr(a, "group", groupName_);
    }
    sendMessage(msg);
}

void SendController::sendTrack() {
    IPtr<IMessage> msg = owned(allocateMessage());
    if (!msg) return;
    msg->setMessageID(kMsgTrack);
    if (auto* a = msg->getAttributes()) setStringAttr(a, "track", trackName_);
    sendMessage(msg);
}

void SendController::markDirty() {
    if (FUnknownPtr<IComponentHandler2> h2(componentHandler); h2) h2->setDirty(true);
}

void SendController::requestStatus() {
    IPtr<IMessage> msg = owned(allocateMessage());
    if (!msg) return;
    msg->setMessageID(kMsgPoll);
    sendMessage(msg);
}

tresult PLUGIN_API SendController::notify(IMessage* message) {
    if (!message || !message->getMessageID()) return kInvalidArgument;
    if (std::strcmp(message->getMessageID(), kMsgStatus) != 0) return EditControllerEx1::notify(message);
    IAttributeList* a = message->getAttributes();
    if (!a) return kResultFalse;

    UiStatus s;
    auto num = [a](const char* k) { int64 v = 0; a->getInt(k, v); return v; };
    auto real = [a](const char* k) { double v = 0; a->getFloat(k, v); return v; };
    s.valid = true;
    s.hasRoute = num("hasRoute") != 0;
    s.available = num("available") != 0;
    s.wanted = readStringAttr(a, "wanted");
    s.name = readStringAttr(a, "name");
    s.address = readStringAttr(a, "address");
    s.channels = static_cast<int>(num("channels"));
    s.trackChannels = static_cast<int>(num("trackChannels"));
    s.first = static_cast<int>(std::clamp<int64>(num("first"), 0, kMaxCh - 1));
    s.count = static_cast<int>(std::clamp<int64>(num("count"), 0, kMaxCh - s.first));
    s.hostRate = real("hostRate");
    s.outRate = real("outRate");
    s.connections = static_cast<int>(num("connections"));
    s.frames = num("frames");
    s.overruns = num("overruns");
    s.jumps = num("jumps");
    s.contributors = static_cast<int>(num("contributors"));
    s.hostTimeAligned = num("aligned") != 0;
    s.backendOk = num("backendOk") != 0;
    s.backend = readStringAttr(a, "backend");
    s.backendError = readStringAttr(a, "backendErr");
    s.offline = num("offline") != 0;
    s.running = num("running") != 0;
    const void* data = nullptr;
    uint32 size = 0;
    if (a->getBinary("map", data, size) == kResultOk && data && size == s.map.size())
        std::memcpy(s.map.data(), data, size);
    if (a->getBinary("meters", data, size) == kResultOk && data && size == sizeof(float) * s.meters.size())
        std::memcpy(s.meters.data(), data, size);
    status_ = std::move(s);
    return kResultOk;
}

IPlugView* PLUGIN_API SendController::createView(FIDString name) {
    if (name && std::strcmp(name, ViewType::kEditor) == 0) return new SendEditor(this);
    return nullptr;
}

}  // namespace omtsend
