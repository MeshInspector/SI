@echo off
REM ================================================================
REM Removes the PROD Local Cache Service from this computer for good:
REM uninstalls its MSI and removes what the MSI leaves behind - the
REM cache of the cases, the logs, a process still holding the port.
REM For a clean install; an ordinary uninstall is "Apps and features".
REM The work is in _uninstall-lcs.ps1.
REM
REM Run as Administrator (script self-elevates).
REM ================================================================

setlocal

net session >nul 2>&1
if errorlevel 1 (
    echo Requesting admin rights...
    powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0_uninstall-lcs.ps1" -Environment prod
set "RESULT=%ERRORLEVEL%"
echo.
pause
endlocal & exit /b %RESULT%
