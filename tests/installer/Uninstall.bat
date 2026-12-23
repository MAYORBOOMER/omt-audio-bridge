@echo off
rem Removes the copy for all users. For a per-user copy: Uninstall.bat -User
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" -Uninstall %*
exit /b %ERRORLEVEL%
