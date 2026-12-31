# Builds release packages into dist/.
#
#   cmake -P scripts/package.cmake [dos-486dx|dos-pentium|dos-386|windows|winxp|linux|macos|
#                                   web|psp|vita|3ds|switch|wii|gamecube|dreamcast|ps2|ps3|ps4|
#                                   android|all]...
#
# (or scripts/package.cmd / scripts/package.sh, which call this). With no
# target, or "all", it packages everything this machine can build: the host
# platform, the DOS builds if the DJGPP cross-compiler is installed, and
# the web, PSP, Vita, 3DS, Switch, Wii and Android packages if their toolchains are (see
# "Cross toolchains" below). On Windows, Linux and the toolchains that only
# exist for Linux (web, PSP, Vita, 3DS, Switch, Wii) are built in WSL, through
# scripts/package-wsl.sh, if there is a WSL distribution with them; so is
# Android when Windows itself has no SDK with an NDK.
#
# The version in the file names comes from $FJ_VERSION, else from
# `git describe`, else "dev". $FJ_VERSION is also the version the game shows
# (see CMakeLists.txt).
#
# Output, per target:
#   dist/fjones-<version>-dos-486dx.zip  FJONES\FJONES.EXE, CWSDPMI.EXE, DATA.PAK, ...
#   dist/fjones-<version>-dos-pentium.zip  the same, compiled for the Pentium
#   dist/fjones-<version>-dos-386.zip      the same, for the 386 (best effort)
#   dist/fjones-<version>-windows.zip
#   dist/fjones-<version>-windows-xp.zip  32-bit, for Windows XP and old graphics cards
#   dist/fjones-<version>-linux.tar.gz    (-linux-arm64 when built on an ARM machine)
#   dist/fjones-<version>-linux.AppImage  (the same, with appimagetool at hand)
#   dist/fjones-<version>-freebsd.tar.gz  (also openbsd, netbsd; -arm64 likewise)
#   dist/fjones-<version>-macos.tar.gz   Frankie Jones 3D.app, ...
#   dist/fjones-<version>-web.zip         fjones.html, .js, .wasm, .data: serve them
#   dist/fjones-<version>-psp.zip         fjones/EBOOT.PBP, DATA.PAK: unzip in ms0:/PSP/GAME/
#   dist/fjones-<version>-vita.vpk        install with VitaShell
#   dist/fjones-<version>-3ds.zip         fjones/fjones.3dsx, DATA.PAK: unzip in sdmc:/3ds/
#   dist/fjones-<version>-switch.zip      fjones/fjones.nro, DATA.PAK, TIMGM6MB.SF2: unzip in sdmc:/switch/
#   dist/fjones-<version>-wii.zip         apps/fjones/boot.dol, DATA.PAK, ...: unzip onto the SD card
#   dist/fjones-<version>-gamecube.zip    fjones/fjones.iso, a bootable disc image
#   dist/fjones-<version>-dreamcast.zip   fjones/fjones.cdi, a self-booting disc image
#   dist/fjones-<version>-ps2.zip         fjones/fjones.iso, a disc image
#   dist/fjones-<version>-ps3.zip         fjones/fjones.pkg, to install on a PS3 that takes homebrew
#   dist/fjones-<version>-ps4.pkg         to install on a PS4 that takes homebrew
#   dist/fjones-<version>-android.apk     signed with a debug key (sideload)
# ($FJ_DIST, if set, is the output folder instead of dist/.)

cmake_minimum_required(VERSION 3.25)

get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(dist "${root}/dist")
if(NOT "$ENV{FJ_DIST}" STREQUAL "")
    set(dist "$ENV{FJ_DIST}")
endif()
set(source_url "https://github.com/axelei/fjones")

if(CMAKE_HOST_WIN32)
    set(host windows)
elseif(CMAKE_HOST_APPLE)
    set(host macos)
elseif(CMAKE_HOST_SYSTEM_NAME MATCHES "^(FreeBSD|OpenBSD|NetBSD)$")
    string(TOLOWER "${CMAKE_HOST_SYSTEM_NAME}" host)
else()
    set(host linux)
endif()

# --- arguments -------------------------------------------------------------

set(requested)
if(CMAKE_ARGC GREATER 3)
    math(EXPR last "${CMAKE_ARGC} - 1")
    foreach(i RANGE 3 ${last})
        list(APPEND requested "${CMAKE_ARGV${i}}")
    endforeach()
endif()
if(NOT requested)
    set(requested all)
endif()

find_program(djgpp_gcc i586-pc-msdosdjgpp-gcc
    HINTS "$ENV{DJGPP_PREFIX}/bin"
    PATHS C:/djgpp/bin /usr/local/djgpp/bin /opt/djgpp/bin
    NO_CACHE
)

# --- Cross toolchains --------------------------------------------------------
# Found from the environment (EMSDK, PSPDEV, VITASDK, DEVKITPRO, ANDROID_HOME)
# or in ~/fj-toolchains (Android: or where its SDK is usually installed). Each sets its variables for the commands run below.
set(tc_home "$ENV{HOME}/fj-toolchains")
set(cross_targets web psp vita 3ds switch wii gamecube dreamcast ps2 ps3 ps4 android)
set(have_web OFF)
set(have_psp OFF)
set(have_vita OFF)
set(have_3ds OFF)
set(have_switch OFF)
set(have_wii OFF)
set(have_gamecube OFF)
set(have_android OFF)
set(have_dreamcast OFF)
set(have_ps2 OFF)
set(have_ps3 OFF)
set(have_ps4 OFF)

find_program(emcmake emcmake
    HINTS "$ENV{EMSDK}/upstream/emscripten" "${tc_home}/emsdk/upstream/emscripten"
    NO_CACHE)
if(emcmake)
    set(have_web ON)
    get_filename_component(emdir "${emcmake}" DIRECTORY)
    set(ENV{PATH} "${emdir}:$ENV{PATH}")
endif()

foreach(var_dir "PSPDEV;pspdev;psp;psp/share/pspdev.cmake"
                "VITASDK;vitasdk;vita;share/vita.toolchain.cmake"
                "DEVKITPRO;devkitpro;3ds;cmake/3DS.cmake"
                "DEVKITPRO;devkitpro;switch;cmake/Switch.cmake")
    list(GET var_dir 0 var)
    list(GET var_dir 1 dir)
    list(GET var_dir 2 name)
    list(GET var_dir 3 file)
    if(NOT "$ENV{${var}}" STREQUAL "")
        set(base "$ENV{${var}}")
    else()
        set(base "${tc_home}/${dir}")
    endif()
    if(EXISTS "${base}/${file}")
        set(have_${name} ON)
        set(${name}_toolchain "${base}/${file}")
        set(ENV{${var}} "${base}")
        set(ENV{PATH} "${base}/bin:${base}/tools/bin:$ENV{PATH}")
        if(name STREQUAL "3ds")
            set(ENV{DEVKITARM} "${base}/devkitARM")
            set(ENV{PATH} "${base}/devkitARM/bin:$ENV{PATH}")
        endif()
        if(name STREQUAL "switch")
            set(ENV{PATH} "${base}/devkitA64/bin:$ENV{PATH}")
        endif()
    endif()
