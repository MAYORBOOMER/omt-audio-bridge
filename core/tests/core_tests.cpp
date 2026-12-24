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
#include <unordered_map>
#include <vector>

#include "backend/redirect_tracker.h"
#include "backend/source_identity.h"
#include "cycle_clock.h"
#include "dsp/resampler.h"

#ifdef _WIN32
// winmm. Declared here because <windows.h> would bring its macros (near, min...).
extern "C" __declspec(dllimport) unsigned int __stdcall timeBeginPeriod(unsigned int);
#endif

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


// Frequency from rising zero crossings, ignoring +-150 samples around the sync
// clicks (|x| > 0.5) whose resampled ringing shifts nearby crossings.
static double estimateFreqClean(const std::vector<float>& x, double rate) {
    std::vector<char> bad(x.size(), 0);
    for (size_t i = 0; i < x.size(); ++i)
        if (std::abs(x[i]) > 0.5f)
            for (size_t j = (i > 150 ? i - 150 : 0); j < std::min(x.size(), i + 150); ++j) bad[j] = 1;
    double sum = 0;
    int n = 0;
    double prev = -1;
    for (size_t i = 1; i < x.size(); ++i) {
        if (bad[i] || bad[i - 1]) { prev = -1; continue; }
        if (x[i - 1] < 0 && x[i] >= 0) {
            const double t = (i - 1) + (-x[i - 1]) / (x[i] - x[i - 1]);
            if (prev >= 0) { sum += t - prev; ++n; }
            prev = t;
        }
    }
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
    CHECK(std::abs(st.playbackSpeed - (1.0 + st.driftPpm * 1e-6)) < 1e-12, "playbackSpeed field");
    CHECK(st.clockDriftPpm * skewPpm > 0, "clockDriftPpm %.1f has the wrong sign", st.clockDriftPpm);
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


// ------------------------------------------------- host-time alignment ---
// Simulated host: each track has its own block size and renders `aheadSec`
// ahead of real time (REAPER anticipative FX). Tracks are processed in a
// different order every pass. `jump(T)` models seek/loop: applied at block
// starts, so each track jumps at a different wall-clock moment.

struct SimTrack {
    int block = 256;
    double aheadSec = 0.0;
    int64_t T = 0;          // host timeline position of the next block
    int64_t rendered = 0;   // samples processed (wall-clock scheduling)
    int pass = 0;           // increments on every timeline jump
    bool stopped = false;   // transport stopped: T frozen
    std::function<void(SimTrack&, int64_t T, int n)> process;
};

static void runHost(double rate, double seconds, std::vector<SimTrack>& tracks,
                    const std::function<int64_t(int64_t)>& jump,
                    const std::function<bool(double)>& stoppedAt = nullptr) {
    const auto start = Clock::now();
    unsigned rot = 0;
    for (;;) {
        const double el = std::chrono::duration<double>(Clock::now() - start).count();
        if (el >= seconds) break;
        const int64_t now = static_cast<int64_t>(el * rate);
        const bool stopped = stoppedAt && stoppedAt(el);
        ++rot;
        // One block per due track per round, like a DAW finishing a processing
        // cycle on every track before the next one. (Running all the due blocks
        // of one track first broke that rule when the test fell behind on a
        // loaded CPU: it is the rule processing-order alignment relies on.)
        for (bool any = true; any;) {
            any = false;
            for (size_t k = 0; k < tracks.size(); ++k) {
                SimTrack& tr = tracks[(k + rot) % tracks.size()];
                if (tr.rendered > now + static_cast<int64_t>(tr.aheadSec * rate)) continue;
                any = true;
                if (!stopped) {
                    const int64_t j = jump ? jump(tr.T) : tr.T;
                    if (j != tr.T) { tr.T = j; ++tr.pass; }
                }
                tr.stopped = stopped;
                tr.process(tr, tr.T, tr.block);
                if (!stopped) tr.T += tr.block;
                tr.rendered += tr.block;
            }
        }
        std::this_thread::sleep_for(std::chrono::microseconds(700));
    }
}

using Rec = std::unordered_map<int64_t, float>;
static int64_t recKey(int pass, int64_t T) { return (int64_t(pass) << 40) + T; }

static int compareRecs(const std::vector<Rec>& recs, size_t* compared) {
    int mismatches = 0;
    *compared = 0;
    for (const auto& kv : recs[0]) {
        bool all = true;
        for (size_t i = 1; i < recs.size(); ++i) {
            auto it = recs[i].find(kv.first);
            if (it == recs[i].end()) { all = false; break; }
            if (it->second != kv.second) { ++mismatches; break; }
        }
        if (all) ++*compared;
    }
    return mismatches;
}

static void testHostTimeAnticipative() {
    std::printf("[host time: 4 tracks, blocks 128/256/96/512, rendered 200/0/60/120 ms ahead]\n");
    const double rate = 48000;
    const int blocks[4] = {128, 256, 96, 512};
    const double ahead[4] = {0.2, 0.0, 0.06, 0.12};
    std::vector<std::shared_ptr<ReceiverHandle>> h;
    std::vector<Rec> rec(4);
    std::vector<SimTrack> tracks(4);
    const int64_t settle = static_cast<int64_t>(1.5 * rate);
    uint64_t underrunsStartup = 0;
    for (int i = 0; i < 4; ++i) {
        h.push_back(ReceiverHandle::acquire("MOCK (Tone 2ch 48k)"));
        h[i]->prepare(rate, 512);
        tracks[i].block = blocks[i];
        tracks[i].aheadSec = ahead[i];
        tracks[i].process = [&, i](SimTrack& tr, int64_t T, int n) {
            std::vector<float> buf(static_cast<size_t>(n));
            float* d[1] = {buf.data()};
            h[i]->read(0, 1, d, n, rate, HostTime{T, true});
            if (T >= settle)
                for (int k = 0; k < n; ++k) rec[i][recKey(tr.pass, T + k)] = buf[k];
            if (i == 1 && T < settle) underrunsStartup = h[0]->status().underruns;
        };
    }
    runHost(rate, 4.0, tracks, nullptr);
    size_t compared = 0;
    const int mism = compareRecs(rec, &compared);
    const auto st = h[0]->status();
    std::printf("  underruns during start-up %llu, after %llu\n", (unsigned long long)underrunsStartup,
                (unsigned long long)(st.underruns - underrunsStartup));
    // Signal check on track B (real time) samples, ordered by T.
    std::vector<float> b;
    for (int64_t T = settle; T < settle + 2 * 48000; ++T) {
        auto it = rec[1].find(recKey(0, T));
        if (it == rec[1].end()) {
            if (b.empty()) continue;  // before B's first recorded block
            break;
        }
        b.push_back(std::abs(it->second) > 0.5f ? 0.0f : it->second);
    }
    std::printf("  compared %zu samples, mismatches %d | aligned=%d jumps=%llu underruns=%llu resyncs=%llu buffered=%.1fms | B: %.2f Hz rms %.3f\n",
                compared, mism, st.hostTimeAligned, (unsigned long long)st.timelineJumps,
                (unsigned long long)st.underruns, (unsigned long long)st.resyncs, st.bufferedMs,
                estimateFreq(b, rate), rms(b));
    CHECK(compared > 48000, "too few overlapping samples %zu", compared);
    CHECK(mism == 0, "%d samples differ between tracks at the same host time", mism);
    CHECK(st.hostTimeAligned, "not in host-time mode");
    CHECK(st.underruns == underrunsStartup, "underruns after start-up");
    CHECK(std::abs(estimateFreq(b, rate) - 220.0) < 0.5 && rms(b) > 0.15, "signal");
}

static void testHostTimeSeekLoop() {
    std::printf("[host time: seek 1.5 s -> 10 s, then 0.61 s loop; tracks 128 @150 ms ahead, 256 @0, 192 @40 ms]\n");
    const double rate = 48000;
    const int64_t seekFrom = 72000, seekTo = 480000, loopLen = 29280, loopEnd = seekTo + loopLen;
    auto jump = [&](int64_t T) -> int64_t {
        if (T >= seekFrom && T < seekTo) return seekTo;
        if (T >= loopEnd) return T - loopLen;
        return T;
    };
    const int blocks[3] = {128, 256, 192};
    const double ahead[3] = {0.15, 0.0, 0.04};
    std::vector<std::shared_ptr<ReceiverHandle>> h;
    std::vector<Rec> rec(3);
    std::vector<SimTrack> tracks(3);
    std::vector<double> lastPassRms(3, 0.0);
    for (int i = 0; i < 3; ++i) {
        h.push_back(ReceiverHandle::acquire("MOCK (Tone 8ch 48k)"));
        h[i]->prepare(rate, 256);
        tracks[i].block = blocks[i];
        tracks[i].aheadSec = ahead[i];
        tracks[i].process = [&, i](SimTrack& tr, int64_t T, int n) {
            std::vector<float> buf(static_cast<size_t>(n));
            float* d[1] = {buf.data()};
            h[i]->read(2, 1, d, n, rate, HostTime{T, true});  // channel 3 (660 Hz)
            if (tr.pass >= 1)
                for (int k = 0; k < n; ++k) rec[i][recKey(tr.pass, T + k)] = buf[k];
        };
    }
    runHost(rate, 4.5, tracks, jump);
    // Skip pass 1 (just after the seek, buffer re-settling) when comparing.
    for (auto& r : rec)
        for (auto it = r.begin(); it != r.end();) it = ((it->first >> 40) <= 1) ? r.erase(it) : std::next(it);
    size_t compared = 0;
    const int mism = compareRecs(rec, &compared);
    const auto st = h[0]->status();
    const int passes = tracks[1].pass;
    int maxPasses = 0;  // the track rendered furthest ahead may have looped once more
    for (auto& t : tracks) maxPasses = std::max(maxPasses, t.pass);
    // Stream must continue across loop passes (no replay): same T in two
    // consecutive passes must carry different audio.
    int same = 0, total = 0;
    for (int p = 2; p + 1 < passes; ++p)
        for (int64_t T = seekTo + 2000; T < seekTo + 4000; ++T) {
            auto a = rec[1].find(recKey(p, T)), b = rec[1].find(recKey(p + 1, T));
            if (a == rec[1].end() || b == rec[1].end()) continue;
            ++total;
            if (a->second == b->second) ++same;
        }
    std::vector<float> lastPass;
    for (int64_t T = seekTo; T < loopEnd; ++T) {
        auto it = rec[1].find(recKey(passes - 1, T));
        if (it != rec[1].end()) lastPass.push_back(std::abs(it->second) > 0.5f ? 0.0f : it->second);
    }
    std::printf("  passes %d, timeline jumps %llu, compared %zu, mismatches %d, repeated %d/%d, last pass %.2f Hz rms %.3f, underruns %llu\n",
                passes, (unsigned long long)st.timelineJumps, compared, mism, same, total,
                estimateFreq(lastPass, rate), rms(lastPass), (unsigned long long)st.underruns);
    CHECK(passes >= 4, "only %d passes", passes);
    CHECK(st.timelineJumps == static_cast<uint64_t>(maxPasses), "jumps %llu != %d (one re-anchor per jump expected)",
          (unsigned long long)st.timelineJumps, maxPasses);
    CHECK(compared > 20000, "too few overlapping samples %zu", compared);
    CHECK(mism == 0, "%d samples differ between tracks", mism);
    CHECK(total > 0 && same < total / 10, "audio repeated across loop passes (%d/%d)", same, total);
    CHECK(std::abs(estimateFreq(lastPass, rate) - 660.0) < 2.0 && rms(lastPass) > 0.15, "signal after loops");
}

static void testHostTimeTransportStop() {
    std::printf("[host time: play 1.2 s, transport stopped 1.2 s (time frozen), play again]\n");
    const double rate = 48000;
    std::vector<std::shared_ptr<ReceiverHandle>> h;
    std::vector<SimTrack> tracks(2);
    std::vector<std::vector<float>> lastBuf(2);
    int stoppedMismatch = 0, stoppedBlocks = 0;
    std::vector<float> stopA, stopB;
    for (int i = 0; i < 2; ++i) {
        h.push_back(ReceiverHandle::acquire("MOCK (Tone 2ch 48k)"));
        h[i]->prepare(rate, 256);
        tracks[i].block = 256;
        tracks[i].process = [&, i](SimTrack& tr, int64_t T, int n) {
            std::vector<float> buf(static_cast<size_t>(n));
            float* d[1] = {buf.data()};
            h[i]->read(0, 1, d, n, rate, HostTime{T, true});
            lastBuf[i] = buf;
            if (tr.stopped) (i == 0 ? stopA : stopB).insert((i == 0 ? stopA : stopB).end(), buf.begin(), buf.end());
        };
    }
    runHost(rate, 3.6, tracks, nullptr, [](double el) { return el > 1.2 && el < 2.4; });
    // While stopped both tracks run in processing-order mode: same blocks.
    const size_t m = std::min(stopA.size(), stopB.size());
    for (size_t k = m / 2; k < m; ++k) if (stopA[k] != stopB[k]) ++stoppedMismatch;
    (void)stoppedBlocks;
    const auto st = h[0]->status();
    std::printf("  stopped: %zu samples, mismatches %d | after restart: aligned=%d jumps=%llu rms %.3f\n", m,
                stoppedMismatch, st.hostTimeAligned, (unsigned long long)st.timelineJumps, rms(lastBuf[0]));
    CHECK(m > 20000 && stoppedMismatch == 0, "tracks differ while stopped (%d)", stoppedMismatch);
    CHECK(st.hostTimeAligned, "not back in host-time mode");
    CHECK(rms(lastBuf[0]) > 0.1 && lastBuf[0] == lastBuf[1], "audio/alignment after restart");
}

static void testHostTimeSender() {
    std::printf("[host time sender: track A (128, 150 ms ahead) -> ch 1-2, track B (256, real time) -> ch 3-4]\n");
    const double rate = 48000;
    auto a = SenderHandle::acquire("TimeMulti", 4);
    auto b = SenderHandle::acquire("TimeMulti", 4);
    a->prepare(rate, 256);
    b->prepare(rate, 256);
    auto rcv = ReceiverHandle::acquire("MOCK (TimeMulti)");
    rcv->prepare(rate, 256);
    std::vector<SimTrack> tracks(3);
    // Each sender writes sin(2*pi*f*T/rate) + a click at every whole second of T:
    // if the two contributions were misaligned, the clicks would not coincide.
    auto gen = [&](int ch, int64_t T, int n, std::vector<float>& out) {
        out.resize(static_cast<size_t>(n));
        const double f = 300.0 * (ch + 1);
        for (int k = 0; k < n; ++k) {
            const int64_t t = T + k;
            out[k] = (t % 48000 == 0) ? 0.9f : static_cast<float>(0.3 * std::sin(2 * kPi * f * double(t % 4800000) / rate));
        }
    };
    std::vector<std::vector<float>> got(4);
    tracks[0].block = 128; tracks[0].aheadSec = 0.15;
    tracks[0].process = [&](SimTrack&, int64_t T, int n) {
        std::vector<float> c0, c1;
        gen(0, T, n, c0); gen(1, T, n, c1);
        const float* p[2] = {c0.data(), c1.data()};
        a->write(0, 2, p, n, rate, HostTime{T, true});
    };
    tracks[1].block = 256; tracks[1].aheadSec = 0.0;
    tracks[1].process = [&](SimTrack&, int64_t T, int n) {
        std::vector<float> c2, c3;
        gen(2, T, n, c2); gen(3, T, n, c3);
        const float* p[2] = {c2.data(), c3.data()};
        b->write(2, 2, p, n, rate, HostTime{T, true});
    };
    tracks[2].block = 256; tracks[2].aheadSec = 0.0;  // the receiver, as a plain real-time track
    tracks[2].process = [&](SimTrack&, int64_t, int n) {
        std::vector<std::vector<float>> o(4, std::vector<float>(static_cast<size_t>(n)));
        float* d[4] = {o[0].data(), o[1].data(), o[2].data(), o[3].data()};
        rcv->read(0, 4, d, n, rate);
        for (int c = 0; c < 4; ++c) got[c].insert(got[c].end(), o[c].begin(), o[c].end());
    };
    runHost(rate, 4.0, tracks, nullptr);
    const auto ss = a->status();
    std::printf("  sender: aligned=%d frames=%llu overruns=%llu\n", ss.hostTimeAligned,
                (unsigned long long)ss.framesSent, (unsigned long long)ss.overruns);
    CHECK(ss.hostTimeAligned, "sender not in host-time mode");
    // Click positions per channel in the second half.
    // Clicks pass through the receiver's resampler (fractional phase when the
    // drift loop corrects), so look for local maxima above 0.45, not exact 0.9.
    std::vector<std::vector<size_t>> clicks(4);
    for (int c = 0; c < 4; ++c) {
        const auto& g = got[c];
        for (size_t i = 24000 + 40; i + 40 < g.size(); ++i) {
            if (g[i] <= 0.45f) continue;
            bool peak = true;
            for (size_t j = i - 40; j <= i + 40 && peak; ++j) if (g[j] > g[i]) peak = false;
            if (peak) clicks[c].push_back(i);
        }
    }
    std::printf("  clicks per channel: %zu %zu %zu %zu\n", clicks[0].size(), clicks[1].size(), clicks[2].size(), clicks[3].size());
    CHECK(clicks[0].size() >= 1 && clicks[0] == clicks[1] && clicks[0] == clicks[2] && clicks[0] == clicks[3],
          "contributions are not sample-aligned");
    for (int c = 0; c < 4; ++c) {
        std::vector<float> t(got[c].begin() + got[c].size() / 2, got[c].end());
        for (size_t k = 0; k < t.size(); ++k)
            if (std::abs(t[k]) > 0.45f) for (size_t j = (k > 30 ? k - 30 : 0); j < std::min(t.size(), k + 30); ++j) t[j] = 0.0f;
        const double f = estimateFreq(t, rate);
        std::printf("  ch%d %.2f Hz rms %.3f\n", c, f, rms(t));
        CHECK(std::abs(f - 300.0 * (c + 1)) < 1.0 && std::abs(rms(t) - 0.3 / std::sqrt(2.0)) < 0.02, "ch%d signal", c);
    }
}

// ------------------------------------------------------- round 3: level ---
// Largest |x[i] - x[i-1]| away from the sync clicks (|x| > 0.5 marks a click).
static double maxStep(const std::vector<float>& x, size_t from) {
    double m = 0;
    for (size_t i = std::max<size_t>(from, 1); i < x.size(); ++i) {
        bool nearClick = false;
        for (size_t j = (i > 80 ? i - 80 : 0); j < std::min(x.size(), i + 80) && !nearClick; ++j)
            if (std::abs(x[j]) > 0.5f) nearClick = true;
        if (!nearClick) m = std::max(m, std::abs(double(x[i]) - x[i - 1]));
    }
    return m;
}

// Chat 3's case: sender and receiver on one thread (blocks of 512), the whole
// thread stalls `pauseMs` 0.2 s after connecting; the backlog then arrives in a
// burst. Before round 3 the receiver drained the excess by playing up to
// +5000 ppm for 5-20 s. Now: one discard, pitch within +-300 ppm.
static void testPauseAfterConnect(int pauseMs) {
    std::printf("[stall %d ms 0.2 s after connecting, sender + receiver on one thread, block 512]\n", pauseMs);
    const double rate = 48000;
    const int block = 512;
    const std::string name = "Pause" + std::to_string(pauseMs);
    auto tx = SenderHandle::acquire(name, 2);
    tx->prepare(rate, block);
    auto rx = ReceiverHandle::acquire("MOCK (" + name + ")");
    rx->prepare(rate, block);
    std::vector<float> s0(block), s1(block), o0(block), o1(block), rec;
    int64_t n = 0;
    double worstPpm = 0;
    const auto t0 = Clock::now();
    bool paused = false;
    runRealtime(rate, block, 4.0, [&](int bi) {
        if (!paused && rx->status().state == ConnectionState::Connected &&
            Clock::now() - t0 > std::chrono::milliseconds(200)) {
            paused = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(pauseMs));
        }
        for (int i = 0; i < block; ++i) {
            s0[i] = static_cast<float>(0.3 * std::sin(2 * kPi * 300.0 * double(n + i) / rate));
            s1[i] = s0[i];
        }
        n += block;
        const float* src[2] = {s0.data(), s1.data()};
        tx->write(0, 2, src, block, rate);
        float* dst[2] = {o0.data(), o1.data()};
        rx->read(0, 2, dst, block, rate);
        rec.insert(rec.end(), o0.begin(), o0.end());
        if (bi * block > 1.5 * rate) worstPpm = std::max(worstPpm, std::abs(rx->status().driftPpm));
    });
    const auto st = rx->status();
    std::vector<float> tail(rec.end() - static_cast<long>(1.5 * rate), rec.end());
    const double f = estimateFreq(tail, rate);
    const double ppmMeasured = (f / 300.0 - 1.0) * 1e6;
    std::printf("  buffered %.1f ms (effective target %.1f), worst correction after 1.5 s %.0f ppm, tone %+.0f ppm, jumps %llu, resyncs %llu, underruns %llu\n",
                st.bufferedMs, st.effectiveTargetMs, worstPpm, ppmMeasured, (unsigned long long)st.bufferJumps,
                (unsigned long long)st.resyncs, (unsigned long long)st.underruns);
    CHECK(worstPpm <= 300, "correction %.0f ppm after settling", worstPpm);
    CHECK(std::abs(ppmMeasured) <= 300, "tone off by %.0f ppm", ppmMeasured);
    CHECK(std::abs(st.bufferedMs - st.effectiveTargetMs) < 8, "buffer %.1f ms far from target %.1f", st.bufferedMs,
          st.effectiveTargetMs);
    CHECK(std::abs(st.playbackSpeed - (1.0 + st.driftPpm * 1e-6)) < 1e-12, "playbackSpeed field");
}

