# The PlayStation Portable build (pspdev): an EBOOT.PBP to put, with DATA.PAK,
# in ms0:/PSP/GAME/fjones/.
#
#   cmake -S . -B build/psp -G Ninja -DCMAKE_BUILD_TYPE=Release \
#         -DCMAKE_TOOLCHAIN_FILE=$PSPDEV/psp/share/pspdev.cmake
#   cmake --build build/psp

function(fj_psp target)
    # All the memory the system leaves (the module's heap is its default
    # 64 KB otherwise); see src/platform/plat_sdl3.c.
    # pspdebug: the exception handler (src/platform/crash_psp.c).
    target_link_libraries(${target} PRIVATE pspdebug pspgu pspdisplay pspge pspctrl pspsascore pspaudio psputility m c pspuser pspkernel pspnet pspnet_inet pspnet_apctl pspnet_resolver pspnet_adhoc pspnet_adhocctl pspnet_adhocmatching)
    create_pbp_file(
        TARGET ${target}
        TITLE "Frankie Jones 3D"
        ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/res/psp_icon0.png"
        BUILD_PRX
    )
endfunction()