endforeach()

# The Wii's and the GameCube's part of devkitPro (libogc) is often a separate, system-wide install (dkp-pacman -S wii-dev).
foreach(base "$ENV{DEVKITPRO}" /opt/devkitpro "${tc_home}/devkitpro")
    if(NOT have_wii AND EXISTS "${base}/cmake/Wii.cmake" AND IS_DIRECTORY "${base}/libogc")
        set(have_wii ON)
        set(wii_devkitpro "${base}")
        set(wii_toolchain "${base}/cmake/Wii.cmake")
    endif()
    if(NOT have_gamecube AND EXISTS "${base}/cmake/GameCube.cmake" AND IS_DIRECTORY "${base}/libogc/lib/cube")
        set(have_gamecube ON)
        set(gamecube_devkitpro "${base}")
        set(gamecube_toolchain "${base}/cmake/GameCube.cmake")
    endif()
endforeach()

# The Dreamcast: KallistiOS, built (its environ.sh), and mkdcdisc ($MKDCDISC, or built beside it).
set(kos "$ENV{KOS_BASE}")
if(kos STREQUAL "")
    set(kos "${tc_home}/dc/kos")
endif()
if(EXISTS "${kos}/environ.sh" AND EXISTS "${kos}/lib/dreamcast/libkallisti.a")
    if("$ENV{MKDCDISC}" STREQUAL "" AND EXISTS "${kos}/../mkdcdisc/build/mkdcdisc")
        set(ENV{MKDCDISC} "${kos}/../mkdcdisc/build/mkdcdisc")
    endif()
    find_program(mkdcdisc mkdcdisc NO_CACHE)
    if(NOT "$ENV{MKDCDISC}" STREQUAL "" OR mkdcdisc)
        set(have_dreamcast ON)
    endif()
endif()

# The PS2: ps2dev ($PS2DEV), unpacked from one of its releases.
set(ps2dev "$ENV{PS2DEV}")
if(ps2dev STREQUAL "")
    set(ps2dev "${tc_home}/ps2dev")
endif()
if(EXISTS "${ps2dev}/share/ps2dev.cmake")
    set(have_ps2 ON)
    set(ps2_toolchain "${ps2dev}/share/ps2dev.cmake")
    set(ENV{PS2DEV} "${ps2dev}")
    set(ENV{PS2SDK} "${ps2dev}/ps2sdk")
    set(ENV{GSKIT} "${ps2dev}/gsKit")
    set(ENV{PATH} "${ps2dev}/bin:${ps2dev}/ee/bin:${ps2dev}/iop/bin:${ps2dev}/dvp/bin:${ps2dev}/ps2sdk/bin:$ENV{PATH}")
endif()

# The PS3: ps3toolchain's compiler and PSL1GHT, both under $PS3DEV.
set(ps3dev "$ENV{PS3DEV}")
if(ps3dev STREQUAL "")
    set(ps3dev "${tc_home}/ps3/ps3dev")
endif()
if(EXISTS "${ps3dev}/ppu/bin/ppu-gcc" AND EXISTS "${ps3dev}/ppu/lib/librsx.a")
    set(have_ps3 ON)
    set(ENV{PS3DEV} "${ps3dev}")
    set(ENV{PSL1GHT} "${ps3dev}")
    set(ENV{PATH} "${ps3dev}/bin:${ps3dev}/ppu/bin:$ENV{PATH}")
    set(ps3_toolchain "${root}/cmake/PS3.cmake")
endif()

# The PS4: the OpenOrbis toolchain ($OO_PS4_TOOLCHAIN), with the system's clang and lld.
set(oo "$ENV{OO_PS4_TOOLCHAIN}")
if(oo STREQUAL "")
    set(oo "${tc_home}/OpenOrbis/PS4Toolchain")
endif()
find_program(ps4_clang clang NO_CACHE)
find_program(ps4_lld ld.lld NO_CACHE)
if(EXISTS "${oo}/link.x" AND ps4_clang AND ps4_lld)
    set(have_ps4 ON)
    set(ENV{OO_PS4_TOOLCHAIN} "${oo}")
    set(ps4_toolchain "${root}/cmake/PS4.cmake")
endif()

# Windows XP: the 32-bit MinGW-w64 of cmake/WindowsXP.cmake, on Windows only.
set(mingw32 "$ENV{FJ_MINGW32}")
if(mingw32 STREQUAL "")
    set(mingw32 "$ENV{USERPROFILE}/fj-toolchains/mingw32-xp/mingw32")
endif()
file(TO_CMAKE_PATH "${mingw32}" mingw32)
set(have_winxp OFF)
if(CMAKE_HOST_WIN32 AND EXISTS "${mingw32}/bin/gcc.exe")
    set(have_winxp ON)
endif()

set(sdk "$ENV{ANDROID_HOME}")
if(sdk STREQUAL "")
    set(sdk "$ENV{ANDROID_SDK_ROOT}")
endif()
if(sdk STREQUAL "") # (the places scripts/build-android.py looks in)
    foreach(guess "$ENV{LOCALAPPDATA}/Android/Sdk" "$ENV{HOME}/Android/Sdk" "$ENV{HOME}/Library/Android/sdk")
        if(IS_DIRECTORY "${guess}")
            file(TO_CMAKE_PATH "${guess}" sdk)
            break()
        endif()
    endforeach()
endif()
if(NOT sdk STREQUAL "")
    file(GLOB ndks "${sdk}/ndk/*")
    find_program(python NAMES python3 python NO_CACHE)
    if((ndks OR EXISTS "$ENV{ANDROID_NDK_HOME}") AND python)
        set(have_android ON)
    endif()
endif()

# Linux and the Linux-only toolchains can be had in WSL from Windows.
set(wsl_targets)
set(wsl_ready OFF)
if(CMAKE_HOST_WIN32)
    find_program(wsl_exe wsl NO_CACHE)
    if(wsl_exe)
        execute_process(COMMAND "${wsl_exe}" -- bash -c "command -v cmake gcc >/dev/null && test -d \"$HOME/fj-toolchains\""
            RESULT_VARIABLE wsl_result OUTPUT_QUIET ERROR_QUIET)
        if(wsl_result EQUAL 0)
            set(wsl_ready ON)
        endif()
    endif()
endif()

