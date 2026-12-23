// SPDX-License-Identifier: MIT
// OMT Receive - class IDs, parameter IDs, message IDs and value mappings.
// The FUIDs below are permanent: never change them once a version is published
// (DAW projects store them).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/vst/vsttypes.h"

namespace omtreceive {

// ------------------------------------------------------------------ classes --
/// Two variants of OMT Receive share processor, controller and editor code:
///  - Insert: audio effect for one track (mode B). Replaces or mixes the track
///    audio with 1-2 channels of an OMT source.
///  - Multi:  instrument with up to 32 output channels on mono/stereo buses
///    (mode A), so the DAW can route every channel to its own track.
enum class Variant : int32_t { Insert = 0, Multi = 1 };

static const Steinberg::FUID kInsertProcessorUID(0xC871B7DD, 0xEB8F4B37, 0x9B24DCBD, 0xEC81D5AE);
static const Steinberg::FUID kInsertControllerUID(0xD37F729A, 0x441849F9, 0x96F040AC, 0x4C4EEC88);
static const Steinberg::FUID kMultiProcessorUID(0x992D7A17, 0xE4944D63, 0xB895F622, 0xA0FF74C6);
static const Steinberg::FUID kMultiControllerUID(0xC60C4611, 0x28B44DDE, 0xABAD6781, 0x5C51F02E);

constexpr const char* kInsertName = "OMT Receive";
constexpr const char* kMultiName = "OMT Receive Multi";
constexpr const char* kInsertCategory = "Fx|Network";
constexpr const char* kMultiCategory = "Instrument|Network";

// --------------------------------------------------------------- parameters --
enum ParamIds : Steinberg::Vst::ParamID {
    // common
    kParamGain = 0,         // dB, -60 (= -inf) .. +12, automatable
    kParamMute = 1,         // toggle, automatable
    kParamLatency = 2,      // target buffer in ms, 5..500 (not automatable)
    kParamBypass = 3,       // Insert only: host bypass (track audio passes unchanged)
    // Insert variant (mode B)
    kParamInsertMode = 10,  // 0 = replace track audio, 1 = mix with track audio
    kParamChannelCount = 11,// 0 = 1 channel (mono source), 1 = 2 channels
    kParamSourceLeft = 12,  // source channel 1..32 -> output L (or mono)
    kParamSourceRight = 13, // source channel 1..32 -> output R
    // Multi variant (mode A)
    kParamLayout = 20,      // output bus layout (see kLayouts)
    kParamFirstChannel = 21 // first source channel 1..32 mapped to bus 1
};

constexpr double kGainMinDb = -60.0;
constexpr double kGainMaxDb = 12.0;
constexpr double kLatencyMinMs = 5.0;
constexpr double kLatencyMaxMs = 500.0;
constexpr double kLatencyDefaultMs = 40.0;
constexpr int kMaxSourceChannels = 32;

inline double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }

inline double gainDbFromNorm(double n) { return kGainMinDb + clamp01(n) * (kGainMaxDb - kGainMinDb); }
inline double gainNormFromDb(double db) { return clamp01((db - kGainMinDb) / (kGainMaxDb - kGainMinDb)); }
/// Linear gain; the bottom of the range is silence.
inline float gainLinearFromNorm(double n) {
    const double db = gainDbFromNorm(n);
    return db <= kGainMinDb + 1e-9 ? 0.0f : static_cast<float>(std::pow(10.0, db / 20.0));
}

inline double latencyMsFromNorm(double n) { return kLatencyMinMs + clamp01(n) * (kLatencyMaxMs - kLatencyMinMs); }
inline double latencyNormFromMs(double ms) { return clamp01((ms - kLatencyMinMs) / (kLatencyMaxMs - kLatencyMinMs)); }

/// Index of a list parameter with `count` entries.
inline int listIndexFromNorm(double n, int count) {
    if (count <= 1) return 0;
    return std::clamp(static_cast<int>(std::lround(clamp01(n) * (count - 1))), 0, count - 1);
}
inline double listNormFromIndex(int index, int count) {
    if (count <= 1) return 0.0;
    return clamp01(static_cast<double>(index) / (count - 1));
}

// ------------------------------------------------------------------ layouts --
/// Output bus layouts of the Multi variant. Bus b (0-based) carries source
/// channels firstChannel + b*width ... (+width-1). Index 0 is the default.
struct Layout {
    const char* name;
    int buses;
    int width;  // 1 = mono, 2 = stereo
};
constexpr Layout kLayouts[] = {
    {"16 x Stereo (32 ch)", 16, 2},
    {"32 x Mono (32 ch)", 32, 1},
    {"8 x Stereo (16 ch)", 8, 2},
    {"16 x Mono (16 ch)", 16, 1},
    {"4 x Stereo (8 ch)", 4, 2},
    {"8 x Mono (8 ch)", 8, 1},
    {"1 x Stereo (2 ch)", 1, 2},
};
constexpr int kNumLayouts = static_cast<int>(sizeof(kLayouts) / sizeof(kLayouts[0]));

inline double defaultNorm(Steinberg::Vst::ParamID id) {
    switch (id) {
        case kParamGain: return gainNormFromDb(0.0);
        case kParamLatency: return latencyNormFromMs(kLatencyDefaultMs);
        case kParamChannelCount: return 1.0;  // 2 channels
        case kParamSourceLeft: return listNormFromIndex(0, kMaxSourceChannels);
        case kParamSourceRight: return listNormFromIndex(1, kMaxSourceChannels);
        default: return 0.0;
    }
}

// ----------------------------------------------------------------- messages --
// Controller <-> processor (IConnectionPoint). All on the UI thread.
constexpr const char* kMsgSetSource = "OMTR_SetSource";  // ctrl->proc  attr "source" (string)
constexpr const char* kMsgConfig = "OMTR_Config";        // ctrl->proc  attrs "latency", "layout", "first" (float, normalized)
constexpr const char* kMsgPoll = "OMTR_Poll";            // ctrl->proc  asks for kMsgStatus
constexpr const char* kMsgStatus = "OMTR_Status";        // proc->ctrl  status + meters (see ReceiveStatusMsg)
constexpr const char* kMsgSource = "OMTR_Source";        // proc->ctrl  attr "source" (after setState)

}  // namespace omtreceive
