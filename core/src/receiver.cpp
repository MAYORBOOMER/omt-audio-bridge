// SPDX-License-Identifier: MIT
// ReceiverEngine: one per OMT source in the process. A network thread receives
// frames, converts them to the host rate (with clock-drift correction) and
// writes them into a shared planar ring. Plugin instances (ReceiverHandle)
// read from the ring on their audio threads without locks or allocation.
#include "omtaudio/receiver.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>

#include "backend/backend.h"
#include "cycle_clock.h"
#include "dsp/resampler.h"
#include "host_timeline.h"
#include "planar_ring.h"

namespace omtaudio {

namespace detail {

ResamplerQuality currentQuality();

class ReceiverEngine {
public:
    explicit ReceiverEngine(std::string source) : source_(std::move(source)), quality_(currentQuality()) {
        thread_ = std::thread([this] { run(); });
    }
    ~ReceiverEngine() {
        stop_.store(true);
        if (thread_.joinable()) thread_.join();
    }

    const std::string& source() const noexcept { return source_; }

    int addTap(double latencyMs) {
        std::lock_guard<std::mutex> lk(tapsM_);
        const int id = ++nextTap_;
        taps_[id] = latencyMs;
        updateTargetLocked();
        return id;
    }
    void removeTap(int id) {
        std::lock_guard<std::mutex> lk(tapsM_);
        taps_.erase(id);
        updateTargetLocked();
    }
    void setTapLatency(int id, double ms) {
        std::lock_guard<std::mutex> lk(tapsM_);
        taps_[id] = ms;
        updateTargetLocked();
    }
    double targetMs() const noexcept { return targetMs_.load(); }

    void prepare(double hostRate, int maxBlock) {
        if (maxBlock > 0) maxBlock_.store(std::clamp(maxBlock, 16, kMaxBlockSize));
        if (hostRate > 0) hostRate_.store(hostRate);
    }

    int numChannels() const noexcept { return numChannels_.load(std::memory_order_relaxed); }
    double sourceRate() const noexcept { return sourceRate_.load(std::memory_order_relaxed); }

    void read(uint32_t& myGen, int first, int count, float* const* dst, int numSamples, double hostRate) noexcept;
    void readTimed(uint32_t& myGen, TimelineTapState& tap, int first, int count, float* const* dst, int numSamples,
                   double hostRate, const HostTime& t) noexcept;
    ReceiverStatus status() const;

private:
    void updateTargetLocked() {
        double t = kDefaultTargetLatencyMs;
        if (!taps_.empty()) {
            t = 0;
            for (auto& kv : taps_) t = std::max(t, kv.second);
        }
        targetMs_.store(std::clamp(t, kMinTargetLatencyMs, kMaxTargetLatencyMs));
    }
    void run();
    /// Copies [start, start+n) of the ring into dst (channels first..), zero
    /// filling what is missing. Returns the samples that were really available.
    int copyOut(const PlanarRing& r, int64_t w, int64_t start, int first, int count, float* const* dst, int offset,
                int n) noexcept {
        int64_t avail = w - start;
        if (avail > r.capacity - n) avail = 0;           // overwritten: treat as missing
        if (w - start > r.capacity) avail = 0;
        const int have = static_cast<int>(std::clamp<int64_t>(avail, 0, n));
        for (int i = 0; i < count; ++i) {
            float* d = dst[i];
            if (!d) continue;
            const int c = first + i;
            if (c >= 0 && c < r.channels && have > 0) r.readChan(c, start, d + offset, have);
            else if (have > 0) std::memset(d + offset, 0, sizeof(float) * static_cast<size_t>(have));
            if (have < n) std::memset(d + offset + have, 0, sizeof(float) * static_cast<size_t>(n - have));
        }
        return have;
    }
    void zeroDst(int count, float* const* dst, int offset, int n) noexcept {
        for (int i = 0; i < count; ++i)
            if (dst[i]) std::memset(dst[i] + offset, 0, sizeof(float) * static_cast<size_t>(n));
    }

