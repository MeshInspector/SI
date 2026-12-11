echo off
setlocal ENABLEDELAYEDEXPANSION

:: Define parameters

:: path to EMSDK
set sdkpath=
:: all or no
set rebuildDefault="no"
set rebuild=
:: no_link_optimization or link_optimization(default) 
set optimizationDefault="link_optimization"
set optimization=
:: SmileInspector/SmileInspector64/SmileViewer/SmileViewer64/SmileViewerSingle/SmilePatientViewer/SmilePatientViewerSingle/SmileAll/SmileAll64
set projectDefault=SmileInspector
set project=

:: parse script arguments
for %%A in (%*) do (
    set "aux=%%~A"
    if "!aux:~0,1!"=="-" (
        set nome=!aux:~1,250!
    ) else (
        set "!nome!=!aux!"
        set nome=
    )
)

if [%rebuild%]==[] (
   set rebuild=%rebuildDefault%
)
if [%optimization%]==[] (
   set optimization=%optimizationDefault%
)
if [%project%]==[] (
   set project=%projectDefault%
)

echo Parameters:
echo sdkpath: "%sdkpath%"
echo rebuild: %rebuild%
echo optimization: %optimization%
echo project: %project%

:: validate arguments
if "%sdkpath%"=="" (
  call :reportNoPathError
  call :showHelp
  goto :end
)


:: init EMSDK environment and display version
echo EMSDK info:
pushd %sdkpath%
call emsdk_env.bat
echo EMSDK installed environment:
emsdk list | findstr INSTALLED
echo %EMSDK%
popd

if %EMSDK%=="" (
  echo EMSDK was not initializated. Probably, given path doesn't point to Emscripten SDK, please, check it.
  call :showHelp
  goto :end
)


:: below is a definition section, so jump to main procudure 
goto :main


:: functions definitions

:: reports error about absent EEMSDK path
:reportNoPathError
  echo "Pass path to the EMSDK as argument to this batch file"
exit /B 0

:: shows help message about this batch file usage
:showHelp
  echo.
  echo.
  echo This tool bulid SmileInspector products for WebAssebmbly platform.
  echo.
  echo Usage:
  echo "build.bat -sdkpath <PATH_TO_EMSDK> [-rebuild <rebuld-mode>] [-optimization <optimization-mode>] [-project <project-preset>]"
  echo "    -sdkpath (required) - path to the EMSDK. Minimal supported version 4.0.10."
  echo "    -rebuild <rebuild-mode> - <rebuild-mode> set to "all" deletes previosly built binaries. Eg. makes clean buid."
  echo "                              Mode "no" (default) preserves it allows to decrease build time due to a build stability."
  echo "    -optimization <optimization-mode> - <optimization-mode> set to "link_optimization" performs aggressive optimization mode."
  echo "                                        it necessary for Release but takes a lot of compillation time. "no_link_optimization" disables linkage optimization."   
  echo "    -project <project-preset> - points projects to build. Can be one of the following presets:"
  echo "                                "SmileInspector" (default) - builds SmileInspector with 32 bit memory mode."
  echo "                                "SmileInspector64" - builds SmileInspector with 64 bit memory mode."
  echo "                                "SmileViewer" - builds SmileInspector Viewer with 32 bit memory mode."
  echo "                                "SmileViewer64" - builds SmileInspector Viewer with 64 bit memory mode."
  echo "                                "SmileViewerSingle" - builds SmileInspector Viewer with 32 bit memory mode and without multithread support. Experimental for iOS platforms."
  echo "                                "SmilePatientViewer" - builds SmileInspector Patient Viewer with 32 bit memory mode."
  echo "                                "SmilePatientViewerSingle" - builds SmileInspector Patient Viewer with 32 bit memory modeand without multithread support."
  echo "                                "SmileAll" - builds both SmileInspector and Viewer with 32 bit memory mode."
  echo "                                "SmileAll64" - builds both SmileInspector and Viewer with 64 bit memory mode."
exit /B 0

:: main script section
:main

set MR_EMSCRIPTEN="ON"
set PREVIOUS_CONFIGURATION = "%project%"
set ERRORCODE=0


