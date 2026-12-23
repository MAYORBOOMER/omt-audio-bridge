// SPDX-License-Identifier: MIT
#include "backend/source_identity.h"

#include <cstdint>
#include <cstdio>

#include "omtaudio/omtaudio.h"

namespace omtaudio::detail {

namespace {

constexpr char kNameTag[] = "; name=";
constexpr char kSourceTag[] = "; source=";

std::string fnvHex(const std::string& s, bool lower) {
    uint64_t h = 14695981039346656037ull;  // FNV-1a 64
    for (unsigned char c : s) {
        if (lower && c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
        h = (h ^ c) * 1099511628211ull;
    }
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(h));
    return hex;
}

/// Value of "; key=<16 hex>" in text, or empty.
std::string tagValue(const std::string& text, const char* key) {
    const size_t at = text.find(key);
    if (at == std::string::npos) return {};
    const size_t from = at + std::char_traits<char>::length(key);
    if (text.size() < from + 16) return {};
    return text.substr(from, 16);
}

}  // namespace

std::string sourceIdentityTags(const std::string& fullName) {
    if (fullName.empty()) return {};
    std::string host, name;
    std::string out;
    if (splitSourceName(fullName, host, name)) out += kNameTag + fnvHex(name, true);
    out += kSourceTag + fnvHex(fullName, false);
    return out;
}

PeerIdentity checkSourceIdentity(const std::string& senderVersion, const std::string& requestedAddress) {
    std::string host, name;
    if (!splitSourceName(requestedAddress, host, name)) return PeerIdentity::Ok;  // omt://... or unusual: cannot check
    const std::string byName = tagValue(senderVersion, kNameTag);
    if (!byName.empty()) return byName == fnvHex(name, true) ? PeerIdentity::Ok : PeerIdentity::Wrong;
    const std::string byFull = tagValue(senderVersion, kSourceTag);
    if (!byFull.empty())
        return (byFull == fnvHex(requestedAddress, false) || byFull == fnvHex(requestedAddress, true))
                   ? PeerIdentity::Ok
                   : PeerIdentity::Wrong;
    return PeerIdentity::Ok;  // sender without our tag (OBS, vMix, ...)
}

}  // namespace omtaudio::detail
