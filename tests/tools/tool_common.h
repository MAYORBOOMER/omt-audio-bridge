// SPDX-License-Identifier: MIT
// Shared helpers for the OMT test tools: command line, clocks, console.
#pragma once

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <timeapi.h>
#endif

namespace omttools {

using Steady = std::chrono::steady_clock;

inline std::atomic<bool>& stopFlag() {
    static std::atomic<bool> f{false};
    return f;
}

inline void installStopHandler() {
    std::signal(SIGINT, [](int) { stopFlag() = true; });
    std::signal(SIGTERM, [](int) { stopFlag() = true; });
}

/// Seconds since the Unix epoch at steady-clock instant `t`. The offset is
/// measured on every call, so NTP corrections during long runs are followed by
/// both tools alike.
inline double utcAt(Steady::time_point t) {
    using namespace std::chrono;
    const auto s0 = Steady::now();
    const auto u = system_clock::now();
    const auto s1 = Steady::now();
    const auto mid = s0 + (s1 - s0) / 2;
    return duration<double>(u.time_since_epoch()).count() + duration<double>(t - mid).count();
}

inline Steady::duration secs(double s) {
    return std::chrono::duration_cast<Steady::duration>(std::chrono::duration<double>(s));
}

/// 1 ms timer resolution and a higher thread priority on Windows.
struct RealtimeScope {
    RealtimeScope() {
#if defined(_WIN32)
        timeBeginPeriod(1);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
#endif
    }
    ~RealtimeScope() {
#if defined(_WIN32)
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
        timeEndPeriod(1);
#endif
    }
};

/// argv as UTF-8 (source names may have accents).
inline std::vector<std::string> utf8Args(int argc, char** argv) {
    std::vector<std::string> out;
#if defined(_WIN32)
    (void)argc;
    (void)argv;
    SetConsoleOutputCP(CP_UTF8);
    int n = 0;
    if (LPWSTR* w = CommandLineToArgvW(GetCommandLineW(), &n)) {
        for (int i = 1; i < n; ++i) {
            const int len = WideCharToMultiByte(CP_UTF8, 0, w[i], -1, nullptr, 0, nullptr, nullptr);
            std::string s(static_cast<size_t>(len > 0 ? len - 1 : 0), '\0');
            if (len > 1) WideCharToMultiByte(CP_UTF8, 0, w[i], -1, s.data(), len, nullptr, nullptr);
            out.push_back(s);
        }
        LocalFree(w);
    }
#else
    for (int i = 1; i < argc; ++i) out.emplace_back(argv[i]);
#endif
    return out;
}

/// "--key value" and "--flag" options. Unknown options are an error.
class Args {
public:
    Args(std::vector<std::string> v, const std::vector<std::string>& valued, const std::vector<std::string>& flags) {
        auto has = [](const std::vector<std::string>& l, const std::string& s) {
            for (const auto& x : l)
                if (x == s) return true;
            return false;
        };
        for (size_t i = 0; i < v.size(); ++i) {
            if (has(flags, v[i])) {
                map_[v[i]] = "1";
            } else if (has(valued, v[i])) {
                if (i + 1 >= v.size()) {
                    error_ = "missing value for " + v[i];
                    return;
                }
                map_[v[i]] = v[i + 1];
                ++i;
            } else {
                error_ = "unknown option " + v[i];
                return;
            }
        }
    }
    const std::string& error() const { return error_; }
    bool has(const std::string& k) const { return map_.count(k) != 0; }
    std::string str(const std::string& k, const std::string& d) const {
        auto it = map_.find(k);
        return it == map_.end() ? d : it->second;
    }
    double num(const std::string& k, double d) {
        auto it = map_.find(k);
        if (it == map_.end()) return d;
        char* end = nullptr;
        const double x = std::strtod(it->second.c_str(), &end);
        if (end == it->second.c_str() || *end) error_ = "not a number: " + k + " " + it->second;
        return x;
    }

private:
    std::map<std::string, std::string> map_;
    std::string error_;
};

}  // namespace omttools
