// SPDX-License-Identifier: MIT
// Host-time alignment: maps the host's sample timeline (ProcessContext
// continuousTimeSamples / projectTimeSamples) to positions in a shared stream,
// so every plugin instance that processes timeline position T touches the same
// stream sample, whatever thread it runs on, how far ahead it renders
// (REAPER "anticipative FX processing") and which block size it uses.
//
//   streamPos = hostTime + offset[epoch]
//
// Epochs handle timeline discontinuities (seek, loop, transport stop/start):
//  - The first instance that jumps opens a new epoch whose offset maps its new
//    time to where the stream currently is (the "lead": the furthest block end
//    any instance of the current epoch has reached), so the stream continues
//    without a gap or a repeat.
//  - Instances still on the old timeline (rendered later, not jumped yet) keep
//    using the old epoch's offset until they jump themselves.
//  - When one of them jumps and lands near the new epoch's anchor time it
//    joins that epoch instead of opening another one.
// Audio threads only use atomics and a try-lock (never wait).
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>

#include "omtaudio/types.h"

namespace omtaudio::detail {

inline int64_t steadyNowNs() noexcept {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

class HostTimeline {
public:
    struct MapResult {
        int64_t pos = 0;          // stream position of the block's first sample
        bool raisedLead = false;  // this block is the furthest so far (current epoch)
    };

    /// Maps block [E, E+n) for one instance. `base`: stream position to use for
    /// the block start when there is no recent lead (first use, or after the
    /// timeline was idle). `joinTol`: how close (samples) a jumping instance must
    /// land to the current epoch's anchor to join it.
    MapResult map(TimelineTapState& tap, int64_t E, int32_t n, int64_t base, int64_t joinTol) noexcept {
        const bool discontinuous = tap.forceJump || (tap.hasHist && E != tap.expectNext);
        tap.forceJump = false;
        tap.hasHist = true;
        tap.expectNext = E + n;

        uint32_t cur = cur_.load(std::memory_order_acquire);
        if (cur == 0) {
            reanchor(cur, E, n, base);  // first use ever
            cur = cur_.load(std::memory_order_acquire);
            if (cur == 0) return {base, false};  // lock contention on the very first block
            tap.epoch = cur;
            return finish(tap, cur, E, n);
        }

        if (tap.epoch == 0) {
            tap.epoch = cur;  // new instance: join the current timeline
        } else if (!discontinuous) {
            if (tap.epoch != cur) {
                // Continuing on an older timeline (not jumped yet): keep its offset.
                const Slot& s = slot(tap.epoch);
                if (s.epoch.load(std::memory_order_acquire) == tap.epoch)
                    return {E + s.offset.load(std::memory_order_relaxed), false};
                tap.epoch = cur;  // too old: join
            }
        } else {
            const Slot& s = slot(cur);
            const int64_t anchorE = s.anchorE.load(std::memory_order_relaxed);
            if (tap.epoch != cur && E >= anchorE - joinTol && E <= anchorE + joinTol) {
                tap.epoch = cur;  // same jump another instance already made
            } else {
                int64_t from = base;
                int64_t leadEnd = 0;
                if (leadStreamEnd(cur, leadEnd) && steadyNowNs() - lastRaiseNs_.load(std::memory_order_relaxed) < kRecentNs)
                    from = leadEnd;  // continue the stream where it is
                reanchor(cur, E, n, from);
                tap.epoch = cur_.load(std::memory_order_acquire);
                jumps_.fetch_add(1, std::memory_order_relaxed);
            }
        }
        return finish(tap, tap.epoch, E, n);
    }

    /// Stream position just after the furthest block of the current epoch.
    bool leadStreamEnd(int64_t& out) const noexcept {
        return leadStreamEnd(cur_.load(std::memory_order_acquire), out);
    }

    /// Moves every instance of the current epoch by `delta` stream samples
    /// (network thread, to skip audio after an overrun).
    void shift(int64_t delta) noexcept {
        const uint32_t cur = cur_.load(std::memory_order_acquire);
        if (cur) slots_[cur % kSlots].offset.fetch_add(delta, std::memory_order_acq_rel);
    }

    bool anchored() const noexcept { return cur_.load(std::memory_order_acquire) != 0; }
    uint64_t jumps() const noexcept { return jumps_.load(std::memory_order_relaxed); }
    int64_t lastRaiseNs() const noexcept { return lastRaiseNs_.load(std::memory_order_relaxed); }

private:
    static constexpr uint32_t kSlots = 4;
    static constexpr int64_t kRecentNs = 250'000'000;  // 250 ms
    static constexpr int64_t kBias = int64_t{1} << 54;
    static constexpr uint64_t kMask56 = (uint64_t{1} << 56) - 1;

    struct Slot {
        std::atomic<uint32_t> epoch{0};
        std::atomic<int64_t> offset{0};
        std::atomic<int64_t> anchorE{0};
    };
    Slot& slot(uint32_t e) noexcept { return slots_[e % kSlots]; }
    const Slot& slot(uint32_t e) const noexcept { return slots_[e % kSlots]; }

    static uint64_t packLead(uint32_t epoch, int64_t end) noexcept {
        return (uint64_t{epoch & 0xFFu} << 56) | (static_cast<uint64_t>(end + kBias) & kMask56);
    }
    static int64_t leadEndOf(uint64_t w) noexcept { return static_cast<int64_t>(w & kMask56) - kBias; }
    static uint32_t leadEpochOf(uint64_t w) noexcept { return static_cast<uint32_t>(w >> 56); }

    bool leadStreamEnd(uint32_t cur, int64_t& out) const noexcept {
        if (cur == 0) return false;
        const Slot& s = slot(cur);
        if (s.epoch.load(std::memory_order_acquire) != cur) return false;
        const uint64_t w = lead_.load(std::memory_order_acquire);
        if (leadEpochOf(w) != (cur & 0xFFu)) return false;
        out = leadEndOf(w) + s.offset.load(std::memory_order_relaxed);
        return true;
    }

    /// Opens epoch expected+1 with block [E, E+n) starting at stream position `from`.
    /// Try-lock: if another instance is re-anchoring right now, do nothing (the
    /// caller then uses whatever epoch is current).
    void reanchor(uint32_t expected, int64_t E, int32_t n, int64_t from) noexcept {
        if (lock_.test_and_set(std::memory_order_acquire)) return;
        if (cur_.load(std::memory_order_acquire) == expected) {
            const uint32_t e = expected + 1;
            Slot& s = slot(e);
            s.epoch.store(0, std::memory_order_release);
            s.offset.store(from - E, std::memory_order_relaxed);
            s.anchorE.store(E, std::memory_order_relaxed);
            s.epoch.store(e, std::memory_order_release);
            lead_.store(packLead(e, E + n), std::memory_order_release);
            lastRaiseNs_.store(steadyNowNs(), std::memory_order_relaxed);
            cur_.store(e, std::memory_order_release);
        }
        lock_.clear(std::memory_order_release);
    }

    MapResult finish(TimelineTapState& tap, uint32_t e, int64_t E, int32_t n) noexcept {
        const Slot& s = slot(e);
        MapResult r;
        r.pos = E + s.offset.load(std::memory_order_acquire);
        // Raise the lead (only within the same epoch).
        uint64_t w = lead_.load(std::memory_order_relaxed);
        const int64_t end = E + n;
        while (leadEpochOf(w) == (e & 0xFFu) && leadEndOf(w) < end) {
            if (lead_.compare_exchange_weak(w, packLead(e, end), std::memory_order_acq_rel, std::memory_order_relaxed)) {
                r.raisedLead = true;
                lastRaiseNs_.store(steadyNowNs(), std::memory_order_relaxed);
                break;
            }
        }
        (void)tap;
        return r;
    }

    std::atomic<uint32_t> cur_{0};
    Slot slots_[kSlots];
    std::atomic<uint64_t> lead_{0};
    std::atomic<int64_t> lastRaiseNs_{0};
    std::atomic<uint64_t> jumps_{0};
    std::atomic_flag lock_ = ATOMIC_FLAG_INIT;
};

}  // namespace omtaudio::detail
