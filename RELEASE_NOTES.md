# Release notes

## OMT Audio Bridge 0.1.0 beta — Windows x64

**Español**

Plugins VST3 para recibir y enviar audio por Open Media Transport (OMT) desde un DAW. Primera versión pública, en fase beta.

Incluye, en un solo `OMT Audio Bridge.vst3`:
- **OMT Receive**: inserción en una pista; toma 1 o 2 canales de una fuente OMT, o la mezcla estéreo de todos, y reemplaza o suma el audio de la pista.
- **OMT Receive Multi**: instrumento con 16 salidas estéreo (32 canales) para repartir una fuente en varias pistas, con opción de mezcla estéreo de todos los canales.
- **OMT Send**: envía una pista o el máster como fuente OMT (hasta 32 canales), o varias pistas a una sola fuente multicanal, en sincronía.

Probado: Windows 10/11 x64, REAPER, OBS con el plugin OMT (enviar y recibir), sesión de 30 min entre dos PCs sin cortes, sincronía exacta entre pistas (inversión de fase), validador VST3 de Steinberg y pluginval nivel 8.

Instalación: descomprime el zip y ejecuta `Install.bat` (todos los usuarios) o `Install for this user only.bat`. Comprueba el archivo con el SHA-256 publicado.

**Límites conocidos de esta versión**
- **Tildes al escribir:** en REAPER no se pueden escribir vocales con tilde en el campo de nombre de OMT Send (y probablemente en Dirección de OMT Receive). Solución: pegar el nombre copiado de otro programa, o usar *Nombre automático*.
- **Pantallas con escala** (125–150 %): la ventana no se agranda; se ve más pequeña que el resto, aunque nítida y completa.
- **Nombres de fuente:** las fuentes con tilde se ven en minúsculas en otros programas, y los puntos se reemplazan por guiones (para evitar un error de libomt 1.0.0.19 en Windows).
- **Sin probar todavía:** vMix, otros DAW (Ableton, Cubase, Studio One, Bitwig…) y macOS. Agradecemos reportes en *Issues*.
- Un flujo de red en vivo no puede renderizarse más rápido que el tiempo real: en exportación offline, OMT Receive entrega lo que haya y OMT Send pausa el envío.

**English**

VST3 plugins to receive and send audio over Open Media Transport (OMT) from a DAW. First public release, beta.

One `OMT Audio Bridge.vst3` with:
- **OMT Receive**: track insert; takes 1 or 2 channels of an OMT source, or a stereo mix of all of them, and replaces or mixes with the track audio.
- **OMT Receive Multi**: instrument with 16 stereo outputs (32 channels) to spread a source over several tracks, with an optional all-channel stereo mix.
- **OMT Send**: sends a track or the master as an OMT source (up to 32 channels), or several tracks into one multichannel source, in sync.

Tested: Windows 10/11 x64, REAPER, OBS with the OMT plugin (send and receive), 30-minute session between two PCs with no dropouts, sample-exact sync between tracks (phase inversion), Steinberg VST3 validator and pluginval level 8.

Install: unzip and run `Install.bat` (all users) or `Install for this user only.bat`. Check the file against the published SHA-256.

**Known limitations**
- **Accented characters:** in REAPER, accented vowels cannot be typed in OMT Send's name field (and probably in OMT Receive's Address field). Workaround: paste the name from another program, or use *Automatic name*.
- **Display scaling** (125–150 %): the window does not grow; it looks smaller than the rest, but sharp and complete.
- **Source names:** names with accented characters show in lowercase in other programs, and dots are replaced by hyphens (to avoid a libomt 1.0.0.19 issue on Windows).
- **Not tested yet:** vMix, other DAWs (Ableton, Cubase, Studio One, Bitwig…) and macOS. Reports are welcome in *Issues*.
- A live network stream cannot be rendered faster than real time: in offline export, OMT Receive delivers what is available and OMT Send pauses sending.

---
OMT Audio Bridge is an independent project, not affiliated with the Open Media Transport project. Code under the MIT license. "VST" is a trademark of Steinberg Media Technologies GmbH. The MAYORBOOMER name and badge are not licensed for third-party versions.
