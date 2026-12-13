# The Nintendo 3DS build (devkitPro): fjones.3dsx, to put with DATA.PAK in
# sdmc:/3ds/fjones/ and run from the Homebrew Launcher.
#
#   cmake -S . -B build/3ds -G Ninja -DCMAKE_BUILD_TYPE=Release \
#         -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/3DS.cmake
#   cmake --build build/3ds

function(fj_3ds target)
    target_link_libraries(${target} PRIVATE citro3d m)
    # The hardware renderer's shader, built in.
    ctr_add_shader_library(hw_shader "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/hw_3ds.v.pica")
    dkp_add_embedded_binary_library(hw_shader_data hw_shader)
    target_link_libraries(${target} PRIVATE hw_shader_data)
    ctr_generate_smdh(
        OUTPUT "${CMAKE_BINARY_DIR}/${target}.smdh"
        NAME "Frankie Jones 3D"
        DESCRIPTION "A 90s shooter in the Doom style"
        AUTHOR "Krusher"
        ICON "${CMAKE_CURRENT_SOURCE_DIR}/res/n3ds_icon.png"
    )
    ctr_create_3dsx(${target}
        SMDH "${CMAKE_BINARY_DIR}/${target}.smdh"
    )
endfunction()
