// SPDX-License-Identifier: MIT
// Core unit tests. Run against the mock backend: no network, no libomt.
// Usage: omtaudio_core_tests [quick]
#include <omtaudio/mock.h>
#include <omtaudio/omtaudio.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "cycle_clock.h"
#include "dsp/resampler.h"

using namespace omtaudio;
using Clock = std::chrono::steady_clock;

static int gFailures = 0;
#define CHECK(cond, ...)                                                        \
    do {                                                                        \
        if (!(cond)) {                                                          \
            ++gFailures;                                                        \
            std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond);       \
            std::printf(__VA_ARGS__);                                           \
            std::printf("\n");                                                  \
        }                                                                       \
    } while (0)

constexpr double kPi = 3.14159265358979323846;

static double estimateFreq(const std::vector<float>& x, double rate) {
    // Median period between rising zero crossings (robust against the sync
    // clicks' ringing, which adds a few spurious crossings).
    std::vector<double> t;
    for (size_t i = 1; i < x.size(); ++i)
        if (x[i - 1] < 0 && x[i] >= 0) t.push_back((i - 1) + (-x[i - 1]) / (x[i] - x[i - 1]));
    if (t.size() < 3) return 0.0;
    std::vector<double> d;
    for (size_t i = 1; i < t.size(); ++i) d.push_back(t[i] - t[i - 1]);
    std::sort(d.begin(), d.end());
    const double med = d[d.size() / 2];
    // Average the periods close to the median for sub-sample precision.
    double sum = 0;
    int n = 0;
    for (double v : d)
        if (std::abs(v - med) < 0.05 * med) { sum += v; ++n; }
    return n ? rate / (sum / n) : 0.0;
}

static double rms(const std::vector<float>& x, size_t from = 0) {
    double s = 0;
    for (size_t i = from; i < x.size(); ++i) s += double(x[i]) * x[i];
    return x.size() > from ? std::sqrt(s / double(x.size() - from)) : 0.0;
}

// Calls fn(block) every block period in real time for `seconds`.
static void runRealtime(double rate, int block, double seconds, const std::function<void(int)>& fn) {
    const auto start = Clock::now();
    const int blocks = static_cast<int>(seconds * rate / block);
    for (int b = 0; b < blocks; ++b) {
        std::this_thread::sleep_until(start + std::chrono::duration_cast<Clock::duration>(
                                                  std::chrono::duration<double>(b * block / rate)));
        fn(b);
    }
}

// ---------------------------------------------------------------------------

static void testCycleClockPacking() {
    std::printf("[cycle clock packing]\n");
    using detail::CycleClock;
    const int64_t big = (int64_t{1} << 41) + 12345;  // beyond 40 bits
    for (int64_t pos : {int64_t{0}, int64_t{1000}, big, big + 5000000}) {
        const uint64_t w = CycleClock::pack(7, 512, pos);
        for (int64_t ref : {pos, pos + 100000, pos - 100000}) {
            const auto c = CycleClock::unpack(w, ref);
            CHECK(c.pos == pos && c.gen == 7 && c.len == 512, "pos=%lld ref=%lld got=%lld", (long long)pos,
                  (long long)ref, (long long)c.pos);
        }
    }
    // Two instances, same cycles: same ranges, one advance per cycle.
    CycleClock clk;
    uint32_t a = 0xFFFFFFFF, b = 0xFFFFFFFF;
    auto id = [](int64_t p, bool) { return p; };
    int64_t pa = clk.begin(a, 256, 0, id, nullptr, nullptr);
    int64_t pb = clk.begin(b, 256, 0, id, nullptr, nullptr);
    CHECK(pa == 0 && pb == 0, "first cycle %lld %lld", (long long)pa, (long long)pb);
    for (int cyc = 1; cyc < 600; ++cyc) {  // crosses the 8-bit generation wrap
        // Alternate who goes first.
        int64_t x, y;
        if (cyc % 2) { x = clk.begin(a, 256, cyc * 256, id, nullptr, nullptr); y = clk.begin(b, 256, cyc * 256, id, nullptr, nullptr); }
        else { y = clk.begin(b, 256, cyc * 256, id, nullptr, nullptr); x = clk.begin(a, 256, cyc * 256, id, nullptr, nullptr); }
        CHECK(x == y && x == int64_t(cyc) * 256, "cycle %d: %lld %lld", cyc, (long long)x, (long long)y);
        if (x != y) break;
    }
    // A late joiner aligns with the current cycle.
    uint32_t c = 0xFFFFFFFF;
    const int64_t pc = clk.begin(c, 256, 600 * 256, id, nullptr, nullptr);
    CHECK(pc == 599 * 256, "late joiner %lld", (long long)pc);
}

