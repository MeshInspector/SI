set "SOURCE_DIR=%1"
set "BUILD_DIR=%2/libE57Format_build"
set "MEMMODE64=%3"
set "SINGLETHREADMODE=%4"

if %SINGLETHREADMODE% NEQ 1 (
 set CFLAGS= -pthread
)

:: -DCMAKE_FIND_DEBUG_MODE=ON
set lib_root_path=%~2/lib/cmake
for %%a in ("%lib_root_path%") do SET lib_root_path_norm=%%~fa
echo "#####################################################"
echo %lib_root_path%
echo %lib_root_path_norm%
echo "#####################################################"

set WASM64_FLAGS= -s MEMORY64=1
set CMAKE_OPTIONS= -D E57_BUILD_TEST=OFF -D E57_XML_PARSER=TinyXML2 -DCMAKE_CXX_STANDARD=20 -DCMAKE_CXX_STANDARD_REQUIRED=ON -D CMAKE_FIND_ROOT_PATH="%2;%lib_root_path_norm%" -D CMAKE_INSTALL_PREFIX=%~2 

if %MEMMODE64% == 1 (
   set "CFLAGS= %CFLAGS% %WASM64_FLAGS%" 
)

echo %CFLAGS%
call emcmake cmake -G "Ninja" -S "%SOURCE_DIR%" -B "%BUILD_DIR%" %CMAKE_OPTIONS% -D CMAKE_C_FLAGS="%CFLAGS%"  
call cmake --build "%BUILD_DIR%"
call cmake --install "%BUILD_DIR%"


