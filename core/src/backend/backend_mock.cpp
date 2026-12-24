// SPDX-License-Identifier: MIT
// In-process fake OMT network. See include/omtaudio/mock.h.
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

#include "backend/backend.h"
#include "backend/redirect_tracker.h"
#include "backend/source_identity.h"
#include "omtaudio/mock.h"

namespace omtaudio::detail {

namespace {

constexpr double kPi = 3.14159265358979323846;

std::atomic<double> gSkewPpm{0.0};
std::atomic<int> gFrameSize{1024};
std::mutex gMisrouteM;
std::string gMisrouteTo;
int gMisrouteTimes = 0;
std::atomic<int> gPeerInfo{0};

struct TestSourceDef {
    const char* name;
    int channels;
    int rate;
};
constexpr TestSourceDef kTestSources[] = {
    {"MOCK (Tone 2ch 48k)", 2, 48000},   {"MOCK (Tone 8ch 48k)", 8, 48000},
    {"MOCK (Tone 32ch 48k)", 32, 48000}, {"MOCK (Tone 2ch 44.1k)", 2, 44100},
    {"MOCK (Tone 2ch 96k)", 2, 96000},
};

// ---- bus used by mock senders -> mock receivers ----------------------------

struct Frame {
    int channels = 0, samples = 0, rate = 0;
    int64_t ts = 0;
    std::vector<float> data;  // planar
};

struct Subscriber {
    std::mutex m;
    std::condition_variable cv;
    std::deque<Frame> q;
};

class Bus {
public:
    static Bus& get() {
        static Bus* b = new Bus;  // leaked on purpose (safe at plugin unload)
        return *b;
    }
    void addSender(const std::string& addr) {
        std::lock_guard<std::mutex> lk(m_);
        senders_[addr]++;
    }
    void removeSender(const std::string& addr) {
        std::lock_guard<std::mutex> lk(m_);
        if (--senders_[addr] <= 0) senders_.erase(addr);
    }
    std::vector<std::string> senders() {
        std::lock_guard<std::mutex> lk(m_);
        std::vector<std::string> v;
        for (auto& kv : senders_) v.push_back(kv.first);
        return v;
    }
    int subscriberCount(const std::string& addr) {
        std::lock_guard<std::mutex> lk(m_);
        auto it = subs_.find(addr);
        if (it == subs_.end()) return 0;
        int n = 0;
        for (auto& w : it->second)
            if (!w.expired()) ++n;
        return n;
    }
    void subscribe(const std::string& addr, const std::shared_ptr<Subscriber>& s) {
        std::lock_guard<std::mutex> lk(m_);
        subs_[addr].push_back(s);
    }
    void publish(const std::string& addr, const Frame& f) {
        std::vector<std::shared_ptr<Subscriber>> targets;
        {
            std::lock_guard<std::mutex> lk(m_);
            auto it = subs_.find(addr);
            if (it == subs_.end()) return;
            auto& v = it->second;
            for (size_t i = 0; i < v.size();) {
                if (auto s = v[i].lock()) {
                    targets.push_back(std::move(s));
                    ++i;
                } else {
                    v.erase(v.begin() + static_cast<std::ptrdiff_t>(i));
                }
            }
        }
        for (auto& s : targets) {
            {
                std::lock_guard<std::mutex> lk(s->m);
                s->q.push_back(f);
                while (s->q.size() > 200) s->q.pop_front();  // bounded
            }
            s->cv.notify_one();
        }
    }

private:
    std::mutex m_;
    std::map<std::string, int> senders_;
    std::map<std::string, std::vector<std::weak_ptr<Subscriber>>> subs_;
};

// ---- receivers ---------------------------------------------------------------

/// Generates a test tone in real time (paced by the steady clock, skewable).
class ToneReceive final : public IReceiveConn {
public:
    ToneReceive(int channels, int rate) : ch_(channels), rate_(rate) {
        start_ = std::chrono::steady_clock::now();
    }
    bool receiveAudio(AudioFrameView& out, int timeoutMs) override {
        const int n = std::max(16, gFrameSize.load());
        // Time at which the next frame is "complete" at the source clock.
        const double skew = 1.0 + gSkewPpm.load() * 1e-6;
        const double due = static_cast<double>(pos_ + n) / (rate_ * skew);
        const auto dueTp = start_ + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                                        std::chrono::duration<double>(due));
        const auto now = std::chrono::steady_clock::now();
        if (dueTp > now + std::chrono::milliseconds(timeoutMs)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(timeoutMs));
            return false;
        }
        if (dueTp > now) std::this_thread::sleep_until(dueTp);
        buf_.resize(static_cast<size_t>(ch_) * static_cast<size_t>(n));
        for (int c = 0; c < ch_; ++c) {
            float* d = buf_.data() + static_cast<size_t>(c) * static_cast<size_t>(n);
            const double w = 2.0 * kPi * 220.0 * (c + 1) / rate_;
            for (int i = 0; i < n; ++i) {
                const int64_t p = pos_ + i;
                float v = static_cast<float>(0.25 * std::sin(w * static_cast<double>(p % (int64_t(rate_) * 100))));
                if (p % rate_ == 0) v = 0.9f;  // 1-sample sync click every second
                d[i] = v;
            }
            out.planes[c] = d;
        }
        out.channels = ch_;
        out.samples = n;
        out.sampleRate = rate_;
        out.timestamp = pos_ * 10000000LL / rate_;
        pos_ += n;
        return true;
    }

private:
    int ch_, rate_;
    int64_t pos_ = 0;
    std::chrono::steady_clock::time_point start_;
    std::vector<float> buf_;
};

