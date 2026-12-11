@echo off
setlocal EnableExtensions EnableDelayedExpansion

REM Run after VS build; output: build\Release_x64 (or change folder to Debug_x64).
cd /d "%~dp0..\..\build\Release_x64"

REM -----------------------------------------------------------------------------
REM Hardcoded folder with case archives (*.zip). Edit this path for your machine.
REM -----------------------------------------------------------------------------

REM set "CASES_DIR=C:\Mac\Home\Desktop\ProblemCases\ss"
set "CASES_DIR=E:\work\SmileInspector\StarSmile_cases2\eX Europe\_output_v2"

REM Unique log beside this script: <cases-folder>_<yyyyMMdd_HHmmss>.log (spaces in the folder name -> '_').
for %%I in ("%CASES_DIR%") do set "CASES_NAME=%%~nxI"
set "CASES_NAME=%CASES_NAME: =_%"
if "%CASES_NAME%"=="" set "CASES_NAME=cases"
for /f "usebackq delims=" %%T in (`powershell -NoProfile -Command "Get-Date -Format yyyyMMdd_HHmmss"`) do set "RUN_TS=%%T"
if not defined RUN_TS set "RUN_TS=%RANDOM%%RANDOM%"
set "LOGFILE=%~dp0SmileInspectorConsoleUpdateMainOnlyBatchZips_%CASES_NAME%_%RUN_TS%.log"
set "CASE_LIST_FILE=%TEMP%\SmileInspectorConsoleUpdateMainOnlyBatchZips_%RANDOM%_%RANDOM%.txt"

if not exist "SmileInspectorConsole.exe" (
  echo [FAIL] SmileInspectorConsole.exe not found in "%CD%". Build Release_x64 or edit path.
  exit /b 1
)

if not exist "%CASES_DIR%\*" (
  echo [FAIL] CASES_DIR does not exist: "%CASES_DIR%"
  exit /b 1
)

echo =============================================================== > "%LOGFILE%"
echo SmileInspectorConsole update-main-only batch run >> "%LOGFILE%"
echo Start: %DATE% %TIME% >> "%LOGFILE%"
echo Cases dir: %CASES_DIR% >> "%LOGFILE%"
echo =============================================================== >> "%LOGFILE%"

dir /b /a-d "%CASES_DIR%\*.zip" > "%CASE_LIST_FILE%" 2>nul

set /a TOTAL=0
set /a OK=0
set /a FAIL=0
set /a LIST_TOTAL=0

for /f "usebackq delims=" %%N in ("%CASE_LIST_FILE%") do (
  set /a LIST_TOTAL+=1
)

for /f "usebackq delims=" %%N in ("%CASE_LIST_FILE%") do (
  set "CASE_PATH=%CASES_DIR%\%%N"
  set /a TOTAL+=1
  echo.
  echo [!TOTAL!/!LIST_TOTAL!] update-main-only: "!CASE_PATH!"
  echo [!TOTAL!/!LIST_TOTAL!] update-main-only: "!CASE_PATH!" >> "%LOGFILE%"

  SmileInspectorConsole.exe -open --case "!CASE_PATH!" --update-main-only
  set "RC=!ERRORLEVEL!"

  if "!RC!"=="0" (
    set /a OK+=1
    echo [!TOTAL!/!LIST_TOTAL!] [OK] "%%N"
    echo [!TOTAL!/!LIST_TOTAL!] [OK] "%%N" >> "%LOGFILE%"
  ) else (
    set /a FAIL+=1
    echo [!TOTAL!/!LIST_TOTAL!] [FAIL !RC!] "%%N"
    echo [!TOTAL!/!LIST_TOTAL!] [FAIL !RC!] "%%N" >> "%LOGFILE%"
  )
)

if %TOTAL%==0 (
  echo [WARN] No *.zip files found in "%CASES_DIR%".
  echo [WARN] No *.zip files found in "%CASES_DIR%". >> "%LOGFILE%"
  del /q "%CASE_LIST_FILE%" >nul 2>&1
  exit /b 0
)

echo.
echo Done. Total=%TOTAL% OK=%OK% FAIL=%FAIL%
echo Done. Total=%TOTAL% OK=%OK% FAIL=%FAIL% >> "%LOGFILE%"
echo End: %DATE% %TIME% >> "%LOGFILE%"

if %FAIL% GTR 0 (
  echo Some cases failed. See log: "%LOGFILE%"
  del /q "%CASE_LIST_FILE%" >nul 2>&1
  exit /b 1
)

echo All cases processed successfully. Log: "%LOGFILE%"
del /q "%CASE_LIST_FILE%" >nul 2>&1
exit /b 0

