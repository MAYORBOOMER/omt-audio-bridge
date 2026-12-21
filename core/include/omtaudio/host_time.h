// SPDX-License-Identifier: MIT
// Helper to build an omtaudio::HostTime from a VST3 ProcessContext without
// making the core depend on the VST3 SDK (template: works with
// Steinberg::Vst::ProcessContext or any struct with the same fields).
#pragma once

#include <cstdint>

#include "omtaudio/types.h"

namespace omtaudio {

/// Usage in IAudioProcessor::process():
///     auto t = omtaudio::hostTimeFromVst3(data.processContext);
///     handle->read(first, n, outs, data.numSamples, sampleRate, t);
///
/// Preference: continuous time (no loop jumps; Steinberg spells the field
/// "continousTimeSamples") when the host flags it valid; otherwise project time
/// while the transport is playing. When stopped without continuous time the
/// result is invalid and the core falls back to processing-order alignment.
template <class ProcessContext>
HostTime hostTimeFromVst3(const ProcessContext* ctx) noexcept {
    if (!ctx) return {};
    constexpr uint32_t kPlaying = 1u << 1;         // ProcessContext::kPlaying
    constexpr uint32_t kContTimeValid = 1u << 17;  // ProcessContext::kContTimeValid
    const uint32_t state = static_cast<uint32_t>(ctx->state);
    if (state & kContTimeValid) return {static_cast<int64_t>(ctx->continousTimeSamples), true};
    if (state & kPlaying) return {static_cast<int64_t>(ctx->projectTimeSamples), true};
    return {};
}

}  // namespace omtaudio
