@echo off
REM Run after VS build; output: build\Release_x64 (or change folder to Debug_x64).
cd /d "%~dp0..\..\build\Release_x64"

REM ---------------------------------------------------------------------------
REM Mode -open
REM ---------------------------------------------------------------------------
REM Full open pipeline (gingiva + teeth + landmarks + revisions -> save):


SmileInspectorConsole.exe -open --no-sign-in --case "C:\path\to\case_zips\CASE1_1.zip" --upper-gingiva "C:\path\to\cases\CASE1\CASE1_objs_1\upperjaw_cut.obj" --lower-gingiva "C:\path\to\cases\CASE1\CASE1_objs_1\lowerjaw_cut.obj" --teeth "C:\path\to\cases\CASE1\CASE1_objs_1" --landmarks "C:\path\to\cases\CASE1\landmarks_CASE1_1.json" --revisions "C:\path\to\cases\CASE1\revisions_CASE1_1.json"

REM Main-revision recompute only (open -> updateMainRevision -> save):
REM SmileInspectorConsole.exe -open --no-sign-in --case "C:\path\to\cases\CASE1\CASE1_1.zip" --update-main-only

pause
