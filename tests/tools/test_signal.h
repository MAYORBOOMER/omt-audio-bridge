// SPDX-License-Identifier: MIT
// Test signal shared by omt_testgen and omt_probe.
//
//  - Channel c (0-based): sine at 220 * (c + 1) Hz. Identifies the channel.
//  - Every channel: a 0.25 ms raised-cosine pulse centred on each whole UTC
//    second. Being tied to the wall clock, it lets a receiver in another
//    process (or another NTP-synchronised PC) measure end-to-end latency.
//    It is band-limited, so sample-rate conversion keeps its height.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "tool_common.h"

namespace omttools {

constexpr double kPi = 3.14159265358979323846;
constexpr double kBaseHz = 220.0;
constexpr double kToneLevel = 0.1;
constexpr double kClickLevel = 0.8;
constexpr double kClickSeconds = 0.00025;

inline double toneHz(int ch) { return kBaseHz * (ch + 1); }

class SignalGenerator {
public:
    SignalGenerator(int channels, double sampleRate, double ppm)
        : sr_(sampleRate), realRate_(sampleRate * (1.0 + ppm * 1e-6)), phase_(static_cast<size_t>(channels), 0.0) {}

    /// Real (skewed) samples per second of wall-clock time.
    double realRate() const { return realRate_; }

    /// Renders a block whose first sample is due at UTC time `utc`.
    void render(float* const* dst, int n, double utc) {
        for (size_t c = 0; c < phase_.size(); ++c) {
            const double inc = toneHz(static_cast<int>(c)) / sr_;
            double p = phase_[c];
            for (int i = 0; i < n; ++i) {
                dst[c][i] = static_cast<float>(kToneLevel * std::sin(2.0 * kPi * p));
                p += inc;
                if (p >= 1.0) p -= 1.0;
            }
            phase_[c] = p;
        }
        // Pulses whose span touches this block (it may straddle two blocks).
        const double half = 0.5 * kClickSeconds;
        for (double s = std::ceil(utc - half); s - half < utc + n / realRate_; s += 1.0) {
            const double centre = (s - utc) * realRate_;
            const double h = half * realRate_;
            const int a = std::max(0, static_cast<int>(std::ceil(centre - h)));
            const int b = std::min(n - 1, static_cast<int>(std::floor(centre + h)));
            for (int i = a; i <= b; ++i) {
                const float v = static_cast<float>(kClickLevel * 0.5 * (1.0 + std::cos(kPi * (i - centre) / h)));
                for (size_t c = 0; c < phase_.size(); ++c) dst[c][i] += v;
            }
        }
    }

private:
    double sr_, realRate_;
    std::vector<double> phase_;
};

}  // namespace omttools
