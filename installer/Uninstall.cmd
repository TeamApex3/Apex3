@echo off
rem Apex3 kaldirma.
rem CWD once %TEMP%'e cekilir: kaldirilacak klasor, surecin calisma dizini
rem iken Windows dizini silmeye izin vermez (pause sirasinda cmd de bekler).
cd /d "%TEMP%"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0uninstall.ps1" %*
echo.
pause
