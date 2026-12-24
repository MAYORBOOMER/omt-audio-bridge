# Release notes

## OMT Audio Bridge 0.1.1 beta — Windows x64

**Español**

**Novedades**
- **Enrutamiento OMT:** OMT Receive ya puede escuchar una salida de OMT Matrix Router que apunta a un OMT Send, y sigue los cambios de destino en vivo. En la 0.1.0 quedaba en "Conectando", sin audio. La ventana muestra a qué fuente está enrutada.
- **Teclado:** se pueden escribir tildes en los campos de texto en REAPER, y todas las letras en Audacity, donde los atajos del programa se quedaban con algunas, como la `u`. Mientras escribes, las teclas de texto no llegan al DAW; al salir del campo, los atajos vuelven.
- **Pantallas con escala:** la ventana crece con la escala de Windows, si el DAW la informa, y solo hasta donde cabe en la pantalla.
- Una fuente con tilde ya no sale repetida en la lista del mismo DAW.
- Logo oficial de OMT.
- Documentación: puertos, firewall y Discovery Server en el README.

Los proyectos guardados con la 0.1.0 siguen funcionando. Conectar a una fuente que acaba de aparecer en la red puede tardar 0,5 s más.

**Probado:** Windows 10 x64, REAPER, Audacity (OMT Send y OMT Receive), OBS con el plugin OMT, OMT Matrix Router, validador VST3 de Steinberg y pluginval nivel 8.

**Instalación:** cierra el DAW y usa **uno** de los dos archivos: el instalador `OMT-Audio-Bridge-0.1.1-Setup.exe`, o el zip (descomprímelo y ejecuta `Install.bat`). Reemplaza la versión anterior. El instalador no está firmado: Windows puede mostrar un aviso de editor desconocido. Comprueba el archivo con el SHA-256 publicado.

**Límites conocidos**
- **Nombres de fuente:** las fuentes con tilde se ven en minúsculas en otros programas, y los puntos se reemplazan por guiones (para evitar un error de libomt 1.0.0.19 en Windows). Si cambias uno con tilde y reabres el DAW enseguida, el nombre anterior puede seguir en la lista alrededor de un minuto.
- **Enrutamiento hacia OMT Send:** necesita que se pueda escribir en `C:\ProgramData\OMT\logs` (lo normal).
- **Audacity** procesa los plugins solo mientras reproduce.
- **Sin probar todavía:** vMix, Discovery Server, otros DAW (Ableton, Cubase, Studio One, Bitwig…) y macOS. Agradecemos reportes en *Issues*.
- Un flujo de red en vivo no puede renderizarse más rápido que el tiempo real.

**English**

**What's new**
- **OMT routing:** OMT Receive can now listen to an OMT Matrix Router output that points to an OMT Send, and follows live changes of destination. In 0.1.0 it stayed on "Connecting", with no audio. The window shows which source it is routed to.
- **Keyboard:** accented letters can be typed in the text fields in REAPER, and every letter in Audacity, whose shortcuts used to take some of them, such as `u`. While you type, text keys do not reach the DAW; when you leave the field, its shortcuts work again.
- **Display scaling:** the window grows with the Windows scale, if the DAW reports it, and only as far as it fits on the screen.
- A source with accents is no longer listed twice in the same DAW.
- Official OMT logo.
- Documentation: ports, firewall and Discovery Server in the README.

Projects saved with 0.1.0 keep working. Connecting to a source that has just appeared on the network may take 0.5 s longer.

**Tested:** Windows 10 x64, REAPER, Audacity (OMT Send and OMT Receive), OBS with the OMT plugin, OMT Matrix Router, Steinberg VST3 validator and pluginval level 8.

**Install:** close the DAW and use **one** of the two files: the installer `OMT-Audio-Bridge-0.1.1-Setup.exe`, or the zip (unzip it and run `Install.bat`). It replaces the previous version. The installer is not signed: Windows may warn about an unknown publisher. Check the file against the published SHA-256.

**Known limitations**
- **Source names:** names with accented characters show in lowercase in other programs, and dots are replaced by hyphens (to avoid a libomt 1.0.0.19 issue on Windows). If you rename one with accents and reopen the DAW right away, the old name may stay in the list for about a minute.
- **Routing to an OMT Send** needs `C:\ProgramData\OMT\logs` to be writable (it normally is).
- **Audacity** runs the plugins only during playback.
- **Not tested yet:** vMix, Discovery Server, other DAWs (Ableton, Cubase, Studio One, Bitwig…) and macOS. Reports are welcome in *Issues*.
- A live network stream cannot be rendered faster than real time.

---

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
