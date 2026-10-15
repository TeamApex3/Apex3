@echo off
rem Apex3 kurulumu (kullanici kapsami, admin gerekmez).
rem Alternatifler: Install.cmd -Scope Machine  (yonetici gerekir)
rem                Install.cmd -InstallDir "D:\Apex3"  -NoPath  -Quiet
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
echo.
pause
