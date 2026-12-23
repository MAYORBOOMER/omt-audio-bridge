// SPDX-License-Identifier: MIT
// Identity of an OMT source, carried in the "Version" text of the sender
// information (OMT transmits no other free field).
//
// Why: OMT resolves "HOST (Name)" to a port through discovery and never checks
// who answers. Right after a program is reopened, the OS may still announce the
// old ports, and one of them may now belong to ANOTHER source of the same host.
// A receiver would then stay connected to the wrong source.
//
// Tags written by our senders (both kept, in this order, for compatibility):
//   "<version>; name=<16 hex>; source=<16 hex>"
//   name   = FNV-1a 64 of the source NAME (part inside the parentheses), ASCII
//            letters lower-cased. Only sources of the same host can take over a
//            stale port, and they always have a different name, so the name is
//            enough. It is not affected by how the host part is written
//            (case, alias) on the receiving machine.
//   source = FNV-1a 64 of the full "HOST (Name)" exactly as libomt returns it
//            (first tag, written by builds before 2026-12-23 evening; still
//            checked when "name=" is missing).
#pragma once

#include <string>

#include "backend/backend.h"

namespace omtaudio::detail {

/// Tag text to append to the sender's version string for `fullName`
/// ("HOST (Name)"). Empty if fullName is empty.
std::string sourceIdentityTags(const std::string& fullName);

/// Compares the sender's version text with the address the receiver asked for.
/// Ok: matches, or the sender has no tag (OBS, vMix, other software), or the
/// address cannot be checked (omt://..., not "HOST (Name)").
PeerIdentity checkSourceIdentity(const std::string& senderVersion, const std::string& requestedAddress);

}  // namespace omtaudio::detail
