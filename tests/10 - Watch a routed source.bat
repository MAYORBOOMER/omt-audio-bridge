@echo off
rem Follows a virtual source (OMT Matrix Router) and logs where it goes while you change it.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\routing_test.ps1" -Watch %*
echo.
pause
