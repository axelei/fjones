# Packs a data directory into DATA.PAK with tools/mkpak.py and places it
# next to the executable (in Contents/Resources of a macOS app bundle).
#
# The pack is the same on every platform, so it can be made once and shared:
# if the environment variable FJ_PAK names a DATA.PAK (a path, relative to
# the source folder if not absolute), that file is copied instead of packing
# again. scripts/package.cmake and the CI make it the first step.

# Where the game looks for its data files: SDL_GetBasePath() is the
# executable's directory, or the bundle's Resources on macOS.
function(fj_data_dir target out_var)
    if(APPLE)
        set(${out_var} "$<TARGET_BUNDLE_CONTENT_DIR:${target}>/Resources" PARENT_SCOPE)
    else()
        set(${out_var} "$<TARGET_FILE_DIR:${target}>" PARENT_SCOPE)
    endif()
endfunction()

find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)

set(FJ_TOOLS_DIR "${CMAKE_CURRENT_LIST_DIR}/../tools")
set(FJ_MKPAK "${FJ_TOOLS_DIR}/mkpak.py")

# Whose spoken lines go in (tools/mkpak.py --voices): "all", or a list such as
# "es,fr". The texts and pictures of every language are always in, and English's
# voices are the game's own. By default the modern platforms (Windows, Linux, macOS
# and the BSDs) carry every language's voices and the others (DOS, web, Android, PSP,
# Vita, 3DS), which are short of space or download time, Spanish's only. Set
# -DFJ_VOICES=... (or the environment variable FJ_VOICES) to change it.
set(FJ_VOICES "" CACHE STRING "Languages whose voices go into DATA.PAK: all, or a list (es,fr); empty is the platform's default")
function(fj_default_voices out_var)
    if(NOT FJ_VOICES STREQUAL "")
        set(${out_var} "${FJ_VOICES}" PARENT_SCOPE)
    elseif(NOT "$ENV{FJ_VOICES}" STREQUAL "")
        set(${out_var} "$ENV{FJ_VOICES}" PARENT_SCOPE)
    elseif(DJGPP OR EMSCRIPTEN OR ANDROID OR PSP OR VITA OR FJ_3DS)
        set(${out_var} "es" PARENT_SCOPE)
    else()
        set(${out_var} "all" PARENT_SCOPE)
    endif()
endfunction()

function(fj_add_data_pak target data_dir)
    file(GLOB_RECURSE data_files CONFIGURE_DEPENDS "${data_dir}/*")
    file(GLOB tool_files CONFIGURE_DEPENDS "${FJ_TOOLS_DIR}/*.py")
    set(pak "${CMAKE_BINARY_DIR}/DATA.PAK")

    set(shared "")
    if(NOT "$ENV{FJ_PAK}" STREQUAL "")
        file(REAL_PATH "$ENV{FJ_PAK}" shared BASE_DIRECTORY "${CMAKE_SOURCE_DIR}")
        if(NOT EXISTS "${shared}")
            message(FATAL_ERROR "FJ_PAK is set to ${shared}, which does not exist")
        endif()
    endif()
    if(shared)
        message(STATUS "Using the DATA.PAK made before: ${shared}")
        add_custom_command(
            OUTPUT "${pak}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${shared}" "${pak}"
            DEPENDS "${shared}"
            COMMENT "Using the shared DATA.PAK"
            VERBATIM
        )
    else()
        fj_default_voices(voices)
        message(STATUS "DATA.PAK voices: ${voices}")
        # Changing the list rebuilds the pack.
        set(voices_stamp "${CMAKE_BINARY_DIR}/voices.txt")
        file(CONFIGURE OUTPUT "${voices_stamp}" CONTENT "${voices}\n" @ONLY)
        add_custom_command(
            OUTPUT "${pak}"
            COMMAND Python3::Interpreter "${FJ_MKPAK}" build "${pak}" "${data_dir}" --voices "${voices}"
            DEPENDS ${tool_files} ${data_files} "${voices_stamp}"
            COMMENT "Packing DATA.PAK"
            VERBATIM
        )
    endif()

    # A separate target (rather than POST_BUILD) so data-only changes still
    # reach the executable's directory without relinking.
    fj_data_dir(${target} dest)
    add_custom_target(${target}_data ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${dest}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${pak}" "${dest}/DATA.PAK"
        DEPENDS "${pak}"
        VERBATIM
    )
    add_dependencies(${target}_data ${target})
endfunction()