// DAW stall while reading the mock tone source: once while settling, once later
// (the "gross excess" path). catchUp = the host calls the missed blocks right
// after the stall (no net excess); otherwise the missed time is simply lost, as
// with an audio device callback that came late (100 ms of excess remain).
static void testReaderStall(bool catchUp) {
    std::printf("[reader stalls 100 ms at 0.2 s and at 2.5 s, tone source, block 512, %s]\n",
                catchUp ? "missed blocks caught up" : "missed time lost");
    const double rate = 48000;
    const int block = 512;
    auto rx = ReceiverHandle::acquire("MOCK (Tone 2ch 48k)");
    rx->prepare(rate, block);
    std::vector<float> o0(block), o1(block), rec;
    double worstPpm = 0;
    uint64_t jumpsBefore2 = 0;
    auto start = Clock::now();
    const auto t0 = start;
    bool p1 = false, p2 = false;
    const int blocks = static_cast<int>(5.0 * rate / block);
    for (int bi = 0, sched = 0; bi < blocks; ++bi, ++sched) {
        std::this_thread::sleep_until(start + std::chrono::duration_cast<Clock::duration>(
                                                  std::chrono::duration<double>(sched * block / rate)));
        const auto el = Clock::now() - t0;
        auto stall = [&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (!catchUp) start += std::chrono::milliseconds(100);
        };
        if (!p1 && el > std::chrono::milliseconds(200)) { p1 = true; stall(); }
        if (!p2 && el > std::chrono::milliseconds(2500)) {
            p2 = true;
            jumpsBefore2 = rx->status().bufferJumps;
            stall();
        }
        float* dst[2] = {o0.data(), o1.data()};
        rx->read(0, 2, dst, block, rate);
        rec.insert(rec.end(), o0.begin(), o0.end());
        if (bi * block > 1.5 * rate) worstPpm = std::max(worstPpm, std::abs(rx->status().driftPpm));
    }
    const auto st = rx->status();
    std::vector<float> tail(rec.end() - static_cast<long>(1.5 * rate), rec.end());
    const double ppmMeasured = (estimateFreqClean(tail, rate) / 220.0 - 1.0) * 1e6;
    std::printf("  buffered %.1f ms, worst correction %.0f ppm, tone %+.0f ppm, jumps %llu (after 2nd stall +%llu), underruns %llu\n",
                st.bufferedMs, worstPpm, ppmMeasured, (unsigned long long)st.bufferJumps,
                (unsigned long long)(st.bufferJumps - jumpsBefore2), (unsigned long long)st.underruns);
    CHECK(worstPpm <= 300, "correction %.0f ppm", worstPpm);
    CHECK(std::abs(ppmMeasured) <= 300, "tone off by %.0f ppm", ppmMeasured);
    if (!catchUp) CHECK(st.bufferJumps > jumpsBefore2, "excess after the late stall was not discarded");
    CHECK(std::abs(st.bufferedMs - st.effectiveTargetMs) < 8, "buffer %.1f ms", st.bufferedMs);
}

