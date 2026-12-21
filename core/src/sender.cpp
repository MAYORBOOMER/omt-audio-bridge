// SPDX-License-Identifier: MIT
// SenderEngine: one per OMT source name in the process. Plugin instances
// (SenderHandle) write their channel ranges into a shared planar ring on their
// audio threads; a network thread sends complete blocks as OMT audio frames.
#include "omtaudio/sender.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>

#include "backend/backend.h"
#include "cycle_clock.h"
#include "dsp/resampler.h"
#include "planar_ring.h"

namespace omtaudio {

namespace detail {

ResamplerQuality currentQuality();

class SenderEngine {
public:
    explicit SenderEngine(std::string name) : name_(std::move(name)), quality_(currentQuality()) {
        ensureRing(48000.0);
        thread_ = std::thread([this] { run(); });
    }
    ~SenderEngine() {
        stop_.store(true);
        if (thread_.joinable()) thread_.join();
    }

    const std::string& name() const noexcept { return name_; }

    int addTap(int channels) {
        std::lock_guard<std::mutex> lk(cfgM_);
        const int id = ++nextTap_;
        taps_[id] = std::clamp(channels, 1, kMaxChannels);
        tapCount_.store(static_cast<int>(taps_.size()));
        updateChannelsLocked();
        return id;
    }
    void removeTap(int id) {
        std::lock_guard<std::mutex> lk(cfgM_);
        taps_.erase(id);
        tapCount_.store(static_cast<int>(taps_.size()));
        updateChannelsLocked();
    }
    void setTapChannels(int id, int channels) {
        std::lock_guard<std::mutex> lk(cfgM_);
        taps_[id] = std::clamp(channels, 1, kMaxChannels);
        updateChannelsLocked();
    }
    void prepare(double hostRate, int maxBlock) {
        std::lock_guard<std::mutex> lk(cfgM_);
        if (maxBlock > 0) maxBlock_.store(std::clamp(maxBlock, 16, kMaxBlockSize));
        if (hostRate > 0) hostRate_.store(hostRate);
        ensureRingLocked(hostRate > 0 ? hostRate : hostRate_.load());
    }
    void setOutputRate(double r) { outputRate_.store(r > 0 ? r : 0.0); }

    void write(uint32_t& myGen, int first, int count, const float* const* src, int numSamples, double hostRate) noexcept;
    SenderStatus status() const;

private:
    void ensureRing(double rate) {
        std::lock_guard<std::mutex> lk(cfgM_);
        ensureRingLocked(rate);
    }
    void ensureRingLocked(double rate) {
        const int ch = std::max(1, channels_.load());
        const int cap = nextPow2(std::max(static_cast<int>(std::max(rate, 8000.0)), 16 * maxBlock_.load()));
        PlanarRing* r = ring_.ownerGet();
        if (!r || r->channels < ch || r->capacity < cap)
            ring_.replace(std::make_unique<PlanarRing>(std::max(ch, r ? r->channels : 1), std::max(cap, r ? r->capacity : 0)));
    }
    void updateChannelsLocked() {
        int ch = 0;
        for (auto& kv : taps_) ch = std::max(ch, kv.second);
        channels_.store(std::max(ch, 1));
        ensureRingLocked(hostRate_.load() > 0 ? hostRate_.load() : 48000.0);
    }
    void run();

    const std::string name_;
    const ResamplerQuality quality_;
    std::thread thread_;
    std::atomic<bool> stop_{false};

    RingSlot ring_;
    CycleClock clock_;
    std::atomic<int64_t> committed_{0};  // end of complete data
    std::atomic<int> tapCount_{0};

    mutable std::mutex cfgM_;
    std::map<int, int> taps_;
    int nextTap_ = 0;
    std::atomic<int> channels_{1};
    std::atomic<double> hostRate_{0.0};
    std::atomic<double> outputRate_{0.0};
    std::atomic<int> maxBlock_{1024};

    std::atomic<bool> available_{false};
    std::atomic<int> connections_{0};
    std::atomic<uint64_t> framesSent_{0}, overruns_{0};
    mutable std::mutex addrM_;
    std::string address_;

