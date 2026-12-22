@echo off
REM Run after VS build; output: build\Release_x64 (or change folder to Debug_x64).
cd /d "%~dp0..\..\build\Release_x64"
if not exist "SmileInspectorConsole.exe" (
  echo [FAIL] SmileInspectorConsole.exe not found in "%CD%". Build Release_x64 or edit path.
  pause
  exit /b 1
)

REM ---------------------------------------------------------------------------
REM Mode -reset (reset local case to minimal "new" state and save zip in place)
REM ---------------------------------------------------------------------------

REM --- edit path ---
set "CASE_ZIP=C:\console-cases\output\CASE1.zip"

SmileInspectorConsole.exe -reset --no-sign-in --case "%CASE_ZIP%"

pause