static void testEffectiveTarget() {
    std::printf("[effective target: block 2048 at 48 kHz, requested 40 ms]\n");
    const double rate = 48000;
    const int block = 2048;
    auto rx = ReceiverHandle::acquire("MOCK (Tone 2ch 48k)");
    rx->setTargetLatencyMs(40);
    rx->prepare(rate, block);
    std::vector<float> o0(block), o1(block);
    uint64_t under0 = 0;
    runRealtime(rate, block, 4.0, [&](int bi) {
        float* dst[2] = {o0.data(), o1.data()};
        rx->read(0, 2, dst, block, rate);
        if (bi * block < 1.5 * rate) under0 = rx->status().underruns;
    });
    const auto st = rx->status();
    const double expect = 1000.0 * block / rate + 15.0;
    std::printf("  requested %.0f ms, effective %.2f ms (expected %.2f), buffered %.1f ms, underruns after start %llu\n",
                st.targetLatencyMs, st.effectiveTargetMs, expect, st.bufferedMs,
                (unsigned long long)(st.underruns - under0));
    CHECK(std::abs(st.effectiveTargetMs - expect) < 0.01, "effectiveTargetMs %.2f", st.effectiveTargetMs);
    CHECK(st.targetLatencyMs == 40, "requested value must still be reported");
    CHECK(st.underruns == under0, "underruns");
    // Small blocks: the requested value wins.
    auto rx2 = ReceiverHandle::acquire("MOCK (Tone 2ch 44.1k)");
    rx2->setTargetLatencyMs(40);
    rx2->prepare(rate, 128);
    std::vector<float> a(128), b(128);
    runRealtime(rate, 128, 0.8, [&](int) { float* d[2] = {a.data(), b.data()}; rx2->read(0, 2, d, 128, rate); });
    CHECK(std::abs(rx2->status().effectiveTargetMs - 40.0) < 0.01, "small block: effective %.2f",
          rx2->status().effectiveTargetMs);
}

static void testLiveTarget() {
    std::printf("[live target: 40 -> 100 ms, drag 90..30 every 50 ms, then 10 ms (below the minimum)]\n");
    const double rate = 48000;
    const int block = 256;
    auto rx = ReceiverHandle::acquire("MOCK (Tone 8ch 48k)");
    rx->prepare(rate, block);
    std::vector<float> o(block), rec;
    double worstPpm = 0;
    struct Probe { double at; double ms; };
    std::vector<std::pair<double, ReceiverStatus>> snaps;
    const Probe plan[] = {{2.0, 100}, {3.2, 90}, {3.25, 80}, {3.3, 70}, {3.35, 60}, {3.4, 50}, {3.45, 40}, {3.5, 30}, {4.6, 10}};
    size_t next = 0;
    std::vector<double> snapAt = {1.9, 3.15, 4.5, 5.7};
    size_t nextSnap = 0;
    uint64_t under0 = 0;
    runRealtime(rate, block, 5.8, [&](int bi) {
        const double t = double(bi) * block / rate;
        while (next < std::size(plan) && t >= plan[next].at) rx->setTargetLatencyMs(plan[next++].ms);
        float* d[1] = {o.data()};
        rx->read(1, 1, d, block, rate);  // channel 2: 440 Hz
        rec.insert(rec.end(), o.begin(), o.end());
        if (t > 1.5) worstPpm = std::max(worstPpm, std::abs(rx->status().driftPpm));
        if (t < 1.5) under0 = rx->status().underruns;
        if (nextSnap < snapAt.size() && t >= snapAt[nextSnap]) snaps.emplace_back(snapAt[nextSnap++], rx->status());
    });
    for (auto& [t, st] : snaps)
        std::printf("  t=%.2f s  target %.0f  effective %.2f  buffered %.1f  jumps %llu\n", t, st.targetLatencyMs,
                    st.effectiveTargetMs, st.bufferedMs, (unsigned long long)st.bufferJumps);
    const double step = maxStep(rec, static_cast<size_t>(1.6 * rate));
    std::printf("  worst correction %.0f ppm, largest sample step %.4f (440 Hz at 0.25 alone: %.4f), underruns after start %llu\n",
                worstPpm, step, 0.25 * 2 * kPi * 440 / rate, (unsigned long long)(rx->status().underruns - under0));
    CHECK(snaps.size() == 4, "snapshots");
    if (snaps.size() == 4) {
        const uint64_t j0 = snaps[0].second.bufferJumps;
        CHECK(std::abs(snaps[1].second.bufferedMs - 100) < 6, "did not move to 100 ms (%.1f)", snaps[1].second.bufferedMs);
        CHECK(snaps[1].second.bufferJumps == j0 + 1, "40->100: %llu jumps", (unsigned long long)(snaps[1].second.bufferJumps - j0));
        CHECK(std::abs(snaps[2].second.bufferedMs - 30) < 6, "did not move to 30 ms (%.1f)", snaps[2].second.bufferedMs);
        CHECK(snaps[2].second.bufferJumps == j0 + 2, "dragging made %llu jumps instead of 1",
              (unsigned long long)(snaps[2].second.bufferJumps - snaps[1].second.bufferJumps));
        const double minMs = 1000.0 * block / rate + 15.0;
        CHECK(std::abs(snaps[3].second.effectiveTargetMs - minMs) < 0.01, "effective %.2f, expected %.2f",
              snaps[3].second.effectiveTargetMs, minMs);
        CHECK(std::abs(snaps[3].second.bufferedMs - minMs) < 6, "did not move to the minimum (%.1f)", snaps[3].second.bufferedMs);
    }
    CHECK(worstPpm <= 300, "target changes bent the pitch: %.0f ppm", worstPpm);
    CHECK(step < 0.05, "audible step %.3f at a jump (crossfade missing?)", step);
    CHECK(rx->status().underruns == under0, "underruns");
}

