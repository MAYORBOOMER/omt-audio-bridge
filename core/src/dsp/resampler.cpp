// SPDX-License-Identifier: MIT
#include "dsp/resampler.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace omtaudio::detail {

namespace {

double besselI0(double x) {
    double sum = 1.0, term = 1.0, k = 1.0;
    const double q = x * x / 4.0;
    while (term > sum * 1e-12) {
        term *= q / (k * k);
        sum += term;
        k += 1.0;
    }
    return sum;
}

constexpr double kPi = 3.14159265358979323846;

}  // namespace

void Resampler::configure(int channels, double inRate, double outRate, ResamplerQuality q,
                          int maxInputFrames) {
    channels_ = std::clamp(channels, 1, kMaxChannels);
    inRate_ = inRate > 0 ? inRate : 48000.0;
    outRate_ = outRate > 0 ? outRate : inRate_;
    nominalStep_ = inRate_ / outRate_;
    quality_ = q;
    linear_ = (q == ResamplerQuality::Linear);
    correction_ = 0.0;
    buildTable();
    histCap_ = 2 * half_ + std::max(1, maxInputFrames) + 64;
    hist_.assign(static_cast<size_t>(channels_), std::vector<float>(static_cast<size_t>(histCap_), 0.0f));
    coeffs_.assign(static_cast<size_t>(2 * half_ + 2), 0.0f);
    reset();
}

void Resampler::buildTable() {
    if (linear_) {
        half_ = 1;
        table_.clear();
        return;
    }
    const int baseHalf = (quality_ == ResamplerQuality::Medium) ? 16 : 32;
    phases_ = (quality_ == ResamplerQuality::Medium) ? 512 : 1024;
    const double beta = (quality_ == ResamplerQuality::Medium) ? 7.0 : 8.6;
    // Cut-off relative to the input Nyquist. When downsampling, scale it down
    // (and widen the kernel) so the output is band limited.
    const double ratio = std::min(1.0, outRate_ / inRate_);
    const double fc = 0.95 * ratio;
    half_ = static_cast<int>(std::ceil(baseHalf / std::max(ratio, 0.05)));
    const int n = 2 * half_ * phases_ + 2;
    table_.assign(static_cast<size_t>(n), 0.0f);
    const double i0b = besselI0(beta);
    for (int i = 0; i < n; ++i) {
        const double x = static_cast<double>(i) / phases_ - half_;  // input samples
        double v = 0.0;
        const double r = x / half_;
        if (std::abs(r) < 1.0) {
            const double arg = kPi * fc * x;
            const double sinc = (std::abs(arg) < 1e-12) ? 1.0 : std::sin(arg) / arg;
            const double w = besselI0(beta * std::sqrt(1.0 - r * r)) / i0b;
            v = fc * sinc * w;
        }
        table_[static_cast<size_t>(i)] = static_cast<float>(v);
    }
}

void Resampler::reset() noexcept {
    for (auto& h : hist_) std::fill(h.begin(), h.end(), 0.0f);
    // Start with 2*half_ zeros of history so the first output is valid; this is
    // the converter's latency (half_ input samples, ~0.7 ms for High at 48k).
    histLen_ = 2 * half_;
    t_ = static_cast<double>(half_ - 1);
}

int Resampler::maxOutputFor(int inFrames) const noexcept {
    const double step = nominalStep_ * (1.0 - 0.01);  // allow 1 % correction margin
    return static_cast<int>(std::ceil((inFrames + 2) / step)) + 2;
}

int Resampler::process(const float* const* in, int inFrames, float* const* out,
                       int outCapacity) noexcept {
    if (channels_ <= 0) return 0;
    // Append input to history (drop if it would not fit: should not happen
    // when callers respect maxInputFrames).
    const int space = histCap_ - histLen_;
    const int n = std::clamp(inFrames, 0, space);
    for (int c = 0; c < channels_; ++c) {
        float* h = hist_[static_cast<size_t>(c)].data() + histLen_;
        if (in && in[c]) std::memcpy(h, in[c], sizeof(float) * static_cast<size_t>(n));
        else std::memset(h, 0, sizeof(float) * static_cast<size_t>(n));
    }
    histLen_ += n;

    const double step = nominalStep_ * (1.0 + correction_);
    int produced = 0;
    const int taps = 2 * half_;
    while (produced < outCapacity) {
        const int i0 = static_cast<int>(t_);
        if (i0 + half_ >= histLen_) break;  // need samples up to i0 + half_
        const double frac = t_ - i0;
        if (linear_) {
            const float a = static_cast<float>(frac);
            for (int c = 0; c < channels_; ++c) {
                const float* h = hist_[static_cast<size_t>(c)].data();
                if (out[c]) out[c][produced] = h[i0] + (h[i0 + 1] - h[i0]) * a;
            }
        } else {
            // Kernel sample for tap k (input index i0 - half_ + 1 + k) at x = (k - half_ + 1) - frac.
            // Table index = (x + half_) * phases_.
            const double pos0 = (1.0 - frac) * phases_;
            const int ib = static_cast<int>(pos0);
            const float a = static_cast<float>(pos0 - ib);
            const float* T = table_.data();
            for (int k = 0; k < taps; ++k) {
                const int idx = ib + k * phases_;
                coeffs_[static_cast<size_t>(k)] = T[idx] + (T[idx + 1] - T[idx]) * a;
            }
            const int start = i0 - half_ + 1;
            for (int c = 0; c < channels_; ++c) {
                if (!out[c]) continue;
                const float* h = hist_[static_cast<size_t>(c)].data() + start;
                float acc = 0.0f;
                for (int k = 0; k < taps; ++k) acc += h[k] * coeffs_[static_cast<size_t>(k)];
                out[c][produced] = acc;
            }
        }
        ++produced;
        t_ += step;
    }

    // Discard history no longer needed (keep from i0 - half_ + 1).
    const int keepFrom = std::max(0, static_cast<int>(t_) - half_ + 1);
    if (keepFrom > 0) {
        const int remain = histLen_ - keepFrom;
        for (auto& h : hist_) std::memmove(h.data(), h.data() + keepFrom, sizeof(float) * static_cast<size_t>(std::max(0, remain)));
        histLen_ = std::max(0, remain);
        t_ -= keepFrom;
    }
    return produced;
}

}  // namespace omtaudio::detail
