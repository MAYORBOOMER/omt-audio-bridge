// SPDX-License-Identifier: MIT
// OMT Send - project state (processor getState/setState and controller
// setComponentState). Little-endian, versioned, forward compatible:
//   int32 magic 'OMTS', int32 version, int32 count, count x (uint32 id, double),
//   then 3 strings (int32 length + UTF-8): own name, group name, track name.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/vst/vsttypes.h"

namespace omtsend {

struct SendState {
    std::vector<std::pair<Steinberg::Vst::ParamID, double>> params;
    std::string ownName;    // Independent mode; empty = automatic (track name)
    std::string groupName;  // Shared mode; empty = kDefaultGroupName
    std::string trackName;  // last track name given by the host

    bool write(Steinberg::IBStream* stream) const;
    bool read(Steinberg::IBStream* stream);
};

/// Trims, drops control characters and limits to kMaxNameBytes (whole UTF-8 characters).
std::string cleanName(const std::string& name, int maxBytes);

/// The name as the core announces it: "." becomes "-" (a dot makes libomt
/// 1.0.0.19 lose the source on Windows).
std::string announcedName(std::string name);

/// Name each mode asks for, as announced (another instance may hold it already).
std::string wantedName(bool shared, const std::string& own, const std::string& group, const std::string& track);

}  // namespace omtsend
