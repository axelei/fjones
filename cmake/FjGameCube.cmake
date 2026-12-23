# The GameCube build (devkitPro, homebrew): fjones.iso, a disc image with the program and DATA.PAK
# (tools/make_gcm.py), for Dolphin and the disc drive emulators; and fjones.dol, to start from an SD card.
#
#   cmake -S . -B build/gamecube -G Ninja -DCMAKE_BUILD_TYPE=Release \
#         -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/GameCube.cmake
#   cmake --build build/gamecube

function(fj_gamecube target)
    ogc_create_dol(${target})
    set(loader_dir "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/gc_apploader")
    add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/apploader.bin"
        COMMAND "${CMAKE_C_COMPILER}" -Os -mcpu=750 -meabi -msdata=none -ffreestanding -fno-builtin -nostdlib -static
            -T "${loader_dir}/apploader.ld" -o "${CMAKE_BINARY_DIR}/apploader.elf" "${loader_dir}/apploader.c"
        COMMAND "${CMAKE_OBJCOPY}" -O binary "${CMAKE_BINARY_DIR}/apploader.elf" "${CMAKE_BINARY_DIR}/apploader.bin"
        DEPENDS "${loader_dir}/apploader.c" "${loader_dir}/apploader.ld"
        VERBATIM)
    fj_data_dir(${target} data_dest)
    add_custom_target(fj_iso ALL
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_gcm.py"
            --apploader "${CMAKE_BINARY_DIR}/apploader.bin" --dol "${CMAKE_BINARY_DIR}/${target}.dol"
            --out "${CMAKE_BINARY_DIR}/${target}.iso" "${data_dest}/DATA.PAK"
        DEPENDS "${CMAKE_BINARY_DIR}/apploader.bin"
        VERBATIM)
    add_dependencies(fj_iso ${target} ${target}_data) # (the pack in place, all of it)
endfunction()
