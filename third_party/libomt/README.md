# libomt (Open Media Transport, C API)

| | |
|---|---|
| Source | https://github.com/openmediatransport/libomt (C wrapper over libomtnet) |
| Binaries | https://github.com/openmediatransport/libomtnet/releases, release **v1.0.0.19** (2026-08-24) |
| Release zip SHA-256 | `c62460174499dabe703e3e57372daf5f1dd95f890355d11e30052b9ed35bdac4` |
| License | MIT, © 2025 Open Media Transport Contributors (`LICENSE.txt`) |

## Contents

```
include/libomt.h        official header (from the release, identical for all platforms)
win-x64/libomt.dll      Windows x64 runtime library (6.9 MB)
win-x64/libomt.lib      import library (not used by the build; kept for reference)
macos/                  phase 2: run fetch_libomt.py to get libomt.dylib
LICENSE.txt             OMT license
fetch_libomt.py         downloads + verifies the release and refreshes these files
```

`python fetch_libomt.py --check` verifies the committed files against pinned SHA-256 values.

## What libomt needs on Windows (verified on release v1.0.0.19)

* `libomt.dll` is built with **.NET Native AOT**: the .NET runtime is compiled in.
  No .NET installation and no `libomtnet.dll` are needed.
* Its imports are only Windows system DLLs (`KERNEL32`, `ADVAPI32`, `WS2_32`,
  `IPHLPAPI`, `bcrypt`, `ncrypt`, `CRYPT32`, `ole32`, `USER32`) and the
  Universal CRT (`api-ms-win-crt-*`), which ships with Windows 10 and later.
  **No Visual C++ redistributable is required.**
* `libvmx.dll` (VMX video codec) is **not needed for audio**: libomtnet only
  creates the VMX codec when a video frame arrives, and our receivers request
  audio frames only. It is therefore not included.
* Minimum OS (release README): Windows 10 x64. macOS 15+ on Apple Silicon for phase 2.
* Network: TCP (default sender ports 6400-6600) and DNS-SD/mDNS discovery.
  The Windows firewall must allow the DAW. Settings and logs live in
  `C:\ProgramData\OMT\` (override with the `OMT_STORAGE_PATH` environment variable).

## How the core uses it

The core does **not** link `libomt.lib`. It loads `libomt.dll` at runtime
(see `core/src/backend/backend_libomt.cpp`), searching in this order:

1. the full path in the environment variable `OMTAUDIO_LIBOMT_PATH`;
2. the folder of the plugin binary (`<Plugin>.vst3/Contents/x86_64-win/`);
   on macOS also `Contents/Frameworks/` and `Contents/Resources/`;
3. the normal OS search path.

If it is not found the plugin still loads; `omtaudio::backendInfo()` and the
receiver/sender status report the error. libomt is never unloaded (Native AOT
libraries cannot be unloaded safely), and `omt_shutdown()` is never called
because a plugin cannot know when the host process exits.

Use the CMake helper `omtaudio_bundle_libomt(<target>)` to copy the DLL next to
a plugin after each build.
