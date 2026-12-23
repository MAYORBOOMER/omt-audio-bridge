// SPDX-License-Identifier: MIT
// Backend over the official libomt C API, loaded at runtime.
//
// Why runtime loading instead of linking libomt.lib:
//  - A VST3 plugin's DLL folder is not on the Windows DLL search path, so a
//    load-time import of libomt.dll would make the plugin fail to load. Here we
//    load it by full path from the plugin's own folder.
//  - If libomt is missing the plugin still loads and shows "libomt not found".
//  - Same code on macOS (dlopen of libomt.dylib inside the bundle).
// libomt is never unloaded (it is a .NET NativeAOT library).
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <type_traits>

#include "backend/backend.h"
#include "platform/dynlib.h"

#include "libomt.h"

namespace omtaudio::detail {

namespace {

struct OmtApi {
    decltype(&omt_discovery_getaddresses) discovery_getaddresses = nullptr;
    decltype(&omt_receive_create) receive_create = nullptr;
    decltype(&omt_receive_destroy) receive_destroy = nullptr;
    decltype(&omt_receive) receive = nullptr;
    decltype(&omt_receive_getaudiostatistics) receive_getaudiostatistics = nullptr;
    decltype(&omt_receive_getsenderinformation) receive_getsenderinformation = nullptr;  // optional
    decltype(&omt_send_create) send_create = nullptr;
    decltype(&omt_send_destroy) send_destroy = nullptr;
    decltype(&omt_send) send = nullptr;
    decltype(&omt_send_connections) send_connections = nullptr;
    decltype(&omt_send_getaddress) send_getaddress = nullptr;
    decltype(&omt_send_setsenderinformation) send_setsenderinformation = nullptr;

    bool load(platform::LibHandle lib, std::string& missing) {
        bool ok = true;
        auto get = [&](auto& fn, const char* name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(platform::findSymbol(lib, name));
            if (!fn) {
                ok = false;
                missing += std::string(missing.empty() ? "" : ", ") + name;
            }
        };
        get(discovery_getaddresses, "omt_discovery_getaddresses");
        get(receive_create, "omt_receive_create");
        get(receive_destroy, "omt_receive_destroy");
        get(receive, "omt_receive");
        get(receive_getaudiostatistics, "omt_receive_getaudiostatistics");
        receive_getsenderinformation = reinterpret_cast<decltype(receive_getsenderinformation)>(
            platform::findSymbol(lib, "omt_receive_getsenderinformation"));
        get(send_create, "omt_send_create");
        get(send_destroy, "omt_send_destroy");
        get(send, "omt_send");
        get(send_connections, "omt_send_connections");
        get(send_getaddress, "omt_send_getaddress");
        get(send_setsenderinformation, "omt_send_setsenderinformation");
        return ok;
    }
};

// ---- identity of a source ---------------------------------------------------
// OMT connects by name -> port and never checks who answers. Right after a
// program is reopened Windows may still announce its old ports, and those may
// now belong to another of its sources: the receiver would stay connected to
// the wrong one. Our senders therefore add a hash of their full name to the
// version text of the sender information (OMT transmits no other free field).
constexpr char kSourceTag[] = "; source=";

std::string sourceTag(const std::string& fullName) {
    uint64_t h = 14695981039346656037ull;  // FNV-1a: plain ASCII, whatever the name contains
    for (unsigned char c : fullName) h = (h ^ c) * 1099511628211ull;
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(h));
    return kSourceTag + std::string(hex);
}

class LibOmtReceive final : public IReceiveConn {
public:
    LibOmtReceive(const OmtApi& api, omt_receive_t* inst, const std::string& address)
        : api_(api), inst_(inst), checkable_(api.receive_getsenderinformation && address.rfind("omt://", 0) != 0),
          tag_(sourceTag(address)) {}

    PeerIdentity identity() override {
        if (!checkable_) return PeerIdentity::Ok;
        OMTSenderInfo info{};
        api_.receive_getsenderinformation(inst_, &info);
        info.ProductName[OMT_MAX_STRING_LENGTH - 1] = info.Version[OMT_MAX_STRING_LENGTH - 1] = '\0';
        if (!info.ProductName[0] && !info.Version[0]) return PeerIdentity::Pending;
        const std::string version = info.Version;
        const size_t at = version.find(kSourceTag);
        return at == std::string::npos || version.compare(at, std::string::npos, tag_) == 0 ? PeerIdentity::Ok
                                                                                            : PeerIdentity::Wrong;
    }
    ~LibOmtReceive() override { api_.receive_destroy(inst_); }

    bool receiveAudio(AudioFrameView& out, int timeoutMs) override {
        OMTMediaFrame* f = api_.receive(inst_, OMTFrameType_Audio, timeoutMs);
        if (!f || f->Type != OMTFrameType_Audio || f->Codec != OMTCodec_FPA1) return false;
        const int ch = f->Channels, n = f->SamplesPerChannel;
        if (ch <= 0 || ch > kMaxChannels || n <= 0 || !f->Data) return false;
        if (static_cast<int64_t>(f->DataLength) < static_cast<int64_t>(ch) * n * 4) return false;
        out.channels = ch;
        out.samples = n;
        out.sampleRate = f->SampleRate;
        out.timestamp = f->Timestamp;
        const float* base = static_cast<const float*>(f->Data);
        for (int c = 0; c < ch; ++c) out.planes[c] = base + static_cast<size_t>(c) * static_cast<size_t>(n);
        return true;
    }

