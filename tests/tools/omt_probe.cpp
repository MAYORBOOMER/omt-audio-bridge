// SPDX-License-Identifier: MIT
// omt_probe: receives an OMT source through the core, simulating an audio
// device, and measures latency, dropouts and clock drift. See tests/README.md.
#include <memory>
#include <mutex>

#include "analyzer.h"
#include "generator_loop.h"
#if defined(_WIN32)
#include "libomt.h"
#endif

using namespace omttools;

static const char* kHelp =
    "omt_probe - receive an OMT source and measure it\n"
    "  --list             list the sources on the network and exit\n"
    "  --source \"HOST (Name)\"   exact name, omt://host:port, or a unique part of the name\n"
    "  --channels N       channels to read (default: all in the source)\n"
    "  --first N          first channel, from 1 (default 1)\n"
    "  --rate HZ --block N       simulated audio device (default 48000 / 512)\n"
    "  --ppm X            simulated clock error of this device\n"
    "  --target MS        latency target of the receiver (default 40)\n"
    "  --seconds S        measuring time after connecting (default 30; 0 = until Ctrl+C)\n"
    "  --warmup S         seconds ignored after connecting (default 3)\n"
    "  --wait S           how long to wait for the source (default 15)\n"
    "  --any              any source (OBS, vMix): no test signal, only levels and gaps\n"
    "  --expect-drops     reconnection test: gaps are fine, but audio must come back\n"
    "  --max-latency MS   fail above this mean latency (default 0 = do not check)\n"
    "  --max-speed PPM    fail if the pitch is ever off by more than this (default 0 = do not check)\n"
    "  --retarget MS      change the latency target live, 5 s after the warm-up: expects one jump\n"
    "  --csv FILE         one line per second\n"
    "  --wav FILE         record what was received (32-bit float)\n"
    "  --mock             mock backend; --self-test  generator + probe over the mock\n"
    "  --loopback         generator + probe in this process over the real libomt\n"
    "  --verbose          print the core log\n"
    "  --peer             print the sender information and check our identity marks (Windows)\n"
    "Exit code: 0 pass, 1 fail, 2 bad arguments, 3 libomt or source not available\n";

namespace {

class WavWriter {
public:
    bool open(const std::string& path, int channels, int rate) {
        f_ = std::fopen(path.c_str(), "wb");
        ch_ = channels;
        rate_ = rate;
        if (f_) header();
        return f_ != nullptr;
    }
    void write(const float* const* p, int n) {
        // A classic WAV cannot pass 4 GB; stop a little earlier.
        if (!f_ || bytes_ > 0xF0000000ull) return;
        inter_.resize(static_cast<size_t>(n * ch_));
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < ch_; ++c) inter_[static_cast<size_t>(i * ch_ + c)] = p[c][i];
        bytes_ += 4 * std::fwrite(inter_.data(), 4, inter_.size(), f_);
    }
    ~WavWriter() {
        if (!f_) return;
        std::fseek(f_, 0, SEEK_SET);
        header();
        std::fclose(f_);
    }

private:
    void u32(uint32_t v) { std::fwrite(&v, 4, 1, f_); }
    void u16(uint16_t v) { std::fwrite(&v, 2, 1, f_); }
    void header() {
        std::fwrite("RIFF", 1, 4, f_);
        u32(static_cast<uint32_t>(36 + bytes_));
        std::fwrite("WAVEfmt ", 1, 8, f_);
        u32(16);
        u16(3);
        u16(static_cast<uint16_t>(ch_));
        u32(static_cast<uint32_t>(rate_));
        u32(static_cast<uint32_t>(rate_ * ch_ * 4));
        u16(static_cast<uint16_t>(ch_ * 4));
        u16(32);
        std::fwrite("data", 1, 4, f_);
        u32(static_cast<uint32_t>(bytes_));
    }
    std::FILE* f_ = nullptr;
    int ch_ = 0, rate_ = 0;
    uint64_t bytes_ = 0;
    std::vector<float> inter_;
};

/// Exact name, or the only source containing `want`. Empty if none (yet).
std::string findSource(const std::string& want, std::string& why) {
    if (want.rfind("omt://", 0) == 0) return want;
    const auto all = omtaudio::listSources();
    std::vector<std::string> hits;
    for (const auto& s : all) {
        if (s == want) return s;
        if (s.find(want) != std::string::npos) hits.push_back(s);
    }
    if (hits.size() == 1) return hits[0];
    why = hits.empty() ? "source not found: " + want : "several sources match \"" + want + "\"; use the full name";
    return {};
}

