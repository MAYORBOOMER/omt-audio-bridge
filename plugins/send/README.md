# OMT Send

Sends the audio of a track or of the master mix as an [Open Media Transport](https://github.com/openmediatransport) source.
Part of the **OMT Audio Bridge.vst3** module (`plugins/bridge`). MIT license.

Envía el audio de una pista o de la mezcla como fuente OMT. Viene dentro del módulo **OMT Audio Bridge.vst3**.

| Dark | Light |
|---|---|
| ![Shared source, dark](docs/omt_send_shared.png) | ![Shared source, light](docs/omt_send_shared_light.png) |
| ![Master with 32 channels, dark](docs/omt_send_master32.png) | ![Independent track, light, Spanish](docs/omt_send_track_es_light.png) |

The sun / moon button switches the theme. The menu next to it chooses the language (*Auto*, *English*, *Español*) of all the plugins; *Auto* follows the operating system. See [plugins/common](../common/README.md) to add a language. / El menú de al lado elige el idioma de todos los plugins.

**Values / Valores:** double-click a number to type it; double-click or Alt+click a slider to return to its default. / Doble clic en el número para escribirlo; doble clic o Alt+clic en el control para volver al valor por defecto.

It is an insert effect (`Fx|Network`), 1 to 32 channels. **The track audio is never changed** (bit-exact, 32 and 64 bit, no added latency): level, mute and bypass only affect what is sent.

Es un efecto de inserción de 1 a 32 canales. **El audio de la pista no cambia nunca**: nivel, mute y bypass solo afectan lo que se envía.

## Uses / Casos

| Case / Caso | Settings / Ajustes |
|---|---|
| Send the mix / Enviar la mezcla | Insert on the master, *Independent source*. Up to 32 channels. |
| One source per track / Una fuente por pista | Insert on each track, *Independent source*. Each source takes the name of its track. |
| One multichannel source / Una fuente multicanal | Insert on each track, *Shared multichannel source*, same **Name** (e.g. "Multipista"). Track 1: first channel 1; track 2: first channel 3 (or press **Next free**). |

## Controls / Controles

- **Name** – name on the network, shown as `HOST (Name)`. Empty = automatic: the track name if the DAW provides it, otherwise "DAW Audio" ("Multitrack" for shared sources). / Vacío = nombre de la pista.
- The name is shown as the network sees it: dots become hyphens ("Mix 2.0" → "Mix 2-0"). Names that differ only in case, accent encoding or `.`/`-` are the same source. / Los puntos se ven como guiones. Los nombres que solo difieren en mayúsculas o en `.`/`-` son la misma fuente.
- If two *independent* instances want the same name, the second is sent as "Name 2" and the editor says so. / Si el nombre ya está en uso, se agrega un número.
- **Mode** – independent or shared source.
- **Channels** – all track channels, 1 (L+R mix at the same level) or 2–32. **First in source** and **Next free** only apply to shared sources.
- **Channel map** – the 32 channels of the source. Blue: this track; gray: other tracks; orange: two tracks on one channel (only one is heard). Click a channel to start there.
- **Plugin channels** – width of the track connection. Leave *Set by DAW*; choose a number only if the DAW gives the plugin fewer channels than the track has. *32 (2 x 16)* is for hosts that limit a VST3 bus to 24 channels.
- **Send level** (−∞…+12 dB) and **Mute send** – automatable.
- Status: address, channels, rate, receivers, dropped audio, tracks in the source.

Everything is saved in the DAW project. / Todo se guarda en el proyecto del DAW.

## Notes / Notas

- **Offline render:** sending pauses while the DAW renders faster than real time (OMT is live). The rendered file is not affected. / El envío se pausa en el render offline; el archivo no se ve afectado.
- **Receivers:** the editor says whether somebody receives the source. *Network connections* is not the number of receivers: an application can open more than one (OBS opens 2), and all the OMT Receive of one DAW share a single one. / *Conexiones de red* no es la cantidad de receptores: OBS abre 2 y todos los OMT Receive de un mismo DAW comparten una.
- **REAPER, anticipative FX:** a shared source is sent when its slowest track has been processed, so the tracks stay aligned to the sample.
- The source appears when the DAW activates the plugin and closes when the plugin is removed.
- Names are checked between the instances of one DAW process, not against other programs.
- Test without network: start the DAW with `OMTAUDIO_BACKEND=mock`; what you send appears as `MOCK (Name)` in OMT Receive.

## Build

Built with the rest of the repository (see the root README). Targets: `omt_send` (static library),
`omt_send_host_test` (functional test, mock backend, `ctest`) and `omt_send_snapshot <folder>` (renders the editor to PNG).