static void testSampleRateConversionReceive() {
    // 44.1k source into a 48k host, and 96k source into a 44.1k host.
    testMockReceive(48000, "MOCK (Tone 2ch 44.1k)", 2, 2.5);
    testMockReceive(44100, "MOCK (Tone 2ch 96k)", 2, 2.5);
}

// A program is reopened and OMT still announces its old ports: the receiver
// reaches another source with audio, or nobody. It must never deliver the
// other source's audio and must find the right one by itself.
static void testStalePort(bool otherAnswers, int times = 2) {
    if (!otherAnswers) times = 1;
    std::printf("[stale port: %s]\n", otherAnswers ? (times > 6 ? "another source with audio answers 7 times (more than the old 6-try limit)"
                                                                : "another source with audio answers twice")
                                                   : "nobody answers the first time");
    const double host = 48000;
    const int block = 256;
    auto good = SenderHandle::acquire("Right", 1), other = SenderHandle::acquire("Other", 1);
    good->prepare(host, block);
    other->prepare(host, block);
    runRealtime(host, block, 0.2, [&](int) {});
    mock::misrouteReceivers(otherAnswers ? "MOCK (Other)" : "", times);
    auto rcv = ReceiverHandle::acquire("MOCK (Right)");
    rcv->prepare(host, block);
    std::vector<float> a(block), b(block), out(block), rec;
    int64_t n = 0;
    double firstAudio = -1;
    // Back-off while another source answers: 0.2, 0.4, 0.8, 1.6, then 3 s, each after
    // 0.25 s of silence in case the news of a redirect is on its way.
    double expectSec = 0;
    for (int k = 1; k <= times && otherAnswers; ++k) expectSec += 0.25 + std::min(200 << std::min(k - 1, 4), 3000) / 1000.0;
    const double runSec = otherAnswers ? std::max(3.0, expectSec + 2.0) : 5.5;
    runRealtime(host, block, runSec, [&](int) {
        for (int i = 0; i < block; ++i) {
            a[i] = static_cast<float>(0.3 * std::sin(2 * kPi * 440.0 * double(n + i) / host));
            b[i] = static_cast<float>(0.3 * std::sin(2 * kPi * 1000.0 * double(n + i) / host));
        }
        const float *pa[1] = {a.data()}, *pb[1] = {b.data()};
        good->write(0, 1, pa, block, host);
        other->write(0, 1, pb, block, host);
        float* o[1] = {out.data()};
        rcv->read(0, 1, o, block, host);
        n += block;
        if (firstAudio < 0 && rms(out) > 0.01) firstAudio = double(n) / host;
        rec.insert(rec.end(), out.begin(), out.end());
    });
    mock::misrouteReceivers("", 0);
    // Amount of the other source's tone in everything received.
    double re = 0, im = 0;
    for (size_t i = 0; i < rec.size(); ++i) {
        re += rec[i] * std::cos(2 * kPi * 1000.0 * double(i) / host);
        im += rec[i] * std::sin(2 * kPi * 1000.0 * double(i) / host);
    }
    const double wrong = 2 * std::sqrt(re * re + im * im) / double(rec.size());
    const std::vector<float> tail(rec.end() - 24000, rec.end());
    std::printf("  audio after %.2f s, %.2f Hz rms %.3f, other source %.5f, %s\n", firstAudio, estimateFreq(tail, host),
                rms(tail), wrong, toString(rcv->status().state));
    CHECK(rcv->status().state == ConnectionState::Connected && std::abs(estimateFreq(tail, host) - 440.0) < 2.0 && rms(tail) > 0.15,
          "right source not received");
    CHECK(wrong < 0.002, "audio of another source delivered (%.5f)", wrong);
    CHECK(firstAudio > 0 && firstAudio < (otherAnswers ? expectSec + 1.0 : 4.0), "too slow: %.2f s", firstAudio);
    if (otherAnswers)
        CHECK(rcv->status().identityMismatches == static_cast<uint64_t>(times), "identityMismatches %llu, expected %d",
              (unsigned long long)rcv->status().identityMismatches, times);
}

// Identity tags written by our senders and how receivers judge them.
static void testIdentityTags() {
    std::printf("[source identity tags]\n");
    using detail::checkSourceIdentity;
    using detail::sourceIdentityTags;
    using detail::PeerIdentity;
    const std::string full = "STUDIO-PC (Mix)";
    const std::string v = std::string("0.1.0") + sourceIdentityTags(full);
    std::printf("  version text: %s\n", v.c_str());
    CHECK(v.find("; name=") != std::string::npos && v.find("; source=") > v.find("; name="), "tag order");
    CHECK(checkSourceIdentity(v, full) == PeerIdentity::Ok, "same source");
    CHECK(checkSourceIdentity(v, "studio-pc (Mix)") == PeerIdentity::Ok, "host written in another case");
    CHECK(checkSourceIdentity(v, "STUDIO-PC.local (MIX)") == PeerIdentity::Ok, "host alias / name case");
    CHECK(checkSourceIdentity(v, "STUDIO-PC (Track 21)") == PeerIdentity::Wrong, "another source of the host");
    CHECK(checkSourceIdentity(v, "STUDIO-PC (Mix 2)") == PeerIdentity::Wrong, "renamed source");
    CHECK(checkSourceIdentity("31.0.0", full) == PeerIdentity::Ok, "sender without tag (OBS, vMix) must pass");
    CHECK(checkSourceIdentity("", full) == PeerIdentity::Ok, "empty version must pass");
    CHECK(checkSourceIdentity(v, "omt://192.168.1.20:6400") == PeerIdentity::Ok, "omt:// addresses are not checked");
    const std::string acc = "PC (Fase ñ y acción)";
    CHECK(checkSourceIdentity("0.1.0" + sourceIdentityTags(acc), acc) == PeerIdentity::Ok, "non-ASCII name");
    // As seen from another program on Windows: lower case and no dots.
    auto seen = [](const char* sent, const char* shown) {
        return checkSourceIdentity("0.1.0" + sourceIdentityTags(sent), shown) == PeerIdentity::Ok;
    };
    CHECK(seen("PC (BATER\xC3\x8D" "A \xC3\x91 1)", "pc (bater\xC3\xAD" "a \xC3\xB1 1)"), "capital letters with accents");
    CHECK(seen("PC (\xD0\x93\xD0\x9E\xD0\x9B\xD0\x9E\xD0\xA1)", "pc (\xD0\xB3\xD0\xBE\xD0\xBB\xD0\xBE\xD1\x81)"), "Cyrillic");
    CHECK(seen("PC (\xE1\xBA\xA4m)", "pc (\xE1\xBA\xA5m)"), "three byte letters");
    CHECK(seen("PC (Mix v2.0)", "PC (Mix v2-0)"), "dots announced as hyphens");
    CHECK(seen("PC (\xE3\x83\x9C \xF0\x9F\x8E\xB8 \xC3)", "PC (\xE3\x83\x9C \xF0\x9F\x8E\xB8 \xC3)"), "no case, emoji, broken UTF-8");
    CHECK(!seen("PC (Bater\xC3\xAD" "a 1)", "pc (bater\xC3\xAD" "a 2)"), "accents, another source");
    CHECK(!seen("PC (Pa\xC3\xB1o)", "pc (pano)"), "\xC3\xB1 is not n");
    CHECK(detail::announcedName("Mix v2.0") == "Mix v2-0", "dots never reach libomt");
    // Builds of round 2 of Chat 4 wrote only "; source=<hash of the exact full name>"
    // and compared from "; source=" to the end of the text.
    const std::string legacyTag = sourceIdentityTags(full).substr(sourceIdentityTags(full).find("; source="));
    const std::string legacy = "0.1.0" + legacyTag;
    CHECK(checkSourceIdentity(legacy, full) == PeerIdentity::Ok, "legacy tag, same source");
    CHECK(checkSourceIdentity(legacy, "STUDIO-PC (Track 21)") == PeerIdentity::Wrong, "legacy tag, other source");
    CHECK(v.compare(v.find("; source="), std::string::npos, legacyTag) == 0,
          "an older receiver must still accept the new text");
}