std::string num(double v, const char* fmt) {
    if (std::isnan(v)) return "-";
    char b[32];
    std::snprintf(b, sizeof b, fmt, v);
    return b;
}

#if defined(_WIN32)
/// Asks libomt itself, outside the core, who is sending. Returns false if the
/// version text is not "x.y.z; name=<16 hex>; source=<16 hex>".
bool checkPeer(const std::string& source) {
    HMODULE lib = GetModuleHandleW(L"libomt.dll");  // already loaded by the core
    const auto create = lib ? reinterpret_cast<decltype(&omt_receive_create)>(GetProcAddress(lib, "omt_receive_create")) : nullptr;
    const auto destroy = lib ? reinterpret_cast<decltype(&omt_receive_destroy)>(GetProcAddress(lib, "omt_receive_destroy")) : nullptr;
    const auto getInfo = lib ? reinterpret_cast<decltype(&omt_receive_getsenderinformation)>(
                                   GetProcAddress(lib, "omt_receive_getsenderinformation")) : nullptr;
    if (!create || !destroy || !getInfo) {
        std::printf("peer:    cannot ask libomt\n");
        return false;
    }
    omt_receive_t* rx = create(source.c_str(), OMTFrameType_Audio, OMTPreferredVideoFormat_UYVY, OMTReceiveFlags_None);
    OMTSenderInfo info{};
    for (int i = 0; rx && i < 60 && !info.ProductName[0]; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        getInfo(rx, &info);
    }
    if (rx) destroy(rx);
    const std::string v = info.Version;
    std::printf("peer:    product \"%s\", manufacturer \"%s\", version \"%s\"\n", info.ProductName, info.Manufacturer, v.c_str());
    const size_t n = v.find("; name="), s = v.find("; source=");
    auto hex16 = [&](size_t at) {
        return v.size() >= at + 16 && v.substr(at, 16).find_first_not_of("0123456789abcdef") == std::string::npos;
    };
    return n != std::string::npos && s == n + 23 && v.size() == s + 25 && hex16(n + 7) && hex16(s + 9);
}
#else
bool checkPeer(const std::string&) { return true; }
#endif

struct Stats {
    double sum = 0, lo = 1e300, hi = -1e300;
    int n = 0;
    void add(double v) {
        if (std::isnan(v)) return;
        sum += v;
        lo = std::min(lo, v);
        hi = std::max(hi, v);
        ++n;
    }
    double mean() const { return n ? sum / n : std::nan(""); }
};

}  // namespace

