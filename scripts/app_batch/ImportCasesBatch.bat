@echo off
setlocal EnableDelayedExpansion
REM ===========================================================================
REM Import all *.zip cases from CASES_DIR into the CMS (SmileInspectorApp --import-cases).
REM The app opens each case, creates a CMS case, uploads it, sets status, then moves to the next.
REM This wrapper shows live progress in THIS window AND writes the full output (incl. errors) to a
REM per-run log next to this script, so a stalled / failed run can be diagnosed afterwards.
REM Set CASES_DIR below. Requires PowerShell (standard on Windows).
REM
REM Diagnosing a stall: the log is flushed per line, so the LAST "opening (N/M)" line in it is the
REM case the run hung on. A rebuilt app aborts a stalled case after ~5 min with a
REM "no progress ... aborting" line and ends with a "finished. OK=.. FAIL=.. SKIP=.." summary;
REM an old build without that watchdog hangs silently (no further lines).
REM ===========================================================================

set "CASES_DIR=E:\work\SmileInspector\StarSmile_cases1\_output_v4"

REM Require a real folder ("path\." exists only for directories).
if not exist "%CASES_DIR%\." (
  echo [FAIL] CASES_DIR is missing or not a folder: "%CASES_DIR%"
  pause
  exit /b 1
)

cd /d "%~dp0..\..\build\Release_x64"
if not exist "SmileInspectorApp.exe" (
  echo [FAIL] SmileInspectorApp.exe not found in "%CD%". Build Release_x64 or edit path.
  pause
  exit /b 1
)

REM Unique log beside this script: ImportCasesBatch_<cases-folder>_<yyyyMMdd_HHmmss>.txt (spaces -> '_').
for %%I in ("%CASES_DIR%") do set "CASES_NAME=%%~nxI"
set "CASES_NAME=!CASES_NAME: =_!"
if "!CASES_NAME!"=="" set "CASES_NAME=cases"
for /f "usebackq delims=" %%T in (`powershell -NoProfile -Command "Get-Date -Format yyyyMMdd_HHmmss"`) do set "RUN_TS=%%T"
if not defined RUN_TS set "RUN_TS=%RANDOM%%RANDOM%"
set "LOGFILE=%~dp0ImportCasesBatch_!CASES_NAME!_!RUN_TS!.txt"

echo Importing cases from : "%CASES_DIR%"
echo Log file             : "!LOGFILE!"
echo.

REM SmileInspectorApp is a GUI-subsystem exe, so we drive it through PowerShell: piping its output makes
REM PowerShell wait for the process and captures the inherited stdout/stderr (where spdlog writes). For each
REM line we echo it (live console) AND append it to the log with Add-Content, which opens+writes+closes per
REM line - so the log is flushed immediately and a hang leaves the last processed case on disk. The app exit
REM code is propagated via $LASTEXITCODE. ErrorActionPreference=Continue keeps native stderr from aborting.
powershell -NoProfile -ExecutionPolicy Bypass -Command "$ErrorActionPreference='Continue'; & '.\SmileInspectorApp.exe' --import-cases '%CASES_DIR%' 2>&1 | ForEach-Object { $_; Add-Content -LiteralPath '!LOGFILE!' -Value $_ -Encoding UTF8 }; exit $LASTEXITCODE"
set "ERR=!errorlevel!"

echo.
echo Done. App exit code: !ERR!
echo Full output (progress + errors) was written to:
echo   !LOGFILE!
pause
endlocal & exit /b %ERR%
