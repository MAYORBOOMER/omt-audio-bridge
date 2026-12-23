// SPDX-License-Identifier: MIT
#pragma once

#include <memory>
#include <string>

#include "omtaudio/types.h"

namespace omtaudio {

namespace detail { class ReceiverEngine; }

/// One per plugin instance. Every ReceiverHandle for the same source shares a
/// single OMT connection, network thread and buffer (ReceiverEngine, ref-counted).
///
/// Threading:
///  - acquire(), prepare(), setTargetLatencyMs(), status(), destructor: any non-audio thread.
///  - read(), numChannels(), sourceSampleRate(): audio thread. Never blocks, never allocates.
///  - One ReceiverHandle must be read from one thread at a time (normal for a plugin instance).
///
/// Alignment: all instances reading the same source in the same DAW processing
/// cycle get the same sample range, so tracks fed from one source stay
/// phase-aligned (assumes all instances use the same block size per cycle,
/// which is how DAWs call plugins).
class ReceiverHandle {
public:
    /// Connects (or joins an existing connection) to `source` ("HOST (Name)" as
    /// returned by listSources(), or "omt://host:port"). Never returns nullptr;
    /// if the backend is unavailable, read() outputs silence and status() says why.
    static std::shared_ptr<ReceiverHandle> acquire(const std::string& source);

    ~ReceiverHandle();
    ReceiverHandle(const ReceiverHandle&) = delete;
    ReceiverHandle& operator=(const ReceiverHandle&) = delete;

    const std::string& source() const noexcept;

    /// Optional but recommended (call from setupProcessing / setActive): lets the
    /// network thread start converting to the host rate before the first read().
    void prepare(double hostSampleRate, int maxBlockSize);

    /// Requested buffer target. The shared connection uses the largest value
    /// requested by its instances, but never less than the host block + 15 ms
    /// (see ReceiverStatus::effectiveTargetMs). Clamped to [kMinTargetLatencyMs,
    /// kMaxTargetLatencyMs]. Applied live: changes are grouped until the value
    /// stays still for 200 ms, then the buffer jumps once with a ~5 ms crossfade
    /// (raising inserts silence, lowering discards audio).
    void setTargetLatencyMs(double ms);
    double targetLatencyMs() const noexcept;

    /// Channels in the stream right now (0 until the first frame). Audio-thread safe.
    int numChannels() const noexcept;
    /// Sample rate of the stream (0 until the first frame). Audio-thread safe.
    double sourceSampleRate() const noexcept;

    /// Copies `numChannels` channels starting at `firstChannel` (0-based) into
    /// dst[0..numChannels-1], already converted to hostSampleRate. Channels not
    /// present in the stream, missing data (underrun) and an unconnected source
    /// produce silence. dst pointers may be null (that channel is skipped but
    /// the timeline still advances). Real-time safe.
    void read(int firstChannel, int numChannels, float* const* dst, int numSamples,
              double hostSampleRate) noexcept;

    /// Same, aligned by host time: every instance that reads timeline position
    /// T gets the same stream sample, even if tracks are rendered ahead of time,
    /// in any order, on any thread, or with different block sizes (REAPER
    /// anticipative FX). Seek, loop and stop/start are handled (the stream
    /// continues without repeating audio). With time.valid == false (or a time
    /// that does not advance, e.g. transport stopped) it behaves like the
    /// overload above. Instances of one source should all use this overload.
    void read(int firstChannel, int numChannels, float* const* dst, int numSamples,
              double hostSampleRate, const HostTime& time) noexcept;

    ReceiverStatus status() const;

private:
    explicit ReceiverHandle(std::shared_ptr<detail::ReceiverEngine> engine);
    std::shared_ptr<detail::ReceiverEngine> engine_;
    int tapId_ = 0;
    double requestedLatencyMs_ = kDefaultTargetLatencyMs;
    uint32_t myGen_ = 0xFFFFFFFFu;  // cycle tracking (audio thread only)
    detail::TimelineTapState tl_;   // host-time tracking (audio thread only)
};

}  // namespace omtaudio
