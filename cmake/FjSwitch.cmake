# The Nintendo Switch build (devkitPro, homebrew): fjones.nro, to put with DATA.PAK in
# sdmc:/switch/fjones/ and run from the Homebrew Launcher.
#
#   cmake -S . -B build/switch -G Ninja -DCMAKE_BUILD_TYPE=Release \
#         -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
#   cmake --build build/switch

# The hardware renderer (src/platform/hw_switch.c, deko3d): its shaders are compiled with devkitPro's
# uam and built into the program. Without uam there is no hardware renderer, only the software one.
function(fj_switch_hardware target)
    find_program(fj_uam uam HINTS "$ENV{DEVKITPRO}/tools/bin" NO_CACHE)
    if(NOT fj_uam)
        message(STATUS "uam (the deko3d shader compiler) not found: no hardware renderer on the Switch")
        return()
    endif()
    set(shader_dir "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/switch_shaders")
    set(compiled)
    # the effects' shader exists twice: for a picture of one sample, and (MS) of four (the antialiasing)
    file(READ "${shader_dir}/post_fsh.glsl" post_source)
    string(REPLACE "#version 460" "#version 460\n#define MS 1" post_ms_source "${post_source}")
    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/shaders")
    file(WRITE "${CMAKE_BINARY_DIR}/shaders/postms_fsh.glsl" "${post_ms_source}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${shader_dir}/post_fsh.glsl")
    foreach(name scene_vsh scene_fsh scene_fx_fsh picture_vsh picture_fsh post_fsh postms_fsh)
        if(name MATCHES "_vsh$")
            set(stage vert)
        else()
            set(stage frag)
        endif()
        set(src "${shader_dir}/${name}.glsl")
        if(name STREQUAL "postms_fsh")
            set(src "${CMAKE_BINARY_DIR}/shaders/postms_fsh.glsl")
        endif()
        set(out "${CMAKE_BINARY_DIR}/shaders/${name}.dksh")
        add_custom_command(
            OUTPUT "${out}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/shaders"
            COMMAND "${fj_uam}" -s ${stage} -o "${out}" "${src}"
            DEPENDS "${src}"
            VERBATIM)
        list(APPEND compiled "${out}")
    endforeach()
    set(embedded "${CMAKE_BINARY_DIR}/shaders/hw_shaders.c")
    add_custom_command(
        OUTPUT "${embedded}"
        COMMAND ${CMAKE_COMMAND} "-DOUT=${embedded}" "-DFILES=${compiled}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedShaders.cmake"
        DEPENDS ${compiled} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedShaders.cmake"
        VERBATIM)
    target_sources(${target} PRIVATE src/platform/hw_scene.c src/platform/hw_switch.c "${embedded}")
    target_compile_definitions(${target} PRIVATE FJ_HW)
    target_link_libraries(${target} PRIVATE deko3d)
endfunction()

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
