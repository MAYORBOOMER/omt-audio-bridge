// SPDX-License-Identifier: MIT
// OMT Send - edit controller (parameters, state, messages, editor).
#pragma once

#include <array>
#include <string>

#include "pluginterfaces/vst/ivstchannelcontextinfo.h"
#include "public.sdk/source/vst/vsteditcontroller.h"
#include "send_ids.h"

namespace omtsend {

/// Last status reported by the processor (kMsgStatus). UI thread only.
struct UiStatus {
    bool valid = false;      // a status message has arrived
    bool hasRoute = false;   // the DAW has activated the plugin: the source exists
    bool available = false;  // the OMT sender is open
    std::string wanted, name, address;
    int channels = 0, trackChannels = 2, first = 0, count = 0;
    double hostRate = 0, outRate = 0;
    int connections = 0;
    long long frames = 0, overruns = 0, jumps = 0;
    int contributors = 0;
    bool hostTimeAligned = false;
    bool backendOk = false;
    std::string backend, backendError;
    bool offline = false;
    bool running = false;    // process() is being called
    std::array<unsigned char, kMaxCh> map{};  // ChannelUse
    std::array<float, kMaxCh> meters{};
};

class SendController : public Steinberg::Vst::EditControllerEx1,
                       public Steinberg::Vst::ChannelContext::IInfoListener {
public:
    SendController();
    static Steinberg::FUnknown* create(void*);

    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* context) override;
    Steinberg::tresult PLUGIN_API connect(Steinberg::Vst::IConnectionPoint* other) override;
    Steinberg::tresult PLUGIN_API setComponentState(Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API setParamNormalized(Steinberg::Vst::ParamID tag,
                                                     Steinberg::Vst::ParamValue value) override;
    Steinberg::tresult PLUGIN_API getParamStringByValue(Steinberg::Vst::ParamID tag,
                                                        Steinberg::Vst::ParamValue valueNormalized,
                                                        Steinberg::Vst::String128 string) override;
    Steinberg::IPlugView* PLUGIN_API createView(Steinberg::FIDString name) override;
    // Controller-only state (UI theme, saved in the project by the host).
    Steinberg::tresult PLUGIN_API setState(Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API getState(Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API notify(Steinberg::Vst::IMessage* message) override;

    /// The host tells the name of the track the plugin is on.
    Steinberg::tresult PLUGIN_API setChannelContextInfos(Steinberg::Vst::IAttributeList* list) override;

    // --- for the editor (UI thread) ---
    const UiStatus& status() const { return status_; }
    bool shared() const;
    /// Name typed for the current mode ("" = automatic).
    const std::string& customName() const { return shared() ? groupName_ : ownName_; }
    void setCustomName(const std::string& name);
    /// Name used when nothing is typed.
    std::string automaticName() const;
    void requestStatus();
    void editParameter(Steinberg::Vst::ParamID id, double normalized, bool gesture = true);
    /// First channel of the first free range of this instance's size, or -1.
    int nextFreeChannel() const;
    int theme() const { return theme_; }  // 0 = dark, 1 = light
    void setTheme(int theme);

    OBJ_METHODS(SendController, Steinberg::Vst::EditControllerEx1)
    DEFINE_INTERFACES
        DEF_INTERFACE(Steinberg::Vst::ChannelContext::IInfoListener)
    END_DEFINE_INTERFACES(Steinberg::Vst::EditControllerEx1)
    DELEGATE_REFCOUNT(Steinberg::Vst::EditControllerEx1)

private:
    void sendConfig();
    void sendNames();
    void sendTrack();
    void markDirty();

    std::string ownName_, groupName_, trackName_;
    bool hostTrackKnown_ = false;  // trackName_ came from the host, not from the project
    UiStatus status_;
    bool loadingState_ = false;
    int theme_;
};

}  // namespace omtsend
