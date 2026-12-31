# The PlayStation Vita build (vitasdk): fjones.vpk, to install with VitaShell.
#
#   cmake -S . -B build/vita -G Ninja -DCMAKE_BUILD_TYPE=Release \
#         -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake
#   cmake --build build/vita

include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

function(fj_vita target)
    # The Vita wants MM.mm: 0.4.0 is 00.40.
    set(fj_vita_major "00${PROJECT_VERSION_MAJOR}")
    string(LENGTH "${fj_vita_major}" fj_len)
    math(EXPR fj_from "${fj_len} - 2")
    string(SUBSTRING "${fj_vita_major}" ${fj_from} 2 fj_vita_major)
    set(fj_vita_minor "${PROJECT_VERSION_MINOR}0")
    string(SUBSTRING "${fj_vita_minor}" 0 2 fj_vita_minor)
    set(fj_vita_version "${fj_vita_major}.${fj_vita_minor}")
    # The hardware renderer (src/platform/hw_vita.c).
    # vita-elf-create writes the system's tables between the code and the data: without
    # room kept there, whether it fits depends on where the code happens to end.
    target_link_options(${target} PRIVATE -Wl,--defsym=__sce_headroom=0x4000)
    target_link_libraries(${target} PRIVATE vita2d SceGxm_stub SceDisplay_stub SceCommonDialog_stub SceSysmodule_stub SceNet_stub SceNetCtl_stub m)
    vita_create_self(${target}.self ${target} UNSAFE)
    set(fj_vita_id FJNS00001)
    if(FJ_TEST_DIR)
        set(fj_vita_id FJHW00001) # beside the real one, not over it
    endif()
    vita_create_vpk(${target}.vpk ${fj_vita_id} ${target}.self
        VERSION "${fj_vita_version}"
        NAME "Frankie Jones 3D"
        FILE "${CMAKE_BINARY_DIR}/DATA.PAK" DATA.PAK
        FILE "${CMAKE_CURRENT_SOURCE_DIR}/soundfont/TimGM6mb.sf2" TIMGM6MB.SF2
        FILE "${CMAKE_CURRENT_SOURCE_DIR}/soundfont/COPYING.GPL2.txt" TIMGM6MB-LICENSE.txt
        FILE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" LICENSE.txt
        FILE "${CMAKE_CURRENT_SOURCE_DIR}/CREDITS.txt" CREDITS.txt
        FILE "${CMAKE_CURRENT_SOURCE_DIR}/licenses/NEWLIB.txt" NEWLIB-LICENSE.txt
        FILE "${CMAKE_CURRENT_SOURCE_DIR}/res/vita/icon0.png" sce_sys/icon0.png
        FILE "${CMAKE_CURRENT_SOURCE_DIR}/res/vita/bg0.png" sce_sys/livearea/contents/bg0.png
        FILE "${CMAKE_CURRENT_SOURCE_DIR}/res/vita/template.xml" sce_sys/livearea/contents/template.xml
    )
    # The pack has to exist before the VPK is cut.
    add_dependencies(${target}.vpk-vpk ${target}_data)
endfunction()
