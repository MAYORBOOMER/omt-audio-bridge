@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\long_test.ps1" %*
set RC=%ERRORLEVEL%
echo.
pause
exit /b %RC%
