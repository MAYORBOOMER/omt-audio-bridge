// SPDX-License-Identifier: MIT
// Analyses received audio: sync pulses (latency), tone continuity (dropouts),
// tone pitch (playback speed) and which tone each channel carries (mapping).
#pragma once

#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

#include "test_signal.h"

namespace omttools {

struct SecondReport {
    bool complete = false;       ///< tone analysis valid (no gap inside this second)
    int pulses = 0;
    double latencyMs = 0.0;      ///< last pulse; NaN if none
    double pulseGapErr = 0.0;    ///< samples: distance between pulses minus one second (NaN if unknown)
    double speedPpm = 0.0;       ///< pitch error of channel 1 (NaN if unknown)
    int breaks = 0;              ///< waveform discontinuities in the first channel
    int silentBlocks = 0;        ///< blocks that were exactly zero on every channel
    std::vector<double> peak;    ///< per channel
    std::vector<int> tone;       ///< per channel: tone number found (1-based), 0 = none
};

class Analyzer {
public:
    Analyzer(int channels, int firstChannel, double rate)
        : n_(static_cast<int>(rate)), rate_(rate), first_(firstChannel), x_(static_cast<size_t>(channels)) {
        for (auto& v : x_) v.reserve(static_cast<size_t>(n_) + 8192);
    }

    /// Adds one block whose first sample is "played" at UTC time `utc`.
    /// Returns true when a full second is ready; then call finish().
    bool add(const float* const* src, int n, double utc) {
        if (x_[0].empty()) startUtc_ = utc;
        bool silent = true;
        for (size_t c = 0; c < x_.size(); ++c) {
            for (int i = 0; i < n && silent; ++i) silent = src[c][i] == 0.0f;
            x_[c].insert(x_[c].end(), src[c], src[c] + n);
        }
        silentBlocks_ += silent;
        return static_cast<int>(x_[0].size()) >= n_;
    }

