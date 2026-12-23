// SPDX-License-Identifier: MIT
#include "omt_ui/strings.h"

#include <array>
#include <atomic>
#include <fstream>
#include <mutex>
#include <system_error>

#include "platform.h"

namespace omtui {

namespace {

constexpr size_t kCount = static_cast<size_t>(Str::kCount);
using Table = std::array<const char*, kCount>;

// A wrong key in a language file does not compile; a missing one is English.
#define OMT_STR(key, text) t[static_cast<size_t>(Str::key)] = text;
Table english() {
    Table t{};
#include "../lang/en.inc"
    return t;
}
Table spanish() {
    Table t{};
#include "../lang/es.inc"
    return t;
}
#undef OMT_STR

struct Entry {
    Language language;
    Table table;
};

/// ADD A LANGUAGE HERE (after writing lang/<code>.inc and its function above).
const std::vector<Entry>& entries() {
    static const std::vector<Entry> list{
        {{"en", "English"}, english()},  // first: the fallback
        {{"es", "Español"}, spanish()},
    };
    return list;
}

size_t indexOf(const std::string& code) {
    for (size_t i = 0; i < entries().size(); ++i)
        if (code == entries()[i].language.code) return i;
    return 0;
}
bool known(const std::string& preference) {
    return preference == "auto" || preference == entries()[indexOf(preference)].language.code;
}

// ------------------------------------------------------------ settings.ini --
constexpr const char* kKey = "language=";

std::vector<std::string> readLines() {
    std::vector<std::string> lines;
    const auto folder = platform::settingsFolder();
    if (folder.empty()) return lines;
    std::ifstream f(folder / "settings.ini");
    for (std::string s; std::getline(f, s);) {
        if (!s.empty() && s.back() == '\r') s.pop_back();
        lines.push_back(s);
    }
    return lines;
}

std::string readPreference() {
    for (const std::string& s : readLines())
        if (s.rfind(kKey, 0) == 0)
            if (const std::string v = s.substr(std::string(kKey).size()); known(v)) return v;
    return "auto";
}

void writePreference(const std::string& preference) {
    const auto folder = platform::settingsFolder();
    if (folder.empty()) return;
    std::vector<std::string> lines = readLines();  // keep other settings
    std::erase_if(lines, [](const std::string& s) { return s.rfind(kKey, 0) == 0; });
    lines.push_back(kKey + preference);
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    // Write apart and rename, so a crash never leaves half a file. If it fails
    // (read-only profile) the choice still works for this session.
    const auto temp = folder / "settings.tmp";
    {
        std::ofstream f(temp, std::ios::trunc);
        for (const std::string& s : lines) f << s << '\n';
        if (!f) return;
    }
    std::filesystem::rename(temp, folder / "settings.ini", ec);
}

// ----------------------------------------------------------------- current --
struct State {
    std::mutex m;
    std::string preference = "auto";
    bool loaded = false;
    std::atomic<size_t> index{0};
    std::atomic<unsigned> generation{1};
};
State& state() {
    static State* s = new State;  // leaked on purpose (safe at module unload)
    return *s;
}

void applyLocked(State& s, const std::string& preference) {
    s.preference = preference;
    s.loaded = true;
    const size_t i = indexOf(resolveLanguage(preference, platform::systemLanguage()));
    if (s.index.exchange(i) != i) s.generation.fetch_add(1);
}
void ensureLoaded() {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.m);
    if (!s.loaded) applyLocked(s, readPreference());
}

}  // namespace

const char* tr(Str key) {
    const auto k = static_cast<size_t>(key);
    const char* t = entries()[state().index.load()].table[k];
    return t ? t : entries()[0].table[k];
}

std::string tr(Str key, std::initializer_list<std::string> args) {
    const std::string pattern = tr(key);
    std::string out;
    for (size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] == '{' && i + 2 < pattern.size() && pattern[i + 2] == '}' && pattern[i + 1] >= '0' && pattern[i + 1] <= '9') {
            const auto n = static_cast<size_t>(pattern[i + 1] - '0');
            if (n < args.size()) out += args.begin()[n];
            i += 2;
        } else {
            out += pattern[i];
        }
    }
    return out;
}

const std::vector<Language>& languages() {
    static const std::vector<Language> list = [] {
        std::vector<Language> l;
        for (const Entry& e : entries()) l.push_back(e.language);
        return l;
    }();
    return list;
}

std::string languagePreference() {
    ensureLoaded();
    std::lock_guard<std::mutex> lock(state().m);
    return state().preference;
}

void setLanguagePreference(const std::string& preference, bool save) {
    if (!known(preference)) return;
    std::lock_guard<std::mutex> lock(state().m);
    applyLocked(state(), preference);
    if (save) writePreference(preference);
}

void reloadLanguagePreference() {
    std::lock_guard<std::mutex> lock(state().m);
    applyLocked(state(), readPreference());
}

std::string currentLanguage() {
    ensureLoaded();
    return entries()[state().index.load()].language.code;
}

unsigned languageGeneration() { return state().generation.load(); }

std::string resolveLanguage(const std::string& preference, const std::string& systemTag) {
    if (preference != "auto" && known(preference)) return preference;
    std::string primary;
    for (char c : systemTag) {
        if (c == '-' || c == '_' || c == '.') break;
        primary += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    }
    return entries()[indexOf(primary)].language.code;
}

const char* rawText(const std::string& code, Str key) { return entries()[indexOf(code)].table[static_cast<size_t>(key)]; }

const char* keyName(Str key) {
    static const char* const names[] = {
#define OMT_STR(key, text) #key,
#include "../lang/en.inc"
#undef OMT_STR
    };
    return names[static_cast<size_t>(key)];
}

}  // namespace omtui