if "%project%" == "SmileInspector" (
  set BUILD_SMILEINSPECTOR="ON"
  set BUILD_SMILEINSPECTOR_VIEWER="OFF"
  set BUILD_SMILEINSPECTOR_PATIENT_VIEWER="OFF"
  set MR_EMSCRIPTEN_SINGLETHREAD=0
  set MR_EMSCRIPTEN_WASM64=0  
)

if "%project%" == "SmileInspector64" (
  set BUILD_SMILEINSPECTOR="ON"
  set BUILD_SMILEINSPECTOR_VIEWER="OFF"
  set BUILD_SMILEINSPECTOR_PATIENT_VIEWER="OFF"
  set MR_EMSCRIPTEN_SINGLETHREAD=0
  set MR_EMSCRIPTEN_WASM64=1  
)

if "%project%" == "SmileViewer" (
  set BUILD_SMILEINSPECTOR="OFF"
  set BUILD_SMILEINSPECTOR_VIEWER="ON"
  set BUILD_SMILEINSPECTOR_PATIENT_VIEWER="OFF"
  set MR_EMSCRIPTEN_SINGLETHREAD=0
  set MR_EMSCRIPTEN_WASM64=0  
)

if "%project%" == "SmileViewer64" (
  set BUILD_SMILEINSPECTOR="OFF"
  set BUILD_SMILEINSPECTOR_VIEWER="ON"
  set BUILD_SMILEINSPECTOR_PATIENT_VIEWER="OFF"
  set MR_EMSCRIPTEN_SINGLETHREAD=0
  set MR_EMSCRIPTEN_WASM64=1  
)

if "%project%" == "SmileViewerSingle" (
  set BUILD_SMILEINSPECTOR="OFF"
  set BUILD_SMILEINSPECTOR_VIEWER="ON"
  set BUILD_SMILEINSPECTOR_PATIENT_VIEWER="OFF"
  set MR_EMSCRIPTEN_SINGLETHREAD=1
  set MR_EMSCRIPTEN_WASM64=0  
)

if "%project%" == "SmilePatientViewer" (
  set BUILD_SMILEINSPECTOR="OFF"
  set BUILD_SMILEINSPECTOR_VIEWER="OFF"
  set BUILD_SMILEINSPECTOR_PATIENT_VIEWER="ON"
  set MR_EMSCRIPTEN_SINGLETHREAD=0
  set MR_EMSCRIPTEN_WASM64=0  
)

if "%project%" == "SmilePatientViewerSingle" (
  set BUILD_SMILEINSPECTOR="OFF"
  set BUILD_SMILEINSPECTOR_VIEWER="OFF"
  set BUILD_SMILEINSPECTOR_PATIENT_VIEWER="ON"
  set MR_EMSCRIPTEN_SINGLETHREAD=1
  set MR_EMSCRIPTEN_WASM64=0  
)

if "%project%" == "SmileAll" (
  set BUILD_SMILEINSPECTOR="ON"
  set BUILD_SMILEINSPECTOR_VIEWER="ON"
  set BUILD_SMILEINSPECTOR_PATIENT_VIEWER="ON"
  set MR_EMSCRIPTEN_SINGLETHREAD=0
  set MR_EMSCRIPTEN_WASM64=0  
)

if "%project%" == "SmileAll64" (
  set BUILD_SMILEINSPECTOR="ON"
  set BUILD_SMILEINSPECTOR_VIEWER="ON"
  set BUILD_SMILEINSPECTOR_PATIENT_VIEWER="ON"
  set MR_EMSCRIPTEN_SINGLETHREAD=0
  set MR_EMSCRIPTEN_WASM64=1  
)

set MR_THIRDPARTY_DIR="%~dp0../thirdparty/"
set TARGET_LIB_DIR="%~dp0..\build\temp\Web"
set TARGET_BIN_DIR="%~dp0..\build\WebViewer"
set MESHLIB_THIRDPARTY_INSTALLATION_DIR=%TARGET_LIB_DIR%

if "%rebuild%" == "rebuild_all" (
  set BUILD_ONLY_PROJECT=0
) else (
  set BUILD_ONLY_PROJECT=1
)

if "%optimization%"=="no_link_optimization" (
  set LINKOPTIMIZATION="OFF"
) else (
  set LINKOPTIMIZATION="ON"
)

