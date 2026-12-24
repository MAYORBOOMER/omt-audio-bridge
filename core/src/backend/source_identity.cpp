// SPDX-License-Identifier: MIT
#include "backend/source_identity.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>

#include "omtaudio/omtaudio.h"

namespace omtaudio::detail {

namespace {

#include "backend/unicode_tables.inc"

constexpr char kIdTag[] = "; id=";
constexpr char kNameTag[] = "; name=";
constexpr char kSourceTag[] = "; source=";

// Invalid UTF-8 bytes travel as U+DC80..U+DCFF (never produced by valid UTF-8,
// since surrogates are rejected) and are written back unchanged.
constexpr uint32_t kRawByte = 0xDC00;

std::vector<uint32_t> decodeUtf8(const std::string& s) {
    std::vector<uint32_t> out;
    out.reserve(s.size());
    const auto byte = [&s](size_t i) { return static_cast<uint32_t>(static_cast<unsigned char>(s[i])); };
    const auto cont = [&](size_t i) { return i < s.size() && (byte(i) & 0xC0) == 0x80; };
    for (size_t i = 0; i < s.size();) {
        const uint32_t b = byte(i);
        uint32_t cp = 0;
        size_t len = 0;
        if (b < 0x80) { cp = b; len = 1; }
        else if (b >= 0xC2 && b <= 0xDF && cont(i + 1)) { cp = ((b & 0x1F) << 6) | (byte(i + 1) & 0x3F); len = 2; }
        else if ((b & 0xF0) == 0xE0 && cont(i + 1) && cont(i + 2)) {
            cp = ((b & 0x0F) << 12) | ((byte(i + 1) & 0x3F) << 6) | (byte(i + 2) & 0x3F);
            len = (cp >= 0x800 && (cp < 0xD800 || cp > 0xDFFF)) ? 3 : 0;  // no overlongs, no surrogates
        } else if (b >= 0xF0 && b <= 0xF4 && cont(i + 1) && cont(i + 2) && cont(i + 3)) {
            cp = ((b & 0x07) << 18) | ((byte(i + 1) & 0x3F) << 12) | ((byte(i + 2) & 0x3F) << 6) | (byte(i + 3) & 0x3F);
            len = (cp >= 0x10000 && cp <= 0x10FFFF) ? 4 : 0;
        }
        if (len == 0) {
            out.push_back(kRawByte | b);
            ++i;
        } else {
            out.push_back(cp);
            i += len;
        }
    }
    return out;
}

void appendUtf8(std::string& out, uint32_t c) {
    if (c >= (kRawByte | 0x80) && c <= (kRawByte | 0xFF)) { out += static_cast<char>(c & 0xFF); return; }
    if (c < 0x80) { out += static_cast<char>(c); return; }
    if (c < 0x800) {
        out += static_cast<char>(0xC0 | (c >> 6));
    } else if (c < 0x10000) {
        out += static_cast<char>(0xE0 | (c >> 12));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (c >> 18));
        out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
    }
    out += static_cast<char>(0x80 | (c & 0x3F));
}

template <size_t N, size_t W>
const uint32_t* findRow(const uint32_t (&table)[N][W], uint32_t c) {
    const auto it = std::lower_bound(std::begin(table), std::end(table), c,
                                     [](const uint32_t (&row)[W], uint32_t v) { return row[0] < v; });
    return (it != std::end(table) && (*it)[0] == c) ? *it : nullptr;
}

uint32_t lowerOf(uint32_t c) {
    const uint32_t* r = findRow(kLower, c);
    return r ? r[1] : c;
}
uint32_t cccOf(uint32_t c) {
    const uint32_t* r = findRow(kCcc, c);
    return r ? r[1] : 0;
}
void decompose(uint32_t c, std::vector<uint32_t>& out) {
    constexpr uint32_t SBase = 0xAC00, LBase = 0x1100, VBase = 0x1161, TBase = 0x11A7;
    constexpr uint32_t TCount = 28, NCount = 21 * 28, SCount = 19 * 21 * 28;
    if (c >= SBase && c < SBase + SCount) {  // Hangul syllable
        const uint32_t s = c - SBase;
        out.push_back(LBase + s / NCount);
        out.push_back(VBase + (s % NCount) / TCount);
        if (s % TCount) out.push_back(TBase + s % TCount);
        return;
    }
    if (const uint32_t* r = findRow(kDecomp, c)) {
        for (uint32_t k = 0; k < r[2]; ++k) out.push_back(kDecompFlat[r[1] + k]);
        return;
    }
    out.push_back(c);
}

std::string fnvHex(const std::string& s, bool asciiLower) {
    uint64_t h = 14695981039346656037ull;  // FNV-1a 64
    for (unsigned char c : s) {
        if (asciiLower && c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
        h = (h ^ c) * 1099511628211ull;
    }
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(h));
    return hex;
}

/// The "name=" form of Chat 4 round 3 (lower case for Latin-1, Latin
/// Extended-A, Greek, Cyrillic and Latin Extended Additional; no dots). Kept
/// unchanged, only to write "name=" for receivers of that build and to accept
/// it from their senders.
std::string legacyName(const std::string& s) {
    auto lowerCase = [](char32_t c) -> char32_t {
        const auto in = [c](char32_t a, char32_t b) { return c >= a && c <= b; };
        if (in('A', 'Z')) return c + 0x20;
        if (in(0xC0, 0xDE) && c != 0xD7) return c + 0x20;
        if (in(0x100, 0x12F) || in(0x132, 0x137) || in(0x14A, 0x177)) return c | 1;
        if (in(0x139, 0x148) || in(0x179, 0x17E)) return c + (c & 1);
        if (c == 0x178) return 0xFF;
        if (in(0x391, 0x3AB)) return c + 0x20;
        if (c == 0x386) return 0x3AC;
        if (in(0x388, 0x38A)) return c + 0x25;
        if (c == 0x38C) return 0x3CC;
        if (in(0x38E, 0x38F)) return c + 0x3F;
        if (in(0x400, 0x40F)) return c + 0x50;
        if (in(0x410, 0x42F)) return c + 0x20;
        if (in(0x460, 0x481) || in(0x48A, 0x4BF) || in(0x4D0, 0x52F)) return c | 1;
        if (in(0x4C1, 0x4CE)) return c + (c & 1);
        if (in(0x1E00, 0x1E95) || in(0x1EA0, 0x1EFF)) return c | 1;
        return c;
    };
    std::string out;
    const auto cont = [&s](size_t i) { return i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80; };
    const auto bits = [&s](size_t i, unsigned mask) { return static_cast<char32_t>(static_cast<unsigned char>(s[i]) & mask); };
    for (size_t i = 0; i < s.size();) {
        const auto b = static_cast<unsigned char>(s[i]);
        if (b >= 0xC2 && b <= 0xDF && cont(i + 1)) {
            const char32_t c = lowerCase((bits(i, 0x1F) << 6) | bits(i + 1, 0x3F));
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
            i += 2;
        } else if ((b & 0xF0) == 0xE0 && cont(i + 1) && cont(i + 2)) {
            const char32_t c = lowerCase((bits(i, 0x0F) << 12) | (bits(i + 1, 0x3F) << 6) | bits(i + 2, 0x3F));
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
            i += 3;
        } else {
            if (b != '.') out += b < 0x80 ? static_cast<char>(lowerCase(b)) : s[i];
            ++i;
        }
    }
    return out;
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

const char* unicodeTablesVersion() { return OMTAUDIO_UNICODE_VERSION; }

std::string canonicalSourceName(const std::string& name) {
    // lower case -> canonical decomposition -> lower case again (for letters
    // whose lower case is not a single code point, e.g. U+0130, whose NFD has an
    // upper-case base) -> canonical order of combining marks -> "." as "-".
    std::vector<uint32_t> cps, d;
    for (uint32_t c : decodeUtf8(name)) decompose(lowerOf(c), d);
    cps.reserve(d.size());
    for (uint32_t c : d) cps.push_back(c == '.' ? uint32_t{'-'} : lowerOf(c));
    for (size_t i = 1; i < cps.size(); ++i) {  // stable insertion sort of each run of marks by class
        const uint32_t k = cccOf(cps[i]);
        if (k == 0) continue;
        for (size_t j = i; j > 0 && cccOf(cps[j - 1]) > k; --j) std::swap(cps[j], cps[j - 1]);
    }
    std::string out;
    out.reserve(name.size() + 8);
    for (uint32_t c : cps) appendUtf8(out, c);
    return out;
}

std::string canonicalSourceAddress(const std::string& fullName) {
    std::string host, name;
    if (!splitSourceName(fullName, host, name)) return {};
    return canonicalSourceName(host) + " (" + canonicalSourceName(name) + ")";
}

std::string announcedName(const std::string& name) {
    std::string out = name;
    std::replace(out.begin(), out.end(), '.', '-');
    return out;
}

std::string sourceIdentityTags(const std::string& fullName) {
    if (fullName.empty()) return {};
    std::string host, name;
    std::string out;
    if (splitSourceName(fullName, host, name)) {
        out += kIdTag + fnvHex(canonicalSourceName(name), false);
        out += kNameTag + fnvHex(legacyName(name), false);
    }
    out += kSourceTag + fnvHex(fullName, false);
    return out;
}

PeerIdentity checkSourceIdentity(const std::string& senderVersion, const std::string& requestedAddress) {
    std::string host, name;
    if (!splitSourceName(requestedAddress, host, name)) return PeerIdentity::Ok;  // omt://... or unusual: cannot check
    const auto verdict = [](bool same) { return same ? PeerIdentity::Ok : PeerIdentity::Wrong; };
    const std::string byId = tagValue(senderVersion, kIdTag);
    if (!byId.empty()) return verdict(byId == fnvHex(canonicalSourceName(name), false));
    // Senders of earlier builds.
    const std::string byName = tagValue(senderVersion, kNameTag);
    if (!byName.empty())
        return verdict(byName == fnvHex(legacyName(name), false) || byName == fnvHex(name, true));
    const std::string byFull = tagValue(senderVersion, kSourceTag);
    if (!byFull.empty())
        return verdict(byFull == fnvHex(requestedAddress, false) || byFull == fnvHex(requestedAddress, true));
    return PeerIdentity::Ok;  // sender without our tag (OBS, vMix, ...)
}

std::string resolveSourceAddress(const std::string& requested, const std::vector<std::string>& discovered) {
    const std::string key = canonicalSourceAddress(requested);
    if (key.empty()) return requested;  // omt://... or unusual
    if (std::find(discovered.begin(), discovered.end(), requested) != discovered.end()) return requested;
    const std::string* found = nullptr;
    for (const auto& d : discovered) {
        if (canonicalSourceAddress(d) != key) continue;
        if (found && *found != d) return requested;  // ambiguous: do not guess
        found = &d;
    }
    return found ? *found : requested;
}

}  // namespace omtaudio::detail
