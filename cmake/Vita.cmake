# The PlayStation Vita build (vitasdk): fjones.vpk, to install with VitaShell.
#
#   cmake -S . -B build/vita -G Ninja -DCMAKE_BUILD_TYPE=Release \
#         -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake
#   cmake --build build/vita

include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

function(fj_vita target)
    target_link_libraries(${target} PRIVATE m)
    vita_create_self(${target}.self ${target} UNSAFE)
    vita_create_vpk(${target}.vpk FJNS00001 ${target}.self
        VERSION "00.10"
        NAME "Frankie Jones 3D"
        FILE "${CMAKE_BINARY_DIR}/DATA.PAK" DATA.PAK
        FILE "${CMAKE_CURRENT_SOURCE_DIR}/res/vita/icon0.png" sce_sys/icon0.png
        FILE "${CMAKE_CURRENT_SOURCE_DIR}/res/vita/bg0.png" sce_sys/livearea/contents/bg0.png
        FILE "${CMAKE_CURRENT_SOURCE_DIR}/res/vita/template.xml" sce_sys/livearea/contents/template.xml
    )
    # The pack has to exist before the VPK is cut.
    add_dependencies(${target}.vpk-vpk ${target}_data)
endfunction()
