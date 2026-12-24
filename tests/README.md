# Pruebas y herramientas / Tests and tools

## Uso rápido (Windows, doble clic, en orden)

| Archivo | Qué hace | Log |
|---|---|---|
| `1 - Build release.bat` | Compila con VS 2022, corre `ctest`, revisa que los textos de la interfaz quepan (`build\snapshots`), deja el paquete en `out\` | `build\logs\build.log` |
| `2 - Validate plugin.bat` | Validador del SDK (extendido) y pluginval nivel 8 (lo descarga la primera vez) | `build\logs\validate.log` |
| `3 - Smoke test libomt.bat` | Núcleo contra libomt real: un proceso, dos procesos, 44.1/48/96 kHz, 32 canales, deriva, nombres con tildes, identidad del emisor. Unos 8 min; con `-Quick`, 2 min | `build\logs\smoke.log` |
| `4 - Receive from OBS.bat` | Recibe 60 s de OBS (o de la fuente que se pase como argumento) | `build\logs\obs.log`, `obs.wav` |
| `6 - Long test 30 min.bat` | Recibe 30 min de una fuente, idealmente de otro PC: cortes, saltos y deriva | `build\logs\long.log`, `long.csv` |
| `7 - Build installer.bat` | Genera `out\...-Setup.exe` si está Inno Setup 6.3 o posterior | `build\logs\installer.log` |
| `8 - Collect OMT logs.bat` | Copia los logs de OMT de hoy para revisarlos | `build\logs\omt\` |
| `9 - Routing check.bat` | Enrutamiento OMT (redirect) con libomt real: 10 pasos y 50 conexiones, unos 3 min | `build\logs\routing.log` |
| `10 - Watch a routed source.bat` | Sigue una salida virtual de OMT Matrix Router y anota cada cambio de destino, rechazos y reconexiones | `build\logs\routing_watch_*.log` |
| `5 - Test source 8ch.bat` | Publica "OMT Test 8ch" hasta cerrar la ventana | |

Requisitos: Visual Studio 2022 con "Desarrollo para el escritorio con C++" (incluye CMake).

## Herramientas (`build\tools\Release`)

- **omt_testgen**: el canal *c* lleva un tono de 220·*c* Hz y, en cada segundo exacto UTC, un pulso de 0,25 ms.
- **omt_probe**: simula una tarjeta de audio, recibe con el núcleo y mide cada segundo. Código de salida: 0 pasa, 1 falla, 2 argumentos, 3 fuente o libomt no disponible. Opciones con `--help`.

| Columna | Significado |
|---|---|
| latency | De extremo a extremo, por el pulso. Ambigua sobre 1 s. Entre dos PCs exige relojes sincronizados (NTP): el error entre relojes se suma |
| speed ppm | Velocidad de reproducción medida en el tono. 1000 ppm = 1,7 centésimas de semitono |
| drift ppm | Corrección que informa el núcleo |
| jumps | Correcciones de nivel del buffer (`bufferJumps`). Lo normal: 0 o 1 al conectar y ninguna después |
| gap err | Muestras entre pulsos menos un segundo |
| breaks | Discontinuidades de la onda (clics, cortes) |
| [probe late] | El PC atrasó a la sonda: ese segundo no es culpa del núcleo |

## Automatización

`.github/workflows/build.yml` compila, prueba, valida y empaqueta en Windows. macOS solo corre a mano (fase 2). Un tag `v*` crea un release en borrador.
Instalador: `tests/installer` (`Install.bat` dentro del zip, y Inno Setup en CI).
Plan manual con OBS, vMix y REAPER: `PLAN_DE_PRUEBAS.md`.

*English: run the numbered .bat files in order; logs go to `build\logs`. `omt_testgen` publishes a tone/pulse source and `omt_probe` measures any OMT source; see `--help`.*
