# OMT Audio Bridge

*Español abajo · English below*

## Español

Plugins de audio (VST3) para **recibir y enviar audio por [Open Media Transport (OMT)](https://github.com/openmediatransport)** desde un DAW.

- **OMT Receive**: toma una fuente OMT de la red y entrega sus canales (hasta 32) al DAW, ya sea como multi-salida o insertado por pista.
- **OMT Send**: publica el master o pistas del DAW como fuentes OMT; varias pistas pueden aportar canales a una misma fuente multicanal.

Estado: **en desarrollo (fase 1: VST3 Windows x64)**. Licencia MIT. Sin JUCE.

### Compilar (Windows, Visual Studio 2022)

```bat
git clone --recursive <url-del-repo> omt-audio
cd omt-audio
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Si ya clonaste sin `--recursive`: `git submodule update --init --recursive`.
Solo el núcleo (sin VST3 SDK): agrega `-DOMTAUDIO_BUILD_PLUGINS=OFF`.

### Probar sin red

El núcleo trae un backend *mock* con fuentes de tono de prueba. Arranca el DAW con
la variable de entorno `OMTAUDIO_BACKEND=mock`, o compila con
`-DOMTAUDIO_DEFAULT_BACKEND_MOCK=ON`.

## English

Audio plugins (VST3) to **receive and send audio over Open Media Transport (OMT)** from a DAW.

- **OMT Receive**: brings an OMT network source into the DAW (up to 32 channels), as a multi-output instrument or as a per-track insert.
- **OMT Send**: publishes the master bus or individual tracks as OMT sources; several tracks can feed channels of one multichannel source.

Status: **work in progress (phase 1: VST3 on Windows x64)**. MIT licensed. No JUCE.

### Build

Same commands as above. Requires CMake ≥ 3.25 and a C++20 compiler.
Set `OMTAUDIO_BACKEND=mock` to run without a network (built-in test tone sources).

## Repository layout

```
core/                 omtaudio_core: OMT discovery, shared receivers/senders, ring buffers,
                      resampling and clock-drift compensation (standard C++20 + libomt)
plugins/receive/      OMT Receive (VST3)
plugins/send/         OMT Send (VST3)
tests/                tools and test plans
third_party/libomt/   libomt header + Windows binaries (MIT)
third_party/vst3sdk/  Steinberg VST 3 SDK 3.8.1 (git submodule, MIT)
cmake/                CMake helpers
```

Third-party licenses: see `THIRD_PARTY_NOTICES.md`. VST is a registered trademark of Steinberg Media Technologies GmbH.