    const std::string source_;
    const ResamplerQuality quality_;
    std::thread thread_;
    std::atomic<bool> stop_{false};

    // Shared stream state.
    RingSlot ring_;
    std::atomic<int64_t> written_{0};     // W: end of valid data (absolute host-rate samples)
    CycleClock clock_;                     // S: start of the current cycle's block
    std::atomic<int64_t> targetSamples_{2048};
    std::atomic<uint64_t> readCount_{0};
    // Time-stamped start of the last cycle (seqlock written only by the
    // advancing audio thread) so the network thread can estimate the readers'
    // position continuously instead of in whole-block steps.
    std::atomic<uint32_t> advSeq_{0};
    std::atomic<int64_t> advPos_{0};
    std::atomic<int64_t> advNs_{0};
    std::atomic<int32_t> advLen_{0};
    void recordAdvance(int64_t pos, int32_t n) noexcept {
        advSeq_.fetch_add(1, std::memory_order_acq_rel);  // odd: writing
        advPos_.store(pos, std::memory_order_relaxed);
        advNs_.store(steadyNowNs(), std::memory_order_relaxed);
        advLen_.store(n, std::memory_order_relaxed);
        advSeq_.fetch_add(1, std::memory_order_release);  // even: done
    }
    // Host-time alignment.
    HostTimeline timeline_;
    std::atomic<uint64_t> timeReads_{0};
    std::atomic<bool> timeMode_{false};

    // Parameters.
    std::atomic<double> hostRate_{0.0};
    std::atomic<int> maxBlock_{1024};
    std::atomic<double> targetMs_{kDefaultTargetLatencyMs};
    std::mutex tapsM_;
    std::map<int, double> taps_;
    int nextTap_ = 0;

    // Status.
    std::atomic<int> numChannels_{0};
    std::atomic<double> sourceRate_{0.0};
    std::atomic<int> state_{static_cast<int>(ConnectionState::Connecting)};
    std::atomic<double> bufferedMs_{0.0};
    std::atomic<double> driftPpm_{0.0};
    std::atomic<double> usedHostRate_{0.0};
    std::atomic<uint64_t> frames_{0}, underruns_{0}, resyncs_{0};
    std::atomic<int64_t> bytes_{0};

