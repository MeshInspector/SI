@echo off
REM Wrapper around MeshLib's install.bat, adding our requirements\windows.txt via --extra-requirements.
call "%~dp0MeshLib\thirdparty\install.bat" --extra-requirements "%~dp0..\requirements\windows.txt" %*
