@echo off
REM Run after VS build; output: build\Release_x64 (or change folder to Debug_x64).
cd /d "%~dp0..\..\build\Release_x64"

REM ---------------------------------------------------------------------------
REM Mode -new
REM ---------------------------------------------------------------------------

SmileInspectorConsole.exe -new --no-sign-in --out-dir "C:\path\to\cases\CASE1" --case-name "CASE1_1" --patient-first "Test" --patient-last "Patient" --upper-scan "C:\path\to\cases\CASE1\CASE1_objs_1\upperjaw_merged.obj" --lower-scan "C:\path\to\cases\CASE1\CASE1_objs_1\lowerjaw_merged.obj"

pause
