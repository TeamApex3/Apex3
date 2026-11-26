@echo off
rem Apex3 install (user scope, admin not required).
rem Alternatives: Install.cmd -Scope Machine  (admin required)
rem               Install.cmd -InstallDir "D:\Apex3"  -NoPath  -Quiet
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
echo.
pause
