@echo off
REM Run after VS build; output: build\Release_x64 (or change folder to Debug_x64).
cd /d "%~dp0..\..\build\Release_x64"

REM ---------------------------------------------------------------------------
REM Mode -new
REM ---------------------------------------------------------------------------

SmileInspectorConsole.exe -new --out-dir "C:\Mac\Home\Desktop\ProblemCases\ss\FANUJ" --case-name "FANUJ_1" --patient-first "Star" --patient-last "Smile" --upper-scan "C:\Mac\Home\Desktop\ProblemCases\ss\FANUJ\FANUJ_objs_1\upperjaw_merged.obj" --lower-scan "C:\Mac\Home\Desktop\ProblemCases\ss\FANUJ\FANUJ_objs_1\lowerjaw_merged.obj"

pause
