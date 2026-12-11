@echo off
setlocal EnableDelayedExpansion

REM ===========================================================================
REM Batch staging-JSON export (-save --staging-only): every *.zip in CASES_DIR
REM (skips archives whose name starts with '.'). For each archive the console
REM writes OUTPUT_DIR\<zip-stem>\staging-for-revision<N>.json (N = main revision):
REM full per-tooth staging of the main revision (MainRevision, StageCount, Teeth:
REM per tooth Strategy + per-stage XF/Type). No objs/clouds/bases/revisions/metadata.
REM Build: Release_x64 (or edit cd path below).
REM Exit code: 0 if every run succeeded OR no .zip found; 1 if CASES_DIR/exe invalid
REM           or any archive run returned non-zero.
REM ===========================================================================

REM --- edit cases dir (also used to build the unique log name; OUTPUT_DIR is in :Main) ---
set "CASES_DIR=E:\work\SmileInspector\StarSmile_cases1\_output_v4"

REM Unique log beside this script: <cases-folder>_<yyyyMMdd_HHmmss>.txt (spaces in the folder name -> '_').
for %%I in ("!CASES_DIR!") do set "CASES_NAME=%%~nxI"
set "CASES_NAME=!CASES_NAME: =_!"
if "!CASES_NAME!"=="" set "CASES_NAME=cases"
for /f "usebackq delims=" %%T in (`powershell -NoProfile -Command "Get-Date -Format yyyyMMdd_HHmmss"`) do set "RUN_TS=%%T"
if not defined RUN_TS set "RUN_TS=%RANDOM%%RANDOM%"
set "LOGFILE=%~dp0SmileInspectorConsoleStagingBatch_!CASES_NAME!_!RUN_TS!.txt"

echo Log file: "!LOGFILE!"
call :Main > "!LOGFILE!" 2>&1
set "ERR=!errorlevel!"

echo.
echo Full session output was written to:
echo   !LOGFILE!
pause
endlocal & exit /b %ERR%

:Main

REM --- edit output dir (CASES_DIR is set at the top of this script for the unique log name) ---
set "OUTPUT_DIR=!CASES_DIR!\_ml-export\_staging"

cd /d "%~dp0..\..\build\Release_x64"
if not exist "SmileInspectorConsole.exe" (
  echo [FAIL] SmileInspectorConsole.exe not found in "%CD%". Build Release_x64 or edit path.
  exit /b 1
)

REM Require a directory (not a file path): "path\." exists only for folders on Windows.
if not exist "%CASES_DIR%\." (
  echo [FAIL] CASES_DIR is missing or not a folder: "%CASES_DIR%"
  exit /b 1
)

mkdir "%OUTPUT_DIR%" 2>nul

set "TOTAL=0"
for /f "delims=" %%_ in ('dir /b "%CASES_DIR%\*.zip" 2^>nul') do (
  set "ZIPNAME=%%_"
  if not "!ZIPNAME:~0,1!"=="." set /a TOTAL+=1
)

set "OK=0"
set "FAIL=0"
set "N=0"

REM %%Z = bare file name from dir; dot-prefixed *.zip names are skipped.
for /f "delims=" %%Z in ('dir /b "%CASES_DIR%\*.zip" 2^>nul') do (
  set "ZIPNAME=%%Z"
  if not "!ZIPNAME:~0,1!"=="." (
    set /a N+=1
    echo.
    echo ========== [!N!/!TOTAL!] %%Z ==========
    echo Case: %%~nZ
    echo Mode: staging-only
    SmileInspectorConsole.exe -save --case "%CASES_DIR%\%%Z" --export-folder "%OUTPUT_DIR%" --staging-only
    set "RC=!errorlevel!"
    if "!RC!"=="0" (
      set /a OK+=1
      echo [OK] "%OUTPUT_DIR%\%%~nZ"
    ) else (
      set /a FAIL+=1
      echo [FAIL] %%Z  exit=!RC!
    )
  )
)

echo.
if "!OK!"=="0" if "!FAIL!"=="0" (
  echo No .zip files found in "%CASES_DIR%".
  goto _Staging_after_summary
)
echo Done: OK=!OK!  FAIL=!FAIL!  staging root: "%OUTPUT_DIR%"
:_Staging_after_summary

set "SCRIPT_EXIT=0"
if not "!FAIL!"=="0" set "SCRIPT_EXIT=1"
exit /b !SCRIPT_EXIT!
