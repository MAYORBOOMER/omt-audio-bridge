# OMT Receive

Receives audio from an [Open Media Transport](https://github.com/openmediatransport) source inside a DAW.
Part of the **OMT Audio Bridge.vst3** module (`plugins/bridge`). MIT license.

Recibe audio de una fuente OMT dentro del DAW. Viene dentro del módulo **OMT Audio Bridge.vst3**.

| Dark | Light |
|---|---|
| ![OMT Receive, dark](docs/omt_receive_insert.png) | ![OMT Receive, light](docs/omt_receive_insert_light.png) |
| ![OMT Receive Multi, dark](docs/omt_receive_multi.png) | ![OMT Receive Multi, light](docs/omt_receive_multi_light.png) |

The sun / moon button (top right) switches between the dark and light themes. The choice is saved with the project, and new instances start with the last theme used. / El botón sol/luna cambia entre tema oscuro y claro; se guarda en el proyecto.

## Two plugins / Dos plugins

| Plugin | Type | Use |
|---|---|---|
| **OMT Receive** | Effect (`Fx\|Network`), mono or stereo | Insert on a track. Replaces the track audio, or mixes into it, with 1 or 2 channels chosen from the source. / Insertar en una pista: reemplaza o mezcla su audio con 1–2 canales de la fuente. |
| **OMT Receive Multi** | Instrument (`Instrument\|Network`), up to 32 channels | Puts up to 32 source channels on separate output buses (16 × stereo, 32 × mono, 8 × stereo, …) so the DAW can route each one to its own track. / Hasta 32 canales en buses de salida separados para repartirlos a pistas. |

Every instance that receives the same source shares **one** network connection.
Instances are aligned sample-accurately by the host timeline (also with REAPER's
anticipative FX and different block sizes).

Todas las instancias que reciben la misma fuente comparten **una** conexión y quedan alineadas por el tiempo del host.

## Controls / Controles

- **Source** – sources found on the network (refreshed every 2 s, or with *Refresh*). **Address** accepts `HOST (Name)` or `omt://host:port`.
- **Gain** (−∞…+12 dB), **Mute**, **Bypass** (insert only).
- **Latency** – target buffer (5–500 ms, default 40). The status line shows the *measured* latency.
- Insert: **Mode** (replace / mix), **Channels** (1 = mono source on both sides, 2 = stereo), **L/M** and **R** source channels.
- Multi: **Outputs** (bus layout) and **First channel** (source channel that goes to bus 1).
- Status: connection state, channels and sample rate of the stream, measured latency, clock drift, underruns, instances sharing the connection, backend (libomt or mock).
- Meters: received channels after gain.

Everything (source included) is saved in the DAW project. / Todo se guarda en el proyecto del DAW.

## Notes / Notas

- **Live stream:** OMT cannot run faster than real time. Offline render / freeze / bounce faster than real time produces gaps; the plugin shows a warning. Render in real time.
- **Latency is not reported to the host** (`getLatencySamples() = 0`): delaying every other track by the network buffer would not align them with a live source.
- **REAPER, anticipative FX:** a track that is not record-armed or monitored is processed ahead of time, so it is heard with *target latency + render-ahead* (~200 ms by default). To listen live with low latency, arm/monitor the track or disable anticipative FX for it.
- **Multi outputs:** bus 1 is the main output; enable the others in the DAW (e.g. REAPER: *Build multichannel routing for output of track*; Cubase: activate outputs in the instrument rack). Changing **Outputs** changes the bus count (the DAW is notified; some DAWs need the plugin re-inserted).
- Test without network: start the DAW with `OMTAUDIO_BACKEND=mock` to get `MOCK (Tone …)` sources.

## Build

Built with the rest of the repository (see the root README). Targets:
`omt_receive` (static library), `omt_audio_bridge` (the `.vst3`), tests
`omt_receive_host_test` (functional test, mock backend, `ctest`) and
`omt_receive_snapshot <folder>` (renders the editors to PNG).
