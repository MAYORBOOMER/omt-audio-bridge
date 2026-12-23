@echo off
rem Downloads pluginval 1.0.4 (Tracktion, 2.4 MB, checksum verified) into build\pluginval the first time.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\validate.ps1" -DownloadPluginval %*
set RC=%ERRORLEVEL%
echo.
if not defined CI pause
exit /b %RC%
