@echo off
setlocal EnableDelayedExpansion

REM ===========================================================================
REM Batch ML export (-save): every *.zip in CASES_DIR (skips archives whose name starts with '.').
REM For each archive: SmileInspectorConsole writes to OUTPUT_DIR\<zip-stem>\
REM   objs/Crown_<U>.obj, clouds/Crown_<U>.xyz (U 1-9 as 01-09), bases.json, revisions/Revision_1..N (+ --export-in-final, --main-revision).
REM Optional: set EXTRA_FLAGS=--export-in-final  or  --main-revision  (combine with space: --export-in-final --main-revision)
REM Build: Release_x64 (or edit cd path below).
REM All stdout/stderr (including the console exe) -> LOGFILE next to this script.
REM Exit code: 0 if every run succeeded OR no .zip found; 1 if CASES_DIR/exe invalid
REM           or any archive run returned non-zero.
REM ===========================================================================

REM --- edit cases dir (also used to build the unique log name; OUTPUT_DIR / flags are in :Main) ---
set "CASES_DIR=E:\work\SmileInspector\StarSmile_cases1\_output_v4"

REM Unique log beside this script: <cases-folder>_<yyyyMMdd_HHmmss>.txt (spaces in the folder name -> '_').
for %%I in ("!CASES_DIR!") do set "CASES_NAME=%%~nxI"
set "CASES_NAME=!CASES_NAME: =_!"
if "!CASES_NAME!"=="" set "CASES_NAME=cases"
for /f "usebackq delims=" %%T in (`powershell -NoProfile -Command "Get-Date -Format yyyyMMdd_HHmmss"`) do set "RUN_TS=%%T"
if not defined RUN_TS set "RUN_TS=%RANDOM%%RANDOM%"
set "LOGFILE=%~dp0SmileInspectorConsoleSaveBatchZips_!CASES_NAME!_!RUN_TS!.txt"

echo Log file: "!LOGFILE!"
call :Main > "!LOGFILE!" 2>&1
set "ERR=!errorlevel!"

echo.
echo Full session output was written to:
echo   !LOGFILE!
pause
endlocal & exit /b %ERR%

:Main

REM --- edit output dir / flags (CASES_DIR is set at the top of this script for the unique log name) ---
set "OUTPUT_DIR=!CASES_DIR!\_ml-export\_clouds"
set "EXTRA_FLAGS=--no-meshes --no-bases --no-xfs"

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

REM %%Z = bare file name from dir; %CASES_DIR% / %OUTPUT_DIR% / %EXTRA_FLAGS% expand when the ( ) block is parsed.
REM Progress [!N!/!TOTAL!]: same dir order as count; dot-prefixed *.zip names are skipped.
for /f "delims=" %%Z in ('dir /b "%CASES_DIR%\*.zip" 2^>nul') do (
  set "ZIPNAME=%%Z"
  if not "!ZIPNAME:~0,1!"=="." (
    set /a N+=1
    echo.
    echo ========== [!N!/!TOTAL!] %%Z ==========
    echo Case: %%~nZ
    echo Mode: export
    SmileInspectorConsole.exe -save --case "%CASES_DIR%\%%Z" --export-folder "%OUTPUT_DIR%" %EXTRA_FLAGS%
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
  goto _BatchZips_after_summary
)
echo Done: OK=!OK!  FAIL=!FAIL!  ML root: "%OUTPUT_DIR%"
:_BatchZips_after_summary

set "SCRIPT_EXIT=0"
if not "!FAIL!"=="0" set "SCRIPT_EXIT=1"
exit /b !SCRIPT_EXIT!