set(targets)
foreach(t IN LISTS requested)
    if(t STREQUAL "all")
        list(APPEND targets ${host})
        if(have_winxp)
            list(APPEND targets winxp)
        endif()
        if(djgpp_gcc)
            list(APPEND targets dos-486dx dos-pentium dos-386)
        else()
            message(WARNING "DJGPP not found; skipping the DOS packages.")
        endif()
        foreach(c IN LISTS cross_targets)
            if(have_${c})
                list(APPEND targets ${c})
            else()
                message(STATUS "No ${c} toolchain found; skipping the ${c} package.")
            endif()
        endforeach()
        if(CMAKE_HOST_WIN32)
            if(wsl_ready)
                list(APPEND wsl_targets linux web psp vita 3ds switch wii gamecube dreamcast ps2 ps3 ps4)
                if(NOT have_android)
                    list(APPEND wsl_targets android)
                endif()
            else()
                message(STATUS "No WSL with the toolchains; skipping the linux, web, psp, vita, 3ds, switch, wii, gamecube, dreamcast, ps2, ps3 and ps4 packages.")
            endif()
        endif()
    elseif(t MATCHES "^(web|psp|vita|3ds|switch|wii|gamecube|dreamcast|ps2|ps3|ps4|android)$")
        if(have_${t})
            list(APPEND targets ${t})
        elseif(CMAKE_HOST_WIN32 AND wsl_ready)
            list(APPEND wsl_targets ${t})
        else()
            message(FATAL_ERROR "No toolchain for the ${t} package (see the top of scripts/package.cmake).")
        endif()
    elseif(t STREQUAL "linux" AND CMAKE_HOST_WIN32 AND wsl_ready)
        list(APPEND wsl_targets linux)
    elseif(t STREQUAL "winxp")
        if(NOT have_winxp)
            message(FATAL_ERROR "The winxp package needs Windows and a 32-bit MinGW-w64 (set FJ_MINGW32; docs/BUILDING.md).")
        endif()
        list(APPEND targets winxp)
    elseif(t MATCHES "^dos-(486dx|pentium|386)$")
        if(NOT djgpp_gcc)
            message(FATAL_ERROR "DOS needs the DJGPP cross-compiler (set DJGPP_PREFIX).")
        endif()
        list(APPEND targets ${t})
    elseif(t MATCHES "^(windows|linux|macos|freebsd|openbsd|netbsd)$")
        if(NOT t STREQUAL host)
            message(FATAL_ERROR "The ${t} package must be built on ${t} (this is ${host}).")
        endif()
        list(APPEND targets ${t})
    else()
        message(FATAL_ERROR "Unknown target '${t}'. Use dos-486dx, dos-pentium, dos-386, windows, winxp, linux, macos, freebsd, openbsd, netbsd, web, psp, vita, 3ds, switch, wii, gamecube, dreamcast, ps2, ps3, ps4, android or all.")
    endif()
endforeach()
list(REMOVE_DUPLICATES targets)
list(REMOVE_DUPLICATES wsl_targets)
# On Windows the "all" above leaves out the host's own Linux-only targets.
if(wsl_targets)
    list(REMOVE_ITEM targets ${wsl_targets})
endif()

# --- version ---------------------------------------------------------------

if(DEFINED ENV{FJ_VERSION} AND NOT "$ENV{FJ_VERSION}" STREQUAL "")
    set(version "$ENV{FJ_VERSION}")
else()
    execute_process(
        COMMAND git describe --tags --always --dirty
        WORKING_DIRECTORY "${root}"
        OUTPUT_VARIABLE version
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE git_result
        ERROR_QUIET
    )
    if(git_result OR version STREQUAL "")
        set(version dev)
    endif()
endif()
# Tags like "release/1.0" would otherwise become directories.
string(REGEX REPLACE "[/\\\\]" "-" version "${version}")

# --- DATA.PAK, once ----------------------------------------------------------
# The data pack is made first, here, and every build uses that file (FJ_PAK, see
# cmake/DataPak.cmake), WSL's too. It has the texts, pictures and spoken lines of every
# language. FJ_VOICES (a list such as es,fr, or all) leaves out the voices of the
# languages not listed. If FJ_PAK is already set (the CI does it) that pack is used
# as it is, for every platform.
set(pak_explicit OFF)
set(pak_modern "")
if(NOT "$ENV{FJ_PAK}" STREQUAL "")
    file(REAL_PATH "$ENV{FJ_PAK}" shared_pak BASE_DIRECTORY "${root}")
    set(ENV{FJ_PAK} "${shared_pak}")
    set(pak_explicit ON)
elseif(targets OR wsl_targets)
    find_program(python NAMES python3 python NO_CACHE)
    if(python)
        file(MAKE_DIRECTORY "${root}/build/pak")
        set(voices all)
        if(NOT "$ENV{FJ_VOICES}" STREQUAL "")
            set(voices "$ENV{FJ_VOICES}")
        endif()
        string(REPLACE "," "-" voices_name "${voices}")
        set(made_pak "${root}/build/pak/DATA-${voices_name}.PAK")
        message(STATUS "=== DATA.PAK, voices: ${voices} (${version})")
        execute_process(COMMAND "${python}" "${root}/tools/mkpak.py" build "${made_pak}" "${root}/data"
            --voices "${voices}" WORKING_DIRECTORY "${root}" RESULT_VARIABLE pak_result)
        if(pak_result)
            message(FATAL_ERROR "Could not build DATA.PAK")
        endif()
        set(pak_modern "${made_pak}")
    else()
        message(WARNING "No Python: every build packs the data on its own.")
    endif()
endif()

# The pack a platform's build uses.
function(use_pak_for target)
    if(NOT pak_explicit AND pak_modern)
        set(ENV{FJ_PAK} "${pak_modern}")
    endif()
endfunction()

# --- one platform at a time --------------------------------------------------
# With several packages to build, each one is built by a separate run of this
# script, so one that fails (no NDK, a broken toolchain, ...) is skipped and
# the others carry on. The summary at the end says what was and wasn't built;
# the exit status is only an error if a platform asked for by name failed
# (with "all", a platform that fails is just left out).
set(jobs ${targets} ${wsl_targets})
list(LENGTH jobs job_count)
if(job_count GREATER 1 AND NOT "$ENV{FJ_PACKAGE_CHILD}" STREQUAL "1")
    set(ENV{FJ_PACKAGE_CHILD} 1)
    set(ENV{FJ_VERSION} "${version}")
    set(built)
    set(failed)
    foreach(job IN LISTS jobs)
        execute_process(COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_LIST_FILE}" ${job}
            RESULT_VARIABLE job_result)
        if(job_result)
            list(APPEND failed ${job})
            message(STATUS "!!! ${job} FAILED (${job_result}); skipping it")
        else()
            list(APPEND built ${job})
        endif()
    endforeach()
    message(STATUS "=== Summary (${version}); packages are in ${dist}")
    foreach(job IN LISTS built)
        message(STATUS "  built:   ${job}")
    endforeach()
    foreach(job IN LISTS failed)
        message(STATUS "  SKIPPED: ${job} (failed: see its output above)")
    endforeach()
    if(failed AND NOT "all" IN_LIST requested)
        message(FATAL_ERROR "Failed: ${failed}")
    endif()
    return()
