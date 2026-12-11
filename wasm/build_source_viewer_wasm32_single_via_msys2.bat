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

REM --- Setup environment ---
call "%~dp0_setup_paths.bat"
if errorlevel 1 exit /b 1

REM --- Build configuration ---
set "PROJECT_ROOT=%~dp0.."
set "CMAKE_GENERATOR=Ninja"

REM --- Run build (cd inside bash to project root) ---
"%BASH_PATH%" -c "cd '%PROJECT_ROOT%' && ./scripts/build_wasm_source.sh -wasm32 -singlethread -project SmileInspectorViewer"
set "EXITCODE=%errorlevel%"

if %EXITCODE% neq 0 (
    echo [ERROR] source build failed
) else (
    echo.
    echo Build done.
)
endlocal ^& exit /b %EXITCODE%