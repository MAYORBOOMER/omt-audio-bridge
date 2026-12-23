// SPDX-License-Identifier: MIT
// OMT Receive - audio processor (VST3 component).
#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "omtaudio/omtaudio.h"
#include "public.sdk/source/vst/vstaudioeffect.h"
#include "receive_ids.h"

namespace omtreceive {

class ReceiveProcessor : public Steinberg::Vst::AudioEffect {
public:
    explicit ReceiveProcessor(Variant variant);
    ~ReceiveProcessor() override;

    static Steinberg::FUnknown* createInsert(void*);
    static Steinberg::FUnknown* createMulti(void*);

    // IPluginBase / IComponent
    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* context) override;
    Steinberg::tresult PLUGIN_API terminate() override;
    Steinberg::tresult PLUGIN_API setActive(Steinberg::TBool state) override;
    Steinberg::tresult PLUGIN_API setState(Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API getState(Steinberg::IBStream* state) override;

    // IAudioProcessor
    Steinberg::tresult PLUGIN_API setBusArrangements(Steinberg::Vst::SpeakerArrangement* inputs,
                                                     Steinberg::int32 numIns,
                                                     Steinberg::Vst::SpeakerArrangement* outputs,
                                                     Steinberg::int32 numOuts) override;
    Steinberg::tresult PLUGIN_API canProcessSampleSize(Steinberg::int32 symbolicSampleSize) override;
    Steinberg::tresult PLUGIN_API setupProcessing(Steinberg::Vst::ProcessSetup& setup) override;
    Steinberg::tresult PLUGIN_API setProcessing(Steinberg::TBool state) override;
    Steinberg::tresult PLUGIN_API process(Steinberg::Vst::ProcessData& data) override;
    Steinberg::uint32 PLUGIN_API getLatencySamples() override { return 0; }
    Steinberg::uint32 PLUGIN_API getTailSamples() override { return Steinberg::Vst::kInfiniteTail; }

    // IConnectionPoint (messages from the controller; UI thread)
    Steinberg::tresult PLUGIN_API notify(Steinberg::Vst::IMessage* message) override;

private:
    // --- configuration (UI thread) ---
    void setSource(const std::string& source);
    void applyLatency();
    void renameOutputBuses();  // Multi: names from firstChannel_/multiMix_ (buses are fixed)
    void purgeRetired(bool force);
    void sendStatus();
    void sendSource();

    // --- audio thread ---
    void processInsert(Steinberg::Vst::ProcessData& data, omtaudio::ReceiverHandle* rx,
                       const omtaudio::HostTime& t, int offset, int n);
    void processMulti(Steinberg::Vst::ProcessData& data, omtaudio::ReceiverHandle* rx,
                      const omtaudio::HostTime& t, int offset, int n);
    void readParameterChanges(Steinberg::Vst::IParameterChanges* changes);
    void updateMeter(int index, const float* samples, int n);
    void readAllChannels(omtaudio::ReceiverHandle* rx, const omtaudio::HostTime& t, int n);  // -> scratch_
    void mixAllChannels(bool pairs, int n, float* L, float* R) const;                       // scratch_ -> L, R

    const Variant variant_;

    // Parameter mirrors (normalized). Written by the audio thread (automation)
    // and by setState/notify; read anywhere.
    std::atomic<double> gain_{defaultNorm(kParamGain)};
    std::atomic<double> mute_{0.0};
    std::atomic<double> latency_{defaultNorm(kParamLatency)};
    std::atomic<double> bypass_{0.0};
    std::atomic<double> insertMode_{0.0};
    std::atomic<double> channelCount_{defaultNorm(kParamChannelCount)};
    std::atomic<double> sourceLeft_{defaultNorm(kParamSourceLeft)};
    std::atomic<double> sourceRight_{defaultNorm(kParamSourceRight)};
    std::atomic<double> multiMix_{0.0};
    std::atomic<double> firstChannel_{0.0};
    std::atomic<double>* mirror(Steinberg::Vst::ParamID id);

    // Receiver handle. `current_` is owned by the UI thread; the audio thread
    // only sees the raw pointer in `live_`. A replaced handle is kept in
    // `retired_` until no process() call can still be using it.
    std::mutex configMutex_;  // guards source_, current_, retired_ (never taken on the audio thread)
    std::string source_;
    std::shared_ptr<omtaudio::ReceiverHandle> current_;
    std::vector<std::pair<std::shared_ptr<omtaudio::ReceiverHandle>, uint64_t>> retired_;
    std::atomic<omtaudio::ReceiverHandle*> live_{nullptr};
    std::atomic<bool> inProcess_{false};
    std::atomic<uint64_t> processCount_{0};
    double appliedLatencyMs_ = -1.0;

    // Processing setup (set in setupProcessing, UI thread, while inactive).
    double sampleRate_ = 48000.0;
    int maxBlock_ = 1024;
    std::atomic<int> processMode_{Steinberg::Vst::kRealtime};
    std::atomic<bool> processing_{false};

    // Audio-thread scratch (allocated in setupProcessing).
    std::vector<float> scratch_;      // 32 x chunk: one buffer per source channel
    std::vector<float> mixScratch_;   // 2 x chunk: stereo mix L, R
    int chunk_ = 0;
    float currentGain_ = 1.0f;        // smoothed gain (audio thread)
    std::array<float, kMaxSourceChannels> meterHold_{};
    std::array<std::atomic<float>, kMaxSourceChannels> meters_{};
    std::atomic<int> meterCount_{0};
    std::atomic<int> numOutputChannelsSeen_{0};
};

}  // namespace omtreceive