if exist %TARGET_BIN_DIR% (
  pushd %TARGET_BIN_DIR%
  if exist configuration.txt ( 
    set /p PREVIOUS_CONFIGURATION=<configuration.txt
  ) else (
    set PREVIOUS_CONFIGURATION = empty
  ) 
  popd
)

echo PREVIOUS_CONFIGURATION="%PREVIOUS_CONFIGURATION%"
if "%PREVIOUS_CONFIGURATION%" == "%project%" (
  echo Found previously build artifacts with same configuration. Continue.
) else (
  echo Found previously build artifacts with different configuration. Erase it to perform clean bulid.
  rmdir /s /q %TARGET_LIB_DIR%
)


if not exist %TARGET_LIB_DIR% (
  set BUILD_ONLY_PROJECT=0
  set LINKOPTIMIZATION="ON"
  echo "Not exist lib folder. Make it..."
  mkdir %TARGET_LIB_DIR%
)

if %BUILD_ONLY_PROJECT% == 0 (

if %MR_EMSCRIPTEN_WASM64% == 1 (
    set "BOOST_LOCALE_DIR=%~dp0thirdparty\boost_locale64"
) else (
    set "BOOST_LOCALE_DIR=%~dp0thirdparty\boost_locale32"
)
 call thirdparty/boost_locale.bat "!BOOST_LOCALE_DIR!" "%TARGET_LIB_DIR%"
 call thirdparty/libjpeg-turbo.bat %MR_THIRDPARTY_DIR%/MeshLib/thirdparty/libjpeg-turbo %TARGET_LIB_DIR% %MR_EMSCRIPTEN_WASM64% %MR_EMSCRIPTEN_SINGLETHREAD%
 call thirdparty/mbedtls.bat %MR_THIRDPARTY_DIR%/MeshLib/thirdparty/mbedtls %TARGET_LIB_DIR% %MR_EMSCRIPTEN_WASM64% %MR_EMSCRIPTEN_SINGLETHREAD%
 call thirdparty/eigen.bat %MR_THIRDPARTY_DIR%/MeshLib/thirdparty/eigen %TARGET_LIB_DIR% %MR_EMSCRIPTEN_WASM64% %MR_EMSCRIPTEN_SINGLETHREAD%
 
 echo "Running cmake for building thirdparty library"
 pushd %TARGET_LIB_DIR%
 echo "Configuring Meshlib thirdparties...."

 set WASM64_FLAGS=-s MEMORY64=1
 set CMAKE_OPTIONS=-DEXPECTED_BUILD_TESTS=OFF -DCMAKE_CXX_STANDARD=20 -DCMAKE_CXX_STANDARD_REQUIRED=ON -DBUILD_STATIC=ON -DBUILD_SHARED=OFF -D CMAKE_INSTALL_PREFIX=%TARGET_LIB_DIR%
 set CMAKE_MEM_FLAGS=

 if %MR_EMSCRIPTEN_WASM64% == 1 (
  set CMAKE_MEM_FLAGS= -DCXXFLAGS="!WASM64_FLAGS!" -DCFLAGS="!WASM64_FLAGS!" -DLDFLAGS="!WASM64_FLAGS!"
  set "CFLAGS=!CFLAGS! !WASM64_FLAGS!"
 )

 echo:!CMAKE_OPTIONS!
 echo:!CMAKE_MEM_FLAGS! 
 
 call emcmake cmake -G "Ninja" -DMR_EMSCRIPTEN=1 -DMR_EMSCRIPTEN_SINGLETHREAD=%MR_EMSCRIPTEN_SINGLETHREAD% ^
   !CMAKE_OPTIONS! -DMR_EMSCRIPTEN_WASM64=%MR_EMSCRIPTEN_WASM64% ^
   -DBUILD_SMILEINSPECTOR_VIEWER=%BUILD_SMILEINSPECTOR_VIEWER% -DBUILD_SMILEINSPECTOR_PATIENT_VIEWER=%BUILD_SMILEINSPECTOR_PATIENT_VIEWER% !CMAKE_MEM_FLAGS! -D CMAKE_C_FLAGS="!CFLAGS!" %MR_THIRDPARTY_DIR%

 if %ERRORLEVEL% NEQ 0 (
  echo "Configuring went wrong"
  set ERRORCODE=%ERRORLEVEL%
  goto :end
 )

 echo "Building Meshlib thirdparties..."
 call cmake --build . --config Release
  if %ERRORLEVEL% NEQ 0 (
  echo "Building went wrong"
  set ERRORCODE=%ERRORLEVEL%
  goto :end
 )
 call cmake --install . 

 popd
 call thirdparty/libE57Format.bat %MR_THIRDPARTY_DIR%/MeshLib/thirdparty/libE57Format %TARGET_LIB_DIR% %MR_EMSCRIPTEN_WASM64% %MR_EMSCRIPTEN_SINGLETHREAD%
 call thirdparty/openvdb.bat %MR_THIRDPARTY_DIR%/MeshLib/thirdparty/openvdb/v10/openvdb %TARGET_LIB_DIR% %MR_EMSCRIPTEN_WASM64% %MR_EMSCRIPTEN_SINGLETHREAD%

)
::  goto :end
echo Building Smile Inspector(s)
echo Current working dir: %cd%

