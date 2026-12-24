// SPDX-License-Identifier: MIT
// omt_testgen: publishes an OMT audio source with per-channel tones and a sync
// pulse on every UTC second. See tests/README.md.
#include "generator_loop.h"

using namespace omttools;

static const char* kHelp =
    "omt_testgen - publish an OMT test source\n"
    "  --name NAME        source name (default Test)\n"
    "  --channels N       1..32 (default 2). Channel c carries 220*c Hz (c from 1)\n"
    "  --rate HZ          44100, 48000, 96000... (default 48000)\n"
    "  --block N          samples per block, 16..8192 (default 512)\n"
    "  --ppm X            simulated clock error of the sender\n"
    "  --copies N         publish N sources from this process: NAME 1, NAME 2...\n"
    "  --tracks N         split the channels among N senders, like DAW tracks\n"
    "  --drop-every S --drop-for S   close and reopen the source (reconnection test)\n"
    "  --seconds S        stop after S seconds (default: until Ctrl+C)\n"
    "  --mock             use the core's mock backend (no network)\n"
    "  --verbose          print the core log\n";

int main(int argc, char** argv) {
    installStopHandler();
    Args a(utf8Args(argc, argv),
           {"--name", "--channels", "--rate", "--block", "--ppm", "--tracks", "--copies", "--drop-every", "--drop-for", "--seconds"},
           {"--mock", "--verbose", "--help"});
    GeneratorConfig c;
    c.name = a.str("--name", c.name);
    c.channels = static_cast<int>(a.num("--channels", c.channels));
    c.rate = a.num("--rate", c.rate);
    c.block = static_cast<int>(a.num("--block", c.block));
    c.ppm = a.num("--ppm", 0);
    c.contributors = static_cast<int>(a.num("--tracks", 1));
    c.dropEvery = a.num("--drop-every", 0);
    c.dropFor = a.num("--drop-for", 3);
    c.seconds = a.num("--seconds", 0);
    const int copies = static_cast<int>(a.num("--copies", 1));
    std::string err = a.error();
    if (err.empty() && (copies < 1 || copies > 16)) err = "--copies must be 1..16";
    if (err.empty() && (c.channels < 1 || c.channels > omtaudio::kMaxChannels)) err = "--channels must be 1..32";
    if (err.empty() && (c.block < 16 || c.block > omtaudio::kMaxBlockSize)) err = "--block must be 16..8192";
    if (err.empty() && (c.rate < 8000 || c.rate > 384000)) err = "--rate must be 8000..384000";
    if (a.has("--help") || !err.empty()) {
        std::printf("%s%s%s", kHelp, err.empty() ? "" : "\nerror: ", err.empty() ? "" : (err + "\n").c_str());
        return err.empty() ? 0 : 2;
    }
    if (a.has("--mock")) omtaudio::setBackend(omtaudio::BackendKind::Mock);
    if (a.has("--verbose"))
        omtaudio::setLogCallback([](const std::string& l) { std::fprintf(stderr, "[core] %s\n", l.c_str()); });
    const auto info = omtaudio::backendInfo();
    if (!info.available) {
        std::fprintf(stderr, "error: %s\n", info.error.c_str());
        return 3;
    }
    std::printf("backend: %s\n%d ch, %.0f Hz, block %d, %+.0f ppm, %d sender(s). Ctrl+C to stop.\n",
                info.description.c_str(), c.channels, c.rate, c.block, c.ppm, c.contributors);
    std::vector<std::thread> more;  // the extra sources are silent about their status
    const std::string base = c.name;
    if (copies > 1) c.name = base + " 1";
    for (int i = 2; i <= copies; ++i) {
        GeneratorConfig g = c;
        g.name = base + " " + std::to_string(i);
        more.emplace_back([g] { runGenerator(g, stopFlag(), [](double, omtaudio::SenderHandle*, double) {}); });
    }
    runGenerator(c, stopFlag(), [](double t, omtaudio::SenderHandle* s, double lateMs) {
        if (!s) {
            std::printf("%7.0f s  source closed\n", t);
        } else {
            const auto st = s->status();
            std::printf("%7.0f s  \"%s\"  connections %d  frames %llu  overruns %llu  late max %.1f ms\n", t, st.address.c_str(),
                        st.connections, static_cast<unsigned long long>(st.framesSent),
                        static_cast<unsigned long long>(st.overruns), lateMs);
        }
        std::fflush(stdout);
    });
    for (auto& t : more) t.join();
    return 0;
}
