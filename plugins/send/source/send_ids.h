// SPDX-License-Identifier: MIT
// OMT Send - class IDs, parameter IDs, message IDs and value mappings.
// The FUIDs below are permanent: never change them once a version is published
// (DAW projects store them).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/vst/vsttypes.h"

namespace omtsend {

static const Steinberg::FUID kProcessorUID(0x74872A9F, 0x00864E20, 0x9B1CF9AF, 0x9EA7CB6E);
static const Steinberg::FUID kControllerUID(0x9C479C8D, 0x922E4578, 0x9B3F0257, 0xF7B3A060);

constexpr const char* kName = "OMT Send";
constexpr const char* kCategory = "Fx|Network";

/// Independent: this instance is a whole OMT source (track or master mix).
/// Shared: this instance contributes a channel range to a multichannel source
/// that other OMT Send instances with the same name also write to.
enum class Mode : int { Independent = 0, Shared = 1 };

// --------------------------------------------------------------- parameters --
enum ParamIds : Steinberg::Vst::ParamID {
    kParamGain = 0,          // level of the sent audio (never the track), dB, automatable
    kParamMute = 1,          // sends silence, automatable
    kParamBypass = 3,        // host bypass: sends silence, the track passes as always
    kParamMode = 10,         // Mode
    kParamCount = 11,        // 0 = all track channels, 1 = mono (L+R mix), 2..32
    kParamFirstChannel = 12, // Shared: first channel in the source (1..32)
    kParamBusLayout = 20     // width of the track connection (see kBusLayouts)
};

constexpr int kMaxCh = 32;
constexpr double kGainMinDb = -60.0;
constexpr double kGainMaxDb = 12.0;
constexpr int kCountEntries = kMaxCh + 1;

inline double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }
inline double gainDbFromNorm(double n) { return kGainMinDb + clamp01(n) * (kGainMaxDb - kGainMinDb); }
inline double gainNormFromDb(double db) { return clamp01((db - kGainMinDb) / (kGainMaxDb - kGainMinDb)); }
/// Linear gain; the bottom of the range is silence and 0 dB is exactly 1.
inline float gainLinearFromNorm(double n) {
    const double db = gainDbFromNorm(n);
    if (db <= kGainMinDb + 1e-9) return 0.0f;
    if (std::abs(db) < 1e-6) return 1.0f;
    return static_cast<float>(std::pow(10.0, db / 20.0));
}
inline int listIndexFromNorm(double n, int count) {
    if (count <= 1) return 0;
    return std::clamp(static_cast<int>(std::lround(clamp01(n) * (count - 1))), 0, count - 1);
}
inline double listNormFromIndex(int index, int count) {
    if (count <= 1) return 0.0;
    return clamp01(static_cast<double>(index) / (count - 1));
}

/// Input/output buses. Entry 0 accepts whatever width the DAW proposes. The
/// others impose a width, for DAWs that do not propose the track's one. The
/// last one is for hosts that limit a VST3 bus to 24 channels.
struct BusLayout {
    const char* name;
    int buses;
    int width;  // 0 = set by the DAW
};
constexpr BusLayout kBusLayouts[] = {
    {"Set by DAW", 1, 0}, {"1 (mono)", 1, 1}, {"2 (stereo)", 1, 2}, {"4", 1, 4},   {"6", 1, 6},   {"8", 1, 8},
    {"12", 1, 12},        {"16", 1, 16},      {"24", 1, 24},        {"32", 1, 32}, {"32 (2 x 16)", 2, 16},
};
constexpr int kNumBusLayouts = static_cast<int>(sizeof(kBusLayouts) / sizeof(kBusLayouts[0]));

inline double defaultNorm(Steinberg::Vst::ParamID id) { return id == kParamGain ? gainNormFromDb(0.0) : 0.0; }

/// Channels sent, given the parameter index, the track width and the first channel.
inline int sentChannels(int countIndex, int trackChannels, int first) {
    const int wanted = countIndex == 0 ? trackChannels : countIndex;
    return std::clamp(wanted, 1, kMaxCh - first);
}

constexpr const char* kDefaultOwnName = "DAW Audio";     // no track name from the host
constexpr const char* kDefaultGroupName = "Multitrack";
/// Longest source name in bytes: "HOST (Name)" must fit a 63-byte DNS-SD label
/// with a 15-character Windows host name.
constexpr int kMaxNameBytes = 45;

/// Owner of each channel of the source, for the channel map (same values as
/// omtui::ChannelUse, checked in send_controller.cpp).
enum ChannelUse : unsigned char { kChFree = 0, kChMine = 1, kChOther = 2, kChOverlap = 3 };

// ----------------------------------------------------------------- messages --
// Controller <-> processor (IConnectionPoint), all on the UI thread.
constexpr const char* kMsgConfig = "OMTS_Config";  // ctrl->proc "mode","count","first","layout" (normalized)
constexpr const char* kMsgNames = "OMTS_Names";    // ctrl->proc "own","group" (strings)
constexpr const char* kMsgTrack = "OMTS_Track";    // ctrl->proc "track" (name given by the host)
constexpr const char* kMsgPoll = "OMTS_Poll";      // ctrl->proc asks for kMsgStatus
constexpr const char* kMsgStatus = "OMTS_Status";  // proc->ctrl status + meters + channel map

}  // namespace omtsend
