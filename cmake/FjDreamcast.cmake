# The Dreamcast build (KallistiOS, homebrew): fjones.cdi, a disc image with the program and DATA.PAK, made
# by mkdcdisc (https://gitlab.com/simulant/mkdcdisc; $MKDCDISC, or on the PATH). It boots in an emulator,
# from a disc drive emulator, or burned to a CD-R. With KallistiOS's environ.sh read:
#
#   cmake -S . -B build/dreamcast -G Ninja -DCMAKE_BUILD_TYPE=Release \
#         -DCMAKE_TOOLCHAIN_FILE=$KOS_CMAKE_TOOLCHAIN
#   cmake --build build/dreamcast

function(fj_dreamcast target)
    find_program(FJ_MKDCDISC mkdcdisc HINTS ENV MKDCDISC NAMES_PER_DIR NO_CMAKE_FIND_ROOT_PATH)
    if(DEFINED ENV{MKDCDISC})
        set(FJ_MKDCDISC "$ENV{MKDCDISC}")
    endif()
    if(NOT FJ_MKDCDISC)
        message(FATAL_ERROR "mkdcdisc not found: it makes the disc image (set MKDCDISC to it)")
    endif()
    fj_data_dir(${target} data_dest)
    add_custom_target(fj_cdi ALL
        COMMAND "${FJ_MKDCDISC}" -e "$<TARGET_FILE:${target}>" -f "${data_dest}/DATA.PAK" -o "${CMAKE_BINARY_DIR}/${target}.cdi"
            -n "FRANKIE JONES 3D" -a "KRUSHER" -N --allow-overwrite -v 0
        VERBATIM)
    add_dependencies(fj_cdi ${target} ${target}_data) # (the pack in place, all of it)
endfunction()
