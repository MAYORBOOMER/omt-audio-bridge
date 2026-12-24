# Plan de pruebas manual

Antes: pasan `1`, `2` y `3`; el plugin está instalado (`out\...\Install.bat`). Anotar versión de cada programa, tamaño de bloque y resultado (OK / falla / no probado).

Nombre de fuente: `PC (Nombre)`. Señal de prueba: `5 - Test source 8ch.bat` (canal *c* = 220·*c* Hz; clic cada segundo).

## A. OBS (plugin OMT oficial)
| # | Prueba | Se espera |
|---|---|---|
| A1 | OBS publica su salida OMT con música sonando; correr `4 - Receive from OBS.bat` | PASS, niveles parecidos a OBS, `obs.wav` limpio |
| A2 | OBS → OMT Receive en una pista de REAPER | Audio limpio 10 min; underruns no suben |
| A3 | OMT Send en el máster → fuente OMT en OBS | OBS muestra nivel y suena limpio |
| A4 | Anotar cuántas "conexiones" muestra OMT Send con 1 OBS conectado | Dato para la UI (se supone 1 o 2) |

## B. REAPER: recepción
| # | Prueba | Se espera |
|---|---|---|
| B1 | OMT Receive Multi, 8 canales a 4 pistas estéreo | Pista 1 = 220/440 Hz, pista 2 = 660/880 Hz... |
| B2 | 4 pistas con OMT Receive, misma fuente y mismos canales; invertir la fase de una y sumar | Cancelación total; la UI de cada uno dice "1 conexión para los 4 OMT Receive de este DAW" |
| B3 | B2 con *anticipative FX processing* activado y desactivado (Preferences > Audio > Buffering) | Cancela en ambos. Anotar latencia, `hostTimeAligned` y saltos |
| B4 | Play, stop, seek y loop de 2 s | Solo un corte breve por salto; B2 sigue cancelando |
| B5 | Bloque del dispositivo 64, 256, 1024 | Sin underruns con objetivo de 40 ms |
| B6 | Render offline | Aviso en la UI, sin cuelgue |
| B7 | Guardar, cerrar y abrir el proyecto | Fuente y ajustes vuelven y conecta sola |

## C. REAPER: envío (medir con `omt_probe --source "Nombre" --any`)
| # | Prueba | Se espera |
|---|---|---|
| C1 | Máster estéreo, fuente independiente | PASS |
| C2 | 3 pistas en "Multipista": canales 1-2, 3-4, 5-6 | Cada pista en sus canales, clics alineados |
| C3 | C2 con anticipative FX activado y desactivado | Igual alineación |
| C4 | Máster de 32 canales | Llegan los 32. Si REAPER corta en 24, usar 32 (2 x 16) y anotarlo |
| C5 | Duplicar una pista con Send independiente | La copia sale como "Nombre 2" |
| C6 | Nombre de pista tomado automáticamente | Anotar si REAPER lo entrega |

## D. Sample rates
Proyecto a 44.1, 48 y 96 kHz, recibiendo OBS (48 kHz) y enviando a OBS: tono en su altura correcta, sin cortes, 3 min cada uno.

## E. Reconexión
| # | Prueba | Se espera |
|---|---|---|
| E1 | Cerrar y volver a abrir la fuente con REAPER en marcha | "No signal", silencio y vuelta sola. Anotar segundos |
| E2 | Desconectar el cable de red 10 s (dos PCs) | Igual |
| E3 | Abrir el proyecto con la fuente apagada y encenderla después | Conecta sola |

## F. Dos PCs
1. Ambos en la misma red, cable si se puede, red marcada como privada y firewall permitido (TCP 6400-6600, UDP 5353).
2. Sincronizar hora en ambos: `w32tm /resync` como administrador.
3. PC A: `omt_testgen --name Red --channels 8`. PC B: `omt_probe --list` y luego `omt_probe --source "(Red)" --seconds 1800 --csv red.csv`.
4. Se espera: 0 cortes en 30 min y `latency slope` cercano a 0. Repetir por Wi-Fi con objetivo 40, 80 y 120 ms.

## G. vMix
Entrada OMT desde OMT Send y salida Master de vMix hacia OMT Receive, 10 min cada una. Con *Audio Only* si está disponible.

## H. Segundo DAW y UI
B1, B2, C1 y B7 en otro DAW VST3. Revisar en ventana real: menú de fuentes, campo de texto, tema claro/oscuro, escala de Windows a 100, 125 y 150 %.

## I. Enrutamiento (OMT Matrix Router)
Antes: `9 - Routing check.bat` en PASS. Durante la prueba, dejar abierta `10 - Watch a routed source.bat` apuntando a la salida virtual; al final, `8 - Collect OMT logs.bat`.

| # | Prueba | Se espera |
|---|---|---|
| I1 | Salida virtual → OMT Send de REAPER; OMT Receive escucha la salida virtual | Suena; `identity mismatches 0` |
| I2 | Salida virtual → OBS | Suena |
| I3 | Cambiar el destino en vivo: Send → otro Send → OBS → Send | Sigue cada cambio en menos de 1 s, sin quedarse en "Conectando" |
| I4 | Router sin destino, abrir el proyecto y asignarlo después | Empieza a sonar solo |
| I5 | Destino con tilde (`Batería`) | Suena; si no, anotar el nombre que muestra el router |
| I6 | Cerrar REAPER con un Receive conectado al router, 5 veces | Se cierra sin congelarse |
