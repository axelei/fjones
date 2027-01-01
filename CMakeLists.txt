cmake_minimum_required(VERSION 3.24)

project(fjones VERSION 0.8.0 LANGUAGES C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
if(EMSCRIPTEN)
    set(CMAKE_C_EXTENSIONS ON) # SDL's JavaScript snippets need the GNU dialect
endif()
if(PS2)
    set(CMAKE_C_EXTENSIONS ON) # ps2sdk's headers are written in GNU's C
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# x86-64 programs for Linux and the BSDs run on any x86-64 processor, not only on the
# newer ones: some distributions' compilers aim at x86-64-v2 or v3 unless told
# otherwise (the 0.4.1 Linux package stopped on a quad core Intel with "CPU ISA
# level is lower than required"). SDL, built along with the game, gets the flags too;
# it picks its AVX and SSE code at run time.
option(FJ_BASELINE_CPU "Compile for any x86-64 processor, whatever the compiler's default" ON)
if(FJ_BASELINE_CPU AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$"
   AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC AND NOT APPLE AND NOT ANDROID
   AND NOT EMSCRIPTEN AND NOT DJGPP)
    string(APPEND CMAKE_C_FLAGS " -march=x86-64 -mtune=generic")
endif()

# DJGPP is set by cmake/djgpp-toolchain.cmake; the 3DS toolchain names its system.
set(FJ_3DS OFF)
if(CMAKE_SYSTEM_NAME STREQUAL "Nintendo3DS")
    set(FJ_3DS ON)
endif()
set(FJ_SWITCH OFF)
if(CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch")
    set(FJ_SWITCH ON)
endif()
set(FJ_OGC OFF)
if(CMAKE_SYSTEM_NAME STREQUAL "NintendoWii" OR CMAKE_SYSTEM_NAME STREQUAL "NintendoGameCube")
    set(FJ_OGC ON)
endif()
set(FJ_DC OFF)
if(CMAKE_SYSTEM_NAME STREQUAL "dreamcast")
    set(FJ_DC ON)
endif()
if(DJGPP)
    set(FJ_PLATFORM dos)
elseif(FJ_SWITCH)
    set(FJ_PLATFORM switch) # (no SDL: its Switch port is under NDA)
elseif(FJ_OGC)
    set(FJ_PLATFORM ogc) # (no SDL: its own layer)
elseif(FJ_DC)
    set(FJ_PLATFORM dc) # (no SDL: its own layer)
elseif(PS3)
    set(FJ_PLATFORM ps3) # (no SDL: its own layer)
elseif(PS4)
    set(FJ_PLATFORM ps4) # (no SDL: its own layer)
else()
    set(FJ_PLATFORM sdl3)
endif()

set(fj_sources
    src/main.c
    src/game.c
    src/gfx.c
    src/image.c
    src/font.c
    src/lang.c
    src/music.c
    src/profile.c
    src/opl_synth.c
    src/sound.c
    src/frankie.c
    src/scores.c
    src/achievements.c
    src/input.c
    src/font8x8.c
    src/pak.c
    src/mods.c
    src/modrules.c
    src/zone.c
    src/tables.c
    src/level.c
    src/hud.c
    src/split.c
    src/automap.c
    src/menu.c
    src/padicons.c
    src/r_main.c
    src/r_scene.c
    src/r_bsp.c
    src/r_segs.c
    src/r_plane.c
    src/r_marks.c
    src/p_marks.c
    src/p_fx.c
    src/p_ambient.c
    src/r_weather.c
    src/r_things.c
    src/r_draw.c
    src/r_data.c
    src/p_mobj.c
    src/p_map.c
    src/p_saveg.c
    src/p_spec.c
    src/p_user.c
    src/p_weapon.c
    src/p_shoot.c
    src/p_antilag.c
    src/p_enemy.c
    src/net_msg.c
    src/net_chan.c
    src/net_proto.c
    src/net_frame.c
    src/net_world.c
    src/net_events.c
    src/net_server.c
    src/bots.c
    src/net_client.c
    src/net_guest.c
    src/net_udp.c
    src/net_upnp.c
    src/textpad.c
    src/platform/net_hh.c
    src/net_ws.c
    src/net_browse.c
    src/platform/plat_${FJ_PLATFORM}.c
    # The tests and the benchmark: in every build, as the test tools run the release ones.
    src/test/test_main.c
    src/test/game_tests.c
)
if(FJ_PLATFORM STREQUAL "dos")
    list(APPEND fj_sources src/platform/snd_sb.c src/platform/snd_isa.c src/platform/snd_wss.c src/platform/snd_pas.c src/platform/snd_gus.c
         src/platform/gus.c src/platform/mus_gus.c src/platform/mus_mt32.c src/platform/awe_sbk.c
         src/platform/snd_speaker.c src/platform/clock_dos.c src/platform/net_ipx.c src/platform/net_serial.c src/platform/net_link_dos.c src/platform/dos_banner.c) # the cards' drivers
endif()
# The consoles with one audio output of their own share the mixing of sound and music (audio_mixed.h).
if(FJ_PLATFORM STREQUAL "switch" OR FJ_PLATFORM STREQUAL "ogc" OR FJ_PLATFORM STREQUAL "ps3" OR FJ_PLATFORM STREQUAL "ps4" OR FJ_PLATFORM STREQUAL "dc")
    list(APPEND fj_sources src/platform/mus_mixed.c src/platform/snd_mixed.c src/platform/audio_mixed.c
         src/platform/audio_${FJ_PLATFORM}.c)
else()
    list(APPEND fj_sources src/platform/mus_${FJ_PLATFORM}.c src/platform/snd_${FJ_PLATFORM}.c)
endif()
# Music on the sound chip of the consoles that have one worth using (wave_synth.h).
if(FJ_PLATFORM STREQUAL "dc" OR FJ_PLATFORM STREQUAL "ogc")
    set(fj_wave ${FJ_PLATFORM})
elseif(PS2)
    set(fj_wave ps2)
elseif(NINTENDO_3DS)
    set(fj_wave 3ds)
elseif(PSP)
    set(fj_wave psp)
endif()
if(fj_wave)
    list(APPEND fj_sources src/wave_synth.c src/platform/mus_wave.c src/platform/wave_${fj_wave}.c)
endif()
if(PS2)
    # The sound chip's module for the I/O processor, carried in the program (wave_ps2.c).
    set(iop "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/ps2iop")
    add_custom_command(OUTPUT fjspu_irx.c
        COMMAND make -C "${iop}" "IOP_BIN=${CMAKE_CURRENT_BINARY_DIR}/fjspu.irx"
                "IOP_OBJS_DIR=${CMAKE_CURRENT_BINARY_DIR}/iop/"
        COMMAND "$ENV{PS2SDK}/bin/bin2c" fjspu.irx fjspu_irx.c fjspu_irx
        DEPENDS "${iop}/fjspu.c" "${iop}/fjspu.h" "${iop}/imports.lst" "${iop}/irx_imports.h" "${iop}/Makefile"
        VERBATIM)
    list(APPEND fj_sources "${CMAKE_CURRENT_BINARY_DIR}/fjspu_irx.c")
    # The USB keyboard's and mouse's drivers, ps2sdk's own.
    foreach(irx usbd ps2kbd ps2mouse)
        add_custom_command(OUTPUT ${irx}_irx.c
            COMMAND "$ENV{PS2SDK}/bin/bin2c" "$ENV{PS2SDK}/iop/irx/${irx}.irx" ${irx}_irx.c ${irx}_irx
            VERBATIM)
        list(APPEND fj_sources "${CMAKE_CURRENT_BINARY_DIR}/${irx}_irx.c")
    endforeach()
endif()
if(ANDROID)
    # The app's activity loads this as libmain.so (and SDL as libSDL3.so).
    add_library(fjones SHARED ${fj_sources})
    set_target_properties(fjones PROPERTIES OUTPUT_NAME main)
else()
    add_executable(fjones ${fj_sources})
endif()
# The version shown on the title screen: $FJ_VERSION if set when configuring
# (CI sets it to the tag being released; a leading "v" is dropped), else the
# project's above.
set(fj_version "${PROJECT_VERSION}")
if(NOT "$ENV{FJ_VERSION}" STREQUAL "")
    string(REGEX REPLACE "^[vV]([0-9])" "\\1" fj_version "$ENV{FJ_VERSION}")
    string(REGEX REPLACE "[^A-Za-z0-9._+-]" "-" fj_version "${fj_version}")
endif()
# macOS wants numbers only.
set(fj_version_number "${PROJECT_VERSION}")
if(fj_version MATCHES "^[0-9]+(\\.[0-9]+)*")
    set(fj_version_number "${CMAKE_MATCH_0}")
endif()
message(STATUS "Frankie Jones 3D version ${fj_version}")
target_compile_definitions(fjones PRIVATE FJ_VERSION="${fj_version}")

# The play-test bot (src/test/playbot.c, tools/playbot_routes.py): a developer tool, never in a release.
option(FJ_PLAYBOT "Build the play-test bot, started with -playbot (developer builds only)" OFF)
if(FJ_PLAYBOT)
    target_sources(fjones PRIVATE src/test/playbot.c src/test/botnav.c)
    target_compile_definitions(fjones PRIVATE FJ_PLAYBOT)
endif()

target_include_directories(fjones PRIVATE src)

# sin/tan/atan for the lookup tables.
if(DJGPP OR (UNIX AND NOT APPLE))
    target_link_libraries(fjones PRIVATE m)
endif()

# The inner drawing loops in assembly, where the processor and the compiler
# allow: DOS, and x86-64 with GCC or Clang (not Android: its libraries are
# position independent, which the assembly isn't). Everything else (macOS, ARM,
# MSVC) draws with the C versions in src/r_draw.c.
option(FJ_ASM "Draw with the x86 assembly loops where the target allows" ON)
set(fj_asm_target OFF)
if(DJGPP)
    set(fj_asm_target ON)
elseif(NOT MSVC AND NOT APPLE AND NOT ANDROID AND CMAKE_SIZEOF_VOID_P EQUAL 8
       AND NOT PS3 AND NOT PS4 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    set(fj_asm_target ON)
endif()
if(FJ_ASM AND fj_asm_target)
    enable_language(ASM)
    target_sources(fjones PRIVATE src/r_draw_x86.S)
    target_compile_definitions(fjones PRIVATE FJ_ASM)
endif()

include(DataPak)
fj_add_data_pak(fjones "${CMAKE_CURRENT_SOURCE_DIR}/data")

if(MSVC)
    target_compile_options(fjones PRIVATE /W4)
else()
    target_compile_options(fjones PRIVATE -Wall -Wextra)
endif()

# The network tests (-testnet, -testhost, ...) are some 40 KB of a program that has 8 MB on a DOS PC: left out of
# DOS builds unless asked for (tools/test_net_dos.py builds its own with this on).
# Nothing in the network code is fast, and a DOS PC has 8 MB: it is compiled for size.
if(FJ_PLATFORM STREQUAL "dos")
    set_source_files_properties(
        src/net_msg.c src/net_chan.c src/net_proto.c src/net_frame.c src/net_world.c src/net_events.c
        src/net_server.c src/bots.c src/net_client.c src/net_guest.c src/net_browse.c src/textpad.c src/p_antilag.c
        src/platform/net_ipx.c src/platform/net_serial.c src/platform/net_link_dos.c
        PROPERTIES COMPILE_OPTIONS "-Os")
    # Nor in the menus, saved games, the game's flow or setting up sound cards: some 100 KB of room for levels.
    # (Nothing here runs for every pixel or every monster.)
    set_source_files_properties(
        src/game.c src/menu.c src/p_saveg.c src/automap.c src/mods.c src/modrules.c
        src/lang.c src/padicons.c src/platform/mus_dos.c src/platform/mus_gus.c src/platform/awe_sbk.c
        src/platform/snd_sb.c src/platform/hw_voodoo.c src/test/game_tests.c src/test/test_main.c
        PROPERTIES COMPILE_OPTIONS "-Os")
endif()
option(FJ_DOS_NET_TESTS "DOS: build the network tests in" OFF)
if(FJ_PLATFORM STREQUAL "dos" AND NOT FJ_DOS_NET_TESTS)
    target_compile_definitions(fjones PRIVATE FJ_NO_NET_TESTS)
else()
    target_sources(fjones PRIVATE src/test/net_sim.c src/test/net_test.c)
endif()

if(FJ_PLATFORM STREQUAL "dos")
    include(CWSDPMI)
    target_compile_definitions(fjones PRIVATE FJ_PLATFORM_DOS)
    # The processor the code is compiled for: i486 runs on anything from a
    # 486DX up; pentium (the dos-pentium preset) only on a Pentium or later;
    # i386 (the dos-386 preset, for fun more than for playing) on a 386 too.
    set(FJ_DOS_CPU "i486" CACHE STRING "CPU the DOS build is for: i386, i486 or pentium")
    set_property(CACHE FJ_DOS_CPU PROPERTY STRINGS i386 i486 pentium)
    target_compile_options(fjones PRIVATE -march=${FJ_DOS_CPU} -mtune=${FJ_DOS_CPU})
    # gnu99 lets the x87 keep doubles at 80 bits in registers, so a value can
    # compare unequal to its own stored copy (p_use_lines looped forever).
    target_compile_options(fjones PRIVATE -fexcess-precision=standard)
    if(FJ_DOS_CPU STREQUAL "i386")
        # A 386SX has no maths coprocessor: DJGPP's emulator stands in
        # (and stays out of the way if there is a 387).
        target_link_libraries(fjones PRIVATE emu)
        # Provided as it is: the game says so itself.
        target_compile_definitions(fjones PRIVATE FJ_BEST_EFFORT)
        # Emulated, the sine and tangent tables would take minutes to
        # compute as the game starts: they are computed here instead.
        set(tables "${CMAKE_CURRENT_BINARY_DIR}/generated/tables_baked.h")
        add_custom_command(OUTPUT "${tables}"
            COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tools/build_tables.py" "${tables}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/build_tables.py"
            VERBATIM)
        target_sources(fjones PRIVATE "${tables}")
        target_include_directories(fjones PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
        target_compile_definitions(fjones PRIVATE FJ_BAKED_TABLES)
    endif()
    # DJGPP hides its DOS-specific API (inportb, uclock, ...) in strict ANSI mode.
    # Its linker always writes a lowercase ".exe"; DOS shows it as FJONES.EXE.
    set_target_properties(fjones PROPERTIES
        C_EXTENSIONS ON
        OUTPUT_NAME FJONES
        SUFFIX .exe
    )
    fj_copy_cwsdpmi(fjones)
    # The stack: DJGPP's default is 512 KB, and the deepest the game goes (boot, all 32 levels, saving and
    # loading, a network game) is about 29 KB. 256 KB keeps a wide margin and gives 256 KB back to the
    # program. The size lives in the program's stub, which stubedit sets.
    get_filename_component(fj_gcc_dir "${CMAKE_C_COMPILER}" DIRECTORY)
    find_program(FJ_STUBEDIT stubedit HINTS "${fj_gcc_dir}/../i586-pc-msdosdjgpp/bin" "${fj_gcc_dir}")
    if(FJ_STUBEDIT)
        add_custom_command(TARGET fjones POST_BUILD
            COMMAND "${FJ_STUBEDIT}" "$<TARGET_FILE:fjones>" minstack=256k
            VERBATIM)
    else()
        message(WARNING "stubedit not found: the DOS program keeps DJGPP's 512 KB stack")
    endif()
    # 3dfx Voodoo cards (not the 386 build): the driver, GLIDE\*.DXE next to
    # the game, is loaded at run time and is not part of this repository.
    if(NOT FJ_DOS_CPU STREQUAL "i386")
        target_sources(fjones PRIVATE src/platform/hw_scene.c src/platform/hw_voodoo.c)
        target_compile_definitions(fjones PRIVATE FJ_HW)
    endif()
    target_sources(fjones PRIVATE src/platform/crash_dos.c)
    target_compile_definitions(fjones PRIVATE FJ_CRASH_REPORT)
elseif(FJ_SWITCH)
    # The emulated FM chips (see mus_mixed.c): other people's code, built without warnings of its own.
    set(fj_chips src/third_party/emu8950.c src/third_party/emuadpcm.c)
    target_sources(fjones PRIVATE ${fj_chips})
    set_source_files_properties(${fj_chips} PROPERTIES COMPILE_OPTIONS "-w")
    target_compile_definitions(fjones PRIVATE FJ_PLATFORM_SWITCH)
    target_link_libraries(fjones PRIVATE m)
    fj_data_dir(fjones data_dest)
    add_custom_command(TARGET fjones POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/soundfont/TimGM6mb.sf2" "${data_dest}/TIMGM6MB.SF2"
        VERBATIM)
    # For a test build (like the other consoles': see FJ_TEST_DIR below): the level test plays by itself.
    set(FJ_TEST_DIR "" CACHE STRING "Console test build: the folder for its files")
    if(FJ_TEST_DIR)
        target_compile_definitions(fjones PRIVATE "FJ_TEST_DIR=\"${FJ_TEST_DIR}\"")
    endif()
    include(FjSwitch)
    fj_switch_hardware(fjones)
    fj_switch(fjones)
elseif(FJ_OGC)
    set(fj_chips src/third_party/emu8950.c src/third_party/emuadpcm.c)
    target_sources(fjones PRIVATE ${fj_chips})
    set_source_files_properties(${fj_chips} PROPERTIES COMPILE_OPTIONS "-w")
    target_compile_definitions(fjones PRIVATE FJ_PLATFORM_OGC)
    # The hardware renderer (GX; see src/platform/hw.h): off until the option turns it on.
    target_sources(fjones PRIVATE src/platform/hw_scene.c src/platform/hw_ogc.c)
    target_compile_definitions(fjones PRIVATE FJ_HW)
    if(CMAKE_SYSTEM_NAME STREQUAL "NintendoGameCube")
        # 24 MB of memory: no SoundFont, which would take half of it.
        target_compile_definitions(fjones PRIVATE FJ_NO_SOUNDFONT)
        target_sources(fjones PRIVATE src/platform/gc_disc.c src/platform/gc_card.c src/platform/lz.c)
        target_link_libraries(fjones PRIVATE asnd fat bba ogc m)
    else()
        target_link_libraries(fjones PRIVATE asnd wiikeyboard wiiuse bte fat ogc m)
    endif()
    set(FJ_TEST_DIR "" CACHE STRING "Console test build: the folder for its files")
    if(FJ_TEST_DIR)
        target_compile_definitions(fjones PRIVATE "FJ_TEST_DIR=\"${FJ_TEST_DIR}\"")
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "NintendoGameCube")
        include(FjGameCube)
        fj_gamecube(fjones)
    else()
        fj_data_dir(fjones data_dest)
        add_custom_command(TARGET fjones POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/soundfont/TimGM6mb.sf2" "${data_dest}/TIMGM6MB.SF2"
            VERBATIM)
        include(FjWii)
        fj_wii(fjones)
    endif()
elseif(FJ_DC)
    set(fj_chips src/third_party/emu8950.c src/third_party/emuadpcm.c)
    target_sources(fjones PRIVATE ${fj_chips} src/platform/dc_vmu.c src/platform/lz.c)
    # The hardware renderer (the PowerVR chip; see src/platform/hw.h): off until the option turns it on.
    target_sources(fjones PRIVATE src/platform/hw_scene.c src/platform/hw_dc.c)
    target_compile_definitions(fjones PRIVATE FJ_HW)
    set_source_files_properties(${fj_chips} PROPERTIES COMPILE_OPTIONS "-w")
    # 16 MB of memory: no SoundFont.
    target_compile_definitions(fjones PRIVATE FJ_PLATFORM_DC FJ_NO_SOUNDFONT)
    # KallistiOS's headers are written in GNU's C: for the files that include them. (The game's own stay
    # in C99, where the system's names don't meet them.)
    set_source_files_properties(src/platform/plat_dc.c src/platform/audio_dc.c src/platform/dc_vmu.c
        src/platform/hw_dc.c src/net_udp.c src/platform/net_hh.c PROPERTIES COMPILE_OPTIONS "-std=gnu99")
    # (int32_t is a long here: the game's %d for one is the same size)
    target_compile_options(fjones PRIVATE -Wno-format)
    target_link_libraries(fjones PRIVATE m)
    set(FJ_TEST_DIR "" CACHE STRING "Console test build: the folder for its files")
    if(FJ_TEST_DIR)
        target_compile_definitions(fjones PRIVATE "FJ_TEST_DIR=\"${FJ_TEST_DIR}\"")
    endif()
    include(FjDreamcast)
    fj_dreamcast(fjones)
elseif(PS3)
    set(fj_chips src/third_party/emu8950.c src/third_party/emuadpcm.c)
    target_sources(fjones PRIVATE ${fj_chips})
    set_source_files_properties(${fj_chips} PROPERTIES COMPILE_OPTIONS "-w")
    target_compile_definitions(fjones PRIVATE FJ_PLATFORM_PS3)
    # The hardware renderer (the RSX; see src/platform/hw.h): off until the option turns it on.
    set(shader_dir "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/ps3_shaders")
    set(rsx_cgc "$ENV{PS3DEV}/bin/rsx-cgc")
    set(vpo "${CMAKE_CURRENT_BINARY_DIR}/view_vp.vpo")
    set(fpo "${CMAKE_CURRENT_BINARY_DIR}/view_fp.fpo")
    set(embedded "${CMAKE_CURRENT_BINARY_DIR}/ps3_shaders.c")
    set(compiled "${vpo}" "${fpo}")
    add_custom_command(OUTPUT "${embedded}"
        COMMAND "${rsx_cgc}" -quiet -profile rsx_vp -bin -o "${vpo}" "${shader_dir}/view_vp.vcg"
        COMMAND "${rsx_cgc}" -quiet -profile rsx_fp -bin -o "${fpo}" "${shader_dir}/view_fp.fcg"
        COMMAND ${CMAKE_COMMAND} "-DOUT=${embedded}" "-DFILES=${compiled}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedShaders.cmake"
        DEPENDS "${shader_dir}/view_vp.vcg" "${shader_dir}/view_fp.fcg"
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedShaders.cmake"
        VERBATIM)
    target_sources(fjones PRIVATE src/platform/hw_scene.c src/platform/hw_ps3.c "${embedded}")
    target_compile_definitions(fjones PRIVATE FJ_HW)
    target_include_directories(fjones PRIVATE src/platform/ps3) # (a header its C library lacks)
    # PSL1GHT's headers are written in GNU's C: for the files that include them.
    set_source_files_properties(src/platform/plat_ps3.c src/platform/audio_ps3.c src/platform/hw_ps3.c src/net_udp.c src/platform/net_hh.c
        PROPERTIES COMPILE_OPTIONS "-std=gnu99")
    target_link_libraries(fjones PRIVATE rsx gcm_sys io sysutil audio net sysmodule rt lv2 m)
    set(FJ_TEST_DIR "" CACHE STRING "Console test build: the folder for its files")
    if(FJ_TEST_DIR)
        target_compile_definitions(fjones PRIVATE "FJ_TEST_DIR=\"${FJ_TEST_DIR}\"")
    endif()
    include(FjPS3)
    fj_ps3(fjones)
elseif(PS4)
    set(fj_chips src/third_party/emu8950.c src/third_party/emuadpcm.c)
    target_sources(fjones PRIVATE ${fj_chips})
    set_source_files_properties(${fj_chips} PROPERTIES COMPILE_OPTIONS "-w")
    target_compile_definitions(fjones PRIVATE FJ_PLATFORM_PS4)
    # (the sockets' headers, like the consoles' others, are written in GNU's C)
    set_source_files_properties(src/net_udp.c src/platform/net_hh.c PROPERTIES COMPILE_OPTIONS "-std=gnu99")
    # The hardware renderer: off until the option turns it on. Its OpenGL ES is the PS4GL_GNM driver's (C++).
    enable_language(CXX)
    set(ps4gl src/third_party/ps4gl/ps4gl.cpp)
    target_sources(fjones PRIVATE src/platform/hw_scene.c src/platform/hw_ps4.c ${ps4gl})
    set_source_files_properties(${ps4gl} PROPERTIES COMPILE_OPTIONS "-std=c++17;-D_GNU_SOURCE;-w")
    set_source_files_properties(src/platform/hw_ps4.c PROPERTIES COMPILE_OPTIONS "-std=gnu99")
    target_include_directories(fjones PRIVATE src/third_party/ps4gl)
    target_compile_definitions(fjones PRIVATE FJ_HW)
    target_link_libraries(fjones PRIVATE c++ c++abi c kernel SceVideoOut SceGnmDriver ScePad SceUserService SceAudioOut
        SceSystemService)
    include(FjPS4)
    fj_ps4(fjones)
else()
    # The emulated FM chips (see mus_sdl3.c): other people's code, built
    # without warnings of its own.
    set(fj_chips src/third_party/emu8950.c src/third_party/emuadpcm.c)
    target_sources(fjones PRIVATE ${fj_chips})
    set_source_files_properties(${fj_chips}
        PROPERTIES COMPILE_OPTIONS "$<IF:$<C_COMPILER_ID:MSVC>,/w,-w>")
    include(SDL3)
    target_compile_definitions(fjones PRIVATE FJ_PLATFORM_SDL3)
    target_link_libraries(fjones PRIVATE SDL3::SDL3)
    # The hardware renderer (SDL_GPU: Vulkan, Metal), for the desktop and Android
    # builds. Shaders: shaders/, built by tools/build_shaders.py.
    if(FJ_WINXP) # old cards: OpenGL 1.1 instead (cmake/WindowsXP.cmake)
        target_sources(fjones PRIVATE src/platform/hw_scene.c src/platform/hw_gl1.c)
        target_compile_definitions(fjones PRIVATE FJ_HW FJ_WINXP)
        target_link_libraries(fjones PRIVATE opengl32)
    elseif(NOT EMSCRIPTEN AND NOT PSP AND NOT VITA AND NOT FJ_3DS AND NOT PS2)
        target_sources(fjones PRIVATE src/platform/gpu.c)
        target_compile_definitions(fjones PRIVATE FJ_GPU)
        # The compiled shaders are committed: say so if the sources have changed since.
        file(GLOB FJ_SHADER_SRC "${CMAKE_SOURCE_DIR}/shaders/*.vert" "${CMAKE_SOURCE_DIR}/shaders/*.frag")
        list(SORT FJ_SHADER_SRC)
        set(FJ_SHADER_TEXT "")
        foreach(f ${FJ_SHADER_SRC})
            file(READ ${f} t)
            string(REPLACE "\r\n" "\n" t "${t}")
            string(APPEND FJ_SHADER_TEXT "${t}")
        endforeach()
        string(SHA256 FJ_SHADER_HASH "${FJ_SHADER_TEXT}")
        file(STRINGS "${CMAKE_SOURCE_DIR}/src/platform/gpu_shaders.h" FJ_SHADER_LINE REGEX "^/\\* sources: ")
        if(NOT FJ_SHADER_LINE MATCHES "${FJ_SHADER_HASH}")
            message(WARNING "shaders/ changed since src/platform/gpu_shaders.h was made: run python tools/build_shaders.py")
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${FJ_SHADER_SRC})
        if(NOT MSVC)
            target_link_libraries(fjones PRIVATE m)
        endif()
    endif()
    if(WIN32)
        target_link_libraries(fjones PRIVATE winmm psapi ws2_32)
        # A message box and a log file if the game crashes.
        target_sources(fjones PRIVATE src/platform/crash_win.c src/platform/mem_win.c src/platform/dinput_win.c)
        target_compile_definitions(fjones PRIVATE FJ_CRASH_REPORT)
        # The program icon (the hero's face), built by tools/build_icon.py.
        enable_language(RC)
        target_sources(fjones PRIVATE res/fjones.rc)
    elseif(APPLE)
        # An app bundle, "Frankie Jones 3D.app", with the same icon.
        set(icns "${CMAKE_CURRENT_SOURCE_DIR}/res/fjones.icns")
        target_sources(fjones PRIVATE "${icns}")
        set_source_files_properties("${icns}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
        set_target_properties(fjones PROPERTIES
            MACOSX_BUNDLE ON
            OUTPUT_NAME "Frankie Jones 3D"
            MACOSX_BUNDLE_BUNDLE_NAME "Frankie Jones 3D"
            MACOSX_BUNDLE_EXECUTABLE_NAME "Frankie Jones 3D"
            MACOSX_BUNDLE_GUI_IDENTIFIER "com.github.axelei.fjones"
            MACOSX_BUNDLE_ICON_FILE fjones.icns
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${fj_version_number}"
            MACOSX_BUNDLE_BUNDLE_VERSION "${fj_version_number}"
            MACOSX_BUNDLE_COPYRIGHT "GNU GPL v3"
        )
    endif()
    # The same on the platforms with a way to catch a crash (the browser's is in
    # web/shell.html; the Vita's system makes its own dump).
    if(PSP)
        target_sources(fjones PRIVATE src/platform/crash_psp.c)
        target_compile_definitions(fjones PRIVATE FJ_CRASH_REPORT)
    elseif(FJ_3DS)
        target_sources(fjones PRIVATE src/platform/crash_3ds.c)
        target_compile_definitions(fjones PRIVATE FJ_CRASH_REPORT)
    elseif(NOT WIN32 AND NOT VITA AND NOT EMSCRIPTEN AND NOT PS2)
        target_sources(fjones PRIVATE src/platform/crash_posix.c)
        target_link_libraries(fjones PRIVATE ${CMAKE_DL_LIBS})
        if(ANDROID)
            target_link_libraries(fjones PRIVATE log) # the crash report goes to logcat too
        endif()
        target_compile_definitions(fjones PRIVATE FJ_CRASH_REPORT)
    endif()
    fj_data_dir(fjones data_dest)
    # The SoundFont synth's instruments (TimGM6mb, GPL v2: see soundfont/).
    # The handhelds have no room for them and play the FM music instead.
    if(NOT PSP AND NOT VITA AND NOT FJ_3DS AND NOT PS2)
        add_custom_command(TARGET fjones POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/soundfont/TimGM6mb.sf2"
                "${data_dest}/TIMGM6MB.SF2"
            VERBATIM
        )
    endif()
    # Gamepad mappings (SDL_GameControllerDB, zlib license: see controllers/).
    add_custom_command(TARGET fjones POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/controllers/gamecontrollerdb.txt"
            "${data_dest}/gamecontrollerdb.txt"
        VERBATIM
    )
    if(EMSCRIPTEN)
        target_sources(fjones PRIVATE src/platform/net_wsc.c)
        include(Web)
        fj_web(fjones)
    endif()
    # The consoles' own hardware renderer (see src/platform/hw.h).
    if(PSP)
        target_sources(fjones PRIVATE src/platform/hw_scene.c src/platform/hw_psp.c)
        target_compile_definitions(fjones PRIVATE FJ_HW)
    elseif(FJ_3DS)
        target_sources(fjones PRIVATE src/platform/hw_scene.c src/platform/hw_3ds.c)
        target_compile_definitions(fjones PRIVATE FJ_HW)
    elseif(VITA)
        target_sources(fjones PRIVATE src/platform/hw_scene.c src/platform/hw_vita.c)
        target_compile_definitions(fjones PRIVATE FJ_HW)
    elseif(PS2) # (hw_ps2.c is also its screen)
        target_sources(fjones PRIVATE src/platform/hw_scene.c src/platform/hw_ps2.c)
        target_compile_definitions(fjones PRIVATE FJ_HW)
    endif()
    # For tools/test_hardware.py only: a console has no command line, so this
    # build plays the level test by itself, keeping its files in this folder.
    set(FJ_TEST_DIR "" CACHE STRING "Console test build: the folder for its files")
    if(FJ_TEST_DIR)
        target_compile_definitions(fjones PRIVATE "FJ_TEST_DIR=\"${FJ_TEST_DIR}\"")
    endif()
    # The 3DS test build can take the depth slider as this many percent.
    set(FJ_TEST_STEREO "" CACHE STRING "3DS test build: the 3D slider, 0 to 100")
    if(FJ_TEST_STEREO)
        target_compile_definitions(fjones PRIVATE "FJ_TEST_STEREO=${FJ_TEST_STEREO}")
    endif()
    if(PSP)
        include(PSP)
        fj_psp(fjones)
    endif()
    if(PS2)
        include(PS2)
        fj_ps2(fjones)
    endif()
    if(VITA)
        target_sources(fjones PRIVATE src/platform/save_vita.c)
        include(Vita)
        fj_vita(fjones)
    endif()
    if(FJ_3DS)
        enable_language(ASM) # for the built-in shader
        include(N3DS)
        fj_3ds(fjones)
    endif()
    set_target_properties(fjones PROPERTIES WIN32_EXECUTABLE ON)
    if(MINGW)
        # Avoid shipping libgcc / libwinpthread DLLs next to the executable.
        target_link_options(fjones PRIVATE -static)
    endif()
endif()
