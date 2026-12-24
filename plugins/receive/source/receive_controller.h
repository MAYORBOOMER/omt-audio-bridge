// SPDX-License-Identifier: MIT
// OMT Receive - edit controller (parameters, state, messages, editor).
#pragma once

#include <array>
#include <string>
#include <vector>

#include "public.sdk/source/vst/vsteditcontroller.h"
#include "receive_ids.h"

namespace omtreceive {

/// Last status reported by the processor (kMsgStatus). UI thread only.
struct UiStatus {
    bool valid = false;           // a status message has arrived
    bool hasSource = false;
    std::string source;
    int state = 0;                // omtaudio::ConnectionState
    int channels = 0;
    double sourceRate = 0, hostRate = 0;
    double targetMs = 0, bufferedMs = 0, driftPpm = 0;
    std::string openedAs;         // address really opened (the source may be announced with another spelling)
    std::string redirectedTo;     // OMT routing (Matrix Router): the source really heard; empty = none
    double effectiveTargetMs = 0;  // target the core really uses (>= targetMs; minimum = host block + 15 ms)
    long long underruns = 0, resyncs = 0, frames = 0, jumps = 0;
    int users = 0;
    bool hostTimeAligned = false;
    bool backendOk = false;
    std::string backend, backendError;
    bool offline = false;         // kOffline: render faster than real time -> red warning
    bool prefetch = false;        // kPrefetch (REAPER anticipative FX, track not monitored) -> info note
    bool processing = false;
    std::array<float, kMaxSourceChannels> meters{};
    int meterCount = 0;
};

class ReceiveController : public Steinberg::Vst::EditControllerEx1 {
public:
    explicit ReceiveController(Variant variant);

    static Steinberg::FUnknown* createInsert(void*);
    static Steinberg::FUnknown* createMulti(void*);

    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* context) override;
    Steinberg::tresult PLUGIN_API setComponentState(Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API setParamNormalized(Steinberg::Vst::ParamID tag,
                                                     Steinberg::Vst::ParamValue value) override;
    Steinberg::tresult PLUGIN_API getParamStringByValue(Steinberg::Vst::ParamID tag,
                                                        Steinberg::Vst::ParamValue valueNormalized,
                                                        Steinberg::Vst::String128 string) override;
    Steinberg::IPlugView* PLUGIN_API createView(Steinberg::FIDString name) override;
    // Controller-only state (UI preferences, saved in the project by the host).
    Steinberg::tresult PLUGIN_API setState(Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API getState(Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API notify(Steinberg::Vst::IMessage* message) override;

    // --- for the editor (UI thread) ---
    Variant variant() const { return variant_; }
    const UiStatus& status() const { return status_; }
    const std::string& source() const { return source_; }
    void selectSource(const std::string& source);  // "" = disconnect
    void requestStatus();                          // processor answers with kMsgStatus
    /// Starts a user edit of a parameter (begin/set/perform/end).
    void editParameter(Steinberg::Vst::ParamID id, double normalized, bool gesture = true);
    /// Editor colour theme: 0 = dark, 1 = light. New instances start with the
    /// last theme chosen in this DAW session.
    int theme() const { return theme_; }
    void setTheme(int theme);

private:
    void sendConfig();
    void markDirty();

    const Variant variant_;
    std::string source_;
    UiStatus status_;
    bool loadingState_ = false;
    int theme_;
};

}  // namespace omtreceive
