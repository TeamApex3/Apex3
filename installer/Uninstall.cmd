@echo off
rem Apex3 uninstall.
rem CWD is first moved to %TEMP%: the folder being deleted cannot be removed
rem while it is the process's working directory (cmd waits during pause).
cd /d "%TEMP%"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0uninstall.ps1" %*
echo.
pause
