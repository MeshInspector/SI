@echo off
setlocal
REM Export Final Position ML data for each .zip case in CASES_DIR (SmileInspectorConsole -save --cases-root).
REM Output goes to "%CASES_DIR%\ml-export\<case>\", as the application's --export-for-ml wrote it before.
REM Normalises each case into the ML-model basis (preXf from the axes of the config) and uses the case's stored main
REM revision. Set CASES_DIR to your folder. For staging-only export, use the commented variant below.

set "CASES_DIR=C:\path\to\case_zips"

if not exist "%CASES_DIR%" (
  echo Not a directory: "%CASES_DIR%"
  exit /b 1
)

cd /d "%~dp0..\..\build\Release_x64"
if not exist "SmileInspectorConsole.exe" (
  echo SmileInspectorConsole.exe not found: "%CD%"
  exit /b 1
)

SmileInspectorConsole.exe -save --no-sign-in --cases-root "%CASES_DIR%" --export-folder "%CASES_DIR%\ml-export" --ml-basis --log-level info
REM SmileInspectorConsole.exe -save --no-sign-in --cases-root "%CASES_DIR%" --export-folder "%CASES_DIR%\ml-export" --ml-basis --staging-only
exit /b %ERRORLEVEL%
