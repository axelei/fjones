@echo off
rem Builds release packages into dist\. Usage: scripts\package.cmd [dos-486dx^|dos-pentium^|dos-386^|windows^|linux^|web^|psp^|vita^|3ds^|switch^|wii^|gamecube^|dreamcast^|ps2^|ps3^|ps4^|android^|all]...
rem See scripts\package.cmake for details.
setlocal

rem Use the MSYS2 UCRT64 toolchain if CMake isn't already on the PATH.
where cmake >nul 2>nul
if errorlevel 1 if exist "C:\msys64\ucrt64\bin\cmake.exe" set "PATH=C:\msys64\ucrt64\bin;%PATH%"

cmake -P "%~dp0package.cmake" %*