    friend class omtaudio::SenderHandle;
};

void SenderEngine::write(uint32_t& myGen, int first, int count, const float* const* src, int numSamples,
                         double hostRate) noexcept {
    if (numSamples <= 0) return;
    if (hostRate > 0 && hostRate != hostRate_.load(std::memory_order_relaxed))
        hostRate_.store(hostRate, std::memory_order_relaxed);
    RingSlot::Guard g(ring_);
    if (!g) return;
    PlanarRing& r = *g.get();
    const bool single = tapCount_.load(std::memory_order_relaxed) <= 1;
    int offset = 0;
    while (offset < numSamples) {
        const int n = std::min({numSamples - offset, kMaxBlockSize, CycleClock::kMaxLen});
        const int64_t ref = committed_.load(std::memory_order_acquire);
        bool advanced = false;
        int64_t prevEnd = 0;
        const int64_t start = clock_.begin(
            myGen, n, ref, [](int64_t p, bool) { return p; }, &advanced, &prevEnd);
        // A new cycle means every instance finished the previous block.
        if (advanced) atomicMax(committed_, prevEnd);
        for (int i = 0; i < count; ++i) {
            const int c = first + i;
            if (c < 0 || c >= r.channels) continue;
            r.writeChan(c, start, (src && src[i]) ? src[i] + offset : nullptr, n);
        }
        // Only one instance: the block is complete right away (saves one block of latency).
        if (single) atomicMax(committed_, start + n);
        offset += n;
    }
}

void SenderEngine::run() {
    using clock = std::chrono::steady_clock;
    std::unique_ptr<ISendConn> conn;
    std::vector<float> staging, staged2;
    std::vector<std::vector<float>> rsOut;
    std::vector<const float*> inPtrs(kMaxChannels, nullptr);
    std::vector<float*> outPtrs(kMaxChannels, nullptr);
    Resampler rs;
    double rsIn = 0, rsOut_ = 0;
    int rsCh = 0;
    int64_t sent = 0;
    int64_t wireSamples = 0;
    const int64_t tsBase =
        std::chrono::duration_cast<std::chrono::microseconds>(clock::now().time_since_epoch()).count() * 10;
    auto lastPoll = clock::now() - std::chrono::seconds(10);
    auto lastOpenTry = clock::now() - std::chrono::seconds(10);
    constexpr int kMaxFrame = 2048;

    while (!stop_.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        const auto now = clock::now();
        if (!conn && now - lastOpenTry > std::chrono::seconds(1)) {
            lastOpenTry = now;
            IBackend& be = backend();
            if (be.info().available) conn = be.openSender(name_);
            available_.store(conn != nullptr);
        }
        if (now - lastPoll > std::chrono::milliseconds(500)) {
            lastPoll = now;
            ring_.collect();
            if (conn) {
                connections_.store(conn->connections());
                std::string a = conn->address();
                std::lock_guard<std::mutex> lk(addrM_);
                address_ = std::move(a);
            }
        }

        RingSlot::Guard g(ring_);
        if (!g) continue;
        PlanarRing& r = *g.get();
        const int64_t committed = committed_.load(std::memory_order_acquire);
        const int maxBlock = maxBlock_.load();
        if (committed - sent > r.capacity - 4 * maxBlock) {  // fell behind: drop the oldest audio
            const int64_t newSent = committed - maxBlock;
            // Clear what we skip so unwritten channels stay silent after the wrap.
            const int64_t len = std::min<int64_t>(newSent - sent, r.capacity - 4 * maxBlock);
            if (len > 0) r.zero(newSent - len, static_cast<int>(len));
            overruns_.fetch_add(1);
            sent = newSent;
        }
        if (sent > committed) sent = committed;  // ring was replaced / restarted
        while (committed - sent > 0 && !stop_.load()) {
            const int k = static_cast<int>(std::min<int64_t>(committed - sent, kMaxFrame));
            const int ch = std::min(channels_.load(), r.channels);
            staging.resize(static_cast<size_t>(ch) * kMaxFrame);
            for (int c = 0; c < ch; ++c) r.readChan(c, sent, staging.data() + static_cast<size_t>(c) * k, k);
            r.zero(sent, k);  // channels nobody writes next time stay silent
            sent += k;
            if (!conn) continue;  // keep draining so the ring never fills up

            double host = hostRate_.load();
            if (host <= 0) host = 48000.0;
            const double outRate = outputRate_.load() > 0 ? outputRate_.load() : host;
            const float* base = staging.data();
            int outN = k;
            if (outRate != host) {
                if (!rs.configured() || rsIn != host || rsOut_ != outRate || rsCh != ch) {
                    rsIn = host;
                    rsOut_ = outRate;
                    rsCh = ch;
                    rs.configure(ch, host, outRate, quality_, kMaxFrame);
                    rsOut.assign(static_cast<size_t>(ch), std::vector<float>(static_cast<size_t>(rs.maxOutputFor(kMaxFrame))));
                }
                for (int c = 0; c < ch; ++c) {
                    inPtrs[static_cast<size_t>(c)] = staging.data() + static_cast<size_t>(c) * k;
                    outPtrs[static_cast<size_t>(c)] = rsOut[static_cast<size_t>(c)].data();
                }
                outN = rs.process(inPtrs.data(), k, outPtrs.data(), static_cast<int>(rsOut[0].size()));
                if (outN <= 0) continue;
                staged2.resize(static_cast<size_t>(ch) * outN);
                for (int c = 0; c < ch; ++c)
                    std::memcpy(staged2.data() + static_cast<size_t>(c) * outN, rsOut[static_cast<size_t>(c)].data(),
                                sizeof(float) * static_cast<size_t>(outN));
                base = staged2.data();
            }
            const int rate = static_cast<int>(outRate + 0.5);
            const int64_t ts = tsBase + wireSamples * 10000000LL / rate;
            conn->sendAudio(base, ch, outN, rate, ts);
            wireSamples += outN;
            framesSent_.fetch_add(1, std::memory_order_relaxed);
        }
    }
    conn.reset();
}

SenderStatus SenderEngine::status() const {
    SenderStatus s;
    s.available = available_.load();
    s.name = name_;
    {
        std::lock_guard<std::mutex> lk(addrM_);
        s.address = address_;
    }
    s.numChannels = channels_.load();
    s.hostSampleRate = hostRate_.load();
    s.outputSampleRate = outputRate_.load() > 0 ? outputRate_.load() : s.hostSampleRate;
    s.connections = connections_.load();
    s.framesSent = framesSent_.load();
    s.overruns = overruns_.load();
    s.contributors = tapCount_.load();
    return s;
}

namespace {
struct SenderRegistry {
    std::mutex m;
    std::map<std::string, std::weak_ptr<SenderEngine>> engines;
};
SenderRegistry& senders() {
    static SenderRegistry* r = new SenderRegistry;  // leaked on purpose
    return *r;
}
}  // namespace

}  // namespace detail

// ------------------------------------------------------------------ handle ---

std::shared_ptr<SenderHandle> SenderHandle::acquire(const std::string& sourceName, int totalChannels) {
    auto& reg = detail::senders();
    std::shared_ptr<detail::SenderEngine> eng;
    {
        std::lock_guard<std::mutex> lk(reg.m);
        for (auto it = reg.engines.begin(); it != reg.engines.end();)
            it = it->second.expired() ? reg.engines.erase(it) : std::next(it);
        eng = reg.engines[sourceName].lock();
        if (!eng) {
            eng = std::make_shared<detail::SenderEngine>(sourceName);
            reg.engines[sourceName] = eng;
        }
    }
    const int id = eng->addTap(totalChannels);
    return std::shared_ptr<SenderHandle>(new SenderHandle(std::move(eng), id));
}

SenderHandle::SenderHandle(std::shared_ptr<detail::SenderEngine> engine, int tapId)
    : engine_(std::move(engine)), tapId_(tapId) {}

SenderHandle::~SenderHandle() { engine_->removeTap(tapId_); }

const std::string& SenderHandle::sourceName() const noexcept { return engine_->name(); }

void SenderHandle::prepare(double hostSampleRate, int maxBlockSize) { engine_->prepare(hostSampleRate, maxBlockSize); }

void SenderHandle::setTotalChannels(int totalChannels) { engine_->setTapChannels(tapId_, totalChannels); }

void SenderHandle::setOutputSampleRate(double rate) { engine_->setOutputRate(rate); }

void SenderHandle::write(int firstChannel, int numChannels, const float* const* src, int numSamples,
                         double hostSampleRate) noexcept {
    engine_->write(myGen_, firstChannel, numChannels, src, numSamples, hostSampleRate);
}

SenderStatus SenderHandle::status() const { return engine_->status(); }

}  // namespace omtaudio
