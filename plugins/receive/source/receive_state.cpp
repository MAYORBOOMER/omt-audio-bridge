// SPDX-License-Identifier: MIT
#include "receive_state.h"

#include "base/source/fstreamer.h"

namespace omtreceive {

using namespace Steinberg;

namespace {
constexpr int32 kMagic = 0x524D544F;  // "OMTR" little-endian
// Version 2 (2026-12-23): "Channels" has 4 entries instead of 2 (stereo mix
// added), Multi has no "Output layout" (ID 20) and gains "Stereo mix" (ID 22).
constexpr int32 kVersion = 2;
constexpr int32 kMaxSourceBytes = 4096;
}  // namespace

std::vector<Vst::ParamID> paramsFor(Variant v) {
    if (v == Variant::Insert)
        return {kParamGain, kParamMute, kParamLatency, kParamBypass, kParamInsertMode, kParamChannelCount,
                kParamSourceLeft, kParamSourceRight};
    return {kParamGain, kParamMute, kParamLatency, kParamFirstChannel, kParamMultiMix};
}

bool ReceiveState::write(IBStream* stream) const {
    if (!stream) return false;
    IBStreamer s(stream, kLittleEndian);
    bool ok = s.writeInt32(kMagic) && s.writeInt32(kVersion) &&
              s.writeInt32(static_cast<int32>(variant)) &&
              s.writeInt32(static_cast<int32>(params.size()));
    for (const auto& [id, value] : params) ok = ok && s.writeInt32u(id) && s.writeDouble(value);
    ok = ok && s.writeInt32(static_cast<int32>(source.size()));
    if (ok && !source.empty())
        ok = s.writeRaw(source.data(), static_cast<int32>(source.size())) == static_cast<int32>(source.size());
    return ok;
}

bool ReceiveState::read(IBStream* stream) {
    if (!stream) return false;
    IBStreamer s(stream, kLittleEndian);
    int32 magic = 0, version = 0, var = 0, count = 0;
    if (!s.readInt32(magic) || magic != kMagic) return false;
    if (!s.readInt32(version) || version < 1) return false;
    if (!s.readInt32(var) || !s.readInt32(count) || count < 0 || count > 1024) return false;
    variant = var == 1 ? Variant::Multi : Variant::Insert;
    params.clear();
    for (int32 i = 0; i < count; ++i) {
        uint32 id = 0;
        double value = 0;
        if (!s.readInt32u(id) || !s.readDouble(value)) return false;
        value = clamp01(value);
        // List parameters store normalized values, so a list that grew must be
        // re-mapped by index: version 1 "Channels" had 2 entries.
        if (version < 2 && id == kParamChannelCount)
            value = listNormFromIndex(listIndexFromNorm(value, kChannelModesV1), kNumChannelModes);
        // Removed parameters stay reserved and are dropped here.
        if (id == kParamLayoutReserved) continue;
        params.emplace_back(id, value);
    }
    int32 len = 0;
    source.clear();
    if (!s.readInt32(len) || len < 0 || len > kMaxSourceBytes) return true;  // params are still valid
    if (len > 0) {
        source.resize(static_cast<size_t>(len));
        if (s.readRaw(source.data(), len) != len) source.clear();
    }
    return true;
}

}  // namespace omtreceive
