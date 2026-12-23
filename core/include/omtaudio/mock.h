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

/// What mock receivers report about the sender's identity (sender information):
/// Normal = known and right; Missing = never received (like some third-party
/// senders); Flicker = unknown for 0.25 s every 0.5 s while audio keeps flowing.
enum class PeerInfo { Normal, Missing, Flicker };
void setPeerInfo(PeerInfo mode);

/// Names of the built-in test sources.
std::vector<std::string> testSources();

}  // namespace omtaudio::mock