endif()

# --- helpers ---------------------------------------------------------------

function(run)
    execute_process(COMMAND ${ARGN} WORKING_DIRECTORY "${root}" RESULT_VARIABLE result)
    if(result)
        list(JOIN ARGN " " cmd)
        message(FATAL_ERROR "Command failed (${result}): ${cmd}")
    endif()
endfunction()

# Writes one line per argument, with CRLF or LF line endings.
function(write_text path style)
    list(JOIN ARGN "\n" text)
    file(CONFIGURE OUTPUT "${path}" CONTENT "${text}\n" @ONLY NEWLINE_STYLE ${style})
endfunction()

# Copies a text file with the given line endings.
function(copy_text src path style)
    file(READ "${src}" text)
    string(REPLACE "\r\n" "\n" text "${text}")
    file(CONFIGURE OUTPUT "${path}" CONTENT "${text}" @ONLY NEWLINE_STYLE ${style})
endfunction()

# Zips (or tars) the folder ${folder} of ${stage_root} into dist/${archive}.
function(make_archive archive format stage_root folder)
    file(REMOVE "${dist}/${archive}")
    if(format STREQUAL "zip")
        set(tar_args cf "${dist}/${archive}" --format=zip)
    else()
        set(tar_args czf "${dist}/${archive}")
    endif()
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E tar ${tar_args} "${folder}"
        WORKING_DIRECTORY "${stage_root}"
        RESULT_VARIABLE result
    )
    if(result)
        message(FATAL_ERROR "Could not create ${archive}")
    endif()
endfunction()

# The 3DS's second package: an installable CIA (for FBI), made from the build just
# done with makerom and bannertool (tools/make_cia.py downloads them). It is a bonus: if
# it can't be made, it says so and the other packages carry on.
function(package_3ds_cia build out_var)
    set(${out_var} "" PARENT_SCOPE)
    find_program(cia_python NAMES python3 python NO_CACHE)
    if(NOT cia_python)
        message(WARNING "No Python: skipping the 3DS CIA")
        return()
    endif()
    set(tools "${root}/build/ciatools")
    set(stage_root "${dist}/stage/3ds-cia")
    set(folder fjones-cia)
    file(REMOVE_RECURSE "${stage_root}")
    file(MAKE_DIRECTORY "${stage_root}/${folder}")
    execute_process(COMMAND "${cia_python}" "${root}/tools/make_cia.py" --fetch "${tools}"
        RESULT_VARIABLE fetched)
    if(fetched EQUAL 0)
        execute_process(COMMAND "${cia_python}" "${root}/tools/make_cia.py" --tools "${tools}"
            --elf "${build}/fjones.elf" --smdh "${build}/fjones.smdh" --pak "${build}/DATA.PAK"
            --version "${version}" --out "${stage_root}/${folder}/fjones.cia"
            RESULT_VARIABLE made)
    endif()
    if(NOT fetched EQUAL 0 OR NOT made EQUAL 0)
        message(WARNING "The 3DS CIA could not be made: skipping it")
        return()
    endif()
    file(COPY_FILE "${root}/LICENSE" "${stage_root}/${folder}/LICENSE.txt")
    copy_text("${root}/CREDITS.txt" "${stage_root}/${folder}/CREDITS.txt" LF)
    copy_text("${root}/licenses/NEWLIB.txt" "${stage_root}/${folder}/NEWLIB-LICENSE.txt" LF)
    write_text("${stage_root}/${folder}/README.txt" LF
        "Frankie Jones 3D ${version} for the 3DS, as an installable CIA"
        ""
        "Install fjones.cia with FBI (or any CIA installer); the game appears on the HOME menu."
        "Everything, DATA.PAK included, is inside it. Saves and settings go in sdmc:/3ds/fjones/."
        "The same game as a .3dsx for the Homebrew Launcher is in fjones-${version}-3ds.zip."
        ""
        "Free software under the GNU GPL v3 (see LICENSE.txt)."
        "Source code: ${source_url}"
        "Uses SDL3 (zlib license), emu8950 (MIT) and fonts from Freedoom; see CREDITS.txt."
        "Packed with makerom and bannertool (MIT); the settings file res/n3ds.rsf is based on Steveice10's buildtools (MIT)."
    )
    set(cia_name "fjones-${version}-3ds-cia.zip")
    make_archive("${cia_name}" zip "${stage_root}" "${folder}")
    set(${out_var} "${cia_name}" PARENT_SCOPE)
endfunction()

# ps2dev ships SDL2 only: SDL3, the release cmake/SDL3.cmake pins, is built with
# its toolchain first, into build/ps2-sdl3.
function(build_ps2_sdl3 out_var)
    file(READ "${root}/cmake/SDL3.cmake" text)
    string(REGEX MATCH "FJ_SDL3_VERSION ([0-9.]+)" found "${text}")
    set(sdl_version "${CMAKE_MATCH_1}")
    string(REGEX MATCH "SHA256=([0-9a-f]+)" found "${text}")
    set(sdl_hash "${CMAKE_MATCH_1}")
    set(dir "${root}/build/ps2-sdl3")
    set(tarball "${dir}/SDL3-${sdl_version}.tar.gz")
    file(DOWNLOAD "https://github.com/libsdl-org/SDL/releases/download/release-${sdl_version}/SDL3-${sdl_version}.tar.gz"
        "${tarball}" EXPECTED_HASH SHA256=${sdl_hash} TLS_VERIFY ON)
    if(NOT EXISTS "${dir}/SDL3-${sdl_version}/CMakeLists.txt")
        file(ARCHIVE_EXTRACT INPUT "${tarball}" DESTINATION "${dir}")
    endif()
    run("${CMAKE_COMMAND}" -S "${dir}/SDL3-${sdl_version}" -B "${dir}/build-${sdl_version}" -G Ninja
        -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=${ps2_toolchain}" "-DCMAKE_INSTALL_PREFIX=${dir}/prefix"
        -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_EXAMPLES=OFF)
    run("${CMAKE_COMMAND}" --build "${dir}/build-${sdl_version}")
    run("${CMAKE_COMMAND}" --install "${dir}/build-${sdl_version}")
    set(${out_var} "${dir}/prefix/lib/cmake/SDL3" PARENT_SCOPE)
endfunction()