// Third-party senders that never send (or briefly lose) their sender
// information must never be blocked or interrupted.
static void testPeerInfo(mock::PeerInfo mode) {
    const bool missing = mode == mock::PeerInfo::Missing;
    std::printf("[sender information %s, host-time reads]\n", missing ? "never received (like some third-party senders)"
                                                                       : "unknown 0.25 s of every 0.5 s while audio flows");
    const double host = 48000;
    const int block = 256;
    auto tx = SenderHandle::acquire(missing ? "NoInfo" : "Flicker", 1);
    tx->prepare(host, block);
    mock::setPeerInfo(mode);
    auto rx = ReceiverHandle::acquire(missing ? "MOCK (NoInfo)" : "MOCK (Flicker)");
    rx->prepare(host, block);
    std::vector<float> a(block), out(block);
    int64_t n = 0;
    double firstAudio = -1;
    uint64_t under0 = 0, resync0 = 0;
    runRealtime(host, block, 4.0, [&](int bi) {
        for (int i = 0; i < block; ++i) a[i] = static_cast<float>(0.3 * std::sin(2 * kPi * 440.0 * double(n + i) / host));
        const float* pa[1] = {a.data()};
        tx->write(0, 1, pa, block, host);
        float* o[1] = {out.data()};
        rx->read(0, 1, o, block, host, HostTime{n, true});
        n += block;
        if (firstAudio < 0 && rms(out) > 0.01) firstAudio = double(n) / host;
        if (bi * block < 1.5 * host) { under0 = rx->status().underruns; resync0 = rx->status().resyncs; }
    });
    mock::setPeerInfo(mock::PeerInfo::Normal);
    const auto st = rx->status();
    std::printf("  audio after %.2f s, %s, underruns after start %llu, resyncs after start %llu, reconnects %llu, mismatches %llu\n",
                firstAudio, toString(st.state), (unsigned long long)(st.underruns - under0),
                (unsigned long long)(st.resyncs - resync0), (unsigned long long)st.reconnects,
                (unsigned long long)st.identityMismatches);
    CHECK(firstAudio > 0 && firstAudio < 0.8, "audio after %.2f s", firstAudio);
    CHECK(st.state == ConnectionState::Connected && st.underruns == under0 && st.resyncs == resync0,
          "audio interrupted while the identity was unknown");
    CHECK(st.reconnects == 0 && st.identityMismatches == 0, "needless reconnection");
}

// The source disappears while the receiver is connected (deleted, or renamed:
// the old name stops existing), stays away past the 3 s retry, and comes back.
static void testSourceGoneDuringRetry() {
    std::printf("[source removed for 4.5 s (receiver retries), then created again]\n");
    const double host = 48000;
    const int block = 256;
    auto tx = SenderHandle::acquire("Comeback", 1);
    tx->prepare(host, block);
    auto rx = ReceiverHandle::acquire("MOCK (Comeback)");
    rx->prepare(host, block);
    std::vector<float> a(block), out(block);
    int64_t n = 0;
    double back = -1, goneAt = -1;
    ConnectionState whileGone = ConnectionState::Connected;
    double rmsWhileGone = 0;
    runRealtime(host, block, 8.0, [&](int bi) {
        const double t = double(bi) * block / host;
        if (t >= 1.5 && goneAt < 0) { tx.reset(); goneAt = t; }
        if (t >= 6.0 && !tx) { tx = SenderHandle::acquire("Comeback", 1); tx->prepare(host, block); }
        for (int i = 0; i < block; ++i) a[i] = static_cast<float>(0.3 * std::sin(2 * kPi * 440.0 * double(n + i) / host));
        if (tx) { const float* pa[1] = {a.data()}; tx->write(0, 1, pa, block, host); }
        float* o[1] = {out.data()};
        rx->read(0, 1, o, block, host);
        n += block;
        if (t > 5.0 && t < 6.0) { whileGone = rx->status().state; rmsWhileGone = std::max(rmsWhileGone, rms(out)); }
        if (t > 6.0 && back < 0 && rms(out) > 0.1) back = t - 6.0;
    });
    const auto st = rx->status();
    std::printf("  while gone: %s, max rms %.3f, reconnects %llu | audio back %.2f s after the source returned\n",
                toString(whileGone), rmsWhileGone, (unsigned long long)st.reconnects, back);
    CHECK(whileGone == ConnectionState::NoSignal && rmsWhileGone == 0.0, "state/silence while the source is gone");
    CHECK(st.reconnects >= 1, "no reconnection attempt");
    CHECK(back >= 0 && back < 1.0, "audio did not come back quickly (%.2f s)", back);
    CHECK(st.state == ConnectionState::Connected, "not connected at the end");
}

// ------------------------------------------------- round 5: source names ---
static void testSourceNames() {
    std::printf("[source names: canonical form, old tags, lookup by spelling] (Unicode tables %s)\n",
                detail::unicodeTablesVersion());
    using detail::canonicalSourceName;
    using detail::checkSourceIdentity;
    using detail::PeerIdentity;
    using detail::resolveSourceAddress;
    using detail::sourceIdentityTags;
    auto seen = [](const std::string& sent, const std::string& shown) {
        return checkSourceIdentity("0.1.0" + sourceIdentityTags(sent), shown) == PeerIdentity::Ok;
    };
    // Letters outside the round-3 table of Chat 4 (it would have blocked these forever).
    CHECK(seen("PC (\xC8\x98OSEA \xC8\x9A" "AR\xC4\x82)", "pc (\xC8\x99osea \xC8\x9B" "ar\xC4\x83)"), "Romanian S/T comma");
    CHECK(seen("PC (\xD4\xB1\xD5\x90)", "pc (\xD5\xA1\xD6\x80)"), "Armenian");
    CHECK(seen("PC (\xE1\x82\xA0)", "pc (\xE2\xB4\x80)"), "Georgian");
    CHECK(seen("PC (\xEF\xBC\xA1\xEF\xBD\x82)", "pc (\xEF\xBD\x81\xEF\xBD\x82)"), "fullwidth");
    CHECK(seen("PC (\xE1\xBA\x9E)", "pc (\xC3\x9F)"), "capital sharp s");
    CHECK(seen("PC (\xC4\xB0stanbul)", "pc (i\xCC\x87stanbul)"), "dotted capital I");
    // NFC and NFD are the same source; mark order does not matter.
    CHECK(seen("PC (Bater\xC3\xAD" "a)", "pc (bateri\xCC\x81" "a)"), "NFC sent, NFD seen");
    CHECK(seen("PC (Bateri\xCC\x81" "a)", "pc (bater\xC3\xAD" "a)"), "NFD sent, NFC seen");
    CHECK(canonicalSourceName("a\xCC\x81\xCC\xA3") == canonicalSourceName("a\xCC\xA3\xCC\x81"), "combining mark order");
    CHECK(seen("PC (\xEB\xB2\xA0\xEC\x9D\xB4\xEC\x8A\xA4)",
               "PC (\xE1\x84\x87\xE1\x85\xA6\xE1\x84\x8B\xE1\x85\xB5\xE1\x84\x89\xE1\x85\xB3)"), "Hangul composed / jamo");
    // Still different sources.
    CHECK(!seen("PC (Pa\xC3\xB1o)", "pc (pano)"), "accent is not dropped");
    CHECK(!seen("PC (\xD0\x93\xD0\xB8\xD1\x82\xD0\xB0\xD1\x80\xD0\xB0)", "pc (\xD0\x91\xD0\xB0\xD1\x81)"), "two Cyrillic names");
    CHECK(!seen("PC (Bater\xC3\xAD" "a 1)", "pc (bater\xC3\xAD" "a 2)"), "numbered names");
    // Invalid UTF-8 is kept byte for byte (same on both sides), never crashes.
    for (const char* bad : {"\xC3", "\xC0\xAF", "\xED\xA0\x80", "\xF5\x80\x80\x80", "x\xFFy", "\xE2\x82"})
        CHECK(canonicalSourceName(bad) == std::string(bad), "invalid UTF-8 changed");
    CHECK(canonicalSourceName("\xC3\x89" "\xC3") == "e\xCC\x81" "\xC3", "valid + truncated");

    // Earlier senders. Build of commit 00bb0b3: "name=" = ASCII lower case of the
    // name, no "id=". Build of Chat 4 round 3: "name=" = its own lower case, no "id=".
    const std::string full = "STUDIO-PC (Mix)";
    const std::string now = "0.1.0" + sourceIdentityTags(full);
    const std::string noId = now.substr(0, now.find("; id=")) + now.substr(now.find("; name="));
    std::printf("  version text: %s\n", now.c_str());
    CHECK(now.find("; id=") < now.find("; name=") && now.find("; name=") < now.find("; source="), "tag order");
    CHECK(checkSourceIdentity(noId, "studio-pc (MIX)") == PeerIdentity::Ok, "sender without id=, same source");
    CHECK(checkSourceIdentity(noId, "STUDIO-PC (Track 21)") == PeerIdentity::Wrong, "sender without id=, other source");
    const std::string accName = "PC (BATER\xC3\x8D" "A \xC3\x91)";
    const std::string accNow = "0.1.0" + sourceIdentityTags(accName);
    const std::string accChat4 = accNow.substr(0, accNow.find("; id=")) + accNow.substr(accNow.find("; name="));
    CHECK(checkSourceIdentity(accChat4, "pc (bater\xC3\xAD" "a \xC3\xB1)") == PeerIdentity::Ok,
          "Chat 4 round 3 sender seen in lower case");

    // Lookup by spelling (the pending item of Chat 4).
    const std::vector<std::string> list = {"pc (bater\xC3\xAD" "a)", "pc (bajo)", "PC (Mix v2-0)", "PC (Dup)", "PC (DUP)"};
    CHECK(resolveSourceAddress("PC (Bater\xC3\xAD" "a)", list) == list[0], "case of a non-ASCII name");
    CHECK(resolveSourceAddress("PC (Bateri\xCC\x81" "a)", list) == list[0], "NFD saved name");
    CHECK(resolveSourceAddress("PC (Mix v2.0)", list) == list[2], "dot in a saved name");
    CHECK(resolveSourceAddress("pc (bajo)", list) == "pc (bajo)", "exact name wins");
    CHECK(resolveSourceAddress("pc (dup)", list) == "pc (dup)", "ambiguous: unchanged");
    CHECK(resolveSourceAddress("PC (Voz)", list) == "PC (Voz)", "not listed: unchanged");
    CHECK(resolveSourceAddress("omt://10.0.0.2:6400", list) == "omt://10.0.0.2:6400", "omt:// untouched");
    CHECK(sourceNameKey("Mix 2.0") == sourceNameKey("mix 2-0") &&
              sourceNameKey("Bater\xC3\xAD" "a") == sourceNameKey("BATER\xC3\x8D" "A") &&
              sourceNameKey("Bajo") != sourceNameKey("Bajo 2"),
          "sourceNameKey");
}

