@echo off
rem Publishes an 8-channel test source until the window is closed.
"%~dp0..\build\tools\Release\omt_testgen.exe" --name "OMT Test 8ch" --channels 8 %*
pause
