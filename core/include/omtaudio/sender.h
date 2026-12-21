// SPDX-License-Identifier: MIT
#pragma once

#include <memory>
#include <string>

#include "omtaudio/types.h"

namespace omtaudio {

namespace detail { class SenderEngine; }

/// One per plugin instance. Every SenderHandle created with the same
/// `sourceName` writes into the same OMT source (SenderEngine, ref-counted), so
/// several tracks can each contribute a channel range of one multichannel
/// source (e.g. "Multitrack": track 1 -> ch 0-1, track 2 -> ch 2-3).
///
/// Threading:
///  - acquire(), prepare(), setOutputSampleRate(), status(), destructor: non-audio thread.
///  - write(): audio thread. Never blocks, never allocates.
///
/// Channels that no instance wrote in a processing cycle are sent as silence
/// (and OMT does not transmit silent channels, so they cost no bandwidth).
/// Two instances writing the same channel: last writer wins (no mixing).
class SenderHandle {
public:
    /// `sourceName` is the OMT name without host (the network sees "HOST (sourceName)").
    /// `totalChannels` (1..32): channels this instance needs in the source. The
    /// source carries the maximum requested by its live instances. Never returns nullptr.
    static std::shared_ptr<SenderHandle> acquire(const std::string& sourceName, int totalChannels);

    ~SenderHandle();
    SenderHandle(const SenderHandle&) = delete;
    SenderHandle& operator=(const SenderHandle&) = delete;

    const std::string& sourceName() const noexcept;

    /// Call from setupProcessing/setActive. Allocates buffers for this rate.
    void prepare(double hostSampleRate, int maxBlockSize);

    /// Change this instance's channel request (non-audio thread).
    void setTotalChannels(int totalChannels);

    /// Rate on the wire. 0 = same as host (default, no conversion).
    /// Shared by all instances of the source: last call wins.
    void setOutputSampleRate(double rate);

    /// Writes src[0..numChannels-1] into channels firstChannel.. of the source.
    /// Null src pointers write silence. Audio passes through untouched (the
    /// caller's buffers are only read). Real-time safe.
    void write(int firstChannel, int numChannels, const float* const* src, int numSamples,
               double hostSampleRate) noexcept;

    SenderStatus status() const;

private:
    SenderHandle(std::shared_ptr<detail::SenderEngine> engine, int tapId);
    std::shared_ptr<detail::SenderEngine> engine_;
    int tapId_ = 0;
    uint32_t myGen_ = 0xFFFFFFFFu;  // cycle tracking (audio thread only)
};

}  // namespace omtaudio
