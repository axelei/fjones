@echo off
rem Builds the DOS version and runs it in DOSBox-X.
rem
rem   scripts\run-dos.cmd [debug] [keep] [nobuild] [conf FILE]
rem
rem   debug      use the Debug build (default: Release)
rem   keep       stay at the DOS prompt after the game exits
rem   nobuild    run the existing build without rebuilding
rem   conf FILE  DOSBox-X config (default: scripts\dosbox-486.conf, a
rem              486DX2-66 with a VLB S3 card)
rem
rem DOSBox-X is found via %%DOSBOX_X%%, then the PATH, then C:\DOSBox-X.
setlocal
for %%i in ("%~dp0..") do set "ROOT=%%~fi"
set "CONFIG=Release"
set "KEEP="
set "BUILD=1"
set "CONF=%~dp0dosbox-486.conf"

:args
if "%~1"=="" goto args_done
if /i "%~1"=="debug" (
    set "CONFIG=Debug"
) else if /i "%~1"=="keep" (
    set "KEEP=1"
) else if /i "%~1"=="nobuild" (
    set "BUILD="
) else if /i "%~1"=="conf" (
    if "%~2"=="" goto usage
    set "CONF=%~f2"
    shift
) else (
    echo Unknown option: %~1
    goto usage
)
shift
goto args
:args_done

if defined BUILD (
    rem Use the MSYS2 UCRT64 toolchain if CMake isn't already on the PATH.
    where cmake >nul 2>nul
    if errorlevel 1 if exist "C:\msys64\ucrt64\bin\cmake.exe" set "PATH=C:\msys64\ucrt64\bin;%PATH%"
    pushd "%ROOT%"
    if not exist "build\dos-486dx\CMakeCache.txt" (
        cmake --preset dos-486dx || goto build_failed
    )
    if /i "%CONFIG%"=="Debug" (
        cmake --build --preset dos-486dx-debug || goto build_failed
    ) else (
        cmake --build --preset dos-486dx-release || goto build_failed
    )
    popd
)

set "DOSBOX=%DOSBOX_X%"
if not defined DOSBOX for /f "delims=" %%i in ('where dosbox-x 2^>nul') do if not defined DOSBOX set "DOSBOX=%%i"
if not defined DOSBOX if exist "C:\DOSBox-X\dosbox-x.exe" set "DOSBOX=C:\DOSBox-X\dosbox-x.exe"
if not defined DOSBOX (
    echo DOSBox-X not found. Set DOSBOX_X to the path of dosbox-x.exe.
    exit /b 1
)
if not exist "%CONF%" (
    echo Config not found: %CONF%
    exit /b 1
)

set "GAME=%ROOT%\build\dos-486dx\%CONFIG%\FJONES.exe"
if not exist "%GAME%" (
    echo %GAME% not found; build it first ^(run without nobuild^).
    exit /b 1
)

rem Passing the program itself makes DOSBox-X mount its folder as C: and run it.
if defined KEEP (
    "%DOSBOX%" -fastlaunch -nopromptfolder -conf "%CONF%" "%GAME%"
) else (
    "%DOSBOX%" -fastlaunch -nopromptfolder -conf "%CONF%" "%GAME%" -exit
)
exit /b %ERRORLEVEL%

:build_failed
set "RESULT=%ERRORLEVEL%"
popd
echo Build failed.
exit /b %RESULT%

:usage
echo Usage: scripts\run-dos.cmd [debug] [keep] [nobuild] [conf FILE]
exit /b 2
