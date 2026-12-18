# The web build: fjones.html, .js, .wasm and .data (the game's files), to be
# served by any web server.
#
#   emcmake cmake -S . -B build/web -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build build/web

function(fj_web target)
    set(web "${CMAKE_CURRENT_SOURCE_DIR}/web")
    set(pak "${CMAKE_BINARY_DIR}/DATA.PAK")
    set(soundfont "${CMAKE_CURRENT_SOURCE_DIR}/soundfont/TimGM6mb.sf2")

    # The pack has to be there before linking, which bundles it.
    add_custom_target(${target}_pak DEPENDS "${pak}")
    add_dependencies(${target} ${target}_pak)

    set_target_properties(${target} PROPERTIES SUFFIX .html)
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS
        "${pak}" "${web}/shell.html" "${web}/pre.js")
    target_link_options(${target} PRIVATE
        "SHELL:--shell-file ${web}/shell.html"
        "SHELL:--pre-js ${web}/pre.js"
        "SHELL:--preload-file ${pak}@/DATA.PAK"
        "SHELL:--preload-file ${soundfont}@/TIMGM6MB.SF2"
        -lidbfs.js
        -lwebsocket.js
        -sALLOW_MEMORY_GROWTH=1
        -sINITIAL_MEMORY=64MB
        -sSTACK_SIZE=1MB
        -sEXPORTED_RUNTIME_METHODS=callMain
        "-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=$addRunDependency,$removeRunDependency,$UTF8ToString"
    )
endfunction()
