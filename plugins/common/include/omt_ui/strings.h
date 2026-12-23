// SPDX-License-Identifier: MIT
// OMT Audio Bridge - texts of the user interface in several languages.
// The texts are in plugins/common/lang/*.inc; see plugins/common/README.md to
// add a language. Parameter and bus names (what the DAW shows) are not here:
// they are always English.
#pragma once

#include <initializer_list>
#include <string>
#include <vector>

namespace omtui {

/// One key per text, in the order of lang/en.inc (the reference language).
enum class Str : int {
#define OMT_STR(key, text) key,
#include "../../lang/en.inc"
#undef OMT_STR
    kCount
};

/// Text in the current language (English if it is not translated).
const char* tr(Str key);
/// Same, replacing {0}, {1}... with the arguments.
std::string tr(Str key, std::initializer_list<std::string> args);

struct Language {
    const char* code;        // ISO 639-1, e.g. "es"; also what the settings file stores
    const char* nativeName;  // "Español"
};
const std::vector<Language>& languages();

/// The user's choice for all the plugins and projects: "auto" or a language code.
std::string languagePreference();
/// Changes it at once in every open editor of this process. `save` writes the
/// settings file.
void setLanguagePreference(const std::string& preference, bool save = true);
/// Reads the settings file again (another DAW may have changed it).
void reloadLanguagePreference();
/// Code of the language in use.
std::string currentLanguage();
/// Grows on every language change; editors compare it to know when to rebuild.
unsigned languageGeneration();

/// Language for a preference and an operating system tag such as "es-CL" or
/// "es_ES.UTF-8": the exact preference, else the system's language, else "en".
std::string resolveLanguage(const std::string& preference, const std::string& systemTag);

// For tests: raw text of a language, nullptr if it has no translation.
const char* rawText(const std::string& code, Str key);
const char* keyName(Str key);

}  // namespace omtui
