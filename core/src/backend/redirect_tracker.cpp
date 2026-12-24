// SPDX-License-Identifier: MIT
#include "backend/redirect_tracker.h"

#include <algorithm>

#include "backend/source_identity.h"
#include "platform/dynlib.h"

namespace omtaudio::detail {

namespace {

constexpr auto kSwitchTime = std::chrono::milliseconds(2000);  // old source may still answer

struct Registry {
    std::mutex m;
    std::vector<std::weak_ptr<RedirectTracker>> list;
    RedirectTracker::Convert toLog = nullptr, fromLog = nullptr;
};
Registry& registry() {
    static Registry* r = new Registry;  // leaked on purpose (safe at plugin unload)
    return *r;
}

std::string toLogText(const std::string& s) {
    const auto f = registry().toLog;
    return f ? f(s) : platform::toSystemText(s);
}
std::string fromLogText(const std::string& s) {
    const auto f = registry().fromLog;
    return f ? f(s) : platform::fromSystemText(s);
}

bool startsWith(const std::string& s, const std::string& prefix) { return s.compare(0, prefix.size(), prefix) == 0; }

}  // namespace

RedirectTracker::RedirectTracker(const std::string& address) : address_(address), addressInLog_(toLogText(address)) {}

std::shared_ptr<RedirectTracker> RedirectTracker::create(const std::string& address) {
    std::shared_ptr<RedirectTracker> t(new RedirectTracker(address));
    auto& r = registry();
    std::lock_guard<std::mutex> lk(r.m);
    r.list.erase(std::remove_if(r.list.begin(), r.list.end(), [](const auto& w) { return w.expired(); }), r.list.end());
    r.list.push_back(t);
    return t;
}

void RedirectTracker::onLogLine(const char* line) noexcept {
    if (!line) return;
    try {
        // "<date>,[<module>],<message>". Only the module that follows redirects,
        // and only at the start of the line: names from the network may be
        // anywhere else in it. (The date depends on the locale but has no "[".)
        static const std::string kModule = ",[OMTReceive],";
        const std::string s(line);
        const size_t at = s.find('[');
        if (at == 0 || at == std::string::npos || s.compare(at - 1, kModule.size(), kModule) != 0) return;
        const std::string message = s.substr(at - 1 + kModule.size());
        std::vector<std::shared_ptr<RedirectTracker>> targets;
        {
            auto& r = registry();
            std::lock_guard<std::mutex> lk(r.m);
            for (auto& w : r.list)
                if (auto t = w.lock()) targets.push_back(std::move(t));
        }
        for (auto& t : targets) t->onMessage(message);
    } catch (...) {  // out of memory: never throw into libomt
    }
}

void RedirectTracker::onMessage(const std::string& message) {
    std::lock_guard<std::mutex> lk(m_);
    const std::string first = "First redirect of " + addressInLog_ + " to ";
    const std::string next = "Redirecting " + addressInLog_ + " to ";
    if (startsWith(message, first)) {
        ++firsts_;
        setTarget(message.substr(first.size()));
        return;
    }
    if (startsWith(message, next)) {
        const std::string text = message.substr(next.size());
        if (firsts_ > 1 && text != targetInLog_) lost_.store(true, std::memory_order_release);
        setTarget(text);
        return;
    }
    static const std::string kSkip = "Skipping redirect to ", kSkipEnd = " due to existing side channel.";
    // This line does not say whose redirect it is. It matters only to a receiver
    // in the state described in the header; reopening one by mistake is harmless.
    if (firstWasEmpty_ && target_.empty() && startsWith(message, kSkip) &&
        message.size() > kSkip.size() + kSkipEnd.size())
        lost_.store(true, std::memory_order_release);
}

void RedirectTracker::setTarget(const std::string& logText) {  // m_ held
    if (!any_ && logText.empty()) firstWasEmpty_ = true;
    if (any_ ? logText == targetInLog_ : logText.empty()) {
        any_ = true;
        return;  // no change
    }
    any_ = true;
    previous_ = target_.empty() ? address_ : target_;
    targetInLog_ = logText;
    target_ = fromLogText(logText);
    changedAt_ = std::chrono::steady_clock::now();
    changes_.fetch_add(1, std::memory_order_acq_rel);
}

std::string RedirectTracker::target() const {
    std::lock_guard<std::mutex> lk(m_);
    return target_;
}

PeerIdentity RedirectTracker::check(const std::string& senderVersion, const Discover& discover) {
    std::string expected, previous, inLog;
    bool redirected, switching;
    {
        std::lock_guard<std::mutex> lk(m_);
        expected = target_.empty() ? address_ : target_;
        previous = previous_;
        inLog = targetInLog_;
        redirected = !target_.empty();
        switching = !previous_.empty() && std::chrono::steady_clock::now() - changedAt_ < kSwitchTime;
    }
    PeerIdentity id = checkSourceIdentity(senderVersion, expected);
    if (id == PeerIdentity::Wrong && redirected && discover) {
        // Did the log lose characters of the target? Then the real name is a listed
        // source that the log would write like this (libomt can only connect to
        // listed ones).
        for (const auto& s : discover()) {
            if (toLogText(s) != inLog || checkSourceIdentity(senderVersion, s) != PeerIdentity::Ok) continue;
            std::lock_guard<std::mutex> lk(m_);
            if (targetInLog_ == inLog) target_ = s;
            return PeerIdentity::Ok;
        }
    }
    if (id == PeerIdentity::Wrong && switching && checkSourceIdentity(senderVersion, previous) == PeerIdentity::Ok)
        return PeerIdentity::Pending;  // about to be moved
    return id;
}

void RedirectTracker::setLogEncodingForTests(Convert toLog, Convert fromLog) {
    auto& r = registry();
    std::lock_guard<std::mutex> lk(r.m);
    r.toLog = toLog;
    r.fromLog = fromLog;
}

}  // namespace omtaudio::detail