    SecondReport finish() {
        SecondReport r;
        const int n = static_cast<int>(x_[0].size());
        const double nan = std::nan("");
        r.silentBlocks = silentBlocks_;
        for (auto& v : x_) {
            float p = 0;
            for (float s : v) p = std::max(p, std::fabs(s));
            r.peak.push_back(p);
        }
        // The end of the previous second is prepended, and the last few ms are
        // left for the next call, so nothing on a boundary is cut or seen twice.
        const std::vector<float>& cur = x_[0];
        std::vector<float> y(carry_);
        const int pre = static_cast<int>(y.size());
        y.insert(y.end(), cur.begin(), cur.end());
        const int len = static_cast<int>(y.size());
        const int guard = std::max(8, static_cast<int>(rate_ * 0.001));
        const double yAbs = total_ - pre;  // absolute index of y[0]
        r.latencyMs = r.pulseGapErr = r.speedPpm = nan;

        // Pulses: energy centroid of what exceeds the threshold.
        int i = static_cast<int>(std::max(0.0, pulseCursor_ - yAbs));
        for (; i < len - guard; ++i) {
            if (std::fabs(y[static_cast<size_t>(i)]) < 0.5 * kClickLevel) continue;
            double w = 0, m = 0;
            for (int k = i; k < i + guard; ++k) {
                const double e = std::max(0.0, std::fabs(y[static_cast<size_t>(k)]) - 0.4 * kClickLevel);
                w += e;
                m += e * k;
            }
            const double abs = yAbs + m / w;
            const double utc = startUtc_ + (abs - total_) / rate_;
            r.latencyMs = (utc - std::floor(utc)) * 1000.0;
            if (!pulses_.empty()) r.pulseGapErr = abs - pulses_.back() - rate_;
            pulses_.push_back(abs);
            if (pulses_.size() > 8) pulses_.erase(pulses_.begin());
            ++r.pulses;
            i += guard * 4;
        }
        pulseCursor_ = yAbs + i;

        // Continuity of the first channel: a pure sine obeys x[n+1] = 2cos(w)x[n] - x[n-1].
        const double w0 = 2.0 * kPi * toneHz(first_) / rate_;
        const double k2 = 2.0 * std::cos(w0);
        const bool toneSeen = r.peak[0] > 0.2 * kToneLevel;
        int j = static_cast<int>(std::max(1.0, breakCursor_ - yAbs));
        for (int lastBreak = -len; j < len - 3 * guard; ++j) {
            const size_t u = static_cast<size_t>(j);
            if (!toneSeen || std::fabs(y[u + 1] - k2 * y[u] + y[u - 1]) <= kBreakThreshold) continue;
            bool pulse = false;
            for (double p : pulses_) pulse = pulse || std::fabs(yAbs + j - p) < 2 * guard;
            if (pulse) continue;
            if (j - lastBreak > guard) ++r.breaks;
            lastBreak = j;
        }
        breakCursor_ = yAbs + j;

        std::vector<int> pulseAt;  // relative to this second
        for (double p : pulses_) pulseAt.push_back(static_cast<int>(p - total_));
        // Pitch: phase of 100 ms Hann windows, skipping those with a pulse.
        const int win = n_ / 10;
        std::vector<double> ppm;
        double prev = 0;
        int prevIdx = -1;
        for (int b = 0; toneSeen && b < 10; ++b) {
            bool dirty = false;
            for (int p : pulseAt) dirty = dirty || (p > b * win - guard && p < (b + 1) * win + guard);
            if (dirty) continue;
            const auto z = bin(cur, b * win, win, w0);
            if (std::abs(z) < 0.2 * kToneLevel) continue;
            const double ph = std::arg(z);
            if (prevIdx >= 0) {
                const double span = static_cast<double>((b - prevIdx) * win);
                ppm.push_back(std::remainder(ph - prev, 2.0 * kPi) / (w0 * span) * 1e6);
            }
            prev = ph;
            prevIdx = b;
        }
        r.complete = r.breaks == 0 && r.silentBlocks == 0 && ppm.size() >= 5;
        if (r.complete) {
            std::sort(ppm.begin(), ppm.end());
            r.speedPpm = ppm[ppm.size() / 2];
        }
        // Tone carried by each channel. Follow the measured speed: at +5000 ppm
        // the high tones would otherwise fall outside the analysis filter.
        const double pitch = std::isnan(r.speedPpm) ? 1.0 : 1.0 + r.speedPpm * 1e-6;
        for (auto& v : x_) {
            int best = 0;
            double bestMag = 0.2 * kToneLevel;
            for (int t = 0; t < 32; ++t) {
                const double w = 2.0 * kPi * toneHz(t) * pitch / rate_;
                if (w >= kPi) break;
                // Use a window away from the pulse.
                int b = 2;
                for (int p : pulseAt)
                    if (p > win && p < 4 * win) b = 6;
                const double m = std::abs(bin(v, b * win, win, w));
                if (m > bestMag) {
                    bestMag = m;
                    best = t + 1;
                }
            }
            r.tone.push_back(best);
        }
        carry_.assign(y.end() - std::min(len, 4 * guard), y.end());
        for (auto& v : x_) v.clear();
        total_ += n;
        silentBlocks_ = 0;
        return r;
    }

private:
    static constexpr double kBreakThreshold = 6e-4;

    /// Hann-windowed amplitude/phase at w rad/sample. Phase is referred to
    /// absolute sample 0 of the vector, so consecutive windows are comparable.
    static std::complex<double> bin(const std::vector<float>& v, int at, int len, double w) {
        std::complex<double> z{0, 0};
        const std::complex<double> step = std::polar(1.0, -w);
        std::complex<double> osc = std::polar(1.0, -w * at);
        const std::complex<double> hs = std::polar(1.0, 2.0 * kPi / len);
        std::complex<double> h{1, 0};
        for (int i = 0; i < len; ++i) {
            z += osc * static_cast<double>(v[static_cast<size_t>(at + i)]) * (1.0 - h.real());
            osc *= step;
            h *= hs;
        }
        return z * (2.0 / len);
    }

    int n_;
    double rate_;
    int first_;
    std::vector<std::vector<float>> x_;
    std::vector<float> carry_;
    std::vector<double> pulses_;  ///< absolute sample positions, latest last
    double startUtc_ = 0, total_ = 0, pulseCursor_ = 0, breakCursor_ = 0;
    int silentBlocks_ = 0;
};

}  // namespace omttools
