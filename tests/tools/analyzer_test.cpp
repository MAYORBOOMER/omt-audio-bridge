// SPDX-License-Identifier: MIT
// Checks omt_probe's analyzer against signals of known speed: a source with the
// sync pulse at many positions inside the second goes through the core's
// resampler (its filter spreads the pulse) with a known speed correction.
#include "analyzer.h"
#include "dsp/resampler.h"

using namespace omttools;

int main() {
    double worstSpeed = 0, worstLat = 0;
    int bad = 0, cases = 0;
    for (double inRate : {44100.0, 48000.0, 96000.0})
        for (double ppm : {0.0, 60.0, -300.0, 2000.0})
            for (int pos = 0; pos < 23; ++pos) {
                const double host = 48000.0;
                const double t0 = 1000.0 + pos / 23.0 + 0.0003 * pos;  // start time decides where the pulse falls
                SignalGenerator gen(2, inRate, 0);
                omtaudio::detail::Resampler rs;
                rs.configure(2, inRate, host, omtaudio::ResamplerQuality::High, 512);
                rs.setCorrection(ppm * 1e-6);
                Analyzer an(2, 0, host);
                const int cap = rs.maxOutputFor(512);
                std::vector<std::vector<float>> in(2, std::vector<float>(512)), out(2, std::vector<float>(static_cast<size_t>(cap)));
                std::vector<const float*> ip{in[0].data(), in[1].data()};
                std::vector<float*> gp{in[0].data(), in[1].data()}, op{out[0].data(), out[1].data()};
                int64_t produced = 0;
                int second = 0;
                double firstLat = std::nan("");
                for (int b = 0; second < 5; ++b) {
                    gen.render(gp.data(), 512, t0 + b * 512 / inRate);
                    const int n = rs.process(ip.data(), 512, op.data(), cap);
                    // The device "plays" the audio 40 ms after it was generated.
                    const bool full = an.add(op.data(), n, t0 + 0.040 + static_cast<double>(produced) / host);
                    produced += n;
                    if (!full) continue;
                    const SecondReport r = an.finish();
                    if (++second < 2) continue;  // the first one contains the filter's start
                    ++cases;
                    const double e = std::fabs(r.speedPpm - ppm);
                    worstSpeed = std::max(worstSpeed, std::isnan(e) ? 1e9 : e);
                    if (!(e < 10) || r.breaks || r.tone[0] != 1 || r.tone[1] != 2) {
                        ++bad;
                        std::printf("in %.0f ppm %.0f pos %d second %d: speed %.1f breaks %d tones %d %d\n", inRate, ppm, pos,
                                    second, r.speedPpm, r.breaks, r.tone[0], r.tone[1]);
                    }
                    if (ppm == 0 && !std::isnan(r.latencyMs)) {
                        if (std::isnan(firstLat)) firstLat = r.latencyMs;
                        worstLat = std::max(worstLat, std::fabs(r.latencyMs - firstLat));
                    }
                }
            }
    std::printf("%d seconds analysed: worst speed error %.2f ppm, worst latency jitter %.4f ms, %d bad\n", cases, worstSpeed,
                worstLat, bad);
    return bad == 0 && worstLat < 0.05 ? 0 : 1;
}
