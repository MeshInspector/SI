@echo off
setlocal
REM Batch facial / anti-facial screenshots for each .zip in CASES_DIR (SmileInspectorApp --screenshots).
REM PNGs are written to "%CASES_DIR%\screenshots\" — no separate output path in the app.
REM Set CASES_DIR to your folder.

REM set "CASES_DIR=E:\work\SmileInspector\StarSmile_cases2\SS\_output_v2"
REM set "CASES_DIR=C:\Mac\Home\Desktop\cases"
set "CASES_DIR=c:\Cases\AI_FinalPos\0"

if not exist "%CASES_DIR%" (
  echo Not a directory: "%CASES_DIR%"
  exit /b 1
)

cd /d "%~dp0..\..\build\Release_x64"
if not exist "SmileInspectorApp.exe" (
  echo SmileInspectorApp.exe not found: "%CD%"
  exit /b 1
)

REM SmileInspectorApp.exe --screenshots "<папка с .zip кейсами>" [--full-batch] [--final-pos-model "<имя модели>"]
SmileInspectorApp.exe --screenshots "%CASES_DIR%" --final-pos-model "PNPP v15.1" -config.technical.Plugins.Save.PreviewScreenshots.AllSetups false
exit /b %ERRORLEVEL%
