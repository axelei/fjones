# The Wii build (devkitPro, homebrew): boot.dol with what the Homebrew Channel shows (meta.xml, icon.png),
# to put with DATA.PAK in apps/fjones/ on the SD card.
#
#   cmake -S . -B build/wii -G Ninja -DCMAKE_BUILD_TYPE=Release \
#         -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Wii.cmake
#   cmake --build build/wii

function(fj_wii target)
    ogc_create_dol(${target})
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/res/wii/meta.xml.in" "${CMAKE_BINARY_DIR}/meta.xml" @ONLY)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/res/wii/icon.png" "${CMAKE_BINARY_DIR}/icon.png"
        VERBATIM)
    # the Homebrew Channel starts boot.dol
    add_custom_target(fj_boot_dol ALL
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_BINARY_DIR}/${target}.dol" "${CMAKE_BINARY_DIR}/boot.dol"
        VERBATIM)
    add_dependencies(fj_boot_dol ${target})
endfunction()
