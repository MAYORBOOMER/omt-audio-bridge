// SPDX-License-Identifier: MIT
// Planar multichannel ring storage addressed by absolute 64-bit sample
// positions, plus a slot that lets a non-real-time thread swap in a bigger
// buffer while audio threads keep using the old one safely.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

namespace omtaudio::detail {

inline int nextPow2(int v) {
    int p = 1;
    while (p < v && p < (1 << 30)) p <<= 1;
    return p;
}

struct PlanarRing {
    PlanarRing(int ch, int cap) : channels(ch), capacity(nextPow2(cap)), mask(capacity - 1),
                                  data(static_cast<size_t>(ch) * static_cast<size_t>(capacity), 0.0f) {}
    const int channels;
    const int capacity;  // power of two
    const int64_t mask;
    std::vector<float> data;

    float* chan(int c) noexcept { return data.data() + static_cast<size_t>(c) * static_cast<size_t>(capacity); }
    const float* chan(int c) const noexcept { return data.data() + static_cast<size_t>(c) * static_cast<size_t>(capacity); }

    /// Copy n samples of channel c starting at absolute position pos into dst.
    void readChan(int c, int64_t pos, float* dst, int n) const noexcept {
        const float* s = chan(c);
        const int off = static_cast<int>(pos & mask);
        const int first = std::min(n, capacity - off);
        std::memcpy(dst, s + off, sizeof(float) * static_cast<size_t>(first));
        if (n > first) std::memcpy(dst + first, s, sizeof(float) * static_cast<size_t>(n - first));
    }
    /// Write n samples (src == nullptr writes zeros).
    void writeChan(int c, int64_t pos, const float* src, int n) noexcept {
        float* d = chan(c);
        const int off = static_cast<int>(pos & mask);
        const int first = std::min(n, capacity - off);
        if (src) {
            std::memcpy(d + off, src, sizeof(float) * static_cast<size_t>(first));
            if (n > first) std::memcpy(d, src + first, sizeof(float) * static_cast<size_t>(n - first));
        } else {
            std::memset(d + off, 0, sizeof(float) * static_cast<size_t>(first));
            if (n > first) std::memset(d, 0, sizeof(float) * static_cast<size_t>(n - first));
        }
    }
    void zero(int64_t pos, int n) noexcept {
        for (int c = 0; c < channels; ++c) writeChan(c, pos, nullptr, n);
    }
};

/// Holds the current PlanarRing. Audio threads use Guard (two atomic ops, no
/// locks). Replacing happens on non-RT threads; old rings are freed only once
/// no audio thread can still be using them.
class RingSlot {
public:
    class Guard {
    public:
        explicit Guard(const RingSlot& s) noexcept : s_(s) {
            s_.users_.fetch_add(1, std::memory_order_seq_cst);
            p_ = s_.cur_.load(std::memory_order_seq_cst);
        }
        ~Guard() { s_.users_.fetch_sub(1, std::memory_order_release); }
        PlanarRing* get() const noexcept { return p_; }
        PlanarRing* operator->() const noexcept { return p_; }
        explicit operator bool() const noexcept { return p_ != nullptr; }
    private:
        const RingSlot& s_;
        PlanarRing* p_;
    };

    ~RingSlot() {
        delete cur_.load();
    }

    /// Non-RT. Publishes `r` and retires the previous ring.
    void replace(std::unique_ptr<PlanarRing> r) {
        std::lock_guard<std::mutex> lk(m_);
        PlanarRing* old = cur_.exchange(r.release(), std::memory_order_seq_cst);
        if (old) retired_.emplace_back(old);
        collectLocked();
    }
    /// Non-RT. Frees retired rings if no audio thread is inside a Guard.
    void collect() {
        std::lock_guard<std::mutex> lk(m_);
        collectLocked();
    }
    /// Non-RT owner access (the thread that calls replace()).
    PlanarRing* ownerGet() const noexcept { return cur_.load(std::memory_order_acquire); }

private:
    void collectLocked() {
        if (!retired_.empty() && users_.load(std::memory_order_seq_cst) == 0) retired_.clear();
    }
    std::atomic<PlanarRing*> cur_{nullptr};
    mutable std::atomic<int> users_{0};
    std::mutex m_;
    std::vector<std::unique_ptr<PlanarRing>> retired_;
};

/// Atomic max for int64.
inline void atomicMax(std::atomic<int64_t>& a, int64_t v) noexcept {
    int64_t cur = a.load(std::memory_order_relaxed);
    while (cur < v && !a.compare_exchange_weak(cur, v, std::memory_order_release, std::memory_order_relaxed)) {}
}

}  // namespace omtaudio::detail