    friend class omtaudio::ReceiverHandle;
};

void ReceiverEngine::read(uint32_t& myGen, int first, int count, float* const* dst, int numSamples,
                          double hostRate) noexcept {
    if (numSamples <= 0 || count <= 0 || !dst) return;
    if (hostRate > 0 && hostRate != hostRate_.load(std::memory_order_relaxed))
        hostRate_.store(hostRate, std::memory_order_relaxed);
    readCount_.fetch_add(1, std::memory_order_relaxed);

    RingSlot::Guard g(ring_);
    int offset = 0;
    while (offset < numSamples) {
        const int n = std::min({numSamples - offset, kMaxBlockSize, CycleClock::kMaxLen});
        if (!g) {
            zeroDst(count, dst, offset, n);
            offset += n;
            continue;
        }
        PlanarRing& r = *g.get();
        const int64_t w = written_.load(std::memory_order_acquire);
        const int64_t target = targetSamples_.load(std::memory_order_relaxed);
        const int64_t maxBlock = maxBlock_.load(std::memory_order_relaxed);
        const int64_t hiAdvance = 2 * target + 2 * maxBlock + 4096;          // far too much buffered
        const int64_t hiFollow = static_cast<int64_t>(r.capacity) - 2 * n;   // data already overwritten
        bool advanced = false;
        const int64_t start = clock_.begin(
            myGen, n, w,
            [&](int64_t p, bool isAdvance) -> int64_t {
                const int64_t fill = w - p;
                if (fill > (isAdvance ? std::min(hiAdvance, hiFollow) : hiFollow)) {
                    resyncs_.fetch_add(1, std::memory_order_relaxed);
                    return w - target;
                }
                return p;
            },
            &advanced, nullptr);

        if (advanced) recordAdvance(start, n);
        const int have = copyOut(r, w, start, first, count, dst, offset, n);
        if (have < n && advanced && state_.load(std::memory_order_relaxed) == static_cast<int>(ConnectionState::Connected))
            underruns_.fetch_add(1, std::memory_order_relaxed);
        offset += n;
    }
}

void ReceiverEngine::readTimed(uint32_t& myGen, TimelineTapState& tap, int first, int count, float* const* dst,
                               int numSamples, double hostRate, const HostTime& t) noexcept {
    if (numSamples <= 0 || count <= 0 || !dst) return;
    // No usable host time, or a time that does not advance (transport stopped):
    // processing-order alignment. The next valid time counts as a jump.
    if (!t.valid || (tap.rawValid && t.samples == tap.lastRaw)) {
        tap.rawValid = t.valid;
        tap.lastRaw = t.samples;
        tap.forceJump = true;
        read(myGen, first, count, dst, numSamples, hostRate);
        return;
    }
    tap.rawValid = true;
    tap.lastRaw = t.samples;
    if (hostRate > 0 && hostRate != hostRate_.load(std::memory_order_relaxed))
        hostRate_.store(hostRate, std::memory_order_relaxed);
    readCount_.fetch_add(1, std::memory_order_relaxed);
    timeReads_.fetch_add(1, std::memory_order_relaxed);

    RingSlot::Guard g(ring_);
    const int64_t maxBlock = maxBlock_.load(std::memory_order_relaxed);
    const int64_t joinTol = std::max<int64_t>(4096, 4 * maxBlock);
    int offset = 0;
    while (offset < numSamples) {
        const int n = std::min({numSamples - offset, kMaxBlockSize, CycleClock::kMaxLen});
        const int64_t w = written_.load(std::memory_order_acquire);
        const int64_t target = targetSamples_.load(std::memory_order_relaxed);
        const auto m = timeline_.map(tap, t.samples + offset, n, w - target - n, joinTol);
        if (m.raisedLead) recordAdvance(m.pos, n);
        if (!g) {
            zeroDst(count, dst, offset, n);
        } else {
            const int have = copyOut(*g.get(), w, m.pos, first, count, dst, offset, n);
            if (have < n && m.raisedLead &&
                state_.load(std::memory_order_relaxed) == static_cast<int>(ConnectionState::Connected))
                underruns_.fetch_add(1, std::memory_order_relaxed);
        }
        offset += n;
    }
}

void ReceiverEngine::run() {
    using clock = std::chrono::steady_clock;
    std::unique_ptr<IReceiveConn> conn;
    Resampler rs;
    std::vector<std::vector<float>> scratch;
    std::vector<float*> outPtrs(kMaxChannels, nullptr);
    const float* inPtrs[kMaxChannels] = {};
    double cfgSrc = 0, cfgHost = 0;
    int cfgChannels = 0, cfgMaxIn = 0;
    double avgFill = 0, integ = 0;
    // After each resync the buffer level is measured for kSettleSec and that
    // level becomes the set point: the loop then only corrects clock drift, not
    // the arbitrary phase of the first frame relative to the DAW's blocks.
    constexpr double kSettleSec = 1.0;
    double settleSec = 0, settleSum = 0, setPoint = 0;
    int settleN = 0;
    bool needResync = true;
    uint64_t lastReadCount = 0, lastTimeReads = 0;
    auto lastTimeChange = clock::now() - std::chrono::seconds(10);
    auto lastReadChange = clock::now() - std::chrono::seconds(10);
    auto lastFrame = clock::now();
    auto lastStats = clock::now();
    bool everReceived = false;

    while (!stop_.load()) {
        if (!conn) {
            IBackend& be = backend();
            if (be.info().available) conn = be.openReceiver(source_);
            if (!conn) {
                state_.store(static_cast<int>(ConnectionState::Unavailable));
                for (int i = 0; i < 20 && !stop_.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
                continue;
            }
            state_.store(static_cast<int>(ConnectionState::Connecting));
            lastFrame = clock::now();
        }

        AudioFrameView f;
        const bool got = conn->receiveAudio(f, 50);
        const auto now = clock::now();

        // Housekeeping.
        const uint64_t rc = readCount_.load(std::memory_order_relaxed);
        if (rc != lastReadCount) {
            lastReadCount = rc;
            lastReadChange = now;
        }
        const bool readersActive = (now - lastReadChange) < std::chrono::milliseconds(300);
        const uint64_t tr = timeReads_.load(std::memory_order_relaxed);
        if (tr != lastTimeReads) {
            lastTimeReads = tr;
            lastTimeChange = now;
        }
        const bool timeMode = timeline_.anchored() && (now - lastTimeChange) < std::chrono::milliseconds(300);
        timeMode_.store(timeMode, std::memory_order_relaxed);
        if (now - lastStats > std::chrono::milliseconds(500)) {
            lastStats = now;
            bytes_.store(conn->bytesReceived());
            ring_.collect();
        }

        if (!got) {
            if (everReceived && now - lastFrame > std::chrono::seconds(1))
                state_.store(static_cast<int>(ConnectionState::NoSignal));
            continue;
        }
        everReceived = true;
        lastFrame = now;
        state_.store(static_cast<int>(ConnectionState::Connected));
        frames_.fetch_add(1, std::memory_order_relaxed);
        numChannels_.store(f.channels, std::memory_order_relaxed);
        sourceRate_.store(f.sampleRate, std::memory_order_relaxed);
        if (f.sampleRate <= 0) continue;

        double host = hostRate_.load();
        if (host <= 0) host = f.sampleRate;
        usedHostRate_.store(host);
        const int64_t target = static_cast<int64_t>(targetMs_.load() * host / 1000.0);
        targetSamples_.store(target, std::memory_order_relaxed);
        const int maxBlock = maxBlock_.load();

        // (Re)allocate the ring when channels grow or the rate needs more room.
        PlanarRing* r = ring_.ownerGet();
        const int wantCap = nextPow2(static_cast<int>(std::max<double>(host * 2.0, 4.0 * static_cast<double>(target) + 4.0 * maxBlock + 16384)));
        if (!r || r->channels < f.channels || r->capacity < wantCap) {
            const int ch = std::max(f.channels, r ? r->channels : 1);
            ring_.replace(std::make_unique<PlanarRing>(ch, std::max(wantCap, r ? r->capacity : 0)));
            r = ring_.ownerGet();
            needResync = true;
        }
        // (Re)configure the converter.
        if (!rs.configured() || cfgSrc != f.sampleRate || cfgHost != host || cfgChannels != r->channels ||
            f.samples > cfgMaxIn) {
            cfgSrc = f.sampleRate;
            cfgHost = host;
            cfgChannels = r->channels;
            cfgMaxIn = std::max({f.samples, cfgMaxIn, 4096});
            rs.configure(cfgChannels, cfgSrc, cfgHost, quality_, cfgMaxIn);
            const int outCap = rs.maxOutputFor(cfgMaxIn);
            scratch.assign(static_cast<size_t>(cfgChannels), std::vector<float>(static_cast<size_t>(outCap), 0.0f));
            for (int c = 0; c < cfgChannels; ++c) outPtrs[static_cast<size_t>(c)] = scratch[static_cast<size_t>(c)].data();
            needResync = true;
            integ = 0;
        }

        // Where are the readers? fill = written - (start of current block + its length).
        int64_t w = written_.load(std::memory_order_relaxed);
        int64_t consumed = 0;
        if (!(timeMode && timeline_.leadStreamEnd(consumed))) {
            const Cycle cyc = CycleClock::unpack(clock_.loadWord(), w);
            consumed = cyc.pos + cyc.len;
        }
        int64_t fill = w - consumed;

        if (needResync || fill < 0) {
            // Restart the buffer `target` samples ahead of the readers, with silence.
            const int64_t newW = consumed + target;
            const int64_t zFrom = std::max(w, newW - r->capacity);
            if (newW > zFrom) r->zero(zFrom, static_cast<int>(newW - zFrom));
            written_.store(newW, std::memory_order_release);
            w = newW;
            fill = target;
            avgFill = static_cast<double>(target);
            setPoint = static_cast<double>(target);
            settleSec = settleSum = 0;
            settleN = 0;
            rs.setCorrection(integ);  // keep the learned drift
            if (!needResync || everReceived) resyncs_.fetch_add(1, std::memory_order_relaxed);
            needResync = false;
        }

        // Host-time mode: far too much buffered -> move every instance forward
        // together (in processing-order mode the readers do this themselves).
        if (timeMode && readersActive && fill > 2 * target + 2 * maxBlock + 4096) {
            timeline_.shift(fill - target);
            fill = target;
            avgFill = static_cast<double>(target);
            settleSec = settleSum = 0;
            settleN = 0;
            resyncs_.fetch_add(1, std::memory_order_relaxed);
        }

        if (!readersActive && fill > target) {
            // Nobody is reading: keep the buffer short instead of filling it.
            bufferedMs_.store(static_cast<double>(fill) * 1000.0 / host);
            continue;
        }

        // Readers' position, continuous: start of the last cycle + elapsed time.
        double fillEst = static_cast<double>(fill);
        for (int tries = 0; tries < 4; ++tries) {
            const uint32_t s1 = advSeq_.load(std::memory_order_acquire);
            if (s1 & 1u) continue;
            const int64_t ap = advPos_.load(std::memory_order_relaxed);
            const int64_t an = advNs_.load(std::memory_order_relaxed);
            const int32_t al = advLen_.load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            if (advSeq_.load(std::memory_order_relaxed) != s1) continue;
            if (an == 0) break;
            const double nowNs = static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                         clock::now().time_since_epoch()).count());
            double pos = static_cast<double>(ap) + (nowNs - static_cast<double>(an)) * 1e-9 * host;
            pos = std::clamp(pos, static_cast<double>(ap), static_cast<double>(ap + 2 * std::max(al, 1)));
            fillEst = static_cast<double>(w) - pos;
            break;
        }

        // Clock-drift control (PI on the smoothed fill level).
        const double frameSec = static_cast<double>(f.samples) / f.sampleRate;
        if (readersActive) {
            if (settleSec < kSettleSec) {
                settleSec += frameSec;
                settleSum += fillEst;
                ++settleN;
                avgFill = settleSum / settleN;
                // Never settle above the target by more than one frame + block.
                if (settleSec >= kSettleSec)
                    setPoint = std::min(avgFill, static_cast<double>(target + f.samples + maxBlock));
            } else {
                const double alpha = std::min(1.0, frameSec / 1.0);  // ~1 s smoothing
                avgFill += alpha * (fillEst - avgFill);
                const double errSec = (avgFill - setPoint) / host;
                constexpr double kp = 0.3, ki = 0.03;  // ~6 s time constant, damping ~0.9
                integ = std::clamp(integ + ki * errSec * frameSec, -0.002, 0.002);
                const double corr = std::clamp(kp * errSec + integ, -0.005, 0.005);
                rs.setCorrection(corr);
                driftPpm_.store(integ * 1e6);
            }
        }
        bufferedMs_.store(avgFill * 1000.0 / host);

        for (int c = 0; c < cfgChannels; ++c) inPtrs[c] = (c < f.channels) ? f.planes[c] : nullptr;
        const int outCap = static_cast<int>(scratch.empty() ? 0 : scratch[0].size());
        const int produced = rs.process(inPtrs, f.samples, outPtrs.data(), outCap);
        if (produced <= 0) continue;
        // Never overwrite data the readers have not consumed yet.
        if (w + produced - consumed > r->capacity - 2 * maxBlock) continue;
        for (int c = 0; c < r->channels; ++c)
            r->writeChan(c, w, c < cfgChannels ? outPtrs[static_cast<size_t>(c)] : nullptr, produced);
        written_.store(w + produced, std::memory_order_release);
    }
    conn.reset();
}

ReceiverStatus ReceiverEngine::status() const {
    ReceiverStatus s;
    s.state = static_cast<ConnectionState>(state_.load());
    s.source = source_;
    s.numChannels = numChannels_.load();
    s.sourceSampleRate = sourceRate_.load();
    s.hostSampleRate = usedHostRate_.load() > 0 ? usedHostRate_.load() : hostRate_.load();
    s.targetLatencyMs = targetMs_.load();
    s.bufferedMs = bufferedMs_.load();
    s.driftPpm = driftPpm_.load();
    s.framesReceived = frames_.load();
    s.underruns = underruns_.load();
    s.resyncs = resyncs_.load();
    s.bytesReceived = bytes_.load();
    s.hostTimeAligned = timeMode_.load();
    s.timelineJumps = timeline_.jumps();
    return s;
}

namespace {
struct ReceiverRegistry {
    std::mutex m;
    std::map<std::string, std::weak_ptr<ReceiverEngine>> engines;
};
ReceiverRegistry& receivers() {
    static ReceiverRegistry* r = new ReceiverRegistry;  // leaked on purpose
    return *r;
}
}  // namespace

}  // namespace detail

