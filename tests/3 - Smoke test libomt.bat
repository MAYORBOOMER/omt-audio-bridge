@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\smoke_test.ps1" %*
set RC=%ERRORLEVEL%
echo.
if not defined CI pause
exit /b %RC%
