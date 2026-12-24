// SPDX-License-Identifier: MIT
// OMT routing: following a source that redirects its receivers
// (omt_send_setredirect, used by OMT Matrix Router / OMT Router).
//
// The problem. A receiver of the virtual source "PC (Router 1)" is moved by
// libomt itself to the real source, e.g. "PC (Voz)". From outside that looks
// exactly like a stale port taken over by another source, which must be refused
// (see source_identity.h): in both cases "PC (Voz)" answers at the address of
// "PC (Router 1)". The C API of libomt 1.0.0.19 does not report the redirect.
//
// The way to tell them apart. libomt writes a log line, before it reconnects,
// for every redirect that a receiver follows, with both addresses:
//     <date>,[OMTReceive],First redirect of <asked> to <target>
//     <date>,[OMTReceive],Redirecting <asked> to <target>
// and offers those lines through its public omt_setloggingcallback(). A reused
// port never produces them. So the identity check does not get weaker, it gets
// the right name to compare with: the target of the redirect instead of the
// address asked for. A stale port of the TARGET is still detected.
// If the lines are missing (no log, other wording in a future libomt) nothing is
// accepted that was not accepted before.
//
// Lines come from libomt's logging thread, usually within a millisecond but in
// no fixed order with the reconnection. check() and the receiver allow for both.
//
// Two cases where libomt 1.0.0.19 receives a change of destination and does not
// follow it. lost() reports them: reopen the connection.
//  - The FIRST redirect was an empty one (the router had no destination yet): all
//    later ones are ignored ("Skipping redirect to ... due to existing side channel").
//  - The side connection that watches the router got the redirect before it was
//    marked as such (OMTRedirect sets redirectMetadataOnly after the constructor
//    has started to connect), and followed it as if it were a normal receiver.
//    Seen as a second "First redirect" line. Later changes then move only the side
//    connection ("Redirecting ..." is logged, but the audio stays where it was).
#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "backend/backend.h"

namespace omtaudio::detail {

/// Redirects of one receive connection. Create it BEFORE the connection.
/// Thread-safe. Lines arrive on libomt's logging thread.
class RedirectTracker {
public:
    using Discover = std::function<std::vector<std::string>()>;

    /// `address`: exactly what is given to omt_receive_create.
    static std::shared_ptr<RedirectTracker> create(const std::string& address);

    /// A libomt log line, in the encoding libomt uses for callbacks (see
    /// platform::fromSystemText). Any line may be passed.
    static void onLogLine(const char* line) noexcept;

    /// Increases with every change of target.
    uint32_t changes() const noexcept { return changes_.load(std::memory_order_acquire); }
    /// Where the source sends its receivers now; empty = nowhere.
    std::string target() const;
    /// libomt will ignore a redirect that it received: open the connection again.
    bool lost() const noexcept { return lost_.load(std::memory_order_acquire); }

    /// checkSourceIdentity() against the current target. Pending for a moment
    /// after a change while the previous source still answers.
    /// `discover` (list of sources) is only called to recover a target name that
    /// the log could not carry (Windows: characters outside the ANSI code page).
    PeerIdentity check(const std::string& senderVersion, const Discover& discover);

    /// Tests: replaces the conversion between UTF-8 and the encoding of log lines.
    using Convert = std::string (*)(const std::string&);
    static void setLogEncodingForTests(Convert toLog, Convert fromLog);  // nullptr: the system's

private:
    explicit RedirectTracker(const std::string& address);
    void onMessage(const std::string& message);
    void setTarget(const std::string& logText);

    const std::string address_;       // UTF-8
    const std::string addressInLog_;  // as it appears in log lines
    std::atomic<uint32_t> changes_{0};
    std::atomic<bool> lost_{false};
    mutable std::mutex m_;
    std::string target_, previous_;  // UTF-8
    std::string targetInLog_;
    bool any_ = false;               // some redirect seen
    bool firstWasEmpty_ = false;
    int firsts_ = 0;                 // "First redirect" lines: more than one = broken side connection
    std::chrono::steady_clock::time_point changedAt_{};
};

}  // namespace omtaudio::detail
