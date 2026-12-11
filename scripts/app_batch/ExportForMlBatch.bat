@echo off
setlocal
REM Export Final Position ML data for each .zip case in CASES_DIR (SmileInspectorApp --export-for-ml).
REM Output is written to "%CASES_DIR%\ml-export\<case>\" — no separate output path in the app.
REM Normalises each case into the ML-model basis (per-case preXf) and uses the case's stored main revision.
REM Set CASES_DIR to your folder. For staging-only export, use the commented variant below.

set "CASES_DIR=C:\path\to\case_zips"

if not exist "%CASES_DIR%" (
  echo Not a directory: "%CASES_DIR%"
  exit /b 1
)

cd /d "%~dp0..\..\build\Release_x64"
if not exist "SmileInspectorApp.exe" (
  echo SmileInspectorApp.exe not found: "%CD%"
  exit /b 1
)

SmileInspectorApp.exe --export-for-ml "%CASES_DIR%"
REM SmileInspectorApp.exe --export-for-ml "%CASES_DIR%" --staging-only
exit /b %ERRORLEVEL%
