@echo off
rem Builds the game (configure, compile, pack DATA.PAK) and runs it.
rem
rem   scripts\run.cmd [dos] [debug] [art]
rem
rem   dos    build the DOS version and run it in DOSBox-X (see run-dos.cmd)
rem   debug  use the Debug build instead of Release
rem   art    regenerate the placeholder art first (overwrites data\ PNGs)
setlocal
for %%i in ("%~dp0..") do set "ROOT=%%~fi"
set "TARGET=windows"
set "CONFIG=Release"
set "ART="

:args
if "%~1"=="" goto args_done
if /i "%~1"=="dos" (
    set "TARGET=dos"
) else if /i "%~1"=="debug" (
    set "CONFIG=Debug"
) else if /i "%~1"=="art" (
    set "ART=1"
) else (
    echo Unknown option: %~1
    echo Usage: scripts\run.cmd [dos] [debug] [art]
    exit /b 2
)
shift
goto args
:args_done

rem Use the MSYS2 UCRT64 toolchain if CMake isn't already on the PATH.
where cmake >nul 2>nul
if errorlevel 1 if exist "C:\msys64\ucrt64\bin\cmake.exe" set "PATH=C:\msys64\ucrt64\bin;%PATH%"

pushd "%ROOT%"

if defined ART (
    python tools\gen_placeholder_art.py || goto failed
)
if not exist "build\%TARGET%\CMakeCache.txt" (
    cmake --preset %TARGET% || goto failed
)
if /i "%CONFIG%"=="Debug" (set "PRESET=%TARGET%-debug") else (set "PRESET=%TARGET%-release")
cmake --build --preset %PRESET% || goto failed

if "%TARGET%"=="dos" (
    if /i "%CONFIG%"=="Debug" (
        call scripts\run-dos.cmd nobuild debug
    ) else (
        call scripts\run-dos.cmd nobuild
    )
) else (
    "build\windows\%CONFIG%\fjones.exe"
)
set "RESULT=%ERRORLEVEL%"
popd
exit /b %RESULT%

:failed
set "RESULT=%ERRORLEVEL%"
popd
echo Build failed.
exit /b %RESULT%