static void testResampler(ResamplerQuality q, double inRate, double outRate) {
    std::printf("[resampler %s %.0f -> %.0f]\n", q == ResamplerQuality::High ? "High" : q == ResamplerQuality::Medium ? "Medium" : "Linear", inRate, outRate);
    detail::Resampler rs;
    const int block = 1000;
    rs.configure(2, inRate, outRate, q, block);
    const double f = 1000.0;
    std::vector<float> in0(block), in1(block);
    std::vector<float> out0(rs.maxOutputFor(block)), out1(rs.maxOutputFor(block));
    std::vector<float> y;
    int64_t n = 0;
    const int blocks = static_cast<int>(inRate * 2 / block);  // 2 s
    for (int b = 0; b < blocks; ++b) {
        for (int i = 0; i < block; ++i, ++n) {
            in0[i] = static_cast<float>(0.5 * std::sin(2 * kPi * f * n / inRate));
            in1[i] = 0.0f;
        }
        const float* ins[2] = {in0.data(), in1.data()};
        float* outs[2] = {out0.data(), out1.data()};
        const int m = rs.process(ins, block, outs, static_cast<int>(out0.size()));
        y.insert(y.end(), out0.begin(), out0.begin() + m);
    }
    const double expectLen = double(blocks) * block * outRate / inRate;
    CHECK(std::abs(double(y.size()) - expectLen) < 200, "len %zu expected ~%.0f", y.size(), expectLen);
    std::vector<float> tail(y.begin() + y.size() / 4, y.end());
    const double fe = estimateFreq(tail, outRate);
    CHECK(std::abs(fe - f) < 0.5, "freq %.3f", fe);
    // Residual after removing the best-fit sine at f (SNR).
    double ss = 0, sc = 0;
    for (size_t i = 0; i < tail.size(); ++i) {
        ss += tail[i] * std::sin(2 * kPi * f * i / outRate);
        sc += tail[i] * std::cos(2 * kPi * f * i / outRate);
    }
    ss *= 2.0 / tail.size();
    sc *= 2.0 / tail.size();
    double err = 0;
    for (size_t i = 0; i < tail.size(); ++i) {
        const double fit = ss * std::sin(2 * kPi * f * i / outRate) + sc * std::cos(2 * kPi * f * i / outRate);
        err += (tail[i] - fit) * (tail[i] - fit);
    }
    const double snr = 10 * std::log10((0.125) / (err / tail.size() + 1e-30));
    const double amp = std::sqrt(ss * ss + sc * sc);
    const double minSnr = q == ResamplerQuality::High ? 80 : q == ResamplerQuality::Medium ? 70 : 30;
    std::printf("  amp %.4f  SNR %.1f dB\n", amp, snr);
    CHECK(std::abs(amp - 0.5) < 0.005, "amp %.4f", amp);
    CHECK(snr > minSnr, "snr %.1f < %.0f", snr, minSnr);
}

