# The PS3 build's programs and package (see cmake/PS3.cmake): fjones.fake.self, which an emulator starts
# with DATA.PAK and the SoundFont beside it (the build folder has them), and the .pkg to install on a
# console that takes homebrew.

function(fj_ps3 target)
    set(tools "$ENV{PS3DEV}/bin")
    set(content_id "UP0001-FJNS00001_00-FRANKIEJONES3D00")
    set(stage "${CMAKE_BINARY_DIR}/pkg")
    set(pkg "${CMAKE_BINARY_DIR}/fjones.pkg")
    set(elf "${CMAKE_BINARY_DIR}/${target}.stripped.elf")
    fj_data_dir(${target} data_dest)
    file(MAKE_DIRECTORY "${stage}/USRDIR")
    add_custom_target(fj_pkg ALL
        COMMAND "${CMAKE_STRIP}" "$<TARGET_FILE:${target}>" -o "${elf}"
        COMMAND "${tools}/sprxlinker" "${elf}"
        COMMAND "${tools}/fself" "${elf}" "${CMAKE_BINARY_DIR}/${target}.fake.self"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${data_dest}/DATA.PAK" "${CMAKE_BINARY_DIR}/DATA.PAK"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/soundfont/TimGM6mb.sf2"
            "${CMAKE_BINARY_DIR}/TIMGM6MB.SF2"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_BINARY_DIR}/DATA.PAK" "${stage}/USRDIR/DATA.PAK"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_BINARY_DIR}/TIMGM6MB.SF2" "${stage}/USRDIR/TIMGM6MB.SF2"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/res/ps3/ICON0.PNG" "${stage}/ICON0.PNG"
        COMMAND "${tools}/make_self_npdrm" "${elf}" "${stage}/USRDIR/EBOOT.BIN" ${content_id}
        COMMAND "${tools}/sfo" --title "Frankie Jones 3D" --appid FJNS00001 -f "${tools}/sfo.xml" "${stage}/PARAM.SFO"
        COMMAND "${tools}/pkg" --contentid ${content_id} "${stage}/" "${pkg}"
        COMMAND "${tools}/package_finalize" "${pkg}"
        BYPRODUCTS "${pkg}"
        VERBATIM)
    add_dependencies(fj_pkg ${target} ${target}_data) # (the pack in place, all of it)
endfunction()
