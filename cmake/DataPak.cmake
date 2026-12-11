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
        add_custom_command(
            OUTPUT "${pak}"
            COMMAND Python3::Interpreter "${FJ_MKPAK}" build "${pak}" "${data_dir}"
            DEPENDS ${tool_files} ${data_files}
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