static void testResamplerCorrection() {
    std::printf("[resampler drift correction]\n");
    detail::Resampler rs;
    rs.configure(1, 48000, 48000, ResamplerQuality::High, 480);
    rs.setCorrection(+0.001);  // consume 0.1 % faster -> 0.1 % fewer outputs
    std::vector<float> in(480, 0.1f), out(rs.maxOutputFor(480));
    int64_t total = 0;
    for (int b = 0; b < 1000; ++b) {
        const float* i[1] = {in.data()};
        float* o[1] = {out.data()};
        total += rs.process(i, 480, o, static_cast<int>(out.size()));
    }
    const double expect = 480000 / 1.001;
    CHECK(std::abs(total - expect) < 80, "total %lld expect %.0f", (long long)total, expect);
}

// ---------------------------------------------------------------------------

static void testMockReceive(double hostRate, const char* source, int expectCh, double seconds) {
    std::printf("[mock receive '%s' at host %.0f]\n", source, hostRate);
    auto a = ReceiverHandle::acquire(source);
    auto b = ReceiverHandle::acquire(source);  // second instance shares the connection
    const int block = 256;
    a->prepare(hostRate, block);
    b->prepare(hostRate, block);
    std::vector<float> a0(block), a1(block), b0(block), b1(block);
    std::vector<float> rec0, rec1;
    bool aligned = true;
    runRealtime(hostRate, block, seconds, [&](int bi) {
        float* da[2] = {a0.data(), a1.data()};
        float* db[2] = {b0.data(), b1.data()};
        // Alternate the call order, as different DAW threads would.
        if (bi % 2) { a->read(0, 2, da, block, hostRate); b->read(0, 2, db, block, hostRate); }
        else { b->read(0, 2, db, block, hostRate); a->read(0, 2, da, block, hostRate); }
        if (std::memcmp(a0.data(), b0.data(), sizeof(float) * block) != 0) aligned = false;
        rec0.insert(rec0.end(), a0.begin(), a0.end());
        rec1.insert(rec1.end(), a1.begin(), a1.end());
    });
    const ReceiverStatus st = a->status();
    std::printf("  state=%s ch=%d src=%.0f buffered=%.1fms target=%.0fms drift=%.1fppm frames=%llu underruns=%llu resyncs=%llu users=%d\n",
                toString(st.state), st.numChannels, st.sourceSampleRate, st.bufferedMs, st.targetLatencyMs, st.driftPpm,
                (unsigned long long)st.framesReceived, (unsigned long long)st.underruns,
                (unsigned long long)st.resyncs, st.users);
    CHECK(st.state == ConnectionState::Connected, "state");
    CHECK(st.numChannels == expectCh, "channels %d", st.numChannels);
    CHECK(st.users == 2, "users %d", st.users);
    CHECK(aligned, "two instances got different samples");
    // Analyse the last half (after start-up).
    const size_t from = rec0.size() / 2;
    std::vector<float> t0(rec0.begin() + from, rec0.end()), t1(rec1.begin() + from, rec1.end());
    // Remove the 1-sample clicks before measuring frequency.
    for (auto* v : {&t0, &t1})
        for (auto& s : *v)
            if (std::abs(s) > 0.5f) s = 0.0f;
    const double f0 = estimateFreq(t0, hostRate), f1 = estimateFreq(t1, hostRate);
    std::printf("  ch0 %.2f Hz rms %.3f | ch1 %.2f Hz rms %.3f\n", f0, rms(t0), f1, rms(t1));
    CHECK(std::abs(f0 - 220) < 1.0, "ch0 freq %.2f", f0);
    CHECK(std::abs(f1 - 440) < 1.5, "ch1 freq %.2f", f1);
    CHECK(rms(t0) > 0.15, "ch0 too quiet");
    CHECK(std::abs(st.bufferedMs - st.targetLatencyMs) < 15, "buffer %.1f far from target", st.bufferedMs);
}

static void testDrift(double skewPpm, double seconds) {
    std::printf("[drift compensation, source clock %+0.f ppm]\n", skewPpm);
    mock::setClockSkewPpm(skewPpm);
    auto r = ReceiverHandle::acquire("MOCK (Tone 2ch 48k)");
    const double host = 48000;
    const int block = 128;
    r->prepare(host, block);
    std::vector<float> a(block), b(block);
    double lastBuf = 0;
    runRealtime(host, block, seconds, [&](int) {
        float* d[2] = {a.data(), b.data()};
        r->read(0, 2, d, block, host);
    });
    const auto st = r->status();
    lastBuf = st.bufferedMs;
    std::printf("  buffered=%.1fms target=%.0f drift=%.1fppm underruns=%llu resyncs=%llu\n", lastBuf,
                st.targetLatencyMs, st.driftPpm, (unsigned long long)st.underruns, (unsigned long long)st.resyncs);
    CHECK(std::abs(lastBuf - st.targetLatencyMs) < 10, "buffer drifted to %.1f", lastBuf);
    // The loop has a ~6 s time constant: after `seconds` the estimate must have
    // the right sign and a good part of the magnitude.
    CHECK(st.driftPpm * skewPpm > 0 && std::abs(st.driftPpm) > 0.3 * std::abs(skewPpm) &&
              std::abs(st.driftPpm) < 1.5 * std::abs(skewPpm),
          "drift estimate %.1f for skew %.0f", st.driftPpm, skewPpm);
    CHECK(st.underruns <= 1, "underruns %llu", (unsigned long long)st.underruns);
    mock::setClockSkewPpm(0);
}

static void testSenderAggregation(double seconds) {
    std::printf("[sender aggregation: 2 instances -> 1 source of 4 ch -> receiver]\n");
    auto s1 = SenderHandle::acquire("Multitrack", 4);
    auto s2 = SenderHandle::acquire("Multitrack", 4);
    const double host = 48000;
    const int block = 256;
    s1->prepare(host, block);
    s2->prepare(host, block);
    auto rcv = ReceiverHandle::acquire("MOCK (Multitrack)");
    rcv->prepare(host, block);

    std::vector<std::vector<float>> src(4, std::vector<float>(block));
    std::vector<std::vector<float>> out(4, std::vector<float>(block));
    std::vector<std::vector<float>> rec(4);
    int64_t n = 0;
    runRealtime(host, block, seconds, [&](int bi) {
        for (int c = 0; c < 4; ++c)
            for (int i = 0; i < block; ++i)
                src[c][i] = static_cast<float>(0.3 * std::sin(2 * kPi * 300.0 * (c + 1) * double(n + i) / host));
        n += block;
        const float* p1[2] = {src[0].data(), src[1].data()};
        const float* p2[2] = {src[2].data(), src[3].data()};
        if (bi % 2) { s1->write(0, 2, p1, block, host); s2->write(2, 2, p2, block, host); }
        else { s2->write(2, 2, p2, block, host); s1->write(0, 2, p1, block, host); }
        float* o[4] = {out[0].data(), out[1].data(), out[2].data(), out[3].data()};
        rcv->read(0, 4, o, block, host);
        for (int c = 0; c < 4; ++c) rec[c].insert(rec[c].end(), out[c].begin(), out[c].end());
    });
    const auto ss = s1->status();
    const auto rs = rcv->status();
    std::printf("  sender: addr='%s' ch=%d frames=%llu conn=%d contributors=%d | receiver: %s ch=%d buffered=%.1fms underruns=%llu\n",
                ss.address.c_str(), ss.numChannels, (unsigned long long)ss.framesSent, ss.connections, ss.contributors,
                toString(rs.state), rs.numChannels, rs.bufferedMs, (unsigned long long)rs.underruns);
    CHECK(ss.contributors == 2 && ss.numChannels == 4, "sender status");
    CHECK(rs.state == ConnectionState::Connected && rs.numChannels == 4, "receiver status");
    for (int c = 0; c < 4; ++c) {
        std::vector<float> t(rec[c].begin() + rec[c].size() / 2, rec[c].end());
        const double f = estimateFreq(t, host);
        std::printf("  ch%d %.2f Hz rms %.3f\n", c, f, rms(t));
        CHECK(std::abs(f - 300.0 * (c + 1)) < 2.0, "ch%d freq %.2f", c, f);
        CHECK(std::abs(rms(t) - 0.3 / std::sqrt(2.0)) < 0.02, "ch%d rms %.3f", c, rms(t));
    }

    // Disconnection: both senders go away; receiver must report NoSignal and
    // output silence without crashing, then recover when a sender returns.
    std::printf("[disconnect / reconnect]\n");
    s1.reset();
    s2.reset();
    std::vector<float> silent(block);
    runRealtime(host, block, 1.6, [&](int) {
        float* o[4] = {out[0].data(), out[1].data(), out[2].data(), out[3].data()};
        rcv->read(0, 4, o, block, host);
    });
    CHECK(rcv->status().state == ConnectionState::NoSignal, "expected NoSignal, got %s", toString(rcv->status().state));
    CHECK(rms(out[0]) == 0.0, "not silent after disconnect");
    auto s3 = SenderHandle::acquire("Multitrack", 2);
    s3->prepare(host, block);
    double lastRms = 0;
    runRealtime(host, block, 1.5, [&](int) {
        const float* p1[2] = {src[0].data(), src[1].data()};
        s3->write(0, 2, p1, block, host);
        float* o[4] = {out[0].data(), out[1].data(), out[2].data(), out[3].data()};
        rcv->read(0, 4, o, block, host);
        lastRms = rms(out[0]);
    });
    std::printf("  after reconnect: %s rms %.3f resyncs=%llu\n", toString(rcv->status().state), lastRms,
                (unsigned long long)rcv->status().resyncs);
    CHECK(rcv->status().state == ConnectionState::Connected, "did not reconnect");
    CHECK(lastRms > 0.1, "no audio after reconnect");
}

