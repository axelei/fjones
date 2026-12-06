# Packs a data directory into DATA.PAK with tools/mkpak.py and places it
# next to the executable.

find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)

set(FJ_TOOLS_DIR "${CMAKE_CURRENT_LIST_DIR}/../tools")
set(FJ_MKPAK "${FJ_TOOLS_DIR}/mkpak.py")

function(fj_add_data_pak target data_dir)
    file(GLOB_RECURSE data_files CONFIGURE_DEPENDS "${data_dir}/*")
    file(GLOB tool_files CONFIGURE_DEPENDS "${FJ_TOOLS_DIR}/*.py")
    set(pak "${CMAKE_BINARY_DIR}/DATA.PAK")

    add_custom_command(
        OUTPUT "${pak}"
        COMMAND Python3::Interpreter "${FJ_MKPAK}" build "${pak}" "${data_dir}"
        DEPENDS ${tool_files} ${data_files}
        COMMENT "Packing DATA.PAK"
        VERBATIM
    )

    # A separate target (rather than POST_BUILD) so data-only changes still
    # reach the executable's directory without relinking.
    add_custom_target(${target}_data ALL
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${pak}" "$<TARGET_FILE_DIR:${target}>/DATA.PAK"
        DEPENDS "${pak}"
        VERBATIM
    )
    add_dependencies(${target}_data ${target})
endfunction()