/// Virtual sources (mock::setRedirect).
struct Routes {
    std::mutex m;
    std::map<std::string, std::string> to;
    std::atomic<uint32_t> version{0};
    std::atomic<int> newsDelayMs{0};
    std::atomic<int> brokenSides{0};
    static Routes& get() {
        static Routes* r = new Routes;  // leaked on purpose
        return *r;
    }
    bool find(const std::string& from, std::string& dest) {
        std::lock_guard<std::mutex> lk(m);
        const auto it = to.find(from);
        if (it == to.end()) return false;
        dest = it->second;
        return true;
    }
    /// Final destination of `from`, through other virtual sources.
    std::string follow(std::string from) {
        std::string dest;
        for (int i = 0; i < 8 && find(from, dest); ++i) from = dest;
        return from;
    }
};

class BusReceive final : public IReceiveConn {
public:
    explicit BusReceive(const std::string& addr) : asked_(addr), redirects_(RedirectTracker::create(addr)) {
        connectTo(asked_);
    }
    bool reportsRedirects() const override { return true; }
    uint32_t redirectChanges() const override { return redirects_->changes(); }
    std::string redirectedTo() const override { return redirects_->target(); }
    bool redirectLost() const override { return redirects_->lost(); }
    PeerIdentity identity() override {
        // Only sources made with SenderHandle carry our tag.
        const auto senders = Bus::get().senders();
        const bool tagged = std::find(senders.begin(), senders.end(), peer_) != senders.end();
        const auto id = redirects_->check(tagged ? "mock" + sourceIdentityTags(peer_) : std::string(),
                                          [] { return Bus::get().senders(); });
        if (id == PeerIdentity::Wrong) return id;
        switch (gPeerInfo.load()) {
            case 1: return PeerIdentity::Pending;
            case 2: {
                const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now().time_since_epoch()).count();
                return (ms % 500) < 250 ? PeerIdentity::Pending : id;
            }
            default: return id;
        }
    }
    bool receiveAudio(AudioFrameView& out, int timeoutMs) override {
        followRoute();
        if (tone_) return tone_->receiveAudio(out, std::min(timeoutMs, 10));
        std::unique_lock<std::mutex> lk(sub_->m);
        // Short waits: a change of route must be noticed in the meantime.
        if (!sub_->cv.wait_for(lk, std::chrono::milliseconds(std::min(timeoutMs, 10)), [&] { return !sub_->q.empty(); }))
            return false;
        cur_ = std::move(sub_->q.front());
        sub_->q.pop_front();
        lk.unlock();
        out.channels = cur_.channels;
        out.samples = cur_.samples;
        out.sampleRate = cur_.rate;
        out.timestamp = cur_.ts;
        for (int c = 0; c < cur_.channels; ++c)
            out.planes[c] = cur_.data.data() + static_cast<size_t>(c) * static_cast<size_t>(cur_.samples);
        return true;
    }

