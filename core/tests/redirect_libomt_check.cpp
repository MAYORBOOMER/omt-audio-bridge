// SPDX-License-Identifier: MIT
// OMT routing (omt_send_setredirect) against the REAL libomt, over the local
// network stack. Not part of ctest: it needs libomt, discovery and a free network.
//
//   omtaudio_redirect_check              everything in one process
//   omtaudio_redirect_check --stress 50   the same process connects 50 times and changes
//                                        the destination twice each time
//   omtaudio_redirect_check --router     only a virtual source "Check Router" whose
//                                        destination is typed on stdin (empty = none)
//   omtaudio_redirect_check --sources    only the destination sources
//   omtaudio_redirect_check --receive "PC (Check Router)" [seconds]
//                                        only an OMT Receive, one status line per second
//
// It does by hand what OMT Matrix Router does: a source without audio that
// redirects its receivers, here to two OMT Send sources (with our identity tag)
// and to one source of "another program" (no tag).
#include <omtaudio/omtaudio.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "libomt.h"
#include "platform/dynlib.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace omtaudio;
using Clock = std::chrono::steady_clock;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kRate = 48000;
constexpr int kBlock = 480;

struct Api {
    decltype(&omt_send_create) create = nullptr;
    decltype(&omt_send_destroy) destroy = nullptr;
    decltype(&omt_send) send = nullptr;
    decltype(&omt_send_setredirect) setRedirect = nullptr;
    decltype(&omt_send_getaddress) getAddress = nullptr;
    bool load() {
        // Same file the core has just loaded: backendInfo().description = "libomt (<path>)".
        const std::string d = backendInfo().description;
        const size_t a = d.find('('), b = d.rfind(')');
        if (!backendInfo().available || a == std::string::npos || b <= a) return false;
        std::string err;
        const auto lib = detail::platform::loadLibrary(d.substr(a + 1, b - a - 1), err);
        const auto get = [&](auto& f, const char* n) {
            f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(detail::platform::findSymbol(lib, n));
            return f != nullptr;
        };
        return lib && get(create, "omt_send_create") && get(destroy, "omt_send_destroy") && get(send, "omt_send") &&
               get(setRedirect, "omt_send_setredirect") && get(getAddress, "omt_send_getaddress");
    }
    std::string address(omt_send_t* s) const {
        char buf[OMT_MAX_STRING_LENGTH] = {};
        getAddress(s, buf, OMT_MAX_STRING_LENGTH);
        return buf;
    }
};