// In the program that creates a source with accents, libomt lists it twice: as
// written and as Windows announces it to everybody (lower case).
static void testRepeatedSources() {
    std::printf("[source listed twice: as written and in lower case]\n");
    using List = std::vector<std::string>;
    using detail::resolveSourceAddress;
    using detail::withoutRepeatedSources;
    const std::string bat = "PC (Bater\xC3\xAD" "a)", batLow = "pc (bater\xC3\xAD" "a)", batNfd = "PC (Bateri\xCC\x81" "a)",
                      batUp = "PC (BATER\xC3\x8D" "A)", batOther = "NOTEBOOK (Bater\xC3\xAD" "a)",
                      batOtherLow = "notebook (bater\xC3\xAD" "a)";
    const auto keeps = [](const List& in, const List& want) { return withoutRepeatedSources(in) == want; };
    CHECK(keeps({bat, "PC (Voz)", batLow}, {bat, "PC (Voz)"}) && keeps({batLow, "PC (Voz)", bat}, {"PC (Voz)", bat}),
          "one entry, the one with capitals, in any order");
    CHECK(keeps({batLow}, {batLow}), "only the lower-case one (source of another program)");
    CHECK(keeps({bat, batLow, batOther, batOtherLow}, {bat, batOther}), "same name on two computers: both stay");
    CHECK(keeps({bat, batOtherLow}, {bat, batOtherLow}), "same name, the other computer in lower case: both stay");
    CHECK(keeps({"PC (Mix)", "PC (MIX)", "pc (mix)"}, {"PC (Mix)", "PC (MIX)", "pc (mix)"}), "ASCII names: untouched");
    CHECK(keeps({bat, batUp}, {bat, batUp}) && keeps({bat, batUp, batLow}, {bat, batUp}), "two spellings with capitals: both stay");
    CHECK(keeps({bat, batNfd, batLow}, {bat}), "NFC and NFD of the same text");
    const std::string dot = "PC (Bater\xC3\xAD" "a 2.0)", dash = "PC (Bater\xC3\xAD" "a 2-0)", dashLow = "pc (bater\xC3\xAD" "a 2-0)";
    CHECK(keeps({dot, dash, dashLow}, {dot, dash}) && keeps({dot, dashLow}, {dot, dashLow}), "\".\" and \"-\" are not joined");
    CHECK(keeps({"PC (\xD0\x93\xD0\xBE\xD0\xBB)", "pc (\xD0\xB3\xD0\xBE\xD0\xBB)"}, {"PC (\xD0\x93\xD0\xBE\xD0\xBB)"}), "Cyrillic");
    CHECK(keeps({"PC (\xE3\x83\x9C\xC3)", "pc (\xE3\x83\x9C\xC3)"}, {"PC (\xE3\x83\x9C\xC3)"}), "letters without case, broken UTF-8");
    CHECK(keeps({}, {}), "empty list");

    // Lookup with both forms listed.
    CHECK(resolveSourceAddress(batNfd, {batLow, bat}) == bat, "saved in NFD");
    CHECK(resolveSourceAddress(batUp, {bat, batLow}) == bat, "saved with other capitals");
    CHECK(resolveSourceAddress(batLow, {bat, batLow}) == batLow && resolveSourceAddress(bat, {bat, batLow}) == bat, "exact name wins");
    CHECK(resolveSourceAddress(dot, {dash, dashLow}) == dash, "saved with a dot");
    CHECK(resolveSourceAddress("pc (BATER\xC3\x8D" "A 2.0)", {dash, dashLow, dot}) == dot, "same dots first");
    CHECK(resolveSourceAddress(batNfd, {batUp, "PC (bATER\xC3\xAD" "A)"}) == batNfd, "really ambiguous: unchanged");
    CHECK(resolveSourceAddress(batNfd, {batOther, batOtherLow}) == batNfd, "another computer: unchanged");

    // Whole path: the virtual source plays the lower-case entry of Windows.
    {
        auto tx = SenderHandle::acquire("Bater\xC3\xAD" "a", 1);
        tx->prepare(48000, 480);
        const std::string own = "MOCK (Bater\xC3\xAD" "a)", low = "mock (bater\xC3\xAD" "a)";
        mock::setRedirect(low, own);
        std::vector<float> in(480), out(480);
        runRealtime(48000, 480, 0.3, [&](int) {  // both forms listed before the receivers look
            const float* p[1] = {in.data()};
            tx->write(0, 1, p, 480, 48000);
        });
        auto rx = ReceiverHandle::acquire("MOCK (Bateri\xCC\x81" "a)");  // project saved in NFD
        auto rxLow = ReceiverHandle::acquire(low);                       // project saved with the other entry
        rx->prepare(48000, 480);
        rxLow->prepare(48000, 480);
        double level = 0, levelLow = 0;
        int ownListed = 0, lowListed = 0;
        int64_t n = 0;
        runRealtime(48000, 480, 1.5, [&](int) {
            for (float& v : in) v = static_cast<float>(0.3 * std::sin(2 * kPi * 440.0 * double(n++) / 48000));
            const float* p[1] = {in.data()};
            tx->write(0, 1, p, 480, 48000);
            float* o[1] = {out.data()};
            rxLow->read(0, 1, o, 480, 48000);
            levelLow = rms(out);
            rx->read(0, 1, o, 480, 48000);
            level = rms(out);
        });
        for (const auto& s : listSources()) ownListed += s == own, lowListed += s == low;
        std::printf("  listed: own %d, lower case %d | NFD opened \"%s\" rms %.2f | lower case rms %.2f\n", ownListed, lowListed,
                    rx->status().openedAs.c_str(), level, levelLow);
        CHECK(ownListed == 1 && lowListed == 0, "listSources");
        CHECK(rx->status().openedAs == own && level > 0.15, "receiver saved in NFD");
        CHECK(rxLow->status().openedAs == low && levelLow > 0.15, "receiver saved with the entry that is no longer shown");
    }
    mock::clearRedirects();
}

// End to end with the mock: the sender announces "." as "-", two spellings of
// one announced name share one source, and a receiver saved with another
// spelling finds it.
static void testSourceNamesEndToEnd() {
    std::printf("[source names end to end: \"Bater\xC3\xAD" "a v1.0\" announced, receiver saved as \"BATER\xC3\x8D" "A V1.0\"]\n");
    const double host = 48000;
    const int block = 256;
    auto a = SenderHandle::acquire("Bater\xC3\xAD" "a v1.0", 2);
    auto b = SenderHandle::acquire("Bater\xC3\xAD" "a v1-0", 2);  // same announced name: same source
    a->prepare(host, block);
    b->prepare(host, block);
    auto rx = ReceiverHandle::acquire("MOCK (BATER\xC3\x8D" "A V1.0)");
    rx->prepare(host, block);
    std::vector<float> s0(block), s1(block), o0(block), o1(block);
    int64_t n = 0;
    double firstAudio = -1;
    runRealtime(host, block, 2.0, [&](int) {
        for (int i = 0; i < block; ++i) {
            s0[i] = static_cast<float>(0.3 * std::sin(2 * kPi * 440.0 * double(n + i) / host));
            s1[i] = static_cast<float>(0.3 * std::sin(2 * kPi * 660.0 * double(n + i) / host));
        }
        const float* pa[1] = {s0.data()};
        const float* pb[1] = {s1.data()};
        a->write(0, 1, pa, block, host);
        b->write(1, 1, pb, block, host);
        float* d[2] = {o0.data(), o1.data()};
        rx->read(0, 2, d, block, host);
        n += block;
        if (firstAudio < 0 && rms(o0) > 0.1) firstAudio = double(n) / host;
    });
    const auto ss = a->status();
    const auto rs = rx->status();
    std::printf("  sender name \"%s\", address \"%s\", contributors %d | receiver opened \"%s\", %s, audio after %.2f s, ch1 rms %.3f ch2 rms %.3f\n",
                ss.name.c_str(), ss.address.c_str(), ss.contributors, rs.openedAs.c_str(), toString(rs.state), firstAudio,
                rms(o0), rms(o1));
    CHECK(ss.name == "Bater\xC3\xAD" "a v1-0" && ss.address == "MOCK (Bater\xC3\xAD" "a v1-0)", "announced name");
    CHECK(ss.contributors == 2, "two spellings must share one source");
    CHECK(rs.openedAs == "MOCK (Bater\xC3\xAD" "a v1-0)" && rs.state == ConnectionState::Connected, "lookup by spelling");
    CHECK(rms(o0) > 0.15 && rms(o1) > 0.15, "audio of both spellings");
}

