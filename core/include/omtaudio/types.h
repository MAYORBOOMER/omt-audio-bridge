// SPDX-License-Identifier: MIT
// OMT Audio Bridge - core public types.
#pragma once

#include <cstdint>
#include <string>

namespace omtaudio {

/// Maximum channels per OMT source (OMT protocol limit).
constexpr int kMaxChannels = 32;

/// Largest block size the core processes in one step. Bigger blocks passed to
/// read()/write() are split internally (no allocation).
constexpr int kMaxBlockSize = 8192;

/// Default latency target for receivers (ms of audio buffered before playback).
constexpr double kDefaultTargetLatencyMs = 40.0;
constexpr double kMinTargetLatencyMs = 5.0;
constexpr double kMaxTargetLatencyMs = 500.0;

/// Position of a block on the host's timeline, in samples at the host rate.
/// Pass it to read()/write() so instances are aligned by host time instead of
/// by processing order (needed for hosts that render tracks ahead of time or
/// with different block sizes, e.g. REAPER's anticipative FX processing).
/// Build it from a VST3 ProcessContext with hostTimeFromVst3() (host_time.h).
struct HostTime {
    int64_t samples = 0;  ///< Timeline position of the block's first sample.
    bool valid = false;   ///< false: the host gave no usable time -> processing-order alignment.
};

namespace detail {
/// Per-instance state for host-time alignment (owned by each handle).
struct TimelineTapState {
    uint32_t epoch = 0;
    int64_t expectNext = 0;
    int64_t lastRaw = 0;
    bool hasHist = false;
    bool forceJump = false;
    bool rawValid = false;
};
}  // namespace detail

/// Which OMT implementation the core uses.
enum class BackendKind {
    Auto,    ///< libomt if it can be loaded; otherwise "unavailable" (never silently mock).
    LibOMT,  ///< Real network through libomt (loaded at runtime).
    Mock     ///< In-process fake network with test tone sources. No network, no libomt.
};

struct BackendInfo {
    BackendKind kind = BackendKind::Auto;  ///< Resolved kind (LibOMT or Mock).
    bool available = false;                ///< false when libomt could not be loaded.
    std::string description;               ///< e.g. "libomt (C:\...\libomt.dll)" or "mock".
    std::string error;                     ///< Load error, empty if none.
};

/// Quality of the sample-rate converter used for clock drift and rate conversion.
enum class ResamplerQuality {
    Linear,  ///< Cheapest. For tests or very high channel counts on weak CPUs.
    Medium,  ///< 32-tap windowed sinc.
    High     ///< 64-tap windowed sinc (default).
};

enum class ConnectionState {
    Unavailable,  ///< Backend not available (libomt missing) or the connection could not be created.
    Connecting,   ///< Created, no audio received yet.
    Connected,    ///< Audio arriving.
    NoSignal      ///< Was receiving, nothing in the last second (sender gone / network issue). Retries automatically.
};

/// Snapshot of a receiver. Values are shared by every instance using the same source.
struct ReceiverStatus {
    ConnectionState state = ConnectionState::Unavailable;
    std::string source;              ///< "HOST (Name)"
    int numChannels = 0;             ///< Channels in the last frame received.
    double sourceSampleRate = 0.0;   ///< Sample rate of the OMT stream.
    double hostSampleRate = 0.0;     ///< Sample rate the DAW asked for.
    double targetLatencyMs = 0.0;    ///< Target buffer.
    double bufferedMs = 0.0;         ///< Measured (smoothed) buffered audio. Approx. added latency.
    double driftPpm = 0.0;           ///< Total speed correction applied right now, in ppm (+ = playing faster).
                                     ///< Includes the clock-drift estimate and the buffer-level correction.
    uint64_t framesReceived = 0;     ///< OMT audio frames received.
    uint64_t underruns = 0;          ///< Blocks where the DAW asked for more audio than was buffered.
    uint64_t resyncs = 0;            ///< Hard buffer resets (after underrun/overrun/rate change).
    int64_t bytesReceived = 0;       ///< From libomt statistics (0 in mock).
    int users = 0;                   ///< Plugin instances sharing this connection.
    bool hostTimeAligned = false;    ///< Instances are aligned by host time (else by processing order).
    uint64_t timelineJumps = 0;      ///< Host timeline discontinuities handled (seek, loop, stop/start).
    // Added in round 3 (append-only).
    double effectiveTargetMs = 0.0;  ///< Target really used: max(requested, host block + 15 ms). Show it in the UI.
    double playbackSpeed = 1.0;      ///< Speed factor applied now (1.0003 = 300 ppm faster). = 1 + driftPpm * 1e-6.
    double clockDriftPpm = 0.0;      ///< Estimated clock difference source vs host (slow, integral part).
    uint64_t bufferJumps = 0;        ///< One-shot level corrections (excess discarded or silence inserted),
                                     ///< each with a ~5 ms crossfade and no pitch change.
    // Added in round 4 (append-only).
    uint64_t identityMismatches = 0; ///< Times another source answered at this source's address (stale
                                     ///< announcement); its audio is never played, the search goes on.
    uint64_t reconnects = 0;         ///< Connection reopened after a long time without audio.
    // Added in round 5 (append-only).
    std::string openedAs;            ///< Address really opened: differs from `source` when the source is
                                     ///< announced with another spelling (e.g. "pc (batería)" for "PC (Batería)").
    // Added in 0.1.1 (append-only).
    std::string redirectedTo;        ///< OMT routing: source that `source` sends its receivers to now (OMT Matrix
                                     ///< Router and similar), the one really heard. Empty = no redirect.
};

/// Snapshot of a sender. Values are shared by every instance writing to the same source.
struct SenderStatus {
    bool available = false;          ///< false if the OMT sender could not be created.
    std::string name;                ///< Name given to acquire().
    std::string address;             ///< Full discovery name "HOST (Name)" once known.
    int numChannels = 0;             ///< Channels per OMT frame (max requested by contributors).
    double hostSampleRate = 0.0;
    double outputSampleRate = 0.0;   ///< Rate on the wire (host rate unless overridden).
    int connections = 0;             ///< omt_send_connections (receivers open 1-2 connections each).
    uint64_t framesSent = 0;
    uint64_t overruns = 0;           ///< Audio dropped because the network thread fell behind.
    int contributors = 0;            ///< Plugin instances writing into this source.
    bool hostTimeAligned = false;    ///< Contributions are aligned by host time (else by processing order).
    uint64_t timelineJumps = 0;      ///< Host timeline discontinuities handled.
};

const char* toString(ConnectionState s) noexcept;
const char* toString(BackendKind k) noexcept;

}  // namespace omtaudio
