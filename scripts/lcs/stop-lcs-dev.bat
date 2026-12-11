@echo off
REM ================================================================
REM Stop DEV LCS Windows service.
REM Thin per-env wrapper; actual work in _stop-lcs.bat.
REM Service stays registered (auto-start untouched): run
REM "sc start SmileInspectorCacheDev" from an elevated console to start it again;
REM to remove it see uninstall-lcs-dev.bat.
REM
REM Run as Administrator (script self-elevates).
REM ================================================================

setlocal

REM ---- Self-elevate to Administrator ------------------------------
net session >nul 2>&1
if errorlevel 1 (
    echo Requesting admin rights...
    powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

set "ENV_TAG=DEV"

call "%~dp0_stop-lcs.bat"
endlocal
