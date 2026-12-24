// SPDX-License-Identifier: MIT
#include "send_state.h"

#include "base/source/fstreamer.h"
#include "send_ids.h"

namespace omtsend {

using namespace Steinberg;

namespace {
constexpr int32 kMagic = 0x53544D4F;  // "OMTS" little-endian
constexpr int32 kVersion = 1;
constexpr int32 kMaxStringBytes = 4096;

bool writeString(IBStreamer& s, const std::string& str) {
    const auto n = static_cast<int32>(str.size());
    return s.writeInt32(n) && (n == 0 || s.writeRaw(str.data(), n) == n);
}
bool readString(IBStreamer& s, std::string& out) {
    int32 n = 0;
    out.clear();
    if (!s.readInt32(n) || n < 0 || n > kMaxStringBytes) return false;
    if (n == 0) return true;
    out.resize(static_cast<size_t>(n));
    if (s.readRaw(out.data(), n) == n) return true;
    out.clear();
    return false;
}
}  // namespace

bool SendState::write(IBStream* stream) const {
    if (!stream) return false;
    IBStreamer s(stream, kLittleEndian);
    bool ok = s.writeInt32(kMagic) && s.writeInt32(kVersion) && s.writeInt32(static_cast<int32>(params.size()));
    for (const auto& [id, value] : params) ok = ok && s.writeInt32u(id) && s.writeDouble(value);
    return ok && writeString(s, ownName) && writeString(s, groupName) && writeString(s, trackName);
}

bool SendState::read(IBStream* stream) {
    if (!stream) return false;
    IBStreamer s(stream, kLittleEndian);
    int32 magic = 0, version = 0, count = 0;
    if (!s.readInt32(magic) || magic != kMagic) return false;
    if (!s.readInt32(version) || version < 1) return false;
    if (!s.readInt32(count) || count < 0 || count > 1024) return false;
    params.clear();
    for (int32 i = 0; i < count; ++i) {
        uint32 id = 0;
        double value = 0;
        if (!s.readInt32u(id) || !s.readDouble(value)) return false;
        params.emplace_back(id, clamp01(value));
    }
    // Parameters stay valid even if the strings are missing.
    (void)(readString(s, ownName) && readString(s, groupName) && readString(s, trackName));
    return true;
}

std::string cleanName(const std::string& name, int maxBytes) {
    std::string out;
    for (char c : name)
        if (static_cast<unsigned char>(c) >= 0x20 && c != 0x7F) out += c;
    if (static_cast<int>(out.size()) > maxBytes) {
        size_t n = static_cast<size_t>(maxBytes);
        while (n > 0 && (static_cast<unsigned char>(out[n]) & 0xC0) == 0x80) --n;  // not inside a character
        out.resize(n);
    }
    const size_t a = out.find_first_not_of(' ');
    if (a == std::string::npos) return {};
    return out.substr(a, out.find_last_not_of(' ') - a + 1);
}

std::string announcedName(std::string name) {
    for (char& c : name)
        if (c == '.') c = '-';
    return name;
}

std::string wantedName(bool shared, const std::string& own, const std::string& group, const std::string& track) {
    std::string n = cleanName(shared ? group : own, kMaxNameBytes);
    if (shared) return n.empty() ? kDefaultGroupName : announcedName(n);
    if (n.empty()) n = cleanName(track, kMaxNameBytes);
    return n.empty() ? kDefaultOwnName : announcedName(n);
}

}  // namespace omtsend
