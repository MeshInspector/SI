@echo off
setlocal ENABLEDELAYEDEXPANSION

set "SOURCE_DIR=%~1"
set "BUILD_DIR=%~2\lib"

if "%SOURCE_DIR%"=="" (
    echo [ERROR] boost_locale.bat: SOURCE_DIR not provided
    exit /b 1
)
if "%~2"=="" (
    echo [ERROR] boost_locale.bat: TARGET_LIB_DIR not provided
    exit /b 1
)
if not exist "%SOURCE_DIR%" (
    echo [ERROR] boost_locale.bat: SOURCE_DIR does not exist: %SOURCE_DIR%
    exit /b 1
)

set "SRC_LIB=%SOURCE_DIR%\libboost_locale.a"
set "SRC_INCLUDE=%SOURCE_DIR%\include"

if not exist "%SRC_INCLUDE%" if exist "%SOURCE_DIR%\boost\locale" set "SRC_INCLUDE=%SOURCE_DIR%"

set "DST_INCLUDE=%~2\include"

echo.
echo === Copying prebuilt Boost.Locale ===
echo   SOURCE_DIR  = %SOURCE_DIR%
echo   BUILD_DIR   = %BUILD_DIR%
echo   DST_INCLUDE = %DST_INCLUDE%
echo   SRC_LIB     = %SRC_LIB%
echo   SRC_INCLUDE = %SRC_INCLUDE%
echo.

if not exist "%SRC_LIB%" (
    echo [ERROR] libboost_locale.a not found at: %SRC_LIB%
    exit /b 1
)

if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"
if not exist "%DST_INCLUDE%\boost" mkdir "%DST_INCLUDE%\boost"

echo Copying library: %SRC_LIB% -^> %BUILD_DIR%\
copy /Y "%SRC_LIB%" "%BUILD_DIR%\libboost_locale.a" >nul
if errorlevel 1 (
    echo [ERROR] Failed to copy library
    exit /b 1
)

if exist "%SRC_INCLUDE%\boost\locale" (
    echo Copying headers: %SRC_INCLUDE%\boost\locale -^> %DST_INCLUDE%\boost\locale
    xcopy /E /I /Y /Q "%SRC_INCLUDE%\boost\locale" "%DST_INCLUDE%\boost\locale" >nul
    if errorlevel 1 (
        echo [ERROR] Failed to copy headers folder
        exit /b 1
    )
    if exist "%SRC_INCLUDE%\boost\locale.hpp" (
        copy /Y "%SRC_INCLUDE%\boost\locale.hpp" "%DST_INCLUDE%\boost\" >nul
    )
) else (
    echo [WARN] Headers not found at %SRC_INCLUDE%\boost\locale
    echo        Skipping. Emscripten USE_BOOST_HEADERS may provide them at link time.
)

echo === Boost.Locale copy done ===
echo.

endlocal
exit /b 0