# Builds release packages into dist/.
#
#   cmake -P scripts/package.cmake [dos-486dx|dos-pentium|dos-386|windows|linux|macos|all]...
#
# (or scripts/package.cmd / scripts/package.sh, which call this). With no
# target, or "all", it packages everything this machine can build: the host
# platform, plus the DOS builds if the DJGPP cross-compiler is installed.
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
#   dist/fjones-<version>-linux.tar.gz
#   dist/fjones-<version>-macos.tar.gz   Frankie Jones 3D.app, ...

cmake_minimum_required(VERSION 3.25)

get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(dist "${root}/dist")
set(source_url "https://github.com/axelei/fjones")

if(CMAKE_HOST_WIN32)
    set(host windows)
elseif(CMAKE_HOST_APPLE)
    set(host macos)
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

set(targets)
foreach(t IN LISTS requested)
    if(t STREQUAL "all")
        list(APPEND targets ${host})
        if(djgpp_gcc)
            list(APPEND targets dos-486dx dos-pentium dos-386)
        else()
            message(WARNING "DJGPP not found; skipping the DOS packages.")
        endif()
    elseif(t MATCHES "^dos-(486dx|pentium|386)$")
        if(NOT djgpp_gcc)
            message(FATAL_ERROR "DOS needs the DJGPP cross-compiler (set DJGPP_PREFIX).")
        endif()
        list(APPEND targets ${t})
    elseif(t MATCHES "^(windows|linux|macos)$")
        if(NOT t STREQUAL host)
            message(FATAL_ERROR "The ${t} package must be built on ${t} (this is ${host}).")
        endif()
        list(APPEND targets ${t})
    else()
        message(FATAL_ERROR "Unknown target '${t}'. Use dos-486dx, dos-pentium, dos-386, windows, linux, macos or all.")
    endif()
endforeach()
list(REMOVE_DUPLICATES targets)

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

# --- packaging -------------------------------------------------------------

file(MAKE_DIRECTORY "${dist}")
set(archives)

foreach(target IN LISTS targets)
    message(STATUS "=== ${target} (${version})")
    run("${CMAKE_COMMAND}" --preset ${target})
    run("${CMAKE_COMMAND}" --build --preset ${target}-release)

    set(out "${root}/build/${target}/Release")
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
        file(COPY_FILE "${root}/LICENSE" "${stage}/LICENSE.TXT")
        copy_text("${root}/CREDITS.txt" "${stage}/CREDITS.TXT" CRLF)
        # The AWE32 bank in DATA.PAK comes from TimGM6mb (GPL v2).
        copy_text("${root}/soundfont/COPYING.GPL2.txt" "${stage}/GPL2.TXT" CRLF)
        write_text("${stage}/README.TXT" CRLF
            "Frankie Jones 3D ${version} for MS-DOS"
            ""
            ${warning}
            "Requirements: ${cpu} or better, VGA, a DPMI host (CWSDPMI.EXE is included)."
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
            "Free software under the GNU GPL v3 (see LICENSE.TXT)."
            "Source code: ${source_url}"
            "Fonts from Freedoom, CWSDPMI by Charles W. Sandmann: see CREDITS.TXT."
        )
        set(archive "fjones-${version}-${target}.zip")
        set(format zip)
    else()
        set(folder "fjones-${version}-${target}")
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
        elseif(target STREQUAL "windows")
            file(COPY_FILE "${out}/DATA.PAK" "${stage}/DATA.PAK")
            file(COPY_FILE "${root}/soundfont/TimGM6mb.sf2" "${stage}/TIMGM6MB.SF2")
            copy_text("${root}/soundfont/COPYING.GPL2.txt" "${stage}/TIMGM6MB-LICENSE.txt" CRLF)
            file(COPY_FILE "${out}/fjones.exe" "${stage}/fjones.exe")
            file(COPY_FILE "${root}/LICENSE" "${stage}/LICENSE.txt")
            copy_text("${root}/CREDITS.txt" "${stage}/CREDITS.txt" CRLF)
            set(readme "${stage}/README.txt")
            set(eol CRLF)
            set(run_hint "Run fjones.exe. Keep DATA.PAK and TIMGM6MB.SF2 next to it.")
            set(archive "${folder}.zip")
            set(format zip)
        else()
            file(COPY_FILE "${out}/DATA.PAK" "${stage}/DATA.PAK")
            file(COPY_FILE "${root}/soundfont/TimGM6mb.sf2" "${stage}/TIMGM6MB.SF2")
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
            file(COPY_FILE "${root}/controllers/gamecontrollerdb.txt" "${stage}/gamecontrollerdb.txt")
        endif()
        copy_text("${root}/controllers/LICENSE" "${stage}/GAMECONTROLLERDB-LICENSE.txt" ${eol})
        write_text("${readme}" ${eol}
            "Frankie Jones 3D ${version} for ${target}"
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
endforeach()

file(REMOVE_RECURSE "${dist}/stage")

message(STATUS "Packages in ${dist}:")
foreach(a IN LISTS archives)
    message(STATUS "  ${a}")
endforeach()
