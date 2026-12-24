// SPDX-License-Identifier: MIT
// Internal abstraction over the OMT implementation (libomt or mock).
// Every method is called from non-audio threads only.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "omtaudio/types.h"

namespace omtaudio::detail {

/// A received audio frame. Pointers stay valid until the next receive call on
/// the same connection.
struct AudioFrameView {
    int channels = 0;
    int samples = 0;            // per channel
    int sampleRate = 0;
    int64_t timestamp = 0;      // 100 ns units
    const float* planes[kMaxChannels] = {};
};

/// Is the other end the source that was asked for?
enum class PeerIdentity {
    Pending,  ///< not known yet (just connected, or the sender does not say)
    Ok,       ///< it is, or it is a sender that cannot be checked (OBS, vMix...)
    Wrong     ///< another source: its port was reused (see LibOmtReceive)
};

class IReceiveConn {
public:
    virtual ~IReceiveConn() = default;
    virtual PeerIdentity identity() { return PeerIdentity::Ok; }
    /// Waits up to timeoutMs. Returns true with an audio frame.
    virtual bool receiveAudio(AudioFrameView& out, int timeoutMs) = 0;
    virtual int64_t bytesReceived() { return 0; }

    // OMT routing (see redirect_tracker.h). identity() already takes it into account.
    /// false: redirects cannot be known on this connection.
    virtual bool reportsRedirects() const { return false; }
    /// Increases every time the source sends its receivers somewhere else.
    virtual uint32_t redirectChanges() const { return 0; }
    /// Source that the receiver was moved to; empty = none.
    virtual std::string redirectedTo() const { return {}; }
    /// A redirect was missed: only a new connection can follow it.
    virtual bool redirectLost() const { return false; }
};

class ISendConn {
public:
    virtual ~ISendConn() = default;
    /// planar[0..channels-1], each `samples` long and contiguous in one block
    /// (planar[c] == base + c*samples). timestamp in 100 ns units.
    virtual bool sendAudio(const float* base, int channels, int samples, int sampleRate,
                           int64_t timestamp) = 0;
    virtual int connections() = 0;
    virtual std::string address() = 0;
};

class IBackend {
public:
    virtual ~IBackend() = default;
    virtual BackendInfo info() const = 0;
    virtual std::vector<std::string> discover() = 0;
    virtual std::unique_ptr<IReceiveConn> openReceiver(const std::string& address) = 0;
    virtual std::unique_ptr<ISendConn> openSender(const std::string& name) = 0;
    /// A new source is announced only after living this long, so names that a
    /// DAW gives for an instant while it loads a project never reach the network.
    virtual int announceDelayMs() const { return 0; }

    /// May a receiver of `address` be opened now? false: not listed, or listed so
    /// recently that opening is not safe yet (see LibOmtBackend::readyToOpen).
    /// Uses the result of the last discover().
    virtual bool readyToOpen(const std::string& /*address*/) { return true; }
    /// false if discover() no longer lists `address` and it needs to be listed.
    virtual bool stillListed(const std::string& /*address*/) { return true; }
};

/// The process-wide backend (created on first use, never destroyed: libomt is
/// a NativeAOT library and must not be unloaded).
IBackend& backend();

std::unique_ptr<IBackend> createMockBackend();
std::unique_ptr<IBackend> createLibOmtBackend();  // returns an "unavailable" backend on failure

void logLine(const std::string& s);

}  // namespace omtaudio::detail
