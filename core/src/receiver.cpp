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
#include "backend/source_identity.h"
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
    void noteBlock(int n) noexcept {
        int cur = blockSeen_.load(std::memory_order_relaxed);
        while (cur < n && !blockSeen_.compare_exchange_weak(cur, n, std::memory_order_relaxed)) {}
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
    std::atomic<double> clockDriftPpm_{0.0};
    std::atomic<double> effectiveTargetMs_{0.0};
    std::atomic<uint64_t> bufferJumps_{0};
    std::atomic<uint64_t> identityMismatches_{0};
    std::atomic<uint64_t> reconnects_{0};
    mutable std::mutex addrM_;
    std::string openedAs_;
    std::string redirectedTo_;
    std::atomic<int> blockSeen_{0};  // largest block read since the network thread last looked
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
    noteBlock(numSamples);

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
    noteBlock(numSamples);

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

    // ---- Buffer-level control -------------------------------------------
    // The level is "fill": audio written but not yet read, measured just
    // before each frame is written (its minimum over the frame period), with
    // the readers' position interpolated in time.
    //  - Settling: after every resync the level is measured for kSettleSec;
    //    any excess over the target is then discarded in one go.
    //  - Gross excess at any time (e.g. a backlog that arrived in a burst after
    //    an underrun, or a reader stall) is discarded as soon as it has been
    //    there for kExcessHoldSec.
    //  - Target changes are applied with one jump once the value has been
    //    still for kTargetQuietSec.
    //  - Jumps never change pitch: ~5 ms crossfade. The PI loop only follows
    //    clock drift, with small gains, so it never audibly bends the pitch.
    constexpr double kSettleSec = 1.0;
    constexpr double kRecentSec = 0.3;
    constexpr double kExcessHoldSec = 0.15;
    constexpr double kTargetQuietSec = 0.2;
    constexpr double kFadeSec = 0.005;
    constexpr double kSettleTolSec = 0.003;
    constexpr double kKp = 0.1, kKi = 0.0025;        // critically damped, ~20 s
    constexpr double kMaxInteg = 0.001, kMaxCorr = 0.002;

    double avgFill = 0, integ = 0, corr = 0, setPoint = 0;
    double settleSec = 0;
    bool settling = true;
    int64_t appliedTarget = 0;          // samples; what readers and the loop use
    int64_t pendingTarget = -1;         // requested change waiting for quiet
    auto pendingSince = clock::now();
    int blockWin = 0, blockPrev = 0;    // observed host block (largest over ~1-2 s)
    auto lastBlockPoll = clock::now();

    struct Recent { double fill; double t; };
    Recent recent[256];
    int recentN = 0, recentHead = 0;
    double streamSec = 0;               // time base for the recent window (source seconds)

    // Crossfade state (allocated with the converter).
    std::vector<std::vector<float>> fadeOld;
    int fadeLen = 0, fadeDone = 0;
    bool fadeFromOld = false;

    bool needResync = true;
    uint64_t lastReadCount = 0, lastTimeReads = 0;
    auto lastTimeChange = clock::now() - std::chrono::seconds(10);
    auto lastReadChange = clock::now() - std::chrono::seconds(10);
    auto lastFrame = clock::now();
    auto lastStats = clock::now();
    bool everReceived = false;

    auto setCorrection = [&](double c) {
        corr = std::clamp(c, -kMaxCorr, kMaxCorr);
        rs.setCorrection(corr);
        driftPpm_.store(corr * 1e6);
        clockDriftPpm_.store(integ * 1e6);
    };
    auto resetRecent = [&] { recentN = 0; recentHead = 0; };
    auto pushRecent = [&](double fill) {
        recent[recentHead] = {fill, streamSec};
        recentHead = (recentHead + 1) % 256;
        recentN = std::min(recentN + 1, 256);
    };
    // Mean / min of the level over the last `sec` seconds; false if the window is not full yet.
    auto recentStats = [&](double sec, double& mean, double& mn) {
        double sum = 0, oldest = streamSec;
        int n = 0;
        mn = 1e300;
        for (int i = 0; i < recentN; ++i) {
            const Recent& e = recent[(recentHead - 1 - i + 256) % 256];
            if (streamSec - e.t > sec) break;
            sum += e.fill;
            mn = std::min(mn, e.fill);
            oldest = e.t;
            ++n;
        }
        mean = n ? sum / n : 0.0;
        return n >= 2 && streamSec - oldest >= sec * 0.6;
    };

    // Connection supervision. OMT finds a source by name -> port. After a
    // program is reopened that port may be stale: nobody answers there, or
    // another source does. Opening the connection again repeats the search.
    //  - No audio for retrySec: reopen (3 s, doubling up to 30 s).
    //  - Another source answered (identity tag, see source_identity.h): reopen,
    //    waiting 0.2 s, 0.4, 0.8, 1.6, then every 3 s. NEVER accepted: playing
    //    another source's audio is worse than waiting (and a renamed source must
    //    not be followed silently). Senders without our tag (OBS, vMix...) are
    //    always Ok, so they can never be blocked by this.
    //  - Identity not known yet (sender info not received): audio is held back
    //    for at most 0.3 s after connecting or after a gap, then accepted.
    //  - OMT routing (redirect_tracker.h): a virtual source may move us to
    //    another one, now or later. libomt does it; identity() then compares with
    //    the new source. The news of the move can come a little after the new
    //    source answers, so a wrong answer is final only after kNewsSec, silent
    //    meanwhile. For kWatchSec after a move every frame is checked.
    constexpr double kRetrySec = 3.0, kMaxRetrySec = 30.0;  // without audio
    constexpr double kIdentityWaitSec = 0.3;
    constexpr int kMaxWrongWaitMs = 3000;
    constexpr double kNewsSec = 0.25, kWatchSec = 2.0;
    double retrySec = kRetrySec;
    int wrongPeers = 0;               // consecutive wrong answers (for the back-off)
    bool identityKnown = false;
    auto connectedSince = clock::now();  // start of the current identity wait
    auto lastIdentityCheck = clock::now();
    auto lastResolve = clock::now();
    uint32_t redirectChanges = 0;
    std::string lastTarget;              // kept across reconnections
    auto lastMove = clock::now() - std::chrono::seconds(10);
    bool wrongAnswer = false;            // wrong, waiting for news
    auto wrongSince = clock::now();
    auto pauseBeforeReopen = [&](int ms) {
        conn.reset();
        for (int i = 0; i < ms / 20 && !stop_.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    };

    while (!stop_.load()) {
        if (!conn) {
            IBackend& be = backend();
            if (be.info().available) {
                // OMT looks names up as written; find the announced spelling first
                // (case, NFC/NFD, "." announced as "-"), see source_identity.h.
                const std::string addr = resolveSourceAddress(source_, be.discover());
                if (!be.readyToOpen(addr)) {
                    // Not announced (yet), or only just now: wait for it.
                    state_.store(static_cast<int>(everReceived ? ConnectionState::NoSignal : ConnectionState::Connecting));
                    {
                        std::lock_guard<std::mutex> lk(addrM_);
                        redirectedTo_.clear();
                    }
                    for (int i = 0; i < 5 && !stop_.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
                    continue;
                }
                if (addr != source_) logLine("\"" + source_ + "\" is announced as \"" + addr + "\"");
                {
                    std::lock_guard<std::mutex> lk(addrM_);
                    openedAs_ = addr;
                    redirectedTo_.clear();
                }
                redirectChanges = 0;
                wrongAnswer = false;
                conn = be.openReceiver(addr);
            }
            if (!conn) {
                state_.store(static_cast<int>(ConnectionState::Unavailable));
                for (int i = 0; i < 20 && !stop_.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
                continue;
            }
            if (!everReceived) state_.store(static_cast<int>(ConnectionState::Connecting));
            lastFrame = connectedSince = clock::now();
            identityKnown = false;
        }

        AudioFrameView f;
        bool got = conn->receiveAudio(f, 50);
        const auto now = clock::now();
        const bool afterGap = got && now - lastFrame > std::chrono::milliseconds(150);

        if (conn->redirectLost()) {
            logLine("\"" + source_ + "\": new destination not followed by libomt; connecting again");
            pauseBeforeReopen(0);
            continue;
        }
        if (const uint32_t rc = conn->redirectChanges(); rc != redirectChanges) {
            // Moved to another source: its identity is not known yet.
            redirectChanges = rc;
            const std::string target = conn->redirectedTo();
            {
                std::lock_guard<std::mutex> lk(addrM_);
                redirectedTo_ = target;
            }
            identityKnown = false;
            connectedSince = lastMove = now;
            if (target != lastTarget) {  // not when the same one is only found again
                logLine("\"" + source_ + "\" " + (target.empty() ? "is not redirected any more" : "is redirected to \"" + target + "\""));
                lastTarget = target;
                wrongPeers = 0;
                retrySec = kRetrySec;
            }
        }

        // Is it the right source? libomt reconnects by itself too, so look again
        // after any gap and from time to time.
        if (!identityKnown || afterGap || now - lastIdentityCheck > std::chrono::milliseconds(200) ||
            now - lastMove < std::chrono::duration<double>(kWatchSec)) {
            lastIdentityCheck = now;
            const PeerIdentity id = conn->identity();
            if (id != PeerIdentity::Wrong) wrongAnswer = false;
            if (id == PeerIdentity::Wrong) {
                if (!wrongAnswer) {
                    wrongAnswer = true;
                    wrongSince = now;
                }
                identityKnown = false;
                if (conn->reportsRedirects() && now - wrongSince < std::chrono::duration<double>(kNewsSec)) continue;
                ++wrongPeers;
                identityMismatches_.fetch_add(1, std::memory_order_relaxed);
                logLine("\"" + source_ + "\": another source answered; searching again (" + std::to_string(wrongPeers) + ")");
                if (everReceived) state_.store(static_cast<int>(ConnectionState::NoSignal));
                pauseBeforeReopen(std::min(200 << std::min(wrongPeers - 1, 4), kMaxWrongWaitMs));
                continue;
            }
            if (id == PeerIdentity::Pending) {
                // Unknown again only matters after a gap (possible silent reconnection
                // by libomt); while audio flows without interruption, keep going.
                if (identityKnown && afterGap) {
                    identityKnown = false;
                    connectedSince = now;
                }
            } else {
                identityKnown = true;
                if (got) wrongPeers = 0;
                if (redirectChanges != 0) {  // the check may have completed the name
                    std::string target = conn->redirectedTo();
                    std::lock_guard<std::mutex> lk(addrM_);
                    redirectedTo_ = std::move(target);
                }
            }
        }
        if (got && !identityKnown && std::chrono::duration<double>(now - connectedSince).count() < kIdentityWaitSec)
            got = false;  // held back: discarded, not delayed
        if (!got && now - lastFrame > std::chrono::seconds(1) && now - lastResolve > std::chrono::seconds(1)) {
            // Waiting for audio: has the source appeared under another spelling?
            lastResolve = now;
            std::string opened;
            {
                std::lock_guard<std::mutex> lk(addrM_);
                opened = openedAs_;
            }
            const std::string addr = resolveSourceAddress(source_, backend().discover());
            // Another spelling, or gone (then wait for it to come back, see readyToOpen).
            if (addr != opened || !backend().stillListed(opened)) {
                pauseBeforeReopen(0);
                continue;
            }
        }
        if (got) {
            retrySec = kRetrySec;
        } else if (std::chrono::duration<double>(now - std::max(lastFrame, lastMove)).count() > retrySec) {
            retrySec = std::min(retrySec * 2, kMaxRetrySec);
            logLine("\"" + source_ + "\": no audio; searching again");
            if (everReceived) state_.store(static_cast<int>(ConnectionState::NoSignal));
            reconnects_.fetch_add(1, std::memory_order_relaxed);
            pauseBeforeReopen(20);
            continue;
        }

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
        if (now - lastBlockPoll > std::chrono::seconds(1)) {
            lastBlockPoll = now;
            const int seen = blockSeen_.exchange(0, std::memory_order_relaxed);
            blockWin = std::max(seen, blockPrev);  // largest block over the last 1-2 s
            blockPrev = seen;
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
        const int maxBlock = maxBlock_.load();
        // Effective target: requested, but at least one host block + 15 ms.
        const int block = blockWin > 0 ? blockWin : maxBlock;
        const double effMs = std::max(targetMs_.load(), 1000.0 * block / host + 15.0);
        effectiveTargetMs_.store(effMs);
        const int64_t wantTarget = static_cast<int64_t>(effMs * host / 1000.0);

        // (Re)allocate the ring when channels grow or the rate needs more room.
        PlanarRing* r = ring_.ownerGet();
        const int wantCap = nextPow2(static_cast<int>(
            std::max<double>(host * 2.0, 4.0 * static_cast<double>(wantTarget) + 4.0 * maxBlock + 16384)));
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
            fadeOld.assign(static_cast<size_t>(cfgChannels),
                           std::vector<float>(static_cast<size_t>(kFadeSec * host) + 2, 0.0f));
            fadeLen = fadeDone = 0;
            needResync = true;
            integ = 0;
        }
        const int fadeS = std::max(1, static_cast<int>(kFadeSec * host));

        // Where are the readers? fill = written - (end of the block being read).
        int64_t w = written_.load(std::memory_order_relaxed);
        int64_t consumed = 0;
        if (!(timeMode && timeline_.leadStreamEnd(consumed))) {
            const Cycle cyc = CycleClock::unpack(clock_.loadWord(), w);
            consumed = cyc.pos + cyc.len;
        }
        int64_t fill = w - consumed;
        const int64_t safety = std::max(block, 64) + static_cast<int64_t>(0.002 * host);

        // ---- one-shot level corrections (writer side only: readers never notice
        // anything but the audio, and it works the same in both alignment modes)
        // Discard d samples of not-yet-played audio, crossfading what would have
        // played into what comes next.
        auto discard = [&](int64_t d) -> int64_t {
            d = std::min(d, fill - safety);
            if (d < 8) return 0;
            const int F = static_cast<int>(std::min<int64_t>(fadeS, d));
            for (int c = 0; c < cfgChannels && c < r->channels; ++c)
                r->readChan(c, w - d, fadeOld[static_cast<size_t>(c)].data(), F);
            w -= d;
            fill -= d;
            written_.store(w, std::memory_order_release);
            fadeLen = F;
            fadeDone = 0;
            fadeFromOld = true;
            bufferJumps_.fetch_add(1, std::memory_order_relaxed);
            return d;
        };
        // Insert `ins` samples of silence: fade out the tail, silence, fade in.
        auto insertSilence = [&](int64_t ins) -> int64_t {
            ins = std::min<int64_t>(ins, r->capacity - 4 * static_cast<int64_t>(maxBlock) - fill - 2 * fadeS);
            if (ins < 8) return 0;
            const int F = static_cast<int>(std::clamp<int64_t>(fill - block, 0, fadeS));
            for (int c = 0; c < r->channels && F > 0; ++c) {
                float* tmp = fadeOld[static_cast<size_t>(std::min(c, cfgChannels - 1))].data();
                r->readChan(c, w - F, tmp, F);
                for (int i = 0; i < F; ++i) tmp[i] *= 1.0f - static_cast<float>(i + 1) / static_cast<float>(F + 1);
                r->writeChan(c, w - F, tmp, F);
            }
            r->zero(w, static_cast<int>(ins));
            w += ins;
            fill += ins;
            written_.store(w, std::memory_order_release);
            fadeLen = fadeS;
            fadeDone = 0;
            fadeFromOld = false;
            bufferJumps_.fetch_add(1, std::memory_order_relaxed);
            return ins;
        };

        if (needResync || fill < 0) {
            // Restart the buffer `target` samples ahead of the readers, with silence.
            appliedTarget = wantTarget;
            pendingTarget = -1;
            targetSamples_.store(appliedTarget, std::memory_order_relaxed);
            const int64_t newW = consumed + appliedTarget;
            const int64_t zFrom = std::max(w, newW - r->capacity);
            if (newW > zFrom) r->zero(zFrom, static_cast<int>(newW - zFrom));
            written_.store(newW, std::memory_order_release);
            w = newW;
            fill = appliedTarget;
            avgFill = setPoint = static_cast<double>(appliedTarget);
            settling = true;
            settleSec = 0;
            resetRecent();
            fadeLen = fadeDone = 0;
            setCorrection(integ);  // keep the learned clock drift while settling
            if (!needResync || everReceived) resyncs_.fetch_add(1, std::memory_order_relaxed);
            needResync = false;
        }

        // Host-time mode: far too much buffered -> move every instance forward
        // together (in processing-order mode the readers do this themselves).
        if (timeMode && readersActive && fill > 2 * appliedTarget + 2 * maxBlock + 4096) {
            timeline_.shift(fill - appliedTarget);
            fill = appliedTarget;
            avgFill = setPoint = static_cast<double>(appliedTarget);
            settling = true;
            settleSec = 0;
            resetRecent();
            resyncs_.fetch_add(1, std::memory_order_relaxed);
        }

        if (!readersActive && fill > appliedTarget) {
            // Nobody is reading: keep the buffer short instead of filling it.
            bufferedMs_.store(static_cast<double>(fill) * 1000.0 / host);
            continue;
        }

        // Readers' position, continuous: start of the last cycle + elapsed time.
        // If the readers have not advanced for a while (DAW stall), the level
        // is not meaningful: hold the loop until they move again.
        double fillEst = static_cast<double>(fill);
        bool readersStalled = false;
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
            const double ageSec = (nowNs - static_cast<double>(an)) * 1e-9;
            readersStalled = ageSec > std::max(3.0 * std::max(al, 1) / host, 0.02);
            double pos = static_cast<double>(ap) + ageSec * host;
            pos = std::clamp(pos, static_cast<double>(ap), static_cast<double>(ap + 2 * std::max(al, 1)));
            fillEst = static_cast<double>(w) - pos;
            break;
        }

        const double frameSec = static_cast<double>(f.samples) / f.sampleRate;
        if (readersActive && !readersStalled) {
            streamSec += frameSec;
            pushRecent(fillEst);
            double mean = 0, mn = 0;

            // 1) Live target change: wait until the value is still, then one jump.
            if (wantTarget != appliedTarget) {
                if (wantTarget != pendingTarget) {
                    pendingTarget = wantTarget;
                    pendingSince = now;
                } else if (now - pendingSince >= std::chrono::duration<double>(kTargetQuietSec)) {
                    const int64_t delta = wantTarget - appliedTarget;
                    const int64_t done = delta > 0 ? insertSilence(delta) : -discard(-delta);
                    appliedTarget = wantTarget;
                    pendingTarget = -1;
                    targetSamples_.store(appliedTarget, std::memory_order_relaxed);
                    setPoint += static_cast<double>(done);
                    avgFill += static_cast<double>(done);
                    fillEst += static_cast<double>(done);
                    resetRecent();
                    pushRecent(fillEst);
                    if (settling) settleSec = 0;  // measure again at the new level
                }
            } else {
                pendingTarget = -1;
            }

            const double target = static_cast<double>(appliedTarget);
            const double tol = kSettleTolSec * host;
            // 2) Gross excess at any time (backlog burst after an underrun, reader stall...).
            const double hiMargin = std::max(2.0 * f.samples + block, 0.015 * host);
            if (recentStats(kExcessHoldSec, mean, mn) && mn > std::max(setPoint, target) + hiMargin) {
                const int64_t d = discard(static_cast<int64_t>(mean - target));
                integ = 0;
                setCorrection(0);
                fillEst -= static_cast<double>(d);
                avgFill = setPoint = fillEst;
                settling = true;  // re-measure from here
                settleSec = 0;
                resetRecent();
            } else if (settling) {
                // 3) End of settling: discard whatever is above the target, once.
                settleSec += frameSec;
                if (settleSec >= kSettleSec && recentStats(kRecentSec, mean, mn)) {
                    double level = mean;
                    if (mean - target > tol) {
                        level -= static_cast<double>(discard(static_cast<int64_t>(mean - target)));
                        integ = 0;  // the excess was not clock drift
                    }
                    setPoint = avgFill = level;
                    settling = false;
                    setCorrection(integ);
                }
            } else if (std::abs(fillEst - setPoint) > hiMargin) {
                // Far off (burst, stall, jitter spike): not clock drift. Hold the
                // loop; a lasting excess is discarded by (2), a lasting deficit
                // ends in a resync.
            } else {
                // 4) Clock drift: PI on the smoothed level, small gains.
                const double alpha = std::min(1.0, frameSec / 1.0);  // ~1 s smoothing
                avgFill += alpha * (fillEst - avgFill);
                const double errSec = (avgFill - setPoint) / host;
                integ = std::clamp(integ + kKi * errSec * frameSec, -kMaxInteg, kMaxInteg);
                setCorrection(kKp * errSec + integ);
            }
        }
        bufferedMs_.store(avgFill * 1000.0 / host);

        for (int c = 0; c < cfgChannels; ++c) inPtrs[c] = (c < f.channels) ? f.planes[c] : nullptr;
        const int outCap = static_cast<int>(scratch.empty() ? 0 : scratch[0].size());
        const int produced = rs.process(inPtrs, f.samples, outPtrs.data(), outCap);
        if (produced <= 0) continue;
        // Never overwrite data the readers have not consumed yet.
        if (w + produced - consumed > r->capacity - 2 * maxBlock) continue;
        // Pending crossfade after a jump.
        if (fadeDone < fadeLen) {
            const int m = std::min(produced, fadeLen - fadeDone);
            for (int c = 0; c < cfgChannels; ++c) {
                float* o = outPtrs[static_cast<size_t>(c)];
                const float* old = fadeOld[static_cast<size_t>(c)].data();
                for (int i = 0; i < m; ++i) {
                    const float g = static_cast<float>(fadeDone + i + 1) / static_cast<float>(fadeLen + 1);
                    o[i] = o[i] * g + (fadeFromOld ? old[fadeDone + i] * (1.0f - g) : 0.0f);
                }
            }
            fadeDone += m;
        }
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
    s.effectiveTargetMs = effectiveTargetMs_.load() > 0 ? effectiveTargetMs_.load() : s.targetLatencyMs;
    s.playbackSpeed = 1.0 + s.driftPpm * 1e-6;
    s.clockDriftPpm = clockDriftPpm_.load();
    s.bufferJumps = bufferJumps_.load();
    s.identityMismatches = identityMismatches_.load();
    s.reconnects = reconnects_.load();
    {
        std::lock_guard<std::mutex> lk(addrM_);
        s.openedAs = openedAs_;
        s.redirectedTo = redirectedTo_;
    }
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