// ------------------------------------------------------------------ handle ---

std::shared_ptr<ReceiverHandle> ReceiverHandle::acquire(const std::string& source) {
    auto& reg = detail::receivers();
    std::shared_ptr<detail::ReceiverEngine> eng;
    {
        std::lock_guard<std::mutex> lk(reg.m);
        for (auto it = reg.engines.begin(); it != reg.engines.end();)
            it = it->second.expired() ? reg.engines.erase(it) : std::next(it);
        eng = reg.engines[source].lock();
        if (!eng) {
            eng = std::make_shared<detail::ReceiverEngine>(source);
            reg.engines[source] = eng;
        }
    }
    return std::shared_ptr<ReceiverHandle>(new ReceiverHandle(std::move(eng)));
}

ReceiverHandle::ReceiverHandle(std::shared_ptr<detail::ReceiverEngine> engine) : engine_(std::move(engine)) {
    tapId_ = engine_->addTap(requestedLatencyMs_);
}

ReceiverHandle::~ReceiverHandle() { engine_->removeTap(tapId_); }

const std::string& ReceiverHandle::source() const noexcept { return engine_->source(); }

void ReceiverHandle::prepare(double hostSampleRate, int maxBlockSize) { engine_->prepare(hostSampleRate, maxBlockSize); }

