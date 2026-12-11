@echo off
setlocal ENABLEDELAYEDEXPANSION

REM --- Parse arguments: -emsdk <path> ---
set "nome="
for %%A in (%*) do (
    set "aux=%%~A"
    if "!aux:~0,1!"=="-" (
        set "nome=!aux:~1,250!"
    ) else (
        if defined nome (
            if /i "!nome!"=="emsdk" set "EMSDK_DIR=!aux!"
            set "nome="
        )
    )
)

REM --- Setup environment (Emscripten, paths, MSYS2) ---
call "%~dp0_setup_paths.bat"
if errorlevel 1 exit /b 1

REM --- CI simulation: env vars same as in GitHub Actions ---
set "MR_EMSCRIPTEN=ON"
set "EMSCRIPTEN_WASM64=OFF"
set "EMSCRIPTEN_SINGLETHREAD=OFF"
set "MR_USE_CPP_23=OFF"
set "USE_LEGACY_BUILD_PATH=1"

set "PROJECT_ROOT=%~dp0.."
set "CMAKE_GENERATOR=Ninja"

REM --- Run thirdparty + source build (single bash command) ---
"%BASH_PATH%" -c "cd '%PROJECT_ROOT%' && ./scripts/build_thirdparty.sh && ./scripts/build_source.sh norebuild SmileInspectorViewer"
set "EXITCODE=%errorlevel%"

if %EXITCODE% neq 0 (
    echo [ERROR] CI simulation failed
) else (
    echo.
    echo CI simulation done.
    echo Artifacts should be in: %PROJECT_ROOT%\build\WebViewer\bin\
)
endlocal ^& exit /b %EXITCODE%