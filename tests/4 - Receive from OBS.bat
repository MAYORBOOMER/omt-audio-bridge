@echo off
rem Receives any OMT source for 60 s, from this PC or another one on the network.
set "PROBE=%~dp0..\build\tools\Release\omt_probe.exe"
set "OUT=%~dp0..\build\logs"
if not exist "%OUT%" mkdir "%OUT%"
set "SRC=%~1"
if not "%SRC%"=="" goto run
echo Buscando fuentes OMT / Looking for OMT sources...
echo.
"%PROBE%" --list
echo.
echo Escribe el nombre de la fuente, o una parte que no se repita, y presiona Enter.
set /p "SRC=Fuente / Source: "
if "%SRC%"=="" set "SRC=OBS"
:run
echo.
echo Recibiendo 60 s / Receiving 60 s...
"%PROBE%" --source "%SRC%" --any --verbose --seconds 60 --wait 30 --csv "%OUT%\obs.csv" --wav "%OUT%\obs.wav" > "%OUT%\obs.log" 2>&1
type "%OUT%\obs.log"
echo.
pause