    int64_t bytesReceived() override {
        OMTStatistics s{};
        api_.receive_getaudiostatistics(inst_, &s);
        return s.BytesReceived;
    }

private:
    const OmtApi& api_;
    omt_receive_t* inst_;
    const bool checkable_;
    const std::string tag_;
};

void copyStr(char* dst, const char* src) {
    const size_t n = std::min(std::strlen(src), static_cast<size_t>(OMT_MAX_STRING_LENGTH - 1));
    std::memcpy(dst, src, n);
    dst[n] = '\0';
}

class LibOmtSend final : public ISendConn {
public:
    LibOmtSend(const OmtApi& api, omt_send_t* inst) : api_(api), inst_(inst) {
        OMTSenderInfo info{};
        copyStr(info.ProductName, "OMT Audio Bridge");
        copyStr(info.Manufacturer, "OMT Audio Bridge contributors");
        const std::string name = address();
        copyStr(info.Version, (OMTAUDIO_VERSION_STRING + (name.empty() ? std::string() : sourceTag(name))).c_str());
        api_.send_setsenderinformation(inst_, &info);
    }
    ~LibOmtSend() override { api_.send_destroy(inst_); }

    bool sendAudio(const float* base, int channels, int samples, int sampleRate, int64_t timestamp) override {
        OMTMediaFrame f{};
        f.Type = OMTFrameType_Audio;
        f.Codec = OMTCodec_FPA1;
        f.Timestamp = timestamp;
        f.SampleRate = sampleRate;
        f.Channels = channels;
        f.SamplesPerChannel = samples;
        f.Data = const_cast<float*>(base);
        f.DataLength = channels * samples * 4;
        return api_.send(inst_, &f) >= 0;
    }
    int connections() override { return api_.send_connections(inst_); }
    std::string address() override {
        char buf[OMT_MAX_STRING_LENGTH] = {};
        const int n = api_.send_getaddress(inst_, buf, OMT_MAX_STRING_LENGTH);
        return n > 0 ? std::string(buf) : std::string();
    }

private:
    const OmtApi& api_;
    omt_send_t* inst_;
};

class LibOmtBackend final : public IBackend {
public:
    LibOmtBackend() {
        std::vector<std::string> paths;
        const std::string env = platform::getEnv("OMTAUDIO_LIBOMT_PATH");
        if (!env.empty()) paths.push_back(env);
        const std::string dir = platform::thisModuleDir();
        for (const auto& name : platform::libomtCandidates()) {
            if (!dir.empty()) {
                paths.push_back(dir + name);
#if defined(__APPLE__)
                paths.push_back(dir + "../Frameworks/" + name);  // inside .vst3/.component bundles
                paths.push_back(dir + "../Resources/" + name);
#endif
            }
            paths.push_back(name);  // OS search path
        }
        std::string errors;
        for (const auto& p : paths) {
            std::string err;
            platform::LibHandle h = platform::loadLibrary(p, err);
            if (!h) {
                errors += (errors.empty() ? "" : "; ") + err;
                continue;
            }
            std::string missing;
            if (!api_.load(h, missing)) {
                errors += (errors.empty() ? "" : "; ") + p + ": missing symbols " + missing;
                continue;  // never unloaded on purpose
            }
            info_.available = true;
            info_.description = "libomt (" + p + ")";
            info_.error.clear();
            logLine("libomt loaded from " + p);
            return;
        }
        info_.available = false;
        info_.description = "libomt (not loaded)";
        info_.error = "libomt not found. Tried: " + errors;
        logLine(info_.error);
    }

    BackendInfo info() const override { return info_; }

    std::vector<std::string> discover() override {
        std::vector<std::string> out;
        if (!info_.available) return out;
        std::lock_guard<std::mutex> lk(discoveryMutex_);  // array valid until next call
        int count = 0;
        char** list = api_.discovery_getaddresses(&count);
        for (int i = 0; list && i < count; ++i)
            if (list[i]) out.emplace_back(list[i]);
        return out;
    }

    std::unique_ptr<IReceiveConn> openReceiver(const std::string& address) override {
        if (!info_.available) return nullptr;
        omt_receive_t* r = api_.receive_create(address.c_str(), OMTFrameType_Audio,
                                               OMTPreferredVideoFormat_UYVY, OMTReceiveFlags_None);
        if (!r) {
            logLine("omt_receive_create failed for " + address);
            return nullptr;
        }
        return std::make_unique<LibOmtReceive>(api_, r, address);
    }

    std::unique_ptr<ISendConn> openSender(const std::string& name) override {
        if (!info_.available) return nullptr;
        omt_send_t* s = api_.send_create(name.c_str(), OMTQuality_Default);
        if (!s) {
            logLine("omt_send_create failed for " + name);
            return nullptr;
        }
        return std::make_unique<LibOmtSend>(api_, s);
    }
    int announceDelayMs() const override { return 700; }

private:
    OmtApi api_;
    BackendInfo info_{BackendKind::LibOMT, false, {}, {}};
    std::mutex discoveryMutex_;
};

}  // namespace

std::unique_ptr<IBackend> createLibOmtBackend() { return std::make_unique<LibOmtBackend>(); }

}  // namespace omtaudio::detail
