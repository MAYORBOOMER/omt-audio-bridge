// SPDX-License-Identifier: MIT
// OMT Receive - project state (shared by processor getState/setState and
// controller setComponentState). Little-endian, versioned, forward compatible:
//   int32 magic 'OMTR', int32 version, int32 variant, int32 count,
//   count x (uint32 paramId, double normalized), int32 len, len bytes UTF-8 source.
// Unknown parameter IDs are ignored on load, missing ones keep their defaults.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/vst/vsttypes.h"
#include "receive_ids.h"

namespace omtreceive {

struct ReceiveState {
    Variant variant = Variant::Insert;
    std::vector<std::pair<Steinberg::Vst::ParamID, double>> params;
    std::string source;  // "HOST (Name)" or "omt://host:port"; empty = none

    bool write(Steinberg::IBStream* stream) const;
    bool read(Steinberg::IBStream* stream);
};

/// Parameters each variant uses (in registration order).
std::vector<Steinberg::Vst::ParamID> paramsFor(Variant v);

}  // namespace omtreceive
