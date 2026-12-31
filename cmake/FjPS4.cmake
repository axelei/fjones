# The PS4 build's package (see cmake/PS4.cmake): the program signed for homebrew (eboot.bin) and, with
# DATA.PAK, the SoundFont and what a package must have, the .pkg to install. The two modules in sce_module/
# and about/right.sprx are the toolchain's own, taken from its sample.

function(fj_ps4 target)
    set(oo "$ENV{OO_PS4_TOOLCHAIN}")
    set(tools "${oo}/bin/linux")
    set(sample "${oo}/samples/hello_world")
    set(stage "${CMAKE_BINARY_DIR}/pkg")
    set(content_id "IV0000-FJNS00001_00-FRANKIEJONES3D00")
    set(pkg "${CMAKE_BINARY_DIR}/${content_id}.pkg")
    set(app_ver "01.00") # (the PS4's own numbering, for updating an installed package: not the game's version)
    # The packer is a .NET program. With no libicu, the first variable is what lets it run; and it wants
    # OpenSSL 1.1, which newer systems no longer have: FJ_OPENSSL11 is a folder with its libssl.so.1.1 and
    # libcrypto.so.1.1 (by default, one unpacked in ~/fj-toolchains).
    set(env DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1)
    set(ssl "$ENV{FJ_OPENSSL11}")
    if(ssl STREQUAL "")
        set(ssl "$ENV{HOME}/fj-toolchains/libssl1.1/root/usr/lib/x86_64-linux-gnu")
    endif()
    if(EXISTS "${ssl}/libssl.so.1.1")
        list(APPEND env "LD_LIBRARY_PATH=${ssl}")
    endif()
    set(pkgtool ${CMAKE_COMMAND} -E env ${env} "${tools}/PkgTool.Core")
    set(sfo sce_sys/param.sfo)
    fj_data_dir(${target} data_dest)

    set(entries
        "APP_TYPE|Integer|4|1"
        "APP_VER|Utf8|8|${app_ver}"
        "ATTRIBUTE|Integer|4|8388608" # (knows of the PS4 Pro: needed for 4K there)
        "CATEGORY|Utf8|4|gd"
        "CONTENT_ID|Utf8|48|${content_id}"
        "DOWNLOAD_DATA_SIZE|Integer|4|0"
        "SYSTEM_VER|Integer|4|0"
        "TITLE|Utf8|128|Frankie Jones 3D"
        "TITLE_ID|Utf8|12|FJNS00001"
        "VERSION|Utf8|8|${app_ver}")
    set(sfo_commands COMMAND ${pkgtool} sfo_new ${sfo})
    list(LENGTH entries n)
    math(EXPR last "${n} - 1")
    foreach(i RANGE ${last})
        list(GET entries ${i} entry)
        string(REPLACE "|" ";" entry "${entry}")
        list(GET entry 0 key)
        list(GET entry 1 type)
        list(GET entry 2 size)
        list(GET entry 3 value)
        list(APPEND sfo_commands COMMAND ${pkgtool} sfo_setentry ${sfo} ${key} --type ${type} --maxsize ${size}
            --value ${value})
    endforeach()

    set(files eboot.bin sce_sys/about/right.sprx sce_sys/param.sfo sce_sys/icon0.png
        sce_module/libSceFios2.prx sce_module/libc.prx DATA.PAK TIMGM6MB.SF2
        LICENSE.txt CREDITS.txt TIMGM6MB-LICENSE.txt)
    list(JOIN files " " file_list)

    add_custom_target(fj_pkg ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${stage}/sce_sys/about" "${stage}/sce_module"
        COMMAND "${tools}/create-fself" "-in=$<TARGET_FILE:${target}>" "-out=${CMAKE_BINARY_DIR}/${target}.oelf"
            --eboot "${stage}/eboot.bin" --paid 0x3800000000000011
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${sample}/sce_sys/about/right.sprx" sce_sys/about/right.sprx
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${sample}/sce_module/libSceFios2.prx" sce_module/libSceFios2.prx
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${sample}/sce_module/libc.prx" sce_module/libc.prx
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/res/ps4/icon0.png" sce_sys/icon0.png
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${data_dest}/DATA.PAK" DATA.PAK
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/soundfont/TimGM6mb.sf2" TIMGM6MB.SF2
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" LICENSE.txt
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/CREDITS.txt" CREDITS.txt
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/soundfont/COPYING.GPL2.txt" TIMGM6MB-LICENSE.txt
        ${sfo_commands}
        COMMAND "${tools}/create-gp4" -out pkg.gp4 --content-id=${content_id} --files "${file_list}"
        COMMAND ${pkgtool} pkg_build pkg.gp4 "${CMAKE_BINARY_DIR}"
        WORKING_DIRECTORY "${stage}"
        BYPRODUCTS "${pkg}"
        VERBATIM)
    file(MAKE_DIRECTORY "${stage}")
    add_dependencies(fj_pkg ${target} ${target}_data) # (the pack in place, all of it)
endfunction()