private:
    using Clock = std::chrono::steady_clock;

    void connectTo(const std::string& addr) {
        peer_ = addr;
        std::string dest;
        if (!Routes::get().find(addr, dest)) {  // a real source: its announcement may be stale
            std::lock_guard<std::mutex> lk(gMisrouteM);
            if (gMisrouteTimes > 0) {
                --gMisrouteTimes;
                peer_ = gMisrouteTo;
            }
        }
        tone_.reset();
        sub_ = std::make_shared<Subscriber>();
        for (const auto& t : kTestSources)
            if (peer_ == t.name) tone_ = std::make_unique<ToneReceive>(t.channels, t.rate);
        if (!tone_) Bus::get().subscribe(peer_, sub_);
    }
    void say(const std::string& message, Clock::time_point when) {
        news_.push_back({"24/12/2026 10:00:00,[OMTReceive]," + message, when});
    }
    /// What libomt does when the source sends <OMTRedirect>, with its log lines.
    void followRoute() {
        const auto now = Clock::now();
        const uint32_t v = Routes::get().version.load();
        if (v != routesSeen_) {
            routesSeen_ = v;
            std::string dest;
            const bool virtualSource = Routes::get().find(asked_, dest);
            if (virtualSource) dest = dest.empty() ? dest : Routes::get().follow(dest);
            if (virtualSource && (!everRedirected_ || dest != dest_)) {
                const int delay = Routes::get().newsDelayMs.load();
                if (stuck_) {
                    say("Skipping redirect to " + dest + " due to existing side channel.", now);
                } else {
                    say((everRedirected_ ? "Redirecting " : "First redirect of ") + asked_ + " to " + dest,
                        now + std::chrono::milliseconds(std::max(delay, 0)));
                    stuck_ = !everRedirected_ && dest.empty();
                    move_ = !brokenSide_;
                    moveAt_ = now + std::chrono::milliseconds(std::max(-delay, 0));
                }
                if (!everRedirected_ && Routes::get().brokenSides.load() > 0) {
                    Routes::get().brokenSides.fetch_sub(1);
                    brokenSide_ = true;
                    say("First redirect of " + asked_ + " to " + dest, now);
                }
                everRedirected_ = true;
                dest_ = dest;
            }
        }
        while (!news_.empty() && news_.front().when <= now) {
            RedirectTracker::onLogLine(news_.front().line.c_str());
            news_.pop_front();
        }
        if (move_ && moveAt_ <= now) {
            move_ = false;
            connectTo(dest_.empty() ? asked_ : dest_);
        }
    }

    const std::string asked_;
    const std::shared_ptr<RedirectTracker> redirects_;
    std::string peer_;  // who answers
    std::shared_ptr<Subscriber> sub_;
    std::unique_ptr<ToneReceive> tone_;
    Frame cur_;
    uint32_t routesSeen_ = 0;
    bool everRedirected_ = false, stuck_ = false, brokenSide_ = false, move_ = false;
    std::string dest_;
    Clock::time_point moveAt_{};
    struct News { std::string line; Clock::time_point when; };
    std::deque<News> news_;
};

class MockSend final : public ISendConn {
public:
    explicit MockSend(std::string addr) : addr_(std::move(addr)) { Bus::get().addSender(addr_); }
    ~MockSend() override { Bus::get().removeSender(addr_); }
    bool sendAudio(const float* base, int channels, int samples, int rate, int64_t ts) override {
        Frame f;
        f.channels = channels;
        f.samples = samples;
        f.rate = rate;
        f.ts = ts;
        f.data.assign(base, base + static_cast<size_t>(channels) * static_cast<size_t>(samples));
        Bus::get().publish(addr_, f);
        return true;
    }
    int connections() override { return Bus::get().subscriberCount(addr_); }
    std::string address() override { return addr_; }

private:
    std::string addr_;
};

class MockBackend final : public IBackend {
public:
    BackendInfo info() const override { return {BackendKind::Mock, true, "mock (in-process test network)", {}}; }
    std::vector<std::string> discover() override {
        std::vector<std::string> v;
        for (const auto& t : kTestSources) v.emplace_back(t.name);
        for (auto& s : Bus::get().senders()) v.push_back(s);
        auto& routes = Routes::get();
        std::lock_guard<std::mutex> lk(routes.m);
        for (auto& kv : routes.to)
            if (std::find(v.begin(), v.end(), kv.first) == v.end()) v.push_back(kv.first);
        return v;
    }
    std::unique_ptr<IReceiveConn> openReceiver(const std::string& address) override {
        for (const auto& t : kTestSources)
            if (address == t.name) return std::make_unique<ToneReceive>(t.channels, t.rate);
        return std::make_unique<BusReceive>(address);  // waits for a mock sender with that address
    }
    std::unique_ptr<ISendConn> openSender(const std::string& name) override {
        return std::make_unique<MockSend>("MOCK (" + name + ")");
    }
};

}  // namespace

std::unique_ptr<IBackend> createMockBackend() { return std::make_unique<MockBackend>(); }

}  // namespace omtaudio::detail

namespace omtaudio::mock {

void setClockSkewPpm(double ppm) { detail::gSkewPpm.store(ppm); }
void setPeerInfo(PeerInfo mode) { detail::gPeerInfo.store(static_cast<int>(mode)); }
void setTestFrameSize(int samples) { detail::gFrameSize.store(std::max(16, std::min(samples, 8192))); }
void misrouteReceivers(const std::string& to, int times) {
    std::lock_guard<std::mutex> lk(detail::gMisrouteM);
    detail::gMisrouteTo = to;
    detail::gMisrouteTimes = times;
}
void setRedirect(const std::string& from, const std::string& to) {
    auto& r = detail::Routes::get();
    std::lock_guard<std::mutex> lk(r.m);
    r.to[from] = to;
    r.version.fetch_add(1);
}
void clearRedirects() {
    auto& r = detail::Routes::get();
    std::lock_guard<std::mutex> lk(r.m);
    r.to.clear();
    r.version.fetch_add(1);
}
void failToFollowRedirects(int times) { detail::Routes::get().brokenSides.store(times); }
void setRedirectNewsDelayMs(int ms) { detail::Routes::get().newsDelayMs.store(ms); }
std::vector<std::string> testSources() {
    std::vector<std::string> v;
    for (const auto& t : detail::kTestSources) v.emplace_back(t.name);
    return v;
}

}  // namespace omtaudio::mock
