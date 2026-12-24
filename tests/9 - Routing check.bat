@echo off
rem OMT routing with the real libomt: 10 steps and 50 connections, about 3 min. No DAW needed.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\routing_test.ps1" %*
set RC=%ERRORLEVEL%
echo.
if not defined CI pause
exit /b %RC%
