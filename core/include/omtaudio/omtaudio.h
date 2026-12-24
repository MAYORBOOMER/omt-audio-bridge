// SPDX-License-Identifier: MIT
// OMT Audio Bridge core: send/receive audio over Open Media Transport.
// Standard C++20 + libomt (loaded at runtime). No JUCE, no VST3 SDK dependency.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "omtaudio/host_time.h"
#include "omtaudio/receiver.h"
#include "omtaudio/sender.h"
#include "omtaudio/types.h"

namespace omtaudio {

/// "0.1.0"
const char* versionString() noexcept;

// ---------------------------------------------------------------- backend ---

/// Selects the backend. Must be called before the first acquire()/listSources();
/// later calls return false and change nothing. When never called (Auto):
/// environment variable OMTAUDIO_BACKEND=mock|libomt, otherwise libomt (or the
/// mock if built with -DOMTAUDIO_DEFAULT_BACKEND_MOCK=ON or without libomt).
bool setBackend(BackendKind kind);

/// Resolves (and loads, the first time) the backend.
BackendInfo backendInfo();

// -------------------------------------------------------------- discovery ---

/// Sources visible on the network, as "HOST (Name)". Non-blocking: returns what
/// discovery (mDNS/DNS-SD, or the OMT discovery server) has found so far; the
/// first call right after start-up may be empty, so call again from a UI timer
/// or a "refresh" button. Call from a non-audio thread. A source of this same
/// program with non-ASCII letters, which Windows also announces in lower case, is
/// listed once, as it was written.
std::vector<std::string> listSources();

/// Splits "HOST (Name)" into host and name. Returns false if not in that form.
bool splitSourceName(const std::string& full, std::string& host, std::string& name);

/// Two source names with the same key are the same source on the network:
/// SenderHandle announces "." as "-", and Windows shows names with non-ASCII
/// letters in lower case to other programs. Compare keys, not raw names, to
/// detect duplicate names among senders ("Mix 2.0" == "mix 2-0", "Batería" ==
/// "BATERÍA"). Fixed Unicode tables, same result on every system.
std::string sourceNameKey(const std::string& name);

// ---------------------------------------------------------------- options ---

/// Resampler quality for receivers/senders created after this call.
void setResamplerQuality(ResamplerQuality q);
ResamplerQuality resamplerQuality();

// ---------------------------------------------------------------- logging ---

/// Receives core log lines (never called from the audio thread). nullptr = off.
void setLogCallback(std::function<void(const std::string&)> cb);

}  // namespace omtaudio
