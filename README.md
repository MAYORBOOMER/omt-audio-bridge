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
- **Red**: 32 canales a 48 kHz ocupan unos 50 Mbps. Usa cable. Puertos y firewall: ver abajo.
- **Latencia "en uso"**: el plugin necesita al menos un bloque del DAW más 15 ms. Con bloques de 4096 muestras son 100 ms; para bajarla, usa un bloque de 256 o 512 en la configuración de audio.
- **Audacity**: procesa los efectos en tiempo real solo mientras reproduce. Con la reproducción detenida, OMT Send no envía y OMT Receive no suena. En REAPER no hace falta reproducir.
- **Exportar (render)**: OMT es en vivo. Renderiza en tiempo real; un render más rápido deja huecos.

### Red y firewall

| Puerto | Para qué | Cuándo |
|---|---|---|
| TCP 6400-6600 | Audio. Cada fuente usa un puerto del PC que envía | Siempre |
| UDP 5353 | Encontrar las fuentes (mDNS / DNS-SD) | Siempre, salvo que uses solo Discovery Server |
| TCP 6399 | OMT Discovery Server (puerto habitual; se puede cambiar) | Solo en el PC que hace de servidor |

- Si Windows pregunta, permite el DAW en redes **privadas**, en los dos PCs, y comprueba que la red esté marcada como privada.
- Si una fuente aparece en la lista pero no suena, revisa el puerto TCP en el PC que envía. Si no aparece, revisa UDP 5353 o usa un Discovery Server.

### Discovery Server (redes sin multicast)

Algunas redes (VLAN, Wi-Fi de empresa, VPN) bloquean el multicast y las fuentes no aparecen. Un Discovery Server las reparte por TCP. OMT Audio Bridge no necesita ajustes propios: libomt lee la configuración de OMT del PC.

1. En un PC con IP fija, ejecuta un servidor: [OMTDiscoveryServer](https://github.com/openmediatransport/OMTDiscoveryServer) o el de [OMT Community Tools](https://github.com/MikanseiLaboratory/omt-community-tools). Permite TCP 6399 en su firewall.
2. En **todos** los PCs que envían o reciben, escribe la dirección del servidor, por ejemplo `omt://192.168.1.10:6399`. Puedes hacerlo con *OMT Settings Manager* (en las [vMix OMT tools](https://cdn.vmix.com/download/vmix-omt-tools-windows.zip)) o a mano en `C:\ProgramData\OMT\settings.xml`:

   ```xml
   <Settings>
     <DiscoveryServer>omt://192.168.1.10:6399</DiscoveryServer>
   </Settings>
   ```
3. Reinicia el DAW y los demás programas OMT: leen el ajuste al arrancar.

Un PC con Discovery Server configurado deja de anunciar sus fuentes por mDNS, así que los PCs sin configurar no las verán. Para volver a lo normal, deja el valor vacío y reinicia los programas.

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
- **Network**: 32 channels at 48 kHz take about 50 Mbps. Use a cable. Ports and firewall: see below.
- **Latency "in use"**: the plugin needs at least one host block plus 15 ms. A 4096-sample block means 100 ms; use 256 or 512 in the audio settings to lower it.
- **Audacity**: it runs real-time effects only during playback. While stopped, OMT Send does not send and OMT Receive is silent. REAPER does not need to be playing.
- **Rendering**: OMT is live. Render in real time; a faster render leaves gaps.

### Network and firewall

| Port | Used for | When |
|---|---|---|
| TCP 6400-6600 | Audio. Each source uses one port on the sending PC | Always |
| UDP 5353 | Finding sources (mDNS / DNS-SD) | Always, unless you only use a Discovery Server |
| TCP 6399 | OMT Discovery Server (usual port; it can be changed) | Only on the PC that runs the server |

- If Windows asks, allow the DAW on **private** networks, on both PCs, and check that the network is set as private.
- If a source is listed but silent, check the TCP port on the sending PC. If it is not listed, check UDP 5353 or use a Discovery Server.

### Discovery Server (networks without multicast)

Some networks (VLANs, corporate Wi-Fi, VPNs) block multicast, so sources do not show up. A Discovery Server shares them over TCP. OMT Audio Bridge has no setting of its own for this: libomt reads the OMT settings of the PC.

1. On a PC with a fixed IP, run a server: [OMTDiscoveryServer](https://github.com/openmediatransport/OMTDiscoveryServer) or the one in [OMT Community Tools](https://github.com/MikanseiLaboratory/omt-community-tools). Allow TCP 6399 in its firewall.
2. On **every** PC that sends or receives, set the address of the server, for example `omt://192.168.1.10:6399`. Use *OMT Settings Manager* (in the [vMix OMT tools](https://cdn.vmix.com/download/vmix-omt-tools-windows.zip)) or edit `C:\ProgramData\OMT\settings.xml` as shown in the Spanish section above.
3. Restart the DAW and any other OMT program: they read the setting when they start.

A PC with a Discovery Server set no longer announces its sources over mDNS, so PCs without the setting will not see them. To go back, clear the value and restart the programs.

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

OMT logo © StudioCoast Pty Ltd, used under the OMT Logos license; independent project, not endorsed by StudioCoast.

Third-party licenses: see `THIRD_PARTY_NOTICES.md`. VST is a registered trademark of Steinberg Media Technologies GmbH.