int main(int argc, char** argv) {
    installStopHandler();
    Args a(utf8Args(argc, argv),
           {"--source", "--channels", "--first", "--rate", "--block", "--ppm", "--target", "--seconds", "--warmup",
            "--wait", "--max-latency", "--max-speed", "--retarget", "--csv", "--wav"},
           {"--list", "--any", "--expect-drops", "--mock", "--verbose", "--peer", "--self-test", "--loopback", "--help"});
    std::string want = a.str("--source", "");
    int channels = static_cast<int>(a.num("--channels", 0));
    const int first = static_cast<int>(a.num("--first", 1)) - 1;
    const double rate = a.num("--rate", 48000);
    const int block = static_cast<int>(a.num("--block", 512));
    const double ppm = a.num("--ppm", 0);
    const double target = a.num("--target", omtaudio::kDefaultTargetLatencyMs);
    const double seconds = a.num("--seconds", 30);
    const int warmup = static_cast<int>(a.num("--warmup", 3));
    const double wait = a.num("--wait", 15);
    const double maxLatency = a.num("--max-latency", 0);
    const double retarget = a.num("--retarget", 0);
    const double maxSpeed = a.num("--max-speed", 0);
    const bool selfTest = a.has("--self-test"), loopback = a.has("--loopback");
    const bool any = a.has("--any"), expectDrops = a.has("--expect-drops");
    std::string err = a.error();
    if (err.empty() && !a.has("--list") && !selfTest && !loopback && !a.has("--help") && want.empty())
        err = "--source is required (see --list)";
    if (err.empty() && (block < 16 || block > omtaudio::kMaxBlockSize)) err = "--block must be 16..8192";
    if (err.empty() && (rate < 8000 || rate > 384000)) err = "--rate must be 8000..384000";
    if (err.empty() && (first < 0 || first >= 32 || channels < 0 || first + channels > 32)) err = "channels out of 1..32";
    if (a.has("--help") || !err.empty()) {
        std::printf("%s%s", kHelp, err.empty() ? "" : ("\nerror: " + err + "\n").c_str());
        return err.empty() ? 0 : 2;
    }
    if (a.has("--mock") || selfTest) omtaudio::setBackend(omtaudio::BackendKind::Mock);
    if (a.has("--verbose"))
        omtaudio::setLogCallback([](const std::string& l) { std::fprintf(stderr, "[core] %s\n", l.c_str()); });
    const auto info = omtaudio::backendInfo();
    if (!info.available) {
        std::fprintf(stderr, "error: %s\n", info.error.c_str());
        return 3;
    }
    std::printf("backend: %s\n", info.description.c_str());

    // Generator in this process (self-test and loopback).
    std::atomic<bool> genStop{false};
    std::thread gen;
    struct Join {
        std::atomic<bool>& s;
        std::thread& t;
        ~Join() {
            s = true;
            if (t.joinable()) t.join();
        }
    } join{genStop, gen};
    if (selfTest || loopback) {
        GeneratorConfig g;
        g.name = "OMT probe \xC3\xB1 loopback";  // an accent: names must survive the round trip
        g.channels = channels > 0 ? first + channels : 8;
        g.contributors = std::min(2, g.channels);
        g.rate = 48000;
        if (expectDrops) {
            g.dropEvery = 8;
            g.dropFor = 3;
        }
        want = g.name;
        gen = std::thread([g, &genStop] { runGenerator(g, genStop, [](double, omtaudio::SenderHandle*, double) {}); });
    }

    if (a.has("--list")) {
        std::vector<std::string> l;
        for (int i = 0; i < 50 && !stopFlag(); ++i) {  // discovery fills in over a few seconds
            l = omtaudio::listSources();
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        for (const auto& s : l) std::printf("%s\n", s.c_str());
        if (l.empty()) std::printf("(no OMT sources found in 5 s)\n");
        return l.empty() ? 3 : 0;
    }

    // Find the source and connect.
    const auto tFind = Steady::now();
    std::string source, why;
    while (source.empty() && !stopFlag() && Steady::now() - tFind < secs(wait)) {
        source = findSource(want, why);
        if (source.empty()) std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    if (source.empty()) {
        std::fprintf(stderr, "error: %s\n", why.c_str());
        return 3;
    }
    auto rx = omtaudio::ReceiverHandle::acquire(source);
    rx->setTargetLatencyMs(target);
    rx->prepare(rate, block);
    while (rx->numChannels() == 0 && !stopFlag() && Steady::now() - tFind < secs(wait))
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (rx->numChannels() == 0) {
        std::fprintf(stderr, "error: \"%s\" is listed but sends no audio (state: %s). Firewall?\n", source.c_str(),
                     omtaudio::toString(rx->status().state));
        return 3;
    }
    const int inSource = rx->numChannels();
    if (channels == 0) channels = std::max(1, inSource - first);
    std::printf("source:  \"%s\"  %d ch  %.0f Hz\ndevice:  %d ch from ch %d, %.0f Hz, block %d (%.1f ms), %+.0f ppm, target %.0f ms\n",
                source.c_str(), inSource, rx->sourceSampleRate(), channels, first + 1, rate, block,
                1000.0 * block / rate, ppm, target);
    const bool peerOk = !a.has("--peer") || checkPeer(source);
    std::printf("\n   s  state       latency  buffer  speed ppm  drift ppm  under  resync  jumps  gap err  breaks  silent  peak ch%d\n",
                first + 1);

    std::FILE* csv = nullptr;
    if (a.has("--csv")) {
        csv = std::fopen(a.str("--csv", "").c_str(), "w");
        if (!csv) {
            std::fprintf(stderr, "error: cannot write the CSV file\n");
            return 2;
        }
        std::fprintf(csv, "second,state,latency_ms,buffer_ms,speed_ppm,drift_ppm,underruns,resyncs,buffer_jumps,pulse_gap_error,breaks,silent_blocks,peak\n");
    }
    WavWriter wav;
    if (a.has("--wav") && !wav.open(a.str("--wav", ""), channels, static_cast<int>(rate))) {
        std::fprintf(stderr, "error: cannot write the WAV file\n");
        return 2;
    }

    // Audio thread -> main thread: finished seconds.
    struct Item {
        SecondReport r;
        omtaudio::ReceiverStatus st;
        double maxLateMs;
    };
    std::mutex m;
    std::vector<Item> queue;
    std::vector<std::vector<std::vector<float>>> wavQueue;  // disk writes stay off the audio thread
    const bool record = a.has("--wav");
    std::atomic<bool> audioStop{false};
    std::thread audio([&] {
        RealtimeScope rt;
        Analyzer an(channels, first, rate);
        std::vector<std::vector<float>> buf(static_cast<size_t>(channels), std::vector<float>(static_cast<size_t>(block)));
        std::vector<float*> p;
        for (auto& b : buf) p.push_back(b.data());
        const double realRate = rate * (1.0 + ppm * 1e-6);
        const auto t0 = Steady::now();
        double late = 0;
        for (int64_t pos = 0; !audioStop; pos += block) {
            const auto due = t0 + secs(static_cast<double>(pos) / realRate);
            std::this_thread::sleep_until(due);
            late = std::max(late, std::chrono::duration<double, std::milli>(Steady::now() - due).count());
            rx->read(first, channels, p.data(), block, rate, omtaudio::HostTime{pos, true});
            if (record) {
                std::lock_guard<std::mutex> lk(m);
                wavQueue.push_back(buf);
            }
            if (an.add(p.data(), block, utcAt(due))) {
                Item it{an.finish(), rx->status(), late};
                late = 0;
                std::lock_guard<std::mutex> lk(m);
                queue.push_back(std::move(it));
            }
        }
    });

    // Report.
    Stats latency, buffer, speed, late;
    std::vector<std::pair<double, double>> trend;
    uint64_t under0 = 0, resync0 = 0, under = 0, resync = 0, jumps0 = 0, jumps = 0, lastJumps = 0;
    uint64_t mismatches = 0, reopened = 0;
    double finalBuffer = 0, effectiveTarget = 0;
    int second = 0, measured = 0, breaks = 0, silent = 0, badGaps = 0, badMap = 0, reconnects = 0, missing = 0;
    bool jumpedBefore = false, wasOut = false, lastGood = false, latePulse = false;
    std::string routedTo;
    std::vector<int> tones;
    std::vector<double> peak(static_cast<size_t>(channels), 0.0);
    while (!stopFlag() && (seconds <= 0 || measured < seconds)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::vector<Item> items;
        std::vector<std::vector<std::vector<float>>> blocks;
        {
            std::lock_guard<std::mutex> lk(m);
            items.swap(queue);
            blocks.swap(wavQueue);
        }
        for (const auto& b : blocks) {
            std::vector<const float*> q;
            for (const auto& c : b) q.push_back(c.data());
            wav.write(q.data(), block);
        }
        for (const Item& it : items) {
            const SecondReport& r = it.r;
            const auto& st = it.st;
            ++second;
            const bool warm = second <= warmup;
            if (st.identityMismatches != mismatches || st.reconnects != reopened)
                std::printf("      identity mismatches: %llu   connection reopened: %llu\n",
                            static_cast<unsigned long long>(st.identityMismatches), static_cast<unsigned long long>(st.reconnects));
            mismatches = st.identityMismatches;
            reopened = st.reconnects;
            if (st.redirectedTo != routedTo) {
                routedTo = st.redirectedTo;
                std::printf("      routed to: %s\n", routedTo.empty() ? "(no destination)" : routedTo.c_str());
            }
            std::string flags = warm ? "  (warm-up)" : "";
            if (it.maxLateMs > 1000.0 * block / rate) flags += "  [probe late " + num(it.maxLateMs, "%.1f") + " ms]";
            const std::string sig = any ? "-" : std::to_string(r.breaks);
            std::printf("%4d  %-10s  %7s  %6.1f  %9s  %+9.1f  %5llu  %6llu  %5llu  %7s  %6s  %6d  %.3f%s\n", second,
                        omtaudio::toString(st.state), any ? "-" : num(r.latencyMs, "%.2f").c_str(), st.bufferedMs,
                        any ? "-" : num(r.speedPpm, "%+.1f").c_str(), st.driftPpm,
                        static_cast<unsigned long long>(st.underruns), static_cast<unsigned long long>(st.resyncs),
                        static_cast<unsigned long long>(st.bufferJumps), any ? "-" : num(r.pulseGapErr, "%+.2f").c_str(), sig.c_str(), r.silentBlocks, r.peak[0],
                        flags.c_str());
            std::fflush(stdout);
            if (csv)
                std::fprintf(csv, "%d,%s,%s,%.2f,%s,%.2f,%llu,%llu,%llu,%s,%d,%d,%.4f\n", second,
                             omtaudio::toString(st.state), any ? "" : num(r.latencyMs, "%.3f").c_str(), st.bufferedMs,
                             any ? "" : num(r.speedPpm, "%.2f").c_str(), st.driftPpm,
                             static_cast<unsigned long long>(st.underruns), static_cast<unsigned long long>(st.resyncs),
                             static_cast<unsigned long long>(st.bufferJumps), any ? "" : num(r.pulseGapErr, "%.3f").c_str(), r.breaks, r.silentBlocks, r.peak[0]);
            if (warm) {
                under0 = st.underruns;
                resync0 = st.resyncs;
                jumps0 = lastJumps = st.bufferJumps;
                continue;
            }
            ++measured;
            under = st.underruns - under0;
            resync = st.resyncs - resync0;
            jumps = st.bufferJumps - jumps0;
            // A jump discards or inserts audio on purpose: its marks are not faults.
            // The analysis lags a few ms, so they may show up one second later.
            const bool jumped = st.bufferJumps != lastJumps || jumpedBefore;
            jumpedBefore = st.bufferJumps != lastJumps;
            lastJumps = st.bufferJumps;
            finalBuffer = st.bufferedMs;
            effectiveTarget = st.effectiveTargetMs;
            if (retarget > 0 && measured == 5) rx->setTargetLatencyMs(retarget);
            if (!(retarget > 0 && jumped)) silent += r.silentBlocks;  // raising the target inserts silence
            buffer.add(st.bufferedMs);
            late.add(it.maxLateMs);
            for (size_t c = 0; c < peak.size(); ++c) peak[c] = std::max(peak[c], r.peak[c]);
            const bool out = r.silentBlocks > 0 && r.peak[0] == 0.0;
            if (wasOut && !out) ++reconnects;
            wasOut = out;
            if (any) {
                lastGood = r.silentBlocks == 0;
                continue;
            }
            latency.add(r.latencyMs);
            speed.add(r.speedPpm);
            if (!std::isnan(r.latencyMs)) trend.emplace_back(measured, r.latencyMs);
            if (!jumped) breaks += r.breaks;
            // A jump to a larger target can push the pulse into the next second. It is
            // not lost if the gap measured there is only the jump, not a whole second.
            if (latePulse) missing += !(std::fabs(r.pulseGapErr) < rate * 0.5);  // NaN counts as lost
            latePulse = r.pulses == 0 && jumped;
            missing += r.pulses == 0 && !jumped;
            // Playing faster shortens the gap without losing audio: discount it.
            const double bySpeed = std::isnan(r.speedPpm) ? 0.0 : rate * r.speedPpm * 1e-6;
            if (!jumped && !std::isnan(r.pulseGapErr) && std::fabs(r.pulseGapErr + bySpeed) > rate * 0.002) ++badGaps;
            bool mapOk = true;
            for (size_t c = 0; c < r.tone.size(); ++c) mapOk = mapOk && r.tone[c] == first + static_cast<int>(c) + 1;
            // A jump inside the analysis window can cancel a tone by phase.
            if (r.complete && !mapOk && !jumped) ++badMap;
            if (r.complete || tones.empty()) tones = r.tone;
            lastGood = r.complete && mapOk;
        }
    }
    audioStop = true;
    audio.join();
    if (csv) std::fclose(csv);

    // Latency slope = drift that the receiver does not correct.
    double slope = std::nan("");
    if (trend.size() >= 5) {
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (auto& [x, y] : trend) {
            sx += x;
            sy += y;
            sxx += x * x;
            sxy += x * y;
        }
        const double n = static_cast<double>(trend.size());
        slope = (n * sxy - sx * sy) / (n * sxx - sx * sx);
    }
    std::printf("\n--- summary (%d s measured, %d s warm-up ignored) ---\n", measured, std::min(second, warmup));
    std::printf("buffer            mean %s ms   min %s   max %s\n", num(buffer.mean(), "%.1f").c_str(),
                num(buffer.n ? buffer.lo : NAN, "%.1f").c_str(), num(buffer.n ? buffer.hi : NAN, "%.1f").c_str());
    if (!any) {
        std::printf("latency           mean %s ms   min %s   max %s   (end to end, needs a common clock)\n",
                    num(latency.mean(), "%.2f").c_str(), num(latency.n ? latency.lo : NAN, "%.2f").c_str(),
                    num(latency.n ? latency.hi : NAN, "%.2f").c_str());
        std::printf("latency slope     %s ms/min\n", num(slope * 60, "%+.2f").c_str());
        std::printf("playback speed    mean %s ppm   min %s   max %s\n", num(speed.mean(), "%+.1f").c_str(),
                    num(speed.n ? speed.lo : NAN, "%+.1f").c_str(), num(speed.n ? speed.hi : NAN, "%+.1f").c_str());
        std::printf("breaks %d   bad pulse gaps %d   seconds without pulse %d\nchannel -> tone  ", breaks, badGaps, missing);
        for (size_t c = 0; c < tones.size(); ++c) std::printf(" %d:%d", first + static_cast<int>(c) + 1, tones[c]);
        std::printf("\n");
    } else {
        std::printf("peak per channel ");
        for (double p : peak) std::printf(" %s", p > 0 ? num(20 * std::log10(p), "%.1f").c_str() : "-inf");
        std::printf(" dBFS\n");
    }
    std::printf("buffer jumps      %llu during the warm-up, %llu after it   (target in use %.1f ms)\n",
                static_cast<unsigned long long>(jumps0), static_cast<unsigned long long>(jumps), effectiveTarget);
    std::printf("identity mismatches %llu   connection reopened %llu\n", static_cast<unsigned long long>(mismatches),
                static_cast<unsigned long long>(reopened));
    std::printf("underruns %llu   resyncs %llu   silent blocks %d   reconnections %d   probe lateness max %s ms\n",
                static_cast<unsigned long long>(under), static_cast<unsigned long long>(resync), silent, reconnects,
                num(late.n ? late.hi : NAN, "%.1f").c_str());

    std::vector<std::string> fails;
    if (measured == 0) fails.push_back("nothing measured");
    if (expectDrops) {
        if (reconnects == 0) fails.push_back("the source never went away and came back");
        if (!lastGood) fails.push_back("audio is not clean at the end");
    } else {
        if (under) fails.push_back("underruns");
        if (resync) fails.push_back("resyncs");
        const uint64_t expected = retarget > 0 ? 1 : 0;
        if (jumps != expected)
            fails.push_back(std::to_string(jumps) + " buffer jumps, expected " + std::to_string(expected));
        if (retarget > 0 && std::fabs(finalBuffer - effectiveTarget) > 8)
            fails.push_back("the buffer did not move to the new target");
        if (any) {
            double top = 0;
            for (double p : peak) top = std::max(top, p);
            if (top <= 0) fails.push_back("only silence received");
        } else {
            if (silent) fails.push_back("silent blocks");
            if (breaks) fails.push_back("discontinuities");
            if (badGaps) fails.push_back("audio lost or repeated between pulses");
            if (missing) fails.push_back("sync pulses missing");
        }
    }
    if (!peerOk) fails.push_back("the sender does not carry the identity marks");
    if (mismatches) fails.push_back("another source answered");
    if (badMap) fails.push_back("channels mixed up");
    if (!any && maxLatency > 0 && !(latency.mean() <= maxLatency)) fails.push_back("latency above the limit");
    const double worst = speed.n ? std::max(std::fabs(speed.lo), std::fabs(speed.hi)) : 0;
    if (!any && maxSpeed > 0 && worst > maxSpeed) fails.push_back("pitch off by " + num(worst, "%.0f") + " ppm");
    else if (worst > 1000)
        std::printf("WARNING: played up to %.0f ppm (%.1f cents) off pitch while the buffer settled\n", worst,
                    1200.0 * std::log2(1.0 + worst * 1e-6));
    std::printf("RESULT: %s", fails.empty() ? "PASS" : "FAIL");
    for (size_t i = 0; i < fails.size(); ++i) std::printf("%s%s", i ? ", " : " - ", fails[i].c_str());
    std::printf("\n");
    return fails.empty() ? 0 : 1;
}
