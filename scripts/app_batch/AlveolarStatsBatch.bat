@echo off
setlocal
REM Collect AlveolarDiscrepancy diagnosis (crowding/spacing + numbers) for each .zip in CASES_DIR
REM (SmileInspectorApp --alveolar-stats). Measured at each case's INITIAL stage.
REM Results are written to a single "%CASES_DIR%\alveolar-stats.json".
REM Add --all-jaw-pairs to measure every jaw pair instead of just the main one.
REM Set CASES_DIR to your folder.

set "CASES_DIR=E:\work\SmileInspector\StarSmile_cases2\SS\_output_v4"

if not exist "%CASES_DIR%" (
  echo Not a directory: "%CASES_DIR%"
  exit /b 1
)

cd /d "%~dp0..\..\build\Release_x64"
if not exist "SmileInspectorApp.exe" (
  echo SmileInspectorApp.exe not found: "%CD%"
  exit /b 1
)

SmileInspectorApp.exe --alveolar-stats "%CASES_DIR%"
exit /b %ERRORLEVEL%
