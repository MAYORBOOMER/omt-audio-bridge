// SPDX-License-Identifier: MIT
// Names and identity of OMT sources.
//
// Why identity: OMT resolves "HOST (Name)" to a port through discovery and
// never checks who answers. Right after a program is reopened, the OS may still
// announce the old ports, and one of them may now belong to ANOTHER source of
// the same host. A receiver would then stay connected to the wrong source.
//
// Why a canonical name: the same source is not written the same everywhere.
//  - Windows announces to other programs every name that has a non-ASCII
//    character in lower case ("BATERÍA Ñ" -> "batería ñ").
//  - Text may arrive precomposed (NFC, "á") or decomposed (NFD, "a" + U+0301).
//  - libomt 1.0.0.19 drops dots when it announces on Windows, so the core never
//    gives it one (announcedName: "." -> "-").
// canonicalSourceName() maps all those spellings to one form using fixed
// Unicode tables (unicode_tables.inc, generated, no OS or locale function): the
// result is identical on every system for the same bytes. Invalid UTF-8 bytes
// are kept as they are.
//
// Tags written by our senders in the sender information "Version" text (OMT
// transmits no other free field), newest first:
//   "<version>; id=<16 hex>; name=<16 hex>; source=<16 hex>"
//   id     = FNV-1a 64 of canonicalSourceName(name)         (round 5, compared first)
//   name   = FNV-1a 64 of the name, lower case, no dots    (rounds 4 and 3 of Chat 4)
//   source = FNV-1a 64 of the full "HOST (Name)" as is     (first version)
// When a virtual source redirects the receiver (OMT routing), the name to compare
// with is the destination's: see redirect_tracker.h.
// Only the source NAME matters: only sources of the same host can take over a
// stale port, and those always have a different name.
#pragma once

#include <string>
#include <vector>

#include "backend/backend.h"

namespace omtaudio::detail {

/// One spelling for every way a source name can arrive (see above).
std::string canonicalSourceName(const std::string& name);

/// "HOST (Name)" -> canonical host + " (" + canonical name + ")"; empty if not that form.
std::string canonicalSourceAddress(const std::string& fullName);

/// Name to give to libomt for a source the user called `name`: dots become "-".
std::string announcedName(const std::string& name);

/// Tag text to append to the sender's version string for `fullName`.
std::string sourceIdentityTags(const std::string& fullName);

/// Compares the sender's version text with the address the receiver asked for.
/// Ok: matches, or the sender has no tag (OBS, vMix, other software), or the
/// address cannot be checked (omt://..., not "HOST (Name)").
PeerIdentity checkSourceIdentity(const std::string& senderVersion, const std::string& requestedAddress);

/// The list to show to the user. In the program that creates "PC (Batería)",
/// libomt lists it twice: as created, and as Windows announces it, "pc (batería)".
/// Only the first is kept. Compares host and name; names that differ in "." and
/// "-", or that only have ASCII letters (Windows keeps their case), are left
/// alone, and so are two spellings that both have capitals: those may be
/// different sources. Never use it on what the receiver or the routing look up.
std::vector<std::string> withoutRepeatedSources(const std::vector<std::string>& discovered);

/// The entry of `discovered` to open for `requested`: `requested` itself if it
/// is listed (or is omt://..., or unusual); otherwise the ONE source with the
/// same canonical address (e.g. a project saved "PC (Batería)" and the source
/// is now announced by another program as "pc (batería)"). A source listed twice
/// (see withoutRepeatedSources) counts as one, and one with the same "." and "-"
/// goes first. With none or several, `requested` unchanged.
std::string resolveSourceAddress(const std::string& requested, const std::vector<std::string>& discovered);

const char* unicodeTablesVersion();

}  // namespace omtaudio::detail
