@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\build_installer.ps1" %*
set RC=%ERRORLEVEL%
echo.
if not defined CI pause
exit /b %RC%