# The packages built with a cross toolchain: web, psp, vita, 3ds, switch, wii, gamecube, dreamcast, ps2, ps3, ps4 and android.
function(package_cross target)
    set(cia_archive)
    set(build "${root}/build/${target}")
    set(archive)
    if(target STREQUAL "android")
        # The script signs and packs the APK itself, into dist/.
        set(ENV{FJ_VERSION} "${version}")
        run("${python}" "${root}/scripts/build-android.py")
        set(archive "fjones-${version}-android.apk")
    elseif(target STREQUAL "vita")
        run("${CMAKE_COMMAND}" -S "${root}" -B "${build}" -G Ninja -DCMAKE_BUILD_TYPE=Release
            "-DCMAKE_TOOLCHAIN_FILE=${vita_toolchain}")
        run("${CMAKE_COMMAND}" --build "${build}")
        set(archive "fjones-${version}-vita.vpk")
        file(COPY_FILE "${build}/fjones.vpk" "${dist}/${archive}")
    elseif(target STREQUAL "ps4") # (the package installs as it is: nothing to zip)
        run("${CMAKE_COMMAND}" -S "${root}" -B "${build}" -G Ninja -DCMAKE_BUILD_TYPE=Release
            "-DCMAKE_TOOLCHAIN_FILE=${ps4_toolchain}")
        run("${CMAKE_COMMAND}" --build "${build}")
        set(archive "fjones-${version}-ps4.pkg")
        file(COPY_FILE "${build}/IV0000-FJNS00001_00-FRANKIEJONES3D00.pkg" "${dist}/${archive}")
    else()
        if(target STREQUAL "dreamcast") # (KallistiOS's settings are a shell script's)
            run(bash -c ". '${kos}/environ.sh' && '${CMAKE_COMMAND}' -S '${root}' -B '${build}' -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=$KOS_CMAKE_TOOLCHAIN && '${CMAKE_COMMAND}' --build '${build}'")
        elseif(target STREQUAL "ps2")
            build_ps2_sdl3(sdl3_dir)
            run("${CMAKE_COMMAND}" -S "${root}" -B "${build}" -G Ninja -DCMAKE_BUILD_TYPE=Release
                "-DCMAKE_TOOLCHAIN_FILE=${ps2_toolchain}" "-DSDL3_DIR=${sdl3_dir}")
        elseif(target STREQUAL "web")
            run("${emcmake}" "${CMAKE_COMMAND}" -S "${root}" -B "${build}" -G Ninja -DCMAKE_BUILD_TYPE=Release)
        else()
            if(target STREQUAL "wii")
                set(ENV{DEVKITPRO} "${wii_devkitpro}")
            elseif(target STREQUAL "gamecube")
                set(ENV{DEVKITPRO} "${gamecube_devkitpro}")
            endif()
            run("${CMAKE_COMMAND}" -S "${root}" -B "${build}" -G Ninja -DCMAKE_BUILD_TYPE=Release
                "-DCMAKE_TOOLCHAIN_FILE=${${target}_toolchain}")
        endif()
        if(NOT target STREQUAL "dreamcast")
            run("${CMAKE_COMMAND}" --build "${build}")
        endif()

        set(stage_root "${dist}/stage/${target}")
        file(REMOVE_RECURSE "${stage_root}")
        if(target STREQUAL "web")
            set(folder "fjones-${version}-web")
            set(files fjones.html fjones.js fjones.wasm fjones.data)
            set(where "Serve this folder with any web server (python -m http.server will do) and open fjones.html. ?lang=es picks Spanish.")
            set(extra "The SoundFont inside fjones.data is TimGM6mb (GPL v2).")
        elseif(target STREQUAL "psp")
            set(folder fjones)
            set(files EBOOT.PBP DATA.PAK)
            set(where "Unzip this folder into ms0:/PSP/GAME/ on the memory stick.")
            set(extra "The music samples in DATA.PAK are from TimGM6mb (GPL v2, see TIMGM6MB-LICENSE.txt).")
        elseif(target STREQUAL "wii")
            set(folder apps/fjones)
            set(files boot.dol meta.xml icon.png DATA.PAK TIMGM6MB.SF2)
            set(where "Unzip onto the SD card (it makes apps/fjones/) and start it from the Homebrew Channel. Saves and settings go in apps/fjones/. Tested only in an emulator so far, not on a console.")
            set(extra "The SoundFont (TIMGM6MB.SF2) is TimGM6mb (GPL v2).")
        elseif(target STREQUAL "gamecube")
            set(folder fjones)
            set(files fjones.iso)
            set(where "fjones.iso is a disc image: start it with Swiss (or another loader) or in the Dolphin emulator. Saves and settings go to a memory card (or fjones/ on an SD card). Tested only in an emulator so far, not on a console.")
            set(extra "The music samples in DATA.PAK are from TimGM6mb (GPL v2, see TIMGM6MB-LICENSE.txt).")
        elseif(target STREQUAL "dreamcast")
            set(folder fjones)
            set(files fjones.cdi)
            set(where "fjones.cdi is a self-booting disc image: burn it to a CD-R, or start it from a disc drive emulator or in an emulator such as Flycast. Saves and settings go to the memory unit (VMU). Tested only in an emulator so far, not on a console.")
            set(extra "Built with KallistiOS (see its licence: https://github.com/KallistiOS/KallistiOS). Music samples from TimGM6mb (GPL v2).")
        elseif(target STREQUAL "ps2")
            set(folder fjones)
            set(files fjones.iso)
            set(where "fjones.iso is a disc image: start it in the PCSX2 emulator, or on a PS2 that runs homebrew. Saves and settings go to the memory card. Tested only in an emulator so far, not on a console.")
            set(extra "Built with ps2dev's ps2sdk and gsKit (https://github.com/ps2dev). The music samples in DATA.PAK are from TimGM6mb (GPL v2, see TIMGM6MB-LICENSE.txt).")
        elseif(target STREQUAL "ps3")
            set(folder fjones)
            set(files fjones.pkg)
            set(where "Install fjones.pkg on a PS3 that takes homebrew (from a USB stick, with the package installer). Saves and settings are kept in the game's folder, so deleting the game deletes them. Tested only in an emulator so far, not on a console.")
            set(extra "The SoundFont inside the package is TimGM6mb (GPL v2).")
        elseif(target STREQUAL "switch")
            set(folder fjones)
            set(files fjones.nro DATA.PAK TIMGM6MB.SF2)
            set(where "Unzip this folder into sdmc:/switch/ and start it from the Homebrew Launcher. Saves and settings go in sdmc:/switch/fjones/. Tested only in an emulator so far, not on a console.")
            set(extra "The SoundFont (TIMGM6MB.SF2) is TimGM6mb (GPL v2).")
        else()
            set(folder fjones)
            set(files fjones.3dsx DATA.PAK)
            set(where "Unzip this folder into sdmc:/3ds/ and start it from the Homebrew Launcher.")
            set(extra "The music samples in DATA.PAK are from TimGM6mb (GPL v2, see TIMGM6MB-LICENSE.txt).")
        endif()
        set(stage "${stage_root}/${folder}")
        file(MAKE_DIRECTORY "${stage}")
        foreach(f IN LISTS files)
            file(COPY_FILE "${build}/${f}" "${stage}/${f}")
        endforeach()
        if(target MATCHES "^(psp|3ds|switch|wii)$")
            file(COPY "${root}/mods/example" DESTINATION "${stage}/mods")
        endif()
        file(COPY_FILE "${root}/LICENSE" "${stage}/LICENSE.txt")
        copy_text("${root}/CREDITS.txt" "${stage}/CREDITS.txt" LF)
        # Every package has samples from TimGM6mb, if only the bank in DATA.PAK: GPL v2.
        copy_text("${root}/soundfont/COPYING.GPL2.txt" "${stage}/TIMGM6MB-LICENSE.txt" LF)
        # The C library of all these, newlib: its notices (the PS3's toolchain has an older one).
        if(target STREQUAL "ps3")
            copy_text("${root}/licenses/NEWLIB-PS3.txt" "${stage}/NEWLIB-LICENSE.txt" LF)
        else()
            copy_text("${root}/licenses/NEWLIB.txt" "${stage}/NEWLIB-LICENSE.txt" LF)
        endif()
        if(target STREQUAL "switch" OR target STREQUAL "wii" OR target STREQUAL "gamecube" OR target STREQUAL "dreamcast" OR target STREQUAL "ps3")
            set(uses "Uses emu8950 (MIT) and fonts from Freedoom (see CREDITS.txt).")
        else()
            set(uses "Uses SDL3 (zlib license), emu8950 (MIT) and fonts from Freedoom (see CREDITS.txt).")
        endif()
        write_text("${stage}/README.txt" LF
            "Frankie Jones 3D ${version} for ${target}"
            ""
            "${where}"
            "${extra}"
            ""
            "Free software under the GNU GPL v3 (see LICENSE.txt)."
            "Source code: ${source_url}"
            "${uses}"
        )
        set(archive "fjones-${version}-${target}.zip")
        string(REGEX REPLACE "/.*" "" top "${folder}")
        make_archive("${archive}" zip "${stage_root}" "${top}")
        if(target STREQUAL "3ds")
            package_3ds_cia("${build}" cia_archive)
        endif()
    endif()
    set(archives ${archives} "${archive}" ${cia_archive} PARENT_SCOPE)
