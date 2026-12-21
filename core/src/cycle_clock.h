// SPDX-License-Identifier: MIT
// Lock-free "processing cycle" clock shared by every plugin instance that uses
// the same engine.
//
// Problem: N plugin instances (possibly on N audio threads) read from / write
// to one shared stream. Within one DAW processing cycle they must all use the
// same sample range, and the range must advance exactly once per cycle.
//
// Solution: one 64-bit atomic word = [gen:8][len:16][pos:40].
//  - Each instance remembers the `gen` it last used.
//  - If the word's gen equals the instance's gen, the instance already did this
//    cycle, so a new cycle has started: it CASes the word to
//    {gen+1, len=n, pos=pos+oldLen} (it becomes the cycle's "advancer").
//  - Otherwise it just uses {pos, n} of the current cycle (a "follower").
// DAWs finish every plugin of cycle k before starting cycle k+1, which is what
// makes this correct. A missed generation wrap (instance idle exactly 256
// cycles) only causes one shared skip; instances never drift apart.
//
// pos is stored modulo 2^40 and rebuilt as a full 64-bit value relative to a
// nearby reference (the ring's write/commit counter).
#pragma once

#include <atomic>
#include <cstdint>

namespace omtaudio::detail {

struct Cycle {
    uint32_t gen = 0;   // 8 bits used
    int32_t len = 0;    // 16 bits used
    int64_t pos = 0;    // full position (rebuilt)
};

class CycleClock {
public:
    static constexpr int kPosBits = 40;
    static constexpr uint64_t kPosMask = (uint64_t{1} << kPosBits) - 1;
    static constexpr int kMaxLen = 0xFFFF;

    static uint64_t pack(uint32_t gen, int32_t len, int64_t pos) noexcept {
        return (uint64_t{gen & 0xFFu} << 56) | (uint64_t(static_cast<uint32_t>(len) & 0xFFFFu) << 40) |
               (static_cast<uint64_t>(pos) & kPosMask);
    }
    static Cycle unpack(uint64_t w, int64_t ref) noexcept {
        Cycle c;
        c.gen = static_cast<uint32_t>(w >> 56) & 0xFFu;
        c.len = static_cast<int32_t>((w >> 40) & 0xFFFFu);
        const uint64_t p40 = w & kPosMask;
        // Signed 40-bit difference between p40 and ref.
        int64_t d = static_cast<int64_t>((p40 - (static_cast<uint64_t>(ref) & kPosMask)) & kPosMask);
        if (d >= (int64_t{1} << (kPosBits - 1))) d -= (int64_t{1} << kPosBits);
        c.pos = ref + d;
        return c;
    }

    uint64_t loadWord() const noexcept { return word_.load(std::memory_order_acquire); }
    bool cas(uint64_t& expected, uint64_t desired) noexcept {
        return word_.compare_exchange_strong(expected, desired, std::memory_order_acq_rel,
                                             std::memory_order_acquire);
    }
    void store(uint32_t gen, int32_t len, int64_t pos) noexcept {
        word_.store(pack(gen, len, pos), std::memory_order_release);
    }

    /// Begin the caller's block of `n` samples. `myGen` is the caller's private
    /// state. `ref` is a 64-bit position near the cycle position.
    /// `fixPos(pos, isAdvance)` may return a corrected start (resync); it is
    /// applied atomically together with the advance. Followers should only
    /// correct clearly stale positions (e.g. the first call after a long idle).
    /// Returns the start position of the caller's block; *advanced tells
    /// whether this caller started a new cycle (and *prevEnd the end of the
    /// previous cycle's block).
    template <typename FixFn>
    int64_t begin(uint32_t& myGen, int32_t n, int64_t ref, FixFn&& fixPos, bool* advanced,
                  int64_t* prevEnd) noexcept {
        uint64_t w = loadWord();
        for (;;) {
            const Cycle c = unpack(w, ref);
            if (c.gen == myGen) {  // myGen > 0xFF means "never used"
                // New cycle: advance by the previous cycle's length.
                const int64_t end = c.pos + c.len;
                const int64_t start = fixPos(end, true);
                const uint32_t g = (c.gen + 1) & 0xFFu;
                if (cas(w, pack(g, n, start))) {
                    myGen = g;
                    if (advanced) *advanced = true;
                    if (prevEnd) *prevEnd = end;
                    return start;
                }
                continue;  // w reloaded by cas
            }
            // Follower (or first call): use the current cycle. If its position
            // is unusable (stale), take over and fix it.
            const int64_t fixed = fixPos(c.pos, false);
            if (fixed != c.pos) {
                const uint32_t g = (c.gen + 1) & 0xFFu;
                if (cas(w, pack(g, n, fixed))) {
                    myGen = g;
                    if (advanced) *advanced = true;
                    if (prevEnd) *prevEnd = c.pos + c.len;
                    return fixed;
                }
                continue;
            }
            if (c.len == 0) {
                // Very first block ever: record its length so the next advance is correct.
                if (!cas(w, pack(c.gen, n, c.pos))) continue;
            }
            myGen = c.gen;
            if (advanced) *advanced = false;
            if (prevEnd) *prevEnd = c.pos;
            return c.pos;
        }
    }

private:
    std::atomic<uint64_t> word_{pack(0, 0, 0)};
};

}  // namespace omtaudio::detail