static void testSampleRateConversionReceive() {
    // 44.1k source into a 48k host, and 96k source into a 44.1k host.
    testMockReceive(48000, "MOCK (Tone 2ch 44.1k)", 2, 2.5);
    testMockReceive(44100, "MOCK (Tone 2ch 96k)", 2, 2.5);
}

int main(int argc, char** argv) {
    const bool quick = argc > 1 && std::strcmp(argv[1], "quick") == 0;
    setBackend(BackendKind::Mock);
    std::printf("omtaudio %s, backend: %s\n", versionString(), backendInfo().description.c_str());

    testCycleClockPacking();
    testResampler(ResamplerQuality::High, 48000, 44100);
    testResampler(ResamplerQuality::High, 44100, 48000);
    testResampler(ResamplerQuality::High, 96000, 48000);
    testResampler(ResamplerQuality::Medium, 48000, 44100);
    testResampler(ResamplerQuality::Linear, 48000, 44100);
    testResamplerCorrection();

    auto sources = listSources();
    std::printf("[discovery] %zu sources\n", sources.size());
    CHECK(sources.size() >= 5, "mock test sources missing");
    std::string h, n;
    CHECK(splitSourceName("STUDIO-PC (Master Mix)", h, n) && h == "STUDIO-PC" && n == "Master Mix", "split");

    testMockReceive(48000, "MOCK (Tone 8ch 48k)", 8, quick ? 2.0 : 3.0);
    if (!quick) testSampleRateConversionReceive();
    testDrift(+500, quick ? 8.0 : 12.0);
    if (!quick) testDrift(-500, 12.0);
    testSenderAggregation(2.0);

    std::printf(gFailures ? "\n%d FAILURE(S)\n" : "\nALL TESTS PASSED\n", gFailures);
    return gFailures ? 1 : 0;
}
