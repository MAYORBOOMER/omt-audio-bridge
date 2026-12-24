// SPDX-License-Identifier: MIT
// Controls for the mock backend (setBackend(BackendKind::Mock) or OMTAUDIO_BACKEND=mock).
//
// The mock is an in-process fake network:
//  - Built-in test sources (always listed):
//      "MOCK (Tone 2ch 48k)", "MOCK (Tone 8ch 48k)", "MOCK (Tone 32ch 48k)",
//      "MOCK (Tone 2ch 44.1k)", "MOCK (Tone 2ch 96k)"
//    Channel c carries a sine at 220 * (c + 1) Hz, amplitude 0.25, plus a
//    1-sample click of 0.9 on every channel at the start of each second
//    (sync marker for latency/alignment checks).
//  - SenderHandle instances appear as "MOCK (<name>)" and can be received by
//    ReceiverHandle instances in the same process (same plugin binary).
// Nothing here is needed with the real libomt backend.
#pragma once

#include <string>
#include <vector>

namespace omtaudio::mock {

/// Makes the test sources' clock run fast (+) or slow (-) by this many ppm,
/// to exercise drift compensation. Default 0.
void setClockSkewPpm(double ppm);

/// Samples per frame produced by test sources (default 1024).
void setTestFrameSize(int samples);

/// The next `times` connections to a SenderHandle source reach the source `to`
/// instead ("MOCK (<name>)"), as happens with a stale OMT announcement. With an
/// empty `to` they reach nobody and stay silent.
void misrouteReceivers(const std::string& to, int times);

/// OMT routing: makes `from` ("MOCK (<name>)", no SenderHandle needed) a virtual
/// source that sends its receivers to `to`: a SenderHandle source, a test source
/// (which has no identity tag, like OBS or vMix) or another virtual source. An
/// empty `to` = no destination. Call it again to change it live; receivers follow
/// like libomt 1.0.0.19 does, including its error when the first destination seen
/// is empty. A pending misrouteReceivers() applies to the connection to `to`.
void setRedirect(const std::string& from, const std::string& to);
void clearRedirects();
/// The next `times` receivers of a virtual source follow the first destination but
/// not the changes, although libomt says so (its error of the side connection,
/// see redirect_tracker.h).
void failToFollowRedirects(int times);
/// When the core learns about a redirect, relative to the move itself: > 0 after
/// it, < 0 before it (ms). Default 0.
void setRedirectNewsDelayMs(int ms);

/// What mock receivers report about the sender's identity (sender information):
/// Normal = known and right; Missing = never received (like some third-party
/// senders); Flicker = unknown for 0.25 s every 0.5 s while audio keeps flowing.
enum class PeerInfo { Normal, Missing, Flicker };
void setPeerInfo(PeerInfo mode);

/// Names of the built-in test sources.
std::vector<std::string> testSources();

}  // namespace omtaudio::mock
