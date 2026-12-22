@echo off
setlocal
REM Collect AlveolarDiscrepancy diagnosis (crowding/spacing + numbers) for each .zip in CASES_DIR
REM (SmileInspectorConsole -alveolar-stats). Measured at each case's INITIAL stage.
REM Results are written to a single "%CASES_DIR%\alveolar-stats.json".
REM Add --all-jaw-pairs to measure every jaw pair instead of just the main one.
REM Set CASES_DIR to your folder.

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

SmileInspectorConsole.exe -alveolar-stats --no-sign-in --cases-root "%CASES_DIR%" --log-level info
exit /b %ERRORLEVEL%
