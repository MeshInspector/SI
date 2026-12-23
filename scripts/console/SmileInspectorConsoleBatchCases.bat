@echo off
if /i "%~1"=="_TEE_RUN" goto :_BatchCasesTeeWorker

setlocal EnableExtensions EnableDelayedExpansion

REM --- edit cases root (also used to build the unique log names; processed in :RunAll) ---
set "CASES_ROOT=C:\path\to\cases"

REM Unique logs beside this script: <cases-folder>_<yyyyMMdd_HHmmss> (spaces in the folder name -> '_').
for %%I in ("!CASES_ROOT!") do set "CASES_NAME=%%~nxI"
set "CASES_NAME=!CASES_NAME: =_!"
if "!CASES_NAME!"=="" set "CASES_NAME=cases"
for /f "usebackq delims=" %%T in (`powershell -NoProfile -Command "Get-Date -Format yyyyMMdd_HHmmss"`) do set "RUN_TS=%%T"
if not defined RUN_TS set "RUN_TS=%RANDOM%%RANDOM%"
set "RUNLOG=%~dp0run-log_!CASES_NAME!_!RUN_TS!.txt"
set "LOG=%~dp0SmileInspectorConsole_batch_cases_!CASES_NAME!_!RUN_TS!.log"

REM ===========================================================================
REM In :RunAll set START_FROM to a case folder name to skip all names that sort strictly before it (IF LSS;
REM case-sensitive ASCII). Leave START_FROM empty to process every case folder. "output" is always excluded.
REM Progress TOTAL counts only non-skipped *objs* jobs.
REM Batch each subfolder of CASES_ROOT:
REM   1) SmileInspectorConsole.exe -new --no-sign-in with explicit --upper-scan and --lower-scan
REM   2) SmileInspectorConsole.exe -open --no-sign-in with explicit --upper-gingiva, --lower-gingiva,
REM      --landmarks, --revisions (and --teeth from the same objs folder)
REM   3) SmileInspectorConsole.exe -save --no-sign-in --export-folder ML_EXPORT_DIR (ML export under <ML_EXPORT_DIR>\<case-stem>\)
REM Assets layout:
REM   Any subfolder of <case_dir> whose name contains "objs" and "_objs_<n>":
REM     merged scans, cut gingiva, tooth meshes in that folder
REM   <case_dir>\landmarks_<case_name>_<n>.json
REM   <case_dir>\revisions_<case_name>_<n>.json
REM All matching *objs* folders are listed; <n> is the part after the first "_objs_".
REM For each <n>, landmarks/revisions must exist; each set runs as --case-name "<case_name>_<n>".
REM :RunAll stdout/stderr (including SmileInspectorConsole.exe) -> RUNLOG and to the console (PowerShell Tee-Object).
REM Working directory is build output (same as other .bat). Set CASES_ROOT at the top of this script; OUT_DIR in :RunAll.
REM Tee: cannot "call :RunAll" on the left of a pipe (breaks labels). Re-invoke this script as _TEE_RUN instead.
REM Exit code after tee: read from SmileInspectorConsole.runall.exitcode beside this .bat.
REM All variable refs inside subroutines use delayed !VAR!: parse-time %VAR% breaks if values contain & ( ) | % " ^.
REM ===========================================================================

echo Console + file log: "!RUNLOG!"
echo.

REM Trailing args are not $args[0] for powershell -Command; pass log path via env (left cmd + powershell inherit it).
set "SI_BATCH_TEE_LOG=!RUNLOG!"
> "%~dp0SmileInspectorConsole.runall.exitcode" echo(0
REM Tee-Object -Encoding is PS7+ only; WinPS 5.1 lacks it. Use StreamWriter with BOM-less UTF-8 for both.
call "%~f0" _TEE_RUN 2>&1 | powershell -NoProfile -Command "[Console]::OutputEncoding = [System.Text.Encoding]::UTF8; $OutputEncoding = [System.Text.Encoding]::UTF8; $p = $env:SI_BATCH_TEE_LOG; if ([string]::IsNullOrWhiteSpace($p)) { Write-Error 'SI_BATCH_TEE_LOG empty'; exit 1 }; $enc = New-Object System.Text.UTF8Encoding($false); $sw = New-Object System.IO.StreamWriter($p, $false, $enc); try { $input | ForEach-Object { [Console]::Out.WriteLine($_); $sw.WriteLine($_) } } finally { $sw.Close() }"
set /p "_EXITCODE=" < "%~dp0SmileInspectorConsole.runall.exitcode" 2>nul
if "!_EXITCODE!"=="" set "_EXITCODE=0"

echo.
echo Full console mirror: "!RUNLOG!"
echo Summary log: "!LOG!"
pause
REM Use %_EXITCODE% not !_EXITCODE!: percent expansion happens when this line is parsed, before endlocal clears it.
endlocal & exit /b %_EXITCODE%

REM ---------------------------------------------------------------------------
REM Second instance: inherits SI_BATCH_TEE_LOG, CASES_ROOT and LOG from the parent's environment (set above before the
REM pipe); START_FROM is set inside :RunAll. Writes exit code for parent.
:_BatchCasesTeeWorker
setlocal EnableExtensions EnableDelayedExpansion
set "RUNALL_RETURN=0"
call :RunAll
> "%~dp0SmileInspectorConsole.runall.exitcode" echo(!RUNALL_RETURN!
endlocal
exit /b 0

:RunAll
REM --- edit paths for your machine (CASES_ROOT is set at the top of this script, for the unique log names) ---
REM Optional: first case folder name to process (skip names that sort before this; see header REM). Example: set "START_FROM=CASE1"
set "START_FROM="
set "OUT_DIR=!CASES_ROOT!\_output_v4"
REM Parent folder for -save: each case writes outputs in "!ML_EXPORT_DIR!\<zip-stem>\"
set "ML_EXPORT_DIR=!OUT_DIR!\ml-export"
REM If true: skip objs-set when output folder already exists in ML_EXPORT_DIR.
set "NO_OVERRIDE=false"
set "PATIENT_FIRST=Star"
set "PATIENT_LAST=Smile"
REM Optional; leave empty to omit doctor from -new.
set "DOCTOR_FIRST="
set "DOCTOR_LAST="

pushd "%~dp0..\..\build\Release_x64" 2>nul
if errorlevel 1 (
  echo [FAIL] cannot cd to "%~dp0..\..\build\Release_x64"
  set "RUNALL_RETURN=1"
  exit /b 1
)
if not exist "SmileInspectorConsole.exe" (
  echo [FAIL] SmileInspectorConsole.exe not found in "!CD!".
  set "RUNALL_RETURN=1"
  popd
  exit /b 1
)

REM Build DOCTOR_ARGS once: delayed expansion lets us embed quoted values safely into the arg string.
set "DOCTOR_ARGS="
if not "!DOCTOR_FIRST!"=="" if not "!DOCTOR_LAST!"=="" set DOCTOR_ARGS=--doctor-first "!DOCTOR_FIRST!" --doctor-last "!DOCTOR_LAST!"

(
  echo Batch cases log
  echo CASES_ROOT=!CASES_ROOT!
  echo OUT_DIR=!OUT_DIR!
  echo ML_EXPORT_DIR=!ML_EXPORT_DIR!
  echo NO_OVERRIDE=!NO_OVERRIDE!
  if not "!START_FROM!"=="" echo START_FROM=!START_FROM!
  echo.
) > "!LOG!"
echo Batch cases log
echo CASES_ROOT=!CASES_ROOT!
echo OUT_DIR=!OUT_DIR!
echo ML_EXPORT_DIR=!ML_EXPORT_DIR!
echo NO_OVERRIDE=!NO_OVERRIDE!
if not "!START_FROM!"=="" echo START_FROM lex-skip: !START_FROM!
echo.

REM Progress [!SET_N!/!TOTAL!]: count *objs* subfolders (same rules as ProcessCase): skip "output"; skip CASE LSS START_FROM.
set "TOTAL=0"
for /d %%D in ("!CASES_ROOT!\*") do (
  set "CASE_NAME_CNT=%%~nxD"
  if /i not "!CASE_NAME_CNT!"=="output" (
    set "DO_CASE_CNT=1"
    if not "!START_FROM!"=="" if "!CASE_NAME_CNT!" LSS "!START_FROM!" set "DO_CASE_CNT=0"
    if "!DO_CASE_CNT!"=="1" (
      for /f "delims=" %%O in ('dir /b /ad "%%~fD\*objs*" 2^>nul') do (
        set /a TOTAL+=1 >nul
      )
    )
  )
)
set "SET_N=0"

for /d %%D in ("!CASES_ROOT!\*") do (
  set "CASE_DIR=%%~fD"
  set "CASE_NAME=%%~nxD"
  if /i not "!CASE_NAME!"=="output" (
    set "DO_CASE=1"
    if not "!START_FROM!"=="" if "!CASE_NAME!" LSS "!START_FROM!" set "DO_CASE=0"
    if "!DO_CASE!"=="1" (
      call :ProcessCase "!CASE_DIR!" "!CASE_NAME!"
    )
  )
)

echo.
if "!TOTAL!"=="0" (
  echo Done. No *objs* subfolders under non-output cases in "!CASES_ROOT!". Full log: "!LOG!"
) else (
  echo Done. Objs-set pipelines: !SET_N! / !TOTAL!  Full log: "!LOG!"
)
popd
goto :eof

REM ---------------------------------------------------------------------------
:ProcessCase
set "DIR=%~1"
set "NAME=%~2"
set "HAS_OBJS="

echo.
echo ========== Case: !NAME! ==========

for /f "delims=" %%O in ('dir /b /ad "!DIR!\*objs*" 2^>nul') do (
  set "HAS_OBJS=1"
  call :ProcessOneObjsSet "!DIR!" "!NAME!" "%%O"
)

if "!HAS_OBJS!"=="" (
  echo [!NAME!] no subfolder matching "*objs*" under "!DIR!"
  >> "!LOG!" echo [!NAME!] FAIL: no *objs* subfolder
  set "RUNALL_RETURN=1"
)
goto :eof

REM ---------------------------------------------------------------------------
REM %1 = case dir, %2 = case name, %3 = objs subfolder basename (e.g. Name_objs_1)
:ProcessOneObjsSet
set "DIR=%~1"
set "NAME=%~2"
set "OBJS_REL=%~3"
set "OBJS_DIR=%~1\%~3"

set /a SET_N+=1 >nul
echo.
echo ========== [!SET_N!/!TOTAL!] !NAME!  "!OBJS_REL!" ==========

echo !OBJS_REL! | findstr /i /c:"_objs_" >nul 2>&1
if errorlevel 1 (
  echo [!NAME!] [!OBJS_REL!] SKIP: name must contain "_objs_"^<n^> to pair with landmarks/revisions JSON
  >> "!LOG!" echo [!NAME!] SKIP !OBJS_REL!: no _objs_ in folder name
  goto :eof
)

set "SUFFIX=!OBJS_REL:*_objs_=!"
if "!SUFFIX!"=="!OBJS_REL!" (
  echo [!NAME!] [!OBJS_REL!] SKIP: cannot derive ^<n^> after "_objs_"
  >> "!LOG!" echo [!NAME!] SKIP !OBJS_REL!: bad _objs_ pattern
  goto :eof
)
if "!SUFFIX!"=="" (
  echo [!NAME!] [!OBJS_REL!] SKIP: empty ^<n^> after "_objs_"
  >> "!LOG!" echo [!NAME!] SKIP !OBJS_REL!: empty suffix
  goto :eof
)

set "SUBNAME=!NAME!_!SUFFIX!"
set "CASE_ZIP=!OUT_DIR!\!SUBNAME!.zip"
set "ML_EXPORT_CASE_DIR=!ML_EXPORT_DIR!\!SUBNAME!"
set "UPPER_SCAN=!OBJS_DIR!\upperjaw_merged.obj"
set "LOWER_SCAN=!OBJS_DIR!\lowerjaw_merged.obj"
set "UPPER_GINGIVA=!OBJS_DIR!\upperjaw_cut.obj"
set "LOWER_GINGIVA=!OBJS_DIR!\lowerjaw_cut.obj"
set "LANDMARKS_JSON=!DIR!\landmarks_!NAME!_!SUFFIX!.json"
set "REVISIONS_JSON=!DIR!\revisions_!NAME!_!SUFFIX!.json"

echo ---------- set ^<n^>=!SUFFIX!  folder "!OBJS_REL!" ^(new / open / -save^) ----------

if /i "!NO_OVERRIDE!"=="true" (
  if exist "!ML_EXPORT_CASE_DIR!" (
    echo [!SUBNAME!] SKIP: NO_OVERRIDE=true and output already exists "!ML_EXPORT_CASE_DIR!"
    >> "!LOG!" echo [!SUBNAME!] SKIP: NO_OVERRIDE=true output exists !ML_EXPORT_CASE_DIR!
    goto :eof
  )
)

if not exist "!LANDMARKS_JSON!" (
  echo [!SUBNAME!] NOT OK: missing landmarks "!LANDMARKS_JSON!"
  >> "!LOG!" echo [!SUBNAME!] FAIL: missing landmarks_!NAME!_!SUFFIX!.json
  set "RUNALL_RETURN=1"
  goto :eof
)
if not exist "!REVISIONS_JSON!" (
  echo [!SUBNAME!] NOT OK: missing revisions "!REVISIONS_JSON!"
  >> "!LOG!" echo [!SUBNAME!] FAIL: missing revisions_!NAME!_!SUFFIX!.json
  set "RUNALL_RETURN=1"
  goto :eof
)

if not exist "!UPPER_SCAN!" (
  echo [!SUBNAME!] -new NOT OK: missing "!UPPER_SCAN!"
  >> "!LOG!" echo [!SUBNAME!] -new FAIL: missing upperjaw_merged.obj in "!OBJS_DIR!"
  set "RUNALL_RETURN=1"
  goto :eof
)
if not exist "!LOWER_SCAN!" (
  echo [!SUBNAME!] -new NOT OK: missing "!LOWER_SCAN!"
  >> "!LOG!" echo [!SUBNAME!] -new FAIL: missing lowerjaw_merged.obj in "!OBJS_DIR!"
  set "RUNALL_RETURN=1"
  goto :eof
)
if not exist "!UPPER_GINGIVA!" (
  echo [!SUBNAME!] -new NOT OK: missing "!UPPER_GINGIVA!"
  >> "!LOG!" echo [!SUBNAME!] -new FAIL: missing upperjaw_cut.obj in "!OBJS_DIR!"
  set "RUNALL_RETURN=1"
  goto :eof
)
if not exist "!LOWER_GINGIVA!" (
  echo [!SUBNAME!] -new NOT OK: missing "!LOWER_GINGIVA!"
  >> "!LOG!" echo [!SUBNAME!] -new FAIL: missing lowerjaw_cut.obj in "!OBJS_DIR!"
  set "RUNALL_RETURN=1"
  goto :eof
)

echo Case: !SUBNAME!
echo Mode: new
SmileInspectorConsole.exe -new --no-sign-in --out-dir "!OUT_DIR!" --case-name "!SUBNAME!" --patient-first "!PATIENT_FIRST!" --patient-last "!PATIENT_LAST!" !DOCTOR_ARGS! --upper-scan "!UPPER_SCAN!" --lower-scan "!LOWER_SCAN!"
set "RC=!errorlevel!"
echo [!SUBNAME!] -new exit !RC!
>> "!LOG!" echo [!SUBNAME!] -new exit !RC!
if !RC! NEQ 0 (
  echo [!SUBNAME!] -new NOT OK ^(exit !RC!^)
  >> "!LOG!" echo [!SUBNAME!] -new FAIL exit=!RC!
  set "RUNALL_RETURN=1"
  goto :eof
)
echo [!SUBNAME!] -new OK
>> "!LOG!" echo [!SUBNAME!] -new OK

echo [!SUBNAME!] pre-open case zip: "!CASE_ZIP!"
>> "!LOG!" echo [!SUBNAME!] pre-open case zip: "!CASE_ZIP!"
if exist "!CASE_ZIP!" (
  echo [!SUBNAME!] pre-open case zip exists
  >> "!LOG!" echo [!SUBNAME!] pre-open case zip exists
) else (
  echo [!SUBNAME!] pre-open case zip missing
  >> "!LOG!" echo [!SUBNAME!] pre-open case zip missing
  echo [!SUBNAME!] -open NOT OK: case zip missing "!CASE_ZIP!"
  >> "!LOG!" echo [!SUBNAME!] -open FAIL: missing "!CASE_ZIP!"
  set "RUNALL_RETURN=1"
  goto :eof
)

echo Case: !SUBNAME!
echo Mode: open
SmileInspectorConsole.exe -open --no-sign-in --case "!CASE_ZIP!" --upper-gingiva "!UPPER_GINGIVA!" --lower-gingiva "!LOWER_GINGIVA!" --teeth "!OBJS_DIR!" --landmarks "!LANDMARKS_JSON!" --revisions "!REVISIONS_JSON!"
set "RC=!errorlevel!"
echo [!SUBNAME!] -open exit !RC!
>> "!LOG!" echo [!SUBNAME!] -open exit !RC!
if !RC! NEQ 0 (
  echo [!SUBNAME!] -open NOT OK ^(exit !RC!^)
  >> "!LOG!" echo [!SUBNAME!] -open FAIL exit=!RC!
  set "RUNALL_RETURN=1"
  goto :eof
)
echo [!SUBNAME!] -open OK
>> "!LOG!" echo [!SUBNAME!] -open OK

echo Case: !SUBNAME!
echo Mode: export
SmileInspectorConsole.exe -save --no-sign-in --case "!CASE_ZIP!" --export-folder "!ML_EXPORT_DIR!"
set "RC=!errorlevel!"
echo [!SUBNAME!] -save exit !RC!
>> "!LOG!" echo [!SUBNAME!] -save exit !RC!
if !RC! NEQ 0 (
  echo [!SUBNAME!] -save NOT OK ^(exit !RC!^)
  >> "!LOG!" echo [!SUBNAME!] -save FAIL exit=!RC!
  set "RUNALL_RETURN=1"
  goto :eof
)
echo [!SUBNAME!] -save OK  outputs "!ML_EXPORT_DIR!\!SUBNAME!"
>> "!LOG!" echo [!SUBNAME!] -save OK ML_EXPORT=!ML_EXPORT_DIR!\!SUBNAME!
goto :eof
