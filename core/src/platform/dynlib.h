// SPDX-License-Identifier: MIT
// The only place with OS-specific code: loading a shared library at runtime and
// finding the folder of the module (plugin binary) that contains the core.
#pragma once

#include <string>
#include <vector>

namespace omtaudio::detail::platform {

/// Opaque library handle (HMODULE / dlopen handle). Never unloaded.
using LibHandle = void*;

/// Loads `path` (full path, or bare file name for the OS search path).
/// Dependencies are searched next to the library first. Returns nullptr and
/// fills `error` on failure.
LibHandle loadLibrary(const std::string& path, std::string& error);
void* findSymbol(LibHandle lib, const char* name);

/// Folder (UTF-8, with trailing separator) of the binary this code is linked
/// into, e.g. "...\OMT Receive.vst3\Contents\x86_64-win\". Empty if unknown.
std::string thisModuleDir();

/// Candidate file names for libomt on this platform, in search order.
std::vector<std::string> libomtCandidates();

/// Machine host name (for mock addresses).
std::string hostName();

/// Read an environment variable (UTF-8). Empty if unset.
std::string getEnv(const char* name);

/// UTF-8 <-> the encoding of the text that libomt gives to callbacks. .NET passes
/// it in the ANSI code page on Windows (characters outside it are lost: "?" or a
/// similar letter) and as UTF-8 elsewhere.
std::string toSystemText(const std::string& utf8);
std::string fromSystemText(const std::string& text);

}  // namespace omtaudio::detail::platform
