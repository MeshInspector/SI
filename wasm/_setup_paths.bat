@echo off
REM ====================================================================
REM Common path setup for all build_*_via_msys2.bat scripts.
REM Must be called via:  call _setup_paths.bat
REM
REM Expects cmake.exe and ninja.exe to be already in Windows PATH.
REM
REM On success, sets the following variables in the caller's scope:
REM   EMSDK_DIR    - path to emsdk
REM   MSYS2_DIR    - path to MSYS2 root
REM   CMAKE_PATH   - full path to cmake.exe
REM   NINJA_PATH   - full path to ninja.exe
REM   BASH_PATH    - full path to bash.exe
REM   EMSDK        - set by emsdk_env.bat
REM   EMSDK_NODE   - set by emsdk_env.bat
REM   EMSDK_PYTHON - set by emsdk_env.bat
REM
REM Returns errorlevel 1 if any required tool is missing.
REM ====================================================================

REM --- Edit these if your installation differs ---
if "%EMSDK_DIR%"=="" set "EMSDK_DIR=C:\emsdk"
if "%MSYS2_DIR%"=="" set "MSYS2_DIR=C:\msys64_meshlib_mrbind"

REM --- Validate emsdk + MSYS2 ---
if not exist "%EMSDK_DIR%\emsdk_env.bat" (
    echo [ERROR] emsdk_env.bat not found at: %EMSDK_DIR%
    echo         Edit _setup_paths.bat or set EMSDK_DIR before calling.
    exit /b 1
)

set "BASH_PATH=%MSYS2_DIR%\usr\bin\bash.exe"
if not exist "%BASH_PATH%" (
    echo [ERROR] MSYS2 bash not found at: %BASH_PATH%
    echo         Edit _setup_paths.bat or set MSYS2_DIR before calling.
    exit /b 1
)
REM --- Add MSYS2 utilities to Windows PATH so bash inherits them ---
set "PATH=%MSYS2_DIR%\usr\bin;%PATH%"

REM --- Validate cmake and ninja are in Windows PATH ---
where /q cmake.exe
if errorlevel 1 (
    echo [ERROR] cmake.exe not found in PATH
    echo         Install CMake and ensure it is in the system PATH.
    exit /b 1
)
where /q ninja.exe
if errorlevel 1 (
    echo [ERROR] ninja.exe not found in PATH
    echo         Install Ninja and ensure it is in the system PATH.
    exit /b 1
)

REM --- Capture full paths to cmake and ninja ---
set "CMAKE_PATH="
set "NINJA_PATH="
for /f "delims=" %%i in ('where cmake.exe') do (
    if not defined CMAKE_PATH set "CMAKE_PATH=%%i"
)
for /f "delims=" %%i in ('where ninja.exe') do (
    if not defined NINJA_PATH set "NINJA_PATH=%%i"
)

REM --- Save EMSDK_DIR before activation, in case emsdk_env.bat overwrites it ---
set "_SAVED_EMSDK_DIR=%EMSDK_DIR%"

REM --- Activate emsdk (sets EMSDK, EMSDK_NODE, EMSDK_PYTHON, prepends PATH) ---
set "EMSDK_QUIET=1"
call "%EMSDK_DIR%\emsdk_env.bat"
if errorlevel 1 (
    echo [ERROR] emsdk_env.bat failed
    exit /b 1
)

REM --- Restore EMSDK_DIR if emsdk_env.bat clobbered it ---
if "%EMSDK_DIR%"=="" set "EMSDK_DIR=%_SAVED_EMSDK_DIR%"

REM --- Sanity check: emsdk really activated ---
if "%EMSDK%"=="" (
    echo [ERROR] EMSDK was not set by emsdk_env.bat
    exit /b 1
)

REM --- Print full configuration ---
echo ============================================================
echo  Build environment
echo ============================================================
echo   MSYS2_DIR     : %MSYS2_DIR%
echo   bash.exe      : %BASH_PATH%
echo   EMSDK_DIR     : %EMSDK_DIR%
echo   EMSDK         : %EMSDK%
echo   EMSDK_NODE    : %EMSDK_NODE%
echo   EMSDK_PYTHON  : %EMSDK_PYTHON%
echo   cmake.exe     : %CMAKE_PATH%
echo   ninja.exe     : %NINJA_PATH%
echo ------------------------------------------------------------

echo ============================================================

exit /b 0