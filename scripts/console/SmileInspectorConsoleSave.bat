@echo off
REM Run after VS build; output: build\Release_x64 (or change folder to Debug_x64).
cd /d "%~dp0..\..\build\Release_x64"
if not exist "SmileInspectorConsole.exe" (
  echo [FAIL] SmileInspectorConsole.exe not found in "%CD%". Build Release_x64 or edit path.
  pause
  exit /b 1
)

REM ---------------------------------------------------------------------------
REM Mode -save  (ML export: open case only, no save / no gingiva / no teeth load)
REM Writes:  <EXPORT_FOLDER>\<case-stem>\objs\Crown_*.obj, clouds\Crown_*.xyz (U 1-9 as 01-09), bases.json, revisions\Revision_1..N.json
REM           (--export-in-final adds objs\Crown_*_final.obj, clouds\Crown_*_final.xyz when enabled)
REM Optional: --no-meshes --no-clouds --no-bases --no-xfs  --main-revision
REM           --export-in-final   -> _final under objs/clouds (same --no-* apply)
REM ---------------------------------------------------------------------------

REM --- edit paths ---
set "CASE_ZIP=C:\console-cases\output\CASE1.zip"
set "EXPORT_FOLDER=C:\console-cases\ml-export"

SmileInspectorConsole.exe -save --no-sign-in --case "%CASE_ZIP%" --export-folder "%EXPORT_FOLDER%"

REM Full options example (uncomment):
REM SmileInspectorConsole.exe -save --no-sign-in --case "%CASE_ZIP%" --export-folder "%EXPORT_FOLDER%" --export-in-final
REM SmileInspectorConsole.exe -save --no-sign-in --case "%CASE_ZIP%" --export-folder "%EXPORT_FOLDER%" --no-bases --no-xfs
REM SmileInspectorConsole.exe -save --no-sign-in --case "%CASE_ZIP%" --export-folder "%EXPORT_FOLDER%" --config-dir "%~dp0.."

pause
