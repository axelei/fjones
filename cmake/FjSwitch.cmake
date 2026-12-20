# The Nintendo Switch build (devkitPro, homebrew): fjones.nro, to put with DATA.PAK in
# sdmc:/switch/fjones/ and run from the Homebrew Launcher.
#
#   cmake -S . -B build/switch -G Ninja -DCMAKE_BUILD_TYPE=Release \
#         -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
#   cmake --build build/switch

function(fj_switch target)
    nx_generate_nacp(
        OUTPUT "${CMAKE_BINARY_DIR}/${target}.nacp"
        NAME "Frankie Jones 3D"
        AUTHOR "Krusher"
        VERSION "${fj_version_number}"
    )
    nx_create_nro(${target}
        NACP "${CMAKE_BINARY_DIR}/${target}.nacp"
        ICON "${CMAKE_CURRENT_SOURCE_DIR}/res/switch_icon.jpg"
    )
endfunction()