// ---- OMT routing (omt_send_setredirect) -------------------------------------

/// Three sources with our tag (440, 1000 and 1500 Hz) and a receiver of the
/// virtual source "MOCK (Router)". Finds which one is heard, block by block.
struct RoutingRig {
    static constexpr double host = 48000;
    static constexpr int block = 480;
    const double freq[3] = {440, 1000, 1500};
    std::shared_ptr<SenderHandle> tx[3];
    std::shared_ptr<ReceiverHandle> rx;
    std::vector<float> buf = std::vector<float>(block), out = std::vector<float>(block);
    int64_t n = 0;
    double heardMs[3] = {};  // per source, since the last run()
    double silentMs = 0, first[3] = {};

    RoutingRig() {
        const char* names[3] = {"Voz", "Guitarra", "Intruso"};
        for (int s = 0; s < 3; ++s) {
            tx[s] = SenderHandle::acquire(names[s], 1);
            tx[s]->prepare(host, block);
        }
    }
    ~RoutingRig() {
        rx.reset();
        mock::clearRedirects();
        mock::setRedirectNewsDelayMs(0);
        mock::misrouteReceivers("", 0);
    }
    void listen(const char* source = "MOCK (Router)") {
        rx.reset();
        rx = ReceiverHandle::acquire(source);
        rx->prepare(host, block);
    }
    void run(double sec) {
        silentMs = 0;
        for (int s = 0; s < 3; ++s) heardMs[s] = 0, first[s] = -1;
        runRealtime(host, block, sec, [&](int b) {
            for (int s = 0; s < 3; ++s) {
                for (int i = 0; i < block; ++i) buf[i] = float(0.3 * std::sin(2 * kPi * freq[s] * double(n + i) / host));
                const float* p[1] = {buf.data()};
                tx[s]->write(0, 1, p, block, host);
            }
            float* o[1] = {out.data()};
            rx->read(0, 1, o, block, host);
            n += block;
            bool any = false;
            for (int s = 0; s < 3; ++s) {
                double re = 0, im = 0;
                for (int i = 0; i < block; ++i) {
                    const double w = 0.5 - 0.5 * std::cos(2 * kPi * i / block);  // Hann: no leakage between tones
                    re += w * out[i] * std::cos(2 * kPi * freq[s] * i / host);
                    im += w * out[i] * std::sin(2 * kPi * freq[s] * i / host);
                }
                if (4 * std::sqrt(re * re + im * im) / block < 0.02) continue;
                any = true;
                heardMs[s] += 1000.0 * block / host;
                if (first[s] < 0) first[s] = b * block / host;
            }
            if (!any) silentMs += 1000.0 * block / host;
        });
    }
    void print(const char* what) const {
        const auto st = rx->status();
        std::printf("  %-44s heard %4.0f / %4.0f / %4.0f ms, silence %4.0f ms, %s, mismatches %llu, reconnects %llu, to \"%s\"\n",
                    what, heardMs[0], heardMs[1], heardMs[2], silentMs, toString(st.state),
                    (unsigned long long)st.identityMismatches, (unsigned long long)st.reconnects, st.redirectedTo.c_str());
    }
};

// A virtual source sends the receiver to an OMT Send with another name: it must
// be heard at once, whatever arrives first (the move or the news of it).
static void testRedirect(int newsDelayMs) {
    std::printf("[redirect to an OMT Send, news %+d ms from the move]\n", newsDelayMs);
    RoutingRig r;
    mock::setRedirectNewsDelayMs(newsDelayMs);
    mock::setRedirect("MOCK (Router)", "MOCK (Voz)");
    r.listen();
    r.run(1.5);
    r.print("connect -> Voz");
    CHECK(r.first[0] >= 0 && r.first[0] < 0.5, "audio after %.2f s", r.first[0]);
    CHECK(r.heardMs[1] == 0 && r.heardMs[2] == 0, "another source was heard");
    CHECK(r.rx->status().redirectedTo == "MOCK (Voz)" && r.rx->status().source == "MOCK (Router)", "redirectedTo");

    // Destination changed live, several times.
    mock::setRedirect("MOCK (Router)", "MOCK (Guitarra)");
    r.run(1.5);
    r.print("live -> Guitarra");
    CHECK(r.first[1] >= 0 && r.first[1] < 0.6 && r.silentMs < 500 && r.heardMs[2] == 0, "live change");
    CHECK(r.rx->status().redirectedTo == "MOCK (Guitarra)", "redirectedTo after a live change");
    mock::setRedirect("MOCK (Router)", "MOCK (Voz)");
    r.run(1.5);
    r.print("live -> Voz again");
    CHECK(r.first[0] >= 0 && r.first[0] < 0.6 && r.silentMs < 500, "back to the first destination");
    const auto st = r.rx->status();
    CHECK(st.state == ConnectionState::Connected && st.identityMismatches == 0 && st.reconnects == 0, "loop or needless reconnection");
}

static void testRedirectOther() {
    std::printf("[redirect: source without tag, chain, fast changes, no destination]\n");
    RoutingRig r;
    mock::setRedirect("MOCK (Router)", "MOCK (Tone 2ch 48k)");
    r.listen();
    r.run(1.0);
    CHECK(r.rx->status().state == ConnectionState::Connected && r.rx->numChannels() == 2 && rms(r.out) > 0.1, "untagged destination");
    mock::setRedirect("MOCK (Second router)", "MOCK (Guitarra)");
    mock::setRedirect("MOCK (Router)", "MOCK (Second router)");
    r.run(1.5);
    r.print("through a second router -> Guitarra");
    CHECK(r.heardMs[1] > 900 && r.rx->status().redirectedTo == "MOCK (Guitarra)", "chain");
    for (int i = 0; i < 12; ++i) {
        mock::setRedirect("MOCK (Router)", i % 2 ? "MOCK (Voz)" : "MOCK (Guitarra)");
        r.run(0.1);
    }
    r.run(1.5);
    r.print("12 changes in 1.2 s, last -> Voz");
    CHECK(r.heardMs[0] > 900 && r.heardMs[2] == 0 && r.rx->status().redirectedTo == "MOCK (Voz)", "fast changes");
    mock::setRedirect("MOCK (Router)", "");
    r.run(1.5);
    r.print("destination removed");
    CHECK(r.heardMs[0] < 200 && r.rx->status().state == ConnectionState::NoSignal && r.rx->status().redirectedTo.empty(), "no destination");
    mock::setRedirect("MOCK (Router)", "MOCK (Guitarra)");
    r.run(1.5);
    r.print("destination again -> Guitarra");
    CHECK(r.first[1] >= 0 && r.first[1] < 0.6, "destination set again");
    CHECK(r.rx->status().identityMismatches == 0 && r.rx->status().reconnects == 0, "loop or needless reconnection");

    // libomt 1.0.0.19 ignores every redirect after a first empty one.
    mock::setRedirect("MOCK (Router)", "");
    r.listen();
    r.run(1.0);
    mock::setRedirect("MOCK (Router)", "MOCK (Voz)");
    r.run(1.5);
    r.print("connected before the first destination");
    CHECK(r.first[0] >= 0 && r.first[0] < 0.6, "redirect lost by libomt: audio after %.2f s", r.first[0]);

    // ... and sometimes says that it follows a change but stays where it was. The
    // old destination has no tag here: its identity cannot reveal it.
    mock::failToFollowRedirects(1);
    mock::setRedirect("MOCK (Router)", "MOCK (Tone 2ch 48k)");
    r.listen();
    r.run(1.0);
    CHECK(r.rx->numChannels() == 2 && rms(r.out) > 0.1, "first destination");
    mock::setRedirect("MOCK (Router)", "MOCK (Guitarra)");
    r.run(1.5);
    r.print("change not followed by libomt -> Guitarra");
    CHECK(r.first[1] >= 0 && r.first[1] < 0.6 && r.rx->status().redirectedTo == "MOCK (Guitarra)", "change not followed");
}

// The redirect is legitimate but the DESTINATION has a stale port: another
// source answers there. Its audio must never be heard.
static void testRedirectStalePort() {
    std::printf("[redirect to a source with a stale port]\n");
    RoutingRig r;
    mock::setRedirect("MOCK (Router)", "MOCK (Voz)");
    mock::misrouteReceivers("MOCK (Intruso)", 2);
    r.listen();
    r.run(3.5);
    r.print("connect, 2 wrong answers");
    CHECK(r.heardMs[2] == 0 && r.heardMs[0] > 1000 && r.rx->status().identityMismatches == 2, "stale port behind a redirect");
    mock::misrouteReceivers("MOCK (Intruso)", 1);
    mock::setRedirect("MOCK (Router)", "MOCK (Guitarra)");
    r.run(3.0);
    r.print("live change, 1 wrong answer");
    CHECK(r.heardMs[2] == 0 && r.heardMs[1] > 1000 && r.rx->status().identityMismatches == 3, "stale port after a live change");
    // Without redirect, a renamed or reused source is still refused.
    mock::misrouteReceivers("MOCK (Voz)", 1000);
    r.listen("MOCK (Guitarra)");
    r.run(2.0);
    r.print("no redirect, port taken by Voz");
    CHECK(r.heardMs[0] == 0 && r.heardMs[2] == 0 && r.rx->status().identityMismatches >= 2 && r.rx->status().redirectedTo.empty(),
          "a reused port must be refused");
}

