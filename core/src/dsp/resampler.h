// SPDX-License-Identifier: MIT
// Streaming multichannel resampler with a continuously adjustable ratio
// (for clock-drift compensation). Polyphase Kaiser-windowed sinc with linear
// interpolation between phases. All allocation happens in configure().
#pragma once

#include <vector>

#include "omtaudio/types.h"

namespace omtaudio::detail {

class Resampler {
public:
    /// Allocates. `maxInputFrames`: largest block passed to process().
    void configure(int channels, double inRate, double outRate, ResamplerQuality q,
                   int maxInputFrames);

    /// Fine ratio correction: input consumed per output sample is multiplied by
    /// (1 + correction). Positive -> fewer output samples (drains a buffer).
    void setCorrection(double correction) noexcept { correction_ = correction; }
    double correction() const noexcept { return correction_; }

    /// Clears history (keeps configuration).
    void reset() noexcept;

    /// Consumes all `inFrames` (<= maxInputFrames) and writes up to `outCapacity`
    /// samples per channel into out[ch]. Returns samples written. If outCapacity
    /// is too small the remaining output is computed on the next call (no loss).
    int process(const float* const* in, int inFrames, float* const* out, int outCapacity) noexcept;

    /// Upper bound of output samples produced for `inFrames` input samples.
    int maxOutputFor(int inFrames) const noexcept;

    int channels() const noexcept { return channels_; }
    double inRate() const noexcept { return inRate_; }
    double outRate() const noexcept { return outRate_; }
    bool configured() const noexcept { return channels_ > 0; }

private:
    void buildTable();
    int channels_ = 0;
    double inRate_ = 0, outRate_ = 0, nominalStep_ = 1.0, correction_ = 0.0;
    ResamplerQuality quality_ = ResamplerQuality::High;
    bool linear_ = false;
    int half_ = 0;                // half kernel width in input samples
    int phases_ = 1024;
    std::vector<float> table_;    // (2*half_*phases_ + 2) entries
    std::vector<float> coeffs_;   // 2*half_ per output sample
    std::vector<std::vector<float>> hist_;
    int histLen_ = 0;             // valid samples in hist_
    int histCap_ = 0;
    double t_ = 0.0;              // read position in hist_ (input samples)
};

}  // namespace omtaudio::detail
