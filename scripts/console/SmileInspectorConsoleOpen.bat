@echo off
REM Run after VS build; output: build\Release_x64 (or change folder to Debug_x64).
cd /d "%~dp0..\..\build\Release_x64"

REM ---------------------------------------------------------------------------
REM Mode -open
REM ---------------------------------------------------------------------------
REM Full open pipeline (gingiva + teeth + landmarks + revisions -> save):


SmileInspectorConsole.exe -open --case "E:\work\SmileInspector\StarSmile_cases1\_output_v2\to-fix\1RYHL_1.zip" --upper-gingiva "E:\work\SmileInspector\StarSmile_cases1\1RYHL\1RYHL_objs_1\upperjaw_cut.obj" --lower-gingiva "E:\work\SmileInspector\StarSmile_cases1\1RYHL\1RYHL_objs_1\lowerjaw_cut.obj" --teeth "E:\work\SmileInspector\StarSmile_cases1\1RYHL\1RYHL_objs_1" --landmarks "E:\work\SmileInspector\StarSmile_cases1\1RYHL\landmarks_1RYHL_1.json" --revisions "E:\work\SmileInspector\StarSmile_cases1\1RYHL\revisions_1RYHL_1.json"

REM Main-revision recompute only (open -> updateMainRevision -> save):
REM SmileInspectorConsole.exe -open --case "C:\Mac\Home\Desktop\ProblemCases\ss\FANUJ\FANUJ_1.zip" --update-main-only

pause