endfunction()

# --- packaging -------------------------------------------------------------

file(MAKE_DIRECTORY "${dist}")
set(archives)

# What WSL builds (the Linux package and the Linux-only toolchains); the
# packages go straight into dist/.
if(wsl_targets)
    message(STATUS "=== ${wsl_targets} in WSL (${version})")
    set(ENV{FJ_VERSION} "${version}")
    # /p turns the pack's Windows path into WSL's.
    # (The FJ_KEY* ones and FJ_VERSION_CODE are for signing an Android release.)
    set(ENV{WSLENV} "FJ_VERSION:FJ_PAK/p:FJ_VOICES:FJ_VERSION_CODE:FJ_KEYSTORE/p:FJ_KEYSTORE_PASS:FJ_KEY_ALIAS")
    string(REGEX REPLACE "^([A-Za-z]):" "/mnt/\\1" wsl_root "${root}")
    string(REGEX MATCH "^/mnt/[A-Za-z]" drive "${wsl_root}")
    string(TOLOWER "${drive}" drive_lower)
    string(REGEX REPLACE "^/mnt/[A-Za-z]" "${drive_lower}" wsl_root "${wsl_root}")
    run("${wsl_exe}" -- bash "${wsl_root}/scripts/package-wsl.sh" ${wsl_targets})
    foreach(t IN LISTS wsl_targets)
        list(APPEND archives "(${t}: see above)")
    endforeach()
endif()