mkdir %TARGET_BIN_DIR%
pushd %TARGET_BIN_DIR%
echo %project%>configuration.txt

set CMAKE_THREADING_OPTIONS=
if %MR_EMSCRIPTEN_SINGLETHREAD% NEQ 1 (
 set CMAKE_THREADING_OPTIONS= -DCMAKE_THREAD_LIBS_INIT=-lpthread -DCMAKE_HAVE_THREADS_LIBRARY=1 -DCMAKE_USE_WIN32_THREADS_INIT=0 -DCMAKE_USE_PTHREADS_INIT=1 -DTHREADS_PREFER_PTHREAD_FLAG=ON 
)

set modules_path=
for %%a in (%TARGET_LIB_DIR%) do SET modules_path=%%~fa
set "modules_path=%modules_path:\=/%"
echo "#####################################################"
echo %modules_path%
echo %CMAKE_THREADING_OPTIONS%
echo "#####################################################"


call emcmake cmake -G "Ninja" %~dp0/.. -DMR_EMSCRIPTEN=1 -DMR_EMSCRIPTEN_SINGLETHREAD=%MR_EMSCRIPTEN_SINGLETHREAD% ^
 -DCMAKE_BUILD_TYPE=Release -DCMAKE_VERBOSE_MAKEFILE:BOOL=ON ^
 -DBUILD_ONLY_PROJECT=%BUILD_ONLY_PROJECT% -DLINKOPTIMIZATION=%LINKOPTIMIZATION% -DMESHLIB_BUILT_LIBRARIES=%TARGET_LIB_DIR% ^
 -DMR_EMSCRIPTEN_WASM64=%MR_EMSCRIPTEN_WASM64% -DBUILD_SMILEINSPECTOR=%BUILD_SMILEINSPECTOR% -DBUILD_SMILEINSPECTOR_VIEWER=%BUILD_SMILEINSPECTOR_VIEWER% -DBUILD_SMILEINSPECTOR_PATIENT_VIEWER=%BUILD_SMILEINSPECTOR_PATIENT_VIEWER% ^
 -DCMAKE_LIBRARY_PATH="%TARGET_LIB_DIR%;%TARGET_LIB_DIR%/lib" ^
 -DCMAKE_MODULE_PATH=%modules_path% ^
 -DCMAKE_INCLUDE_PATH="%TARGET_LIB_DIR%/lib/include;%TARGET_LIB_DIR%/include" ^
 -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=BOTH ^
 -DCMAKE_FIND_ROOT_PATH="%TARGET_LIB_DIR%/lib/cmake;%TARGET_LIB_DIR%/lib/gdcm-3.0" ^
 %CMAKE_THREADING_OPTIONS%

:: DCMAKE_FIND_DEBUG_MODE=ON 

if %ERRORLEVEL% NEQ 0 (
  set ERRORCODE=%ERRORLEVEL%
  goto :end
)
call cmake --build . --config Release -v 
 if %ERRORLEVEL% NEQ 0 (
  set ERRORCODE=%ERRORLEVEL%
  goto :end
)




popd

echo Build is done.

goto :end


:end
endlocal
echo Bye
exit /b %ERRORCODE%

