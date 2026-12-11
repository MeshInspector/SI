@echo off
setlocal

REM --- Set Debug build type and delegate to the Release wrapper ---
set "CMAKE_BUILD_TYPE=Debug"

call "%~dp0build_source_patient_wasm32_via_msys2.bat" %*
set "EXITCODE=%errorlevel%"

endlocal ^& exit /b %EXITCODE%