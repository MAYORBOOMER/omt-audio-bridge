# OMT Audio Bridge

*Español abajo · English below*

## Español

Plugins de audio (VST3) para **recibir y enviar audio por [Open Media Transport (OMT)](https://github.com/openmediatransport)** desde un DAW.

- **OMT Receive**: toma una fuente OMT de la red y entrega sus canales (hasta 32) al DAW, ya sea como multi-salida o insertado por pista.
- **OMT Send**: publica el master o pistas del DAW como fuentes OMT; varias pistas pueden aportar canales a una misma fuente multicanal.

Estado: **en desarrollo (fase 1: VST3 Windows x64)**. Licencia MIT. Sin JUCE.

### Uso y consejos

- **Escuchar en vivo en REAPER**: activa el monitoreo de la pista. Sin monitoreo, REAPER procesa la pista por adelantado (*anticipative FX processing*) y la oyes con más retraso; el plugin lo indica con una nota.
- **La entrada de la pista puede estar apagada**: OMT Receive genera su propio audio, así que suena igual.
- **Repartir una fuente en pistas** (REAPER): inserta *OMT Receive Multi* en una pista, haz clic derecho sobre él en la cadena de efectos y elige *Build multichannel routing for output of selected FX*. Crea una pista por cada salida estéreo. Otra forma: un *OMT Receive* por pista; todos comparten una sola conexión y quedan alineados.
- **Escuchar todo junto**: opción *Mezcla estéreo* (*Stereo mix*). Suma los canales sin atenuarlos, así que puede saturar: baja la ganancia.
- **OBS** (plugin OMT) puede enviar sus 6 pistas de audio como 12 canales: pista 1 = canales 1-2, pista 2 = 3-4, … pista 6 = 11-12.
- **Enviar varias pistas en una fuente**: *OMT Send* en cada pista, modo *Fuente multicanal compartida*, el mismo nombre en todas y canales distintos. El envío va antes del fader de REAPER.
- **Red**: 32 canales a 48 kHz ocupan unos 50 Mbps. Usa cable. OMT usa los puertos TCP 6400-6600 y mDNS (UDP 5353); permite el DAW en el firewall para redes privadas.
- **Latencia "en uso"**: el plugin necesita al menos un bloque del DAW más 15 ms. Con bloques de 4096 muestras son 100 ms; para bajarla, usa un bloque de 256 o 512 en la configuración de audio.
- **Exportar (render)**: OMT es en vivo. Renderiza en tiempo real; un render más rápido deja huecos.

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

### Usage notes

- **Live listening in REAPER**: turn on track monitoring. Otherwise REAPER renders the track ahead of time (*anticipative FX processing*) and you hear it later; the plugin shows a note.
- **The track input can be off**: OMT Receive generates its own audio.
- **One source to many tracks** (REAPER): insert *OMT Receive Multi*, right-click it in the FX chain and choose *Build multichannel routing for output of selected FX*. Or use one *OMT Receive* per track: they share a single connection and stay aligned.
- **Hear everything at once**: *Stereo mix*. Channels are summed at unity gain and may clip: lower the gain.
- **OBS** (OMT plugin) can send its 6 audio tracks as 12 channels: track 1 = channels 1-2, track 2 = 3-4, … track 6 = 11-12.
- **Several tracks into one source**: *OMT Send* on each track, *Shared multichannel source* mode, same name, different channels. The send is taken before REAPER's fader.
- **Network**: 32 channels at 48 kHz take about 50 Mbps. Use a cable. OMT uses TCP ports 6400-6600 and mDNS (UDP 5353); allow the DAW through the firewall on private networks.
- **Latency "in use"**: the plugin needs at least one host block plus 15 ms. A 4096-sample block means 100 ms; use 256 or 512 in the audio settings to lower it.
- **Rendering**: OMT is live. Render in real time; a faster render leaves gaps.

### Build

Same commands as above. Requires CMake ≥ 3.25 and a C++20 compiler.
Set `OMTAUDIO_BACKEND=mock` to run without a network (built-in test tone sources).

## Repository layout

```
core/                 omtaudio_core: OMT discovery, shared receivers/senders, ring buffers,
                      resampling and clock-drift compensation (standard C++20 + libomt)
plugins/receive/      OMT Receive (VST3)
plugins/send/         OMT Send (VST3)
plugins/common/       shared UI: themes, widgets, languages
plugins/bridge/       builds the single module "OMT Audio Bridge.vst3"
tests/                tools and test plans
third_party/libomt/   libomt header + Windows binaries (MIT)
third_party/vst3sdk/  Steinberg VST 3 SDK 3.8.1 (git submodule, MIT)
cmake/                CMake helpers
```

Third-party licenses: see `THIRD_PARTY_NOTICES.md`. VST is a registered trademark of Steinberg Media Technologies GmbH.