double seconds(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

template <class S>
std::string redirectedTo(const S& s) {
    if constexpr (requires { s.redirectedTo; }) return s.redirectedTo;
    else return "(not reported)";
}

/// Level of a tone in a block (Goertzel-like correlation).
double toneLevel(const std::vector<float>& x, double f) {
    double re = 0, im = 0;
    for (size_t i = 0; i < x.size(); ++i) {
        re += x[i] * std::cos(2 * kPi * f * double(i) / kRate);
        im += x[i] * std::sin(2 * kPi * f * double(i) / kRate);
    }
    return 2 * std::sqrt(re * re + im * im) / double(x.size());
}

struct Sources {
    // 400 Hz and 1000 Hz: OMT Send. 600 Hz: another program (libomt used directly, no tag).
    std::shared_ptr<SenderHandle> voz, bateria;
    omt_send_t* foreign = nullptr;
    const Api& api;
    int64_t n = 0;
    std::vector<float> buf = std::vector<float>(kBlock);
    explicit Sources(const Api& a) : api(a) {
        voz = SenderHandle::acquire("Check Voz", 1);
        bateria = SenderHandle::acquire("Check Bater\xC3\xAD" "a", 1);
        voz->prepare(kRate, kBlock);
        bateria->prepare(kRate, kBlock);
        foreign = api.create("Check Foreign", OMTQuality_Default);
    }
    ~Sources() { api.destroy(foreign); }
    const float* tone(double f) {
        for (int i = 0; i < kBlock; ++i) buf[size_t(i)] = float(0.3 * std::sin(2 * kPi * f * double(n + i) / kRate));
        return buf.data();
    }
    void process() {
        const float* p[1] = {tone(400)};
        voz->write(0, 1, p, kBlock, kRate);
        p[0] = tone(1000);
        bateria->write(0, 1, p, kBlock, kRate);
        OMTMediaFrame f{};
        f.Type = OMTFrameType_Audio;
        f.Codec = OMTCodec_FPA1;
        f.Timestamp = n * 10000000LL / int64_t(kRate);
        f.SampleRate = int(kRate);
        f.Channels = 1;
        f.SamplesPerChannel = kBlock;
        f.Data = const_cast<float*>(tone(600));
        f.DataLength = kBlock * 4;
        api.send(foreign, &f);
        n += kBlock;
    }
};

void paced(double sec, const std::function<void()>& fn) {
    const auto t0 = Clock::now();
    for (int b = 0; b * kBlock < sec * kRate; ++b) {
        std::this_thread::sleep_until(t0 + std::chrono::microseconds(int64_t(b) * kBlock * 1000000 / int64_t(kRate)));
        fn();
    }
}

struct Listener {
    std::shared_ptr<ReceiverHandle> rx;
    std::vector<float> out = std::vector<float>(kBlock);
    explicit Listener(const std::string& src) : rx(ReceiverHandle::acquire(src)) { rx->prepare(kRate, kBlock); }
    void process() {
        float* o[1] = {out.data()};
        rx->read(0, 1, o, kBlock, kRate);
    }
    double level(double f) const { return toneLevel(out, f); }
};

int gFail = 0;

/// Runs `sec` seconds and says when the wanted tone started (0 = silence wanted).
void phase(const char* what, double sec, Sources& src, Listener& l, double wantHz, double maxDelay) {
    const auto t0 = Clock::now();
    const auto s0 = l.rx->status();
    double first = -1;
    int wrongBlocks = 0, last = 0;
    paced(sec, [&] {
        src.process();
        l.process();
        const double levels[3] = {l.level(400), l.level(600), l.level(1000)};
        const double freqs[3] = {400, 600, 1000};
        bool right = false, any = false;
        for (int i = 0; i < 3; ++i) {
            if (levels[i] < 0.1) continue;
            any = true;
            if (freqs[i] == wantHz) right = true;
        }
        if (right && first < 0) first = seconds(t0);
        if (first >= 0 && any && !right) ++wrongBlocks;
        last = right ? 1 : (any ? -1 : 0);
    });
    const auto s = l.rx->status();
    const bool ok = wantHz > 0 ? (first >= 0 && first <= maxDelay && last == 1 && wrongBlocks == 0) : last == 0;
    if (!ok) ++gFail;
    std::printf("%s %-58s start %5.2f s | %-10s mismatches +%llu reconnects +%llu | redirectedTo \"%s\"\n", ok ? "ok  " : "FAIL",
                what, first, toString(s.state), (unsigned long long)(s.identityMismatches - s0.identityMismatches),
                (unsigned long long)(s.reconnects - s0.reconnects), redirectedTo(s).c_str());
    std::fflush(stdout);
}

/// Seconds until `hz` is the only tone heard for 0.2 s; -1 if not within `maxSec`.
double settleOn(double hz, double maxSec, Sources& src, Listener& l) {
    const auto t0 = Clock::now();
    double since = -1;
    while (seconds(t0) < maxSec) {
        paced(0.05, [&] { src.process(); l.process(); });
        bool only = l.level(hz) > 0.1;
        for (double f : {400.0, 600.0, 1000.0})
            if (f != hz && l.level(f) > 0.1) only = false;
        if (!only) since = -1;
        else if (since < 0) since = seconds(t0);
        else if (seconds(t0) - since > 0.2) return since;
    }
    return -1;
}

void waitListed(const std::string& name) {
    for (int i = 0; i < 100; ++i) {
        for (const auto& s : listSources())
            if (s == name) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    std::printf("warning: \"%s\" not listed by discovery\n", name.c_str());
}

}  // namespace

int main(int argc, char** argv) {
#if defined(_WIN32)
    SetConsoleOutputCP(CP_UTF8);
#endif
    const std::string mode = argc > 1 ? argv[1] : "";
    setBackend(BackendKind::LibOMT);
    setLogCallback([](const std::string& s) { std::printf("     core: %s\n", s.c_str()); });
    Api api;
    if (!api.load()) {
        std::printf("libomt not available: %s\n", backendInfo().error.c_str());
        return 2;
    }

    if (mode == "--receive") {
        Listener l(argc > 2 ? argv[2] : "");
        const int sec = argc > 3 ? std::atoi(argv[3]) : 3600;
        for (int i = 0; i < sec; ++i) {
            paced(1.0, [&] { l.process(); });
            const auto s = l.rx->status();
            std::printf("%3d s %-10s 400 Hz %.2f  600 Hz %.2f  1000 Hz %.2f | mismatches %llu reconnects %llu | redirectedTo \"%s\"\n",
                        i + 1, toString(s.state), l.level(400), l.level(600), l.level(1000),
                        (unsigned long long)s.identityMismatches, (unsigned long long)s.reconnects, redirectedTo(s).c_str());
            std::fflush(stdout);
        }
        return 0;
    }
    if (mode == "--sources") {
        Sources src(api);
        for (;;) paced(3600, [&] { src.process(); });
    }

    omt_send_t* router = api.create("Check Router", OMTQuality_Default);
    if (!router) {
        std::printf("omt_send_create failed (see the libomt log)\n");
        return 2;
    }
    const std::string routerAddr = api.address(router);
    if (mode == "--router") {
        std::printf("virtual source: %s\n", routerAddr.c_str());
        std::string line;
        while (std::getline(std::cin, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
            api.setRedirect(router, line.c_str());
            std::printf("redirected to \"%s\"\n", line.c_str());
            std::fflush(stdout);
        }
        api.destroy(router);
        return 0;
    }

    {
        Sources src(api);
        paced(1.5, [&] { src.process(); });  // announced after 0.7 s
        const std::string voz = src.voz->status().address, bat = src.bateria->status().address, other = api.address(src.foreign);
        std::printf("router \"%s\" -> \"%s\", \"%s\", \"%s\"\n", routerAddr.c_str(), voz.c_str(), bat.c_str(), other.c_str());
        for (const auto& a : {routerAddr, voz, bat, other}) waitListed(a);

        if (mode == "--stress") {
            const int times = argc > 2 ? std::atoi(argv[2]) : 50;
            const struct { std::string addr; double hz; } dest[3] = {{voz, 400}, {other, 600}, {bat, 1000}};
            double worst = 0;
            uint64_t mismatches = 0;
            int changes = 0;
            for (int i = 0; i < times; ++i) {
                api.setRedirect(router, dest[i % 3].addr.c_str());
                paced(0.1, [&] { src.process(); });
                Listener l(routerAddr);
                for (int k = 0; k < 3; ++k) {
                    const auto& d = dest[(i + k) % 3];
                    if (k) api.setRedirect(router, d.addr.c_str());
                    const double t = settleOn(d.hz, 6, src, l);
                    ++changes;
                    if (t < 0) {
                        ++gFail;
                        std::printf("FAIL connection %d, step %d: %s not heard; redirectedTo \"%s\"\n", i + 1, k, d.addr.c_str(),
                                    redirectedTo(l.rx->status()).c_str());
                    }
                    worst = std::max(worst, t);
                }
                mismatches += l.rx->status().identityMismatches;
            }
            std::printf("%d connections, %d destinations: %d failures, slowest %.2f s, mismatches %llu\n", times, changes, gFail,
                        worst, (unsigned long long)mismatches);
            std::fflush(stdout);
            api.destroy(router);
            return gFail ? 1 : 0;
        }

        api.setRedirect(router, voz.c_str());
        {
            Listener l(routerAddr);
            phase("connect: router -> OMT Send \"Voz\"", 4, src, l, 400, 1.5);
            api.setRedirect(router, bat.c_str());
            phase("live: -> OMT Send \"Bater\xC3\xAD" "a\"", 3, src, l, 1000, 1.5);
            api.setRedirect(router, other.c_str());
            phase("live: -> another program (no tag)", 3, src, l, 600, 1.5);
            api.setRedirect(router, voz.c_str());
            phase("live: -> OMT Send \"Voz\" again", 3, src, l, 400, 1.5);
            for (int i = 0; i < 10; ++i) {
                api.setRedirect(router, (i % 2 ? voz : bat).c_str());
                paced(0.15, [&] { src.process(); l.process(); });
            }
            phase("10 changes in 1.5 s, last one \"Voz\"", 4, src, l, 400, 2.5);
            api.setRedirect(router, "");
            phase("live: no destination (silence)", 3, src, l, 0, 0);
            api.setRedirect(router, bat.c_str());
            phase("live: destination again -> \"Bater\xC3\xAD" "a\"", 4, src, l, 1000, 2.5);
        }
        api.setRedirect(router, "");
        {
            Listener l(routerAddr);
            phase("connect while the router has no destination (silence)", 2, src, l, 0, 0);
            api.setRedirect(router, voz.c_str());
            phase("... and then it gets one -> \"Voz\"", 5, src, l, 400, 1.5);
        }
        {
            Listener l(bat);
            phase("direct connection, no router", 2, src, l, 1000, 1.5);
        }
    }
    api.destroy(router);
    std::printf(gFail ? "\n%d FAILURE(S)\n" : "\nALL OK\n", gFail);
    return gFail ? 1 : 0;
}
