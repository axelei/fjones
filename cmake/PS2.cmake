# The PlayStation 2 build (ps2dev): a disc image, fjones.iso, to start in an
# emulator or load on a console that runs homebrew. SDL3 is built first, with
# the same toolchain (docs/BUILDING.md).
#
#   cmake -S . -B build/ps2 -G Ninja -DCMAKE_BUILD_TYPE=Release \
#         -DCMAKE_TOOLCHAIN_FILE=$PS2DEV/share/ps2dev.cmake -DSDL3_DIR=...
#   cmake --build build/ps2

function(fj_ps2 target)
    # gsKit sets the video mode (src/platform/hw_ps2.c).
    target_include_directories(${target} PRIVATE "$ENV{GSKIT}/include")
    target_link_directories(${target} PRIVATE "$ENV{GSKIT}/lib")
    target_link_libraries(${target} PRIVATE gskit dmakit kbd mouse m)
    # (int32_t is a long here: the game's %d for one is the same size)
    target_compile_options(${target} PRIVATE -Wno-format)
    set_target_properties(${target} PROPERTIES SUFFIX .elf)
    fj_data_dir(${target} data_dest)
    # A target of its own, so that data changes reach the disc too.
    set(card "${CMAKE_BINARY_DIR}/card") # (the memory card browser's title and icon)
    add_custom_target(fj_iso ALL
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_ps2save.py"
            "${card}" "${CMAKE_CURRENT_SOURCE_DIR}/art/icon/icon.png"
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_ps2iso.py"
            "$<TARGET_FILE_DIR:${target}>/fjones.iso" "$<TARGET_FILE:${target}>" "${data_dest}/DATA.PAK"
            "${card}/ICON.SYS" "${card}/FJONES.ICN"
        VERBATIM)
    add_dependencies(fj_iso ${target} ${target}_data) # (the pack in place, all of it)
endfunction()
