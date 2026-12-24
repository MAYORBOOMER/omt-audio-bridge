// SPDX-License-Identifier: MIT
#include "platform/dynlib.h"

#include <cstdlib>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

namespace omtaudio::detail::platform {

#if defined(_WIN32)

namespace {
std::wstring toWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
std::string toUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
}  // namespace

LibHandle loadLibrary(const std::string& path, std::string& error) {
    const std::wstring w = toWide(path);
    const bool hasDir = path.find_first_of("\\/") != std::string::npos;
    // LOAD_WITH_ALTERED_SEARCH_PATH: dependencies of a full-path load are
    // searched in that library's folder (not the DAW's folder).
    HMODULE h = LoadLibraryExW(w.c_str(), nullptr, hasDir ? LOAD_WITH_ALTERED_SEARCH_PATH : 0);
    if (!h) error = "LoadLibrary failed for " + path + " (error " + std::to_string(GetLastError()) + ")";
    return reinterpret_cast<LibHandle>(h);
}

void* findSymbol(LibHandle lib, const char* name) {
    return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(lib), name));
}

std::string thisModuleDir() {
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&thisModuleDir), &self))
        return {};
    std::wstring buf(32768, L'\0');
    const DWORD n = GetModuleFileNameW(self, buf.data(), static_cast<DWORD>(buf.size()));
    if (n == 0) return {};
    buf.resize(n);
    const size_t slash = buf.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    return toUtf8(buf.substr(0, slash + 1));
}

std::vector<std::string> libomtCandidates() { return {"libomt.dll"}; }

std::string hostName() {
    wchar_t buf[256];
    DWORD n = 256;
    if (GetComputerNameW(buf, &n)) return toUtf8(std::wstring(buf, n));
    return "LOCALHOST";
}

std::string getEnv(const char* name) {
    const std::wstring wn = toWide(name);
    const DWORD n = GetEnvironmentVariableW(wn.c_str(), nullptr, 0);
    if (n == 0) return {};
    std::wstring v(n, L'\0');
    const DWORD m = GetEnvironmentVariableW(wn.c_str(), v.data(), n);
    v.resize(m);
    return toUtf8(v);
}

std::string toSystemText(const std::string& utf8) {
    const std::wstring w = toWide(utf8);
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_ACP, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_ACP, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string fromSystemText(const std::string& text) {
    if (text.empty()) return {};
    const int n = MultiByteToWideChar(CP_ACP, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_ACP, 0, text.c_str(), static_cast<int>(text.size()), w.data(), n);
    return toUtf8(w);
}

#else  // POSIX (macOS, Linux)

LibHandle loadLibrary(const std::string& path, std::string& error) {
    void* h = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        const char* e = dlerror();
        error = "dlopen failed for " + path + ": " + (e ? e : "?");
    }
    return h;
}

void* findSymbol(LibHandle lib, const char* name) { return dlsym(lib, name); }

std::string thisModuleDir() {
    Dl_info info{};
    if (dladdr(reinterpret_cast<void*>(&thisModuleDir), &info) == 0 || !info.dli_fname) return {};
    std::string p = info.dli_fname;
    const size_t slash = p.find_last_of('/');
    if (slash == std::string::npos) return {};
    return p.substr(0, slash + 1);
}

std::vector<std::string> libomtCandidates() {
#if defined(__APPLE__)
    return {"libomt.dylib"};
#else
    return {"libomt.so"};
#endif
}

std::string hostName() {
    char buf[256] = {};
    if (gethostname(buf, sizeof(buf) - 1) == 0 && buf[0]) return buf;
    return "LOCALHOST";
}

std::string getEnv(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
}

std::string toSystemText(const std::string& utf8) { return utf8; }
std::string fromSystemText(const std::string& text) { return text; }

#endif

}  // namespace omtaudio::detail::platform
