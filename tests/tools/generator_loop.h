// SPDX-License-Identifier: MIT
// Paces a SignalGenerator like an audio device and writes it to an OMT source.
#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "omtaudio/omtaudio.h"
#include "test_signal.h"

namespace omttools {

struct GeneratorConfig {
    std::string name = "Test";
    int channels = 2;
    double rate = 48000.0;
    int block = 512;
    double ppm = 0.0;        ///< clock skew of the simulated device
    int contributors = 1;    ///< >1: split the channels among several SenderHandles, like DAW tracks
    double dropEvery = 0.0;  ///< close the source every N seconds...
    double dropFor = 0.0;    ///< ...for M seconds (reconnection test)
    double seconds = 0.0;    ///< 0 = until stopped
};

/// Runs until `stop`, or cfg.seconds. `onStatus(t, sender or nullptr, lateMs)` is
/// called about once a second from another thread, so printing to a slow disk or
/// console never delays the audio. lateMs: worst lateness of the audio loop so far.
template <class OnStatus>
void runGenerator(const GeneratorConfig& cfg, const std::atomic<bool>& stop, OnStatus onStatus) {
    std::mutex shownM;  // taken by the audio loop only while opening or closing the source
    std::weak_ptr<omtaudio::SenderHandle> shown;
    std::atomic<double> lateMs{0.0};
    std::atomic<bool> done{false};
    std::thread reporter([&] {
        const auto start = Steady::now();
        for (int s = 1; !done; ++s) {
            while (!done && Steady::now() < start + std::chrono::seconds(s))
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            if (done) break;
            std::shared_ptr<omtaudio::SenderHandle> h;
            {
                std::lock_guard<std::mutex> lk(shownM);
                h = shown.lock();
            }
            onStatus(static_cast<double>(s), h.get(), lateMs.load());
        }
    });
    struct Join {
        std::atomic<bool>& d;
        std::thread& t;
        ~Join() {
            d = true;
            t.join();
        }
    } join{done, reporter};

    RealtimeScope rt;
    SignalGenerator gen(cfg.channels, cfg.rate, cfg.ppm);
    const int parts = std::clamp(cfg.contributors, 1, cfg.channels);
    std::vector<std::shared_ptr<omtaudio::SenderHandle>> tx;
    auto open = [&] {
        for (int i = 0; i < parts; ++i) {
            tx.push_back(omtaudio::SenderHandle::acquire(cfg.name, cfg.channels));
            tx.back()->prepare(cfg.rate, cfg.block);
        }
        std::lock_guard<std::mutex> lk(shownM);
        shown = tx.front();
    };
    open();

    std::vector<std::vector<float>> buf(static_cast<size_t>(cfg.channels),
                                        std::vector<float>(static_cast<size_t>(cfg.block)));
    std::vector<float*> ptr;
    for (auto& b : buf) ptr.push_back(b.data());

    const auto t0 = Steady::now() + secs(0.05);
    int64_t pos = 0;
    double nextDrop = cfg.dropEvery, reopenAt = 0.0;
    while (!stop.load() && !stopFlag().load()) {
        const double t = static_cast<double>(pos) / gen.realRate();  // when this block is due
        if (cfg.seconds > 0 && t >= cfg.seconds) break;
        const auto due = t0 + secs(t);
        std::this_thread::sleep_until(due);
        lateMs = std::max(lateMs.load(), std::chrono::duration<double, std::milli>(Steady::now() - due).count());
        gen.render(ptr.data(), cfg.block, utcAt(due));

        if (cfg.dropEvery > 0 && !tx.empty() && t >= nextDrop) {
            tx.clear();
            reopenAt = t + cfg.dropFor;
        }
        if (tx.empty() && t >= reopenAt) {
            open();
            nextDrop = t + cfg.dropEvery;
        }
        const omtaudio::HostTime ht{pos, true};
        for (size_t i = 0; i < tx.size(); ++i) {
            const int a = cfg.channels * static_cast<int>(i) / parts;
            const int b = cfg.channels * (static_cast<int>(i) + 1) / parts;
            tx[i]->write(a, b - a, ptr.data() + a, cfg.block, cfg.rate, ht);
        }
        pos += cfg.block;
    }
}

}  // namespace omttools
