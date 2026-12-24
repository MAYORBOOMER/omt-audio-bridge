@echo off
rem Copies the OMT logs of the last day (REAPER, OBS...) next to the test logs.
robocopy "%ProgramData%\OMT\logs" "%~dp0..\build\logs\omt" *.log /MAXAGE:1 /NJH /NJS /NDL
echo.
echo Listo / Done
pause
