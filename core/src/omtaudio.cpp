// SPDX-License-Identifier: MIT
#include "omtaudio/omtaudio.h"

#include <atomic>
#include <mutex>

#include "backend/backend.h"
#include "backend/source_identity.h"
#include "omtaudio/mock.h"
#include "platform/dynlib.h"

#ifndef OMTAUDIO_DEFAULT_MOCK
#define OMTAUDIO_DEFAULT_MOCK 0
#endif

#ifndef OMTAUDIO_VERSION_STRING
#define OMTAUDIO_VERSION_STRING "0.1.0"
#endif

namespace omtaudio {

namespace detail {

namespace {

struct Globals {
    std::mutex m;
    bool resolved = false;
    BackendKind requested = BackendKind::Auto;
    std::unique_ptr<IBackend> backend;
    std::mutex logM;
    std::function<void(const std::string&)> logCb;
    std::atomic<ResamplerQuality> quality{ResamplerQuality::High};
};

Globals& g() {
    static Globals* p = new Globals;  // leaked on purpose: no destructor runs at plugin unload
    return *p;
}

}  // namespace

IBackend& backend() {
    Globals& G = g();
    std::lock_guard<std::mutex> lk(G.m);
    if (!G.resolved) {
        BackendKind k = G.requested;
        if (k == BackendKind::Auto) {
            const std::string env = platform::getEnv("OMTAUDIO_BACKEND");
            if (env == "mock" || env == "MOCK") k = BackendKind::Mock;
            else if (env == "libomt" || env == "LIBOMT") k = BackendKind::LibOMT;
            else k = OMTAUDIO_DEFAULT_MOCK ? BackendKind::Mock : BackendKind::LibOMT;
        }
#if !OMTAUDIO_HAS_LIBOMT
        if (k == BackendKind::LibOMT) {
            logLine("built without libomt support: using mock backend");
            k = BackendKind::Mock;
        }
#endif
        if (k == BackendKind::Mock) G.backend = createMockBackend();
#if OMTAUDIO_HAS_LIBOMT
        else G.backend = createLibOmtBackend();
#endif
        G.resolved = true;
    }
    return *G.backend;
}

void logLine(const std::string& s) {
    Globals& G = g();
    std::lock_guard<std::mutex> lk(G.logM);
    if (G.logCb) G.logCb("[omtaudio] " + s);
}

ResamplerQuality currentQuality() { return g().quality.load(); }

}  // namespace detail

const char* versionString() noexcept { return OMTAUDIO_VERSION_STRING; }

const char* toString(ConnectionState s) noexcept {
    switch (s) {
        case ConnectionState::Unavailable: return "Unavailable";
        case ConnectionState::Connecting: return "Connecting";
        case ConnectionState::Connected: return "Connected";
        case ConnectionState::NoSignal: return "NoSignal";
    }
    return "?";
}

const char* toString(BackendKind k) noexcept {
    switch (k) {
        case BackendKind::Auto: return "Auto";
        case BackendKind::LibOMT: return "LibOMT";
        case BackendKind::Mock: return "Mock";
    }
    return "?";
}

bool setBackend(BackendKind kind) {
    auto& G = detail::g();
    std::lock_guard<std::mutex> lk(G.m);
    if (G.resolved) return false;
    G.requested = kind;
    return true;
}

BackendInfo backendInfo() { return detail::backend().info(); }

std::vector<std::string> listSources() {
    try {
        return detail::withoutRepeatedSources(detail::backend().discover());
    } catch (...) {
        return {};
    }
}

bool splitSourceName(const std::string& full, std::string& host, std::string& name) {
    const size_t open = full.find(" (");
    if (open == std::string::npos || full.size() < open + 3 || full.back() != ')') return false;
    host = full.substr(0, open);
    name = full.substr(open + 2, full.size() - open - 3);
    return !host.empty() && !name.empty();
}

std::string sourceNameKey(const std::string& name) { return detail::canonicalSourceName(name); }

void setResamplerQuality(ResamplerQuality q) { detail::g().quality.store(q); }
ResamplerQuality resamplerQuality() { return detail::g().quality.load(); }

void setLogCallback(std::function<void(const std::string&)> cb) {
    auto& G = detail::g();
    std::lock_guard<std::mutex> lk(G.logM);
    G.logCb = std::move(cb);
}

}  // namespace omtaudio
