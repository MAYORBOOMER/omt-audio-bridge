// SPDX-License-Identifier: MIT
// OMT Send - audio processor (VST3 component). The track audio always passes
// unchanged (bit-exact, 32 and 64 bit); a copy goes to the OMT core.
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "omtaudio/omtaudio.h"
#include "public.sdk/source/vst/vstaudioeffect.h"
#include "send_ids.h"

namespace omtsend {

class SendProcessor : public Steinberg::Vst::AudioEffect {
public:
    SendProcessor();
    ~SendProcessor() override;
    static Steinberg::FUnknown* create(void*);

    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* context) override;
    Steinberg::tresult PLUGIN_API terminate() override;
    Steinberg::tresult PLUGIN_API setActive(Steinberg::TBool state) override;
    Steinberg::tresult PLUGIN_API setState(Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API getState(Steinberg::IBStream* state) override;

    Steinberg::tresult PLUGIN_API setBusArrangements(Steinberg::Vst::SpeakerArrangement* inputs,
                                                     Steinberg::int32 numIns,
                                                     Steinberg::Vst::SpeakerArrangement* outputs,
                                                     Steinberg::int32 numOuts) override;
    Steinberg::tresult PLUGIN_API canProcessSampleSize(Steinberg::int32 symbolicSampleSize) override;
    Steinberg::tresult PLUGIN_API setupProcessing(Steinberg::Vst::ProcessSetup& setup) override;
    Steinberg::tresult PLUGIN_API setProcessing(Steinberg::TBool) override { return Steinberg::kResultOk; }
    Steinberg::tresult PLUGIN_API process(Steinberg::Vst::ProcessData& data) override;
    Steinberg::uint32 PLUGIN_API getLatencySamples() override { return 0; }
    /// Realtime: infinite, so the host keeps processing silent tracks and the
    /// stream does not stop. Offline there is nothing to add to the render.
    Steinberg::uint32 PLUGIN_API getTailSamples() override;

    Steinberg::tresult PLUGIN_API notify(Steinberg::Vst::IMessage* message) override;

private:
    /// What the audio thread needs, published as one unit so a name change
    /// never mixes the old handle with the new channel range.
    struct Route {
        std::shared_ptr<omtaudio::SenderHandle> handle;
        std::string name;
        int first = 0;
        int count = 0;
        bool monoMix = false;  // one channel = (L+R)/2
    };
    struct Desired {
        bool shared = false;
        std::string name;
        int first = 0, count = 2;
        bool monoMix = false;
    };

    // --- configuration (never the audio thread). All instances of the module
    // are configured under one lock, because they agree on source names. ---
    struct Registry;
    static Registry& registry();
    static void resolveLocked(Registry& r);
    Desired desiredLocked() const;
    void publishLocked(std::unique_ptr<Route> next);
    void purgeRetiredLocked(bool force);
    void leaveRegistry();
    void reconfigure();
    void rebuildBuses();
    int trackChannels() const;
    void sendStatus();

    // --- audio thread ---
    void readParameterChanges(Steinberg::Vst::IParameterChanges* changes);
    template <class T>
    void passThrough(Steinberg::Vst::ProcessData& data);
    template <class T>
    void sendAudio(Steinberg::Vst::ProcessData& data, const Route* route);
    void updateMeter(int index, const float* samples, int n);

    std::atomic<double>* mirror(Steinberg::Vst::ParamID id);
    std::atomic<double> gain_{defaultNorm(kParamGain)}, mute_{0.0}, bypass_{0.0};
    std::atomic<double> mode_{0.0}, count_{0.0}, first_{0.0}, layout_{0.0};

    // Guarded by the registry lock.
    std::string ownName_, groupName_, trackName_, actualName_;
    std::unique_ptr<Route> route_;
    std::vector<std::pair<std::unique_ptr<Route>, uint64_t>> retired_;
    bool registered_ = false;
    uint64_t lastSeenCount_ = 0;
    std::chrono::steady_clock::time_point lastSeenTime_{};

    // Shared with the audio thread.
    std::atomic<const Route*> live_{nullptr};
    std::atomic<bool> inProcess_{false};
    std::atomic<uint64_t> processCount_{0};
    std::atomic<bool> offline_{false};
    std::array<std::atomic<float>, kMaxCh> meters_{};

    double sampleRate_ = 48000.0;
    int maxBlock_ = 1024;

    // Audio-thread scratch (allocated in setActive, while not processing).
    std::vector<float> scratch_;
    int chunk_ = 0;
    int scratchCh_ = 0;
    float currentGain_ = 1.0f;
    std::array<float, kMaxCh> meterHold_{};
};

}  // namespace omtsend
