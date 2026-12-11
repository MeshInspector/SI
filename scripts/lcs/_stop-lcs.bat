@echo off
REM ================================================================
REM Shared stop body for the DEV/QA LCS stop wrappers.
REM Not meant to be invoked directly — call from
REM stop-lcs-dev.bat / stop-lcs-qa.bat with this var set:
REM
REM   ENV_TAG               short tag, uppercase  (e.g. DEV / QA)
REM
REM Assumes the caller has already self-elevated to Administrator.
REM ================================================================

setlocal EnableExtensions

if "%ENV_TAG%"=="" (
    echo INTERNAL ERROR: ENV_TAG not set. Use stop-lcs-dev.bat / stop-lcs-qa.bat instead.
    exit /b 2
)

set "SERVICE_ID=SmileInspectorCache%ENV_TAG%"

sc query "%SERVICE_ID%" >nul 2>&1
if errorlevel 1 (
    echo Service %SERVICE_ID% is not installed. Nothing to stop.
    pause
    exit /b 0
)

echo Stopping %SERVICE_ID% ...
sc stop "%SERVICE_ID%"
if errorlevel 1 (
    echo.
    echo Failed to stop service (it may already be stopped).
    pause
    exit /b 1
)

echo.
echo === %SERVICE_ID% stopped ===
pause
endlocal