foreach(target IN LISTS targets)
    message(STATUS "=== ${target} (${version})")
    use_pak_for(${target})
    if(target IN_LIST cross_targets)
        package_cross(${target})
        continue()
    endif()
    if(target STREQUAL "winxp") # (no preset: a toolchain file, one configuration)
        set(path_before "$ENV{PATH}")
        set(ENV{PATH} "${mingw32}/bin;$ENV{PATH}")
        run("${CMAKE_COMMAND}" -S "${root}" -B "${root}/build/winxp" -G Ninja -DCMAKE_BUILD_TYPE=Release
            "-DCMAKE_TOOLCHAIN_FILE=${root}/cmake/WindowsXP.cmake")
        run("${CMAKE_COMMAND}" --build "${root}/build/winxp")
        set(ENV{PATH} "${path_before}")
        set(out "${root}/build/winxp")
    else()
        run("${CMAKE_COMMAND}" --preset ${target})
        run("${CMAKE_COMMAND}" --build --preset ${target}-release)
        set(out "${root}/build/${target}/Release")
    endif()

    set(stage_root "${dist}/stage/${target}")
    file(REMOVE_RECURSE "${stage_root}")

    if(target MATCHES "^dos")
        # The 386 build comes with a warning at the top of its README.TXT.
        set(warning)
        if(target STREQUAL "dos-pentium")
            set(cpu "Pentium")
        elseif(target STREQUAL "dos-386")
            set(cpu "386SX")
            # The final \n leaves a blank line (an empty list item would be dropped).
            set(warning
                "BEST EFFORT, NO GUARANTEES: this 386 build is there for the fun of it."
                "There is no promise that it works, keeps working or gets fixed. It is"
                "ATROCIOUSLY SLOW: on a 386SX at 25 MHz it takes about a minute and a"
                "half to reach the title screen. Without a maths coprocessor, DJGPP's"
                "emulator does that work. There is no star transition between screens."
                "With a 486 or better, play the dos-486dx or dos-pentium package instead.\n")
        else()
            set(cpu "486DX")
        endif()
        # DOS tools expect 8.3 names, so the folder inside the zip is FJONES.
        set(folder FJONES)
        set(stage "${stage_root}/${folder}")
        file(MAKE_DIRECTORY "${stage}")
        file(COPY_FILE "${out}/FJONES.exe" "${stage}/FJONES.EXE")
        file(COPY_FILE "${out}/CWSDPMI.EXE" "${stage}/CWSDPMI.EXE")
        file(COPY_FILE "${out}/DATA.PAK" "${stage}/DATA.PAK")
        file(COPY "${root}/mods/example" DESTINATION "${stage}/mods")
        file(COPY_FILE "${root}/LICENSE" "${stage}/LICENSE.TXT")
        copy_text("${root}/CREDITS.txt" "${stage}/CREDITS.TXT" CRLF)
        # The AWE32 bank in DATA.PAK comes from TimGM6mb (GPL v2).
        copy_text("${root}/soundfont/COPYING.GPL2.txt" "${stage}/GPL2.TXT" CRLF)
        # The Voodoo drivers (not for the 386), as scripts/build_glide.sh left
        # them, with 3dfx's licence. It asks for their source too: that goes
        # beside the package, to be published in the same place (3.3 d), and
        # SOURCE.TXT says where.
        set(glide_dir "$ENV{FJ_GLIDE_DIR}")
        if(NOT glide_dir)
            set(glide_dir "${root}/build/glide")
        endif()
        set(voodoo)
        if(NOT target STREQUAL "dos-386")
            if(EXISTS "${glide_dir}/SOURCE.ZIP")
                file(MAKE_DIRECTORY "${stage}/GLIDE")
                foreach(f VOODOO1.DXE VOODOO2.DXE VOODOO3.DXE VOODOO4.DXE)
                    file(COPY_FILE "${glide_dir}/${f}" "${stage}/GLIDE/${f}")
                endforeach()
                copy_text("${glide_dir}/COPYING" "${stage}/GLIDE/COPYING" CRLF)
                set(glide_source "fjones-${version}-${target}-glide-source.zip")
                file(COPY_FILE "${glide_dir}/SOURCE.ZIP" "${dist}/${glide_source}")
                write_text("${stage}/GLIDE/SOURCE.TXT" CRLF
                    "The Voodoo drivers in this folder (VOODOO1.DXE to VOODOO4.DXE) are 3dfx's"
                    "Glide, under the licence in COPYING."
                    ""
                    "Their complete source code, with the script that builds them, is published"
                    "in the same place as this game, free of charge. Download the file whose name"
                    "ends in glide-source.zip from:"
                    ""
                    "  ${source_url}/releases/tag/${version}"
                    ""
                    "If you pass these drivers on, their licence asks you to offer that source"
                    "with them.")
                set(voodoo
                    "3dfx Voodoo cards draw the 3D view on a 16 MB machine. Keep the GLIDE folder"
                    "with the game. Options > Video setup > Renderer turns it off. Its drivers are"
                    "Glide, under 3dfx's licence (GLIDE\\COPYING), see GLIDE\\SOURCE.TXT.\n")
            else()
                message(WARNING "No Voodoo drivers in ${glide_dir}: the package goes without them "
                                "(see scripts/build_glide.sh).")
            endif()
        endif()
        write_text("${stage}/README.TXT" CRLF
            "Frankie Jones 3D ${version} for MS-DOS"
            ""
            ${warning}
            "Requirements: ${cpu} or better, VGA, a DPMI host (CWSDPMI.EXE is included)."
            "8 MB of memory; 16 MB is recommended for playing with mods (the mods folder)."
            ""
            "Keep FJONES.EXE, CWSDPMI.EXE and DATA.PAK in the same directory"
            "and run FJONES. Arrows move, Ctrl fires, Space opens doors, Esc opens the menu (Help lists all keys)."
            "English or Spanish, by the DOS country setting or with FJONES -lang es"
            "(or -lang en)."
            ""
            "Music: AWE32/AWE64, OPL3, OPL2 (AdLib, Sound Blaster) or a General MIDI"
            "device on an MPU-401; the best card found is used, or pick one in"
            "Options > Sound setup. Sound effects: any Sound Blaster (1.0, 2.0, Pro,"
            "16, AWE). Ports, IRQ and DMA come from the BLASTER variable."
            ""
            ${voodoo}
            "Free software under the GNU GPL v3 (see LICENSE.TXT)."
            "Source code: ${source_url}"
            "Fonts from Freedoom, CWSDPMI by Charles W. Sandmann: see CREDITS.TXT."
        )
        set(archive "fjones-${version}-${target}.zip")
        set(format zip)
    else()
        # Packages for ARM machines say so in their names.
        set(label "${target}")
        # (CMAKE_HOST_SYSTEM_PROCESSOR is empty in script mode, so ask the system.)
        set(host_arch "$ENV{PROCESSOR_ARCHITECTURE}")
        if(NOT CMAKE_HOST_WIN32)
            execute_process(COMMAND uname -m OUTPUT_VARIABLE host_arch OUTPUT_STRIP_TRAILING_WHITESPACE
                            ERROR_QUIET)
        endif()
        if(host_arch MATCHES "^(aarch64|arm64|ARM64)$")
            set(label "${target}-arm64")
        endif()
        if(target STREQUAL "winxp") # (32-bit, whatever builds it)
            set(label "windows-xp")
        endif()
        set(folder "fjones-${version}-${label}")
        set(stage "${stage_root}/${folder}")
        file(MAKE_DIRECTORY "${stage}")
        if(target STREQUAL "macos")
            # The app bundle holds DATA.PAK and the SoundFont itself.
            file(COPY "${out}/Frankie Jones 3D.app" DESTINATION "${stage}" USE_SOURCE_PERMISSIONS)
            set(run_hint "Open Frankie Jones 3D.app. If macOS says it is damaged or can't be checked, run this in Terminal from this folder, once: xattr -dr com.apple.quarantine \"Frankie Jones 3D.app\"")
            file(COPY_FILE "${root}/LICENSE" "${stage}/LICENSE")
            copy_text("${root}/soundfont/COPYING.GPL2.txt" "${stage}/TIMGM6MB-LICENSE" LF)
            copy_text("${root}/CREDITS.txt" "${stage}/CREDITS" LF)
            set(readme "${stage}/README")
            set(eol LF)
            set(archive "${folder}.tar.gz")
            set(format gz)
        elseif(target MATCHES "^(windows|winxp)$")
            file(COPY_FILE "${out}/DATA.PAK" "${stage}/DATA.PAK")
            file(COPY_FILE "${root}/soundfont/TimGM6mb.sf2" "${stage}/TIMGM6MB.SF2")
            copy_text("${root}/soundfont/COPYING.GPL2.txt" "${stage}/TIMGM6MB-LICENSE.txt" CRLF)
            file(COPY_FILE "${out}/fjones.exe" "${stage}/fjones.exe")
            file(COPY_FILE "${root}/LICENSE" "${stage}/LICENSE.txt")
            copy_text("${root}/CREDITS.txt" "${stage}/CREDITS.txt" CRLF)
            set(readme "${stage}/README.txt")
            set(eol CRLF)
            set(run_hint "Run fjones.exe. Keep DATA.PAK and TIMGM6MB.SF2 next to it.")
            if(target STREQUAL "winxp")
                string(APPEND run_hint " For Windows XP and later, 32-bit; hardware rendering needs the graphics card maker's OpenGL driver. Not tried on Windows XP or an old card yet.")
            endif()
            set(archive "${folder}.zip")
            set(format zip)
        else()
            file(COPY_FILE "${out}/DATA.PAK" "${stage}/DATA.PAK")
            file(COPY_FILE "${root}/soundfont/TimGM6mb.sf2" "${stage}/TIMGM6MB.SF2")
            # An x86-64 program that needs more than the baseline would stop with "CPU ISA level
            # is lower than required" on older processors: refuse to package it.
            find_program(readelf_exe readelf NO_CACHE)
            if(readelf_exe)
                execute_process(COMMAND "${readelf_exe}" -n "${out}/fjones" OUTPUT_VARIABLE notes ERROR_QUIET)
                if(notes MATCHES "x86 ISA needed:[^\n]*x86-64-v[234]")
                    message(FATAL_ERROR "${out}/fjones needs a newer processor than x86-64 baseline: ${notes}")
                endif()
            endif()
            file(COPY_FILE "${out}/fjones" "${stage}/fjones")
            file(CHMOD "${stage}/fjones"
                PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE
                            GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
            set(run_hint "Run ./fjones from this directory. Keep DATA.PAK and TIMGM6MB.SF2 next to it.")
            file(COPY_FILE "${root}/LICENSE" "${stage}/LICENSE")
            copy_text("${root}/soundfont/COPYING.GPL2.txt" "${stage}/TIMGM6MB-LICENSE" LF)
            copy_text("${root}/CREDITS.txt" "${stage}/CREDITS" LF)
            set(readme "${stage}/README")
            set(eol LF)
            set(archive "${folder}.tar.gz")
            set(format gz)
        endif()
        # Gamepad mappings; in the macOS app they are already inside.
        if(NOT target STREQUAL "macos")
            file(COPY "${root}/mods/example" DESTINATION "${stage}/mods")
            file(COPY_FILE "${root}/controllers/gamecontrollerdb.txt" "${stage}/gamecontrollerdb.txt")
        endif()
        copy_text("${root}/controllers/LICENSE" "${stage}/GAMECONTROLLERDB-LICENSE.txt" ${eol})
        write_text("${readme}" ${eol}
            "Frankie Jones 3D ${version} for ${label}"
            ""
            "${run_hint}"
            "Arrows move, Ctrl fires, Space opens doors, Esc opens the menu (Help lists all keys). Alt+Enter: fullscreen."
            "English or Spanish by the system language; -lang es (or en) picks one."
            ""
            "Free software under the GNU GPL v3 (see LICENSE)."
            "Source code: ${source_url}"
            "Uses SDL3 (zlib license, https://libsdl.org), TinySoundFont (MIT), the"
            "TimGM6mb SoundFont (GPL v2, see TIMGM6MB-LICENSE), SDL_GameControllerDB"
            "(zlib, see GAMECONTROLLERDB-LICENSE.txt) and fonts from Freedoom; see CREDITS."
        )
    endif()

    file(REMOVE "${dist}/${archive}")
    if(format STREQUAL "zip")
        set(tar_args cf "${dist}/${archive}" --format=zip)
    else()
        set(tar_args czf "${dist}/${archive}")
    endif()
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E tar ${tar_args} "${folder}"
        WORKING_DIRECTORY "${stage_root}"
        RESULT_VARIABLE result
    )
    if(result)
        message(FATAL_ERROR "Could not create ${archive}")
    endif()
    list(APPEND archives "${archive}")

    # Linux also comes as an AppImage (one file that runs anywhere), made from the
    # stage with appimagetool: FJ_APPIMAGETOOL names it, or it is looked up on PATH.
    # Without it the tar.gz is all there is.
    if(target STREQUAL "linux")
        set(appimagetool "$ENV{FJ_APPIMAGETOOL}")
        if(NOT appimagetool)
            find_program(appimagetool NAMES appimagetool appimagetool-x86_64.AppImage
                         appimagetool-aarch64.AppImage NO_CACHE)
        endif()
        if(appimagetool)
            set(appdir "${stage_root}/AppDir")
            file(REMOVE_RECURSE "${appdir}")
            file(MAKE_DIRECTORY "${appdir}/usr/bin" "${appdir}/usr/share/doc/fjones"
                                "${appdir}/usr/share/icons/hicolor/128x128/apps")
            # The game finds DATA.PAK and the SoundFont next to its own executable.
            foreach(f fjones DATA.PAK TIMGM6MB.SF2 gamecontrollerdb.txt)
                file(COPY "${stage}/${f}" DESTINATION "${appdir}/usr/bin" USE_SOURCE_PERMISSIONS)
            endforeach()
            foreach(f LICENSE TIMGM6MB-LICENSE CREDITS GAMECONTROLLERDB-LICENSE.txt)
                file(COPY_FILE "${stage}/${f}" "${appdir}/usr/share/doc/fjones/${f}")
            endforeach()
            file(COPY_FILE "${root}/art/icon/icon.png" "${appdir}/fjones.png")
            file(COPY_FILE "${root}/art/icon/icon.png" "${appdir}/usr/share/icons/hicolor/128x128/apps/fjones.png")
            # (file(WRITE) with one string: the semicolons of Categories would split the lines
            # of write_text's arguments in two, and appimagetool refuses the file.)
            file(WRITE "${appdir}/fjones.desktop"
"[Desktop Entry]
Type=Application
Name=Frankie Jones 3D
Comment=A first-person 3D game in 320x200 and 256 colors
Exec=fjones
Icon=fjones
Terminal=false
Categories=Game;ActionGame;
")
            write_text("${appdir}/AppRun" LF
                "#!/bin/sh"
                "HERE=\"$(dirname \"$(readlink -f \"$0\")\")\""
                "exec \"$HERE/usr/bin/fjones\" \"$@\""
            )
            file(CHMOD "${appdir}/AppRun" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE
                GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
            if(host_arch MATCHES "^(aarch64|arm64|ARM64)$")
                set(appimage_arch aarch64)
            else()
                set(appimage_arch x86_64)
            endif()
            set(appimage "fjones-${version}-${label}.AppImage")
            file(REMOVE "${dist}/${appimage}")
            # APPIMAGE_EXTRACT_AND_RUN: build machines often have no FUSE.
            execute_process(
                COMMAND "${CMAKE_COMMAND}" -E env ARCH=${appimage_arch} APPIMAGE_EXTRACT_AND_RUN=1
                        "${appimagetool}" --no-appstream "${appdir}" "${dist}/${appimage}"
                RESULT_VARIABLE appimage_result
            )
            if(appimage_result)
                message(WARNING "appimagetool failed (${appimage_result}): no AppImage")
            else()
                list(APPEND archives "${appimage}")
            endif()
        else()
            message(STATUS "No appimagetool (see FJ_APPIMAGETOOL): no AppImage, only the tar.gz")
        endif()
    endif()
endforeach()

file(REMOVE_RECURSE "${dist}/stage")

message(STATUS "Packages in ${dist}:")
foreach(a IN LISTS archives)
    message(STATUS "  ${a}")
endforeach()