void ReceiverHandle::setTargetLatencyMs(double ms) {
    requestedLatencyMs_ = std::clamp(ms, kMinTargetLatencyMs, kMaxTargetLatencyMs);
    engine_->setTapLatency(tapId_, requestedLatencyMs_);
}

double ReceiverHandle::targetLatencyMs() const noexcept { return engine_->targetMs(); }

int ReceiverHandle::numChannels() const noexcept { return engine_->numChannels(); }

double ReceiverHandle::sourceSampleRate() const noexcept { return engine_->sourceRate(); }

void ReceiverHandle::read(int firstChannel, int numChannels, float* const* dst, int numSamples,
                          double hostSampleRate) noexcept {
    engine_->read(myGen_, firstChannel, numChannels, dst, numSamples, hostSampleRate);
}

void ReceiverHandle::read(int firstChannel, int numChannels, float* const* dst, int numSamples,
                          double hostSampleRate, const HostTime& time) noexcept {
    engine_->readTimed(myGen_, tl_, firstChannel, numChannels, dst, numSamples, hostSampleRate, time);
}

ReceiverStatus ReceiverHandle::status() const {
    ReceiverStatus s = engine_->status();
    {
        std::lock_guard<std::mutex> lk(engine_->tapsM_);
        s.users = static_cast<int>(engine_->taps_.size());
    }
    return s;
}

}  // namespace omtaudio