static void testRedirectTracker() {
    std::printf("[redirect tracker: libomt log lines]\n");
    using detail::PeerIdentity;
    using detail::RedirectTracker;
    const auto say = [](const std::string& s) { RedirectTracker::onLogLine(s.c_str()); };
    const auto by = [](const std::string& full) { return "0.1.1" + detail::sourceIdentityTags(full); };
    const std::string T = "24/12/2026 10:43:08,[OMTReceive],";
    auto a = RedirectTracker::create("PC (Router 1)");
    auto b = RedirectTracker::create("PC (Router 2)");
    CHECK(a->check(by("PC (Voz)"), nullptr) == PeerIdentity::Wrong, "no redirect: refused");
    // Not redirects of ours.
    say("24/12/2026 10:43:08,[OMTRedirect],Redirecting PC (Router 1) to PC (Voz) and monitoring for updates from PC (Router 1)");
    say("24/12/2026 10:43:08,[OMTMetadata],Invalid XML: ,[OMTReceive],First redirect of PC (Router 1) to PC (Voz)");
    say(T + "Reconnect: PC (Voz)");
    say(T + "First redirect of PC (Router 10) to PC (Voz)");
    say(T + "Skipping redirect to PC (Voz) due to existing side channel.");
    say("");
    say("[OMTReceive],First redirect of PC (Router 1) to PC (Voz)");
    RedirectTracker::onLogLine(nullptr);
    CHECK(a->changes() == 0 && a->target().empty() && !a->lost(), "unrelated lines");
    // Other date formats; a name with " to ".
    say("2026-12-24 10.43.08 p. m.,[OMTReceive],First redirect of PC (Router 1) to PC (Voz to Mix)");
    CHECK(a->target() == "PC (Voz to Mix)" && a->changes() == 1 && b->changes() == 0, "first redirect: \"%s\"", a->target().c_str());
    CHECK(a->check(by("PC (Voz to Mix)"), nullptr) == PeerIdentity::Ok, "target accepted");
    CHECK(a->check(by("PC (Otra)"), nullptr) == PeerIdentity::Wrong, "another source at the target's port refused");
    CHECK(a->check("31.0.0", nullptr) == PeerIdentity::Ok, "target without tag accepted");
    CHECK(a->check(by("PC (Router 1)"), nullptr) == PeerIdentity::Pending, "the source before the move, just after it");
    say(T + "Redirecting PC (Router 1) to OTRO-PC (Bajo)");
    CHECK(a->check(by("OTRO-PC (Bajo)"), nullptr) == PeerIdentity::Ok &&
              a->check(by("PC (Voz to Mix)"), nullptr) == PeerIdentity::Pending, "live change to another computer");
    say(T + "Redirecting PC (Router 1) to OTRO-PC (Bajo)");
    CHECK(a->changes() == 2, "repeated line");
    say(T + "Redirecting PC (Router 1) to omt://10.0.0.5:6400");
    CHECK(a->check(by("X (Y)"), nullptr) == PeerIdentity::Ok, "omt:// target cannot be checked");
    say(T + "Redirecting PC (Router 1) to ");
    CHECK(a->target().empty() && a->changes() == 4 && a->check(by("PC (Router 1)"), nullptr) == PeerIdentity::Ok, "no destination");
    say(T + "Skipping redirect to PC (Voz) due to existing side channel.");
    CHECK(!a->lost(), "normal skip");
    say(T + "First redirect of PC (Router 2) to ");
    CHECK(!b->lost() && b->changes() == 0, "first redirect empty");
    say(T + "Skipping redirect to  due to existing side channel.");
    CHECK(!b->lost(), "empty skip");
    say(T + "Skipping redirect to PC (Voz) due to existing side channel.");
    CHECK(b->lost() && !a->lost(), "lost redirect");
    auto side = RedirectTracker::create("PC (Router 3)");
    say(T + "First redirect of PC (Router 3) to PC (Voz)");
    say(T + "First redirect of PC (Router 3) to PC (Voz)");
    CHECK(!side->lost() && side->changes() == 1, "broken side connection, no change yet");
    say(T + "Redirecting PC (Router 3) to PC (Bajo)");
    CHECK(side->lost(), "broken side connection: change not followed");
    // Windows: log text in the ANSI code page. Here: Latin-1, the rest as "?".
    RedirectTracker::setLogEncodingForTests(
        [](const std::string& s) {
            std::string o;
            for (size_t i = 0; i < s.size(); ++i) {
                const auto c = static_cast<unsigned char>(s[i]);
                if (c < 0x80) o += s[i];
                else if (c == 0xC3 && i + 1 < s.size()) o += static_cast<char>(static_cast<unsigned char>(s[++i]) + 0x40);
                else if (c >= 0xC0) o += '?';
            }
            return o;
        },
        [](const std::string& s) {
            std::string o;
            for (char ch : s) {
                const auto c = static_cast<unsigned char>(ch);
                if (c < 0x80) { o += ch; continue; }
                o += static_cast<char>(0xC0 | (c >> 6));
                o += static_cast<char>(0x80 | (c & 0x3F));
            }
            return o;
        });
    auto w = RedirectTracker::create("PC (Mon\xC3\xADtor)");
    say(T + "First redirect of PC (Mon\xEDtor) to PC (Bater\xED" "a)");
    CHECK(w->target() == "PC (Bater\xC3\xAD" "a)" && w->check(by("PC (Bater\xC3\xAD" "a)"), nullptr) == PeerIdentity::Ok, "ANSI log text");
    const std::string golos = "PC (\xD0\x93\xD0\xBE\xD0\xBB\xD0\xBE\xD1\x81)", other = "PC (\xD0\x91\xD0\xB0\xD1\x81)";
    const RedirectTracker::Discover list = [&] { return std::vector<std::string>{"PC (Voz)", other, golos}; };
    say(T + "Redirecting PC (Mon\xEDtor) to PC (\?\?\?\?\?)");
    CHECK(w->check(by(other), list) == PeerIdentity::Wrong, "lost characters: another source still refused");
    CHECK(w->check(by(golos), list) == PeerIdentity::Ok && w->target() == golos, "lost characters: name recovered from the list");
    RedirectTracker::setLogEncodingForTests(nullptr, nullptr);
}

int main(int argc, char** argv) {
#ifdef _WIN32
    timeBeginPeriod(1);  // like a DAW: the default timer (15.6 ms on some PCs) is too coarse for real time
#endif
    const bool quick = argc > 1 && std::strcmp(argv[1], "quick") == 0;
    // Optional: omtaudio_core_tests quick|full <text> runs only the real-time tests whose name contains <text>.
    const std::string only = argc > 2 ? argv[2] : "";
    auto want = [&](const char* name) { return only.empty() || std::string(name).find(only) != std::string::npos; };
    setBackend(BackendKind::Mock);
    std::printf("omtaudio %s, backend: %s\n", versionString(), backendInfo().description.c_str());

    if (want("testCycleClockPacking")) testCycleClockPacking();
    if (want("testResampler")) testResampler(ResamplerQuality::High, 48000, 44100);
    if (want("testResampler")) testResampler(ResamplerQuality::High, 44100, 48000);
    if (want("testResampler")) testResampler(ResamplerQuality::High, 96000, 48000);
    if (want("testResampler")) testResampler(ResamplerQuality::Medium, 48000, 44100);
    if (want("testResampler")) testResampler(ResamplerQuality::Linear, 48000, 44100);
    if (want("testResamplerCorrection")) testResamplerCorrection();

    auto sources = listSources();
    std::printf("[discovery] %zu sources\n", sources.size());
    CHECK(sources.size() >= 5, "mock test sources missing");
    std::string h, n;
    CHECK(splitSourceName("STUDIO-PC (Master Mix)", h, n) && h == "STUDIO-PC" && n == "Master Mix", "split");

    if (want("testMockReceive")) testMockReceive(48000, "MOCK (Tone 8ch 48k)", 8, quick ? 2.0 : 3.0);
    if (want("testSampleRateConversionReceive") && !quick) testSampleRateConversionReceive();
    if (want("testDrift")) testDrift(+500, quick ? 8.0 : 12.0);
    if (want("testDrift") && !quick) testDrift(-500, 12.0);
    if (want("testSenderAggregation")) testSenderAggregation(2.0);
    if (want("testHostTimeAnticipative")) testHostTimeAnticipative();
    if (want("testHostTimeSeekLoop")) testHostTimeSeekLoop();
    if (want("testHostTimeTransportStop")) testHostTimeTransportStop();
    if (want("testHostTimeSender")) testHostTimeSender();
    if (want("testPauseAfterConnect")) testPauseAfterConnect(30);
    if (want("testPauseAfterConnect")) testPauseAfterConnect(60);
    if (want("testPauseAfterConnect")) testPauseAfterConnect(100);
    if (want("testReaderStall")) testReaderStall(true);
    if (want("testReaderStall")) testReaderStall(false);
    if (want("testEffectiveTarget")) testEffectiveTarget();
    if (want("testLiveTarget")) testLiveTarget();
    if (want("testStalePort")) testStalePort(true);
    if (want("testStalePort")) testStalePort(false);
    if (want("testStalePort")) testStalePort(true, 7);
    if (want("testIdentityTags")) testIdentityTags();
    if (want("testPeerInfo")) testPeerInfo(mock::PeerInfo::Missing);
    if (want("testPeerInfo")) testPeerInfo(mock::PeerInfo::Flicker);
    if (want("testSourceGoneDuringRetry")) testSourceGoneDuringRetry();
    if (want("testSourceNames")) testSourceNames();
    if (want("testRepeatedSources")) testRepeatedSources();
    if (want("testSourceNamesEndToEnd")) testSourceNamesEndToEnd();
    if (want("testRedirectTracker")) testRedirectTracker();
    for (int d : {0, 100, -100})
        if (want("testRedirect")) testRedirect(d);
    if (want("testRedirectOther")) testRedirectOther();
    if (want("testRedirectStalePort")) testRedirectStalePort();

    std::printf(gFailures ? "\n%d FAILURE(S)\n" : "\nALL TESTS PASSED\n", gFailures);
    return gFailures ? 1 : 0;
}
