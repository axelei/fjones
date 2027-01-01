# The README.txt that goes in each package: one place for all of them, used by scripts/package.cmake
# and, run on its own, by the CI jobs that pack by hand:
#
#   cmake -DFJ_TARGET=switch -DFJ_VERSION=1.0.0 -DFJ_OUT=dist/fjones/README.txt -P scripts/readme.cmake
#
# FJ_TARGET: windows, windows-xp, linux, linux-arm64, macos, macos-arm64, freebsd, dos-486dx,
# dos-pentium, dos-386, web, psp, 3ds, 3ds-cia, switch, wii, gamecube, dreamcast, ps2 or ps3.
#
# The lines are plain ASCII, under 80 columns (DOS shows it), with no semicolons.

# Adds its arguments to `text`, a line each.
macro(fj_line)
    foreach(fj_l IN ITEMS ${ARGN})
        string(APPEND text "${fj_l}\n")
    endforeach()
    if("${ARGC}" STREQUAL "0")
        string(APPEND text "\n")
    endif()
endmacro()

macro(fj_blank)
    string(APPEND text "\n")
endmacro()

macro(fj_head title)
    fj_blank()
    fj_line("${title}")
    string(LENGTH "${title}" fj_n)
    string(REPEAT "-" ${fj_n} fj_bar)
    fj_line("${fj_bar}")
endmacro()

# Writes the README of `target`, with LF or CRLF line ends (`eol`). `extra` is a
# block of more text for one package (the DOS ones' Voodoo drivers), or empty.
function(fj_readme out target version source_url eol extra)
    set(text "")
    set(family "${target}")
    if(target MATCHES "^dos-")
        set(family dos)
    elseif(target MATCHES "^(windows|linux|macos|freebsd)")
        set(family pc)
    elseif(target MATCHES "^3ds")
        set(family 3ds)
    endif()

    if(family STREQUAL "dos")
        set(system "MS-DOS")
    elseif(target STREQUAL "windows")
        set(system "Windows")
    elseif(target STREQUAL "windows-xp")
        set(system "Windows XP and later (32-bit)")
    elseif(target MATCHES "^linux")
        set(system "Linux")
    elseif(target MATCHES "^macos")
        set(system "macOS")
    elseif(target STREQUAL "freebsd")
        set(system "FreeBSD")
    elseif(target STREQUAL "web")
        set(system "the web browser")
    elseif(target STREQUAL "psp")
        set(system "the PSP")
    elseif(target STREQUAL "3ds")
        set(system "the Nintendo 3DS")
    elseif(target STREQUAL "3ds-cia")
        set(system "the Nintendo 3DS (installable CIA)")
    elseif(target STREQUAL "switch")
        set(system "the Nintendo Switch (homebrew)")
    elseif(target STREQUAL "wii")
        set(system "the Nintendo Wii (homebrew)")
    elseif(target STREQUAL "gamecube")
        set(system "the Nintendo GameCube (homebrew)")
    elseif(target STREQUAL "dreamcast")
        set(system "the Sega Dreamcast (homebrew)")
    elseif(target STREQUAL "ps2")
        set(system "the PlayStation 2 (homebrew)")
    elseif(target STREQUAL "ps3")
        set(system "the PlayStation 3 (homebrew)")
    else()
        message(FATAL_ERROR "No README text for ${target}")
    endif()

    fj_line("Frankie Jones 3D ${version} for ${system}")
    fj_blank()
    fj_line("A first-person shooter: 32 levels in eight wings, a final boss, six weapons,"
        "21 achievements and its own soundtrack.")

    if(target STREQUAL "dos-386")
        fj_blank()
        fj_line("BEST EFFORT, NO GUARANTEES: this 386 build is there for the fun of it."
            "There is no promise that it works, keeps working or gets fixed. It is"
            "ATROCIOUSLY SLOW: on a 386SX at 25 MHz it takes about a minute and a"
            "half to reach the title screen. Without a maths coprocessor, DJGPP's"
            "emulator does that work. There is no star transition between screens."
            "With a 486 or better, play the dos-486dx or dos-pentium package instead.")
    endif()

    # --- how to start it --------------------------------------------------------------
    fj_head("Starting")
    if(family STREQUAL "dos")
        if(target STREQUAL "dos-pentium")
            set(cpu "Pentium")
        elseif(target STREQUAL "dos-386")
            set(cpu "386SX")
        else()
            set(cpu "486DX")
        endif()
        fj_line("Needs a ${cpu} or better, VGA, 8 MB of memory and a DPMI host (CWSDPMI.EXE"
            "is included). 16 MB is recommended for mods and for hosting a network game."
            "Keep FJONES.EXE, CWSDPMI.EXE and DATA.PAK in one directory and run FJONES.")
    elseif(target MATCHES "^windows")
        fj_line("Run fjones.exe. Keep DATA.PAK and TIMGM6MB.SF2 next to it.")
        if(target STREQUAL "windows-xp")
            fj_line("Hardware rendering needs the graphics card maker's OpenGL driver."
                "Not tried on Windows XP itself or an old card yet.")
        endif()
    elseif(target MATCHES "^macos")
        fj_line("Open Frankie Jones 3D.app. The app is not signed: if macOS says it is damaged"
            "or cannot be checked, run this once in Terminal, from this folder:")
        fj_blank()
        fj_line("    xattr -dr com.apple.quarantine \"Frankie Jones 3D.app\"")
    elseif(family STREQUAL "pc")
        fj_line("Run ./fjones from this folder. Keep DATA.PAK and TIMGM6MB.SF2 next to it.")
    elseif(target STREQUAL "web")
        fj_line("Serve this folder with any web server (python -m http.server will do) and"
            "open fjones.html. ?lang=es picks Spanish.")
    elseif(target STREQUAL "psp")
        fj_line("Unzip the folder into ms0:/PSP/GAME/ on the memory stick.")
    elseif(target STREQUAL "3ds")
        fj_line("Unzip the folder into sdmc:/3ds/ and start it from the Homebrew Launcher."
            "Saves and settings go in sdmc:/3ds/fjones/.")
    elseif(target STREQUAL "3ds-cia")
        fj_line("Install fjones.cia with FBI (or any CIA installer). The game appears on the"
            "HOME menu. Everything is inside it. Saves and settings go in sdmc:/3ds/fjones/.")
    elseif(target STREQUAL "switch")
        fj_line("Unzip the folder into sdmc:/switch/ and start it from the Homebrew Launcher."
            "Saves and settings go in sdmc:/switch/fjones/. What the game says is in"
            "FJLOG.TXT there.")
    elseif(target STREQUAL "wii")
        fj_line("Unzip onto the SD card (it makes apps/fjones/) and start it from the"
            "Homebrew Channel. Saves and settings go in apps/fjones/."
            "Tested only in an emulator so far, not on a console.")
    elseif(target STREQUAL "gamecube")
        fj_line("fjones.iso is a disc image: start it with Swiss (or another loader) or in the"
            "Dolphin emulator. Saves and settings go to a memory card (or fjones/ on an SD"
            "card). Tested only in an emulator so far, not on a console.")
    elseif(target STREQUAL "dreamcast")
        fj_line("fjones.cdi is a self-booting disc image: burn it to a CD-R, or start it from"
            "a disc drive emulator or in an emulator such as Flycast. Saves and settings go"
            "to the memory unit (VMU). Tested only in an emulator so far, not on a console.")
    elseif(target STREQUAL "ps2")
        fj_line("fjones.iso is a disc image: start it in the PCSX2 emulator, or on a PS2 that"
            "runs homebrew. Saves and settings go to the memory card."
            "Tested only in an emulator so far, not on a console.")
    elseif(target STREQUAL "ps3")
        fj_line("Install fjones.pkg on a PS3 that takes homebrew (from a USB stick, with the"
            "package installer). Saves and settings are kept in the game's folder, so"
            "deleting the game deletes them."
            "Tested only in an emulator so far, not on a console.")
    endif()
    if(family STREQUAL "3ds")
        fj_line("Sound needs the console's DSP firmware in sdmc:/3ds/dspfirm.cdc: open the"
            "Rosalina menu (L + Down + Select), Miscellaneous options, Dump DSP firmware.")
    endif()

    # --- controls ---------------------------------------------------------------------
    fj_head("Controls")
    if(family MATCHES "^(pc|dos|web)$")
        set(fire "Ctrl or left button")
        set(use "Space, E or right button")
        if(target STREQUAL "web")
            set(fire "Ctrl, F or left button")
        endif()
        fj_line("Move                 Up/W, Down/S"
            "Turn                 Left, Right, or the mouse"
            "Strafe               A/D (or hold Alt with Left and Right)"
            "Run                  Shift"
            "Fire                 ${fire}"
            "Open doors, use      ${use}"
            "Weapons              1 to 6, or the mouse wheel"
            "Look up and down     the mouse, PgUp and PgDn (End: straight ahead)"
            "Map                  Tab"
            "Menu                 Esc")
        if(family STREQUAL "pc")
            fj_line("Fullscreen           Alt+Enter or F11")
        endif()
        if(family STREQUAL "dos")
            fj_blank()
            fj_line("The mouse needs a mouse driver. For a joystick on the game port, turn"
                "Gamepad on in the options.")
        else()
            fj_blank()
            fj_line("Gamepads work: left stick moves, right stick turns and looks, right trigger"
                "fires, A uses, Start opens the menu.")
        endif()
    elseif(target STREQUAL "psp" OR family STREQUAL "3ds")
        fj_line("Stick or d-pad walks and turns, L and R strafe. The face buttons fire (bottom),"
            "use (right), run (left) and change weapon (top). Select shows the map, Start"
            "opens the menu.")
        if(family STREQUAL "3ds")
            fj_line("On a New 3DS: both sticks, ZR fires, ZL runs, L and R change weapon, A uses.")
        endif()
    elseif(target STREQUAL "dreamcast")
        fj_line("Stick walks and turns, the triggers strafe. A fires, B uses, X runs, Y changes"
            "weapon. D-pad: up map, left and right weapons, down look ahead. Start opens"
            "the menu. A USB-style keyboard and mouse can be turned on in the options.")
    elseif(target STREQUAL "wii")
        fj_line("Wii Remote and Nunchuk: the stick moves and turns, B or Z fires, A uses, C runs,"
            "1 and 2 change weapon, Minus shows the map, Plus opens the menu, HOME quits."
            "A Classic or GameCube controller works as any gamepad.")
    elseif(target STREQUAL "gamecube")
        fj_line("Control stick moves, C stick turns and looks. R fires, A uses, L runs, X and Z"
            "change weapon, Y shows the map, Start opens the menu.")
    elseif(target MATCHES "^ps[23]$")
        fj_line("Left stick moves, right stick turns and looks. R2 fires, Cross uses, L2 runs,"
            "L1 and R1 change weapon, Select shows the map, Start opens the menu.")
    else()
        fj_line("Left stick moves, right stick turns and looks, Plus opens the menu. Options >"
            "Controls shows what every button does, and changes it.")
    endif()
    fj_line("Every control can be changed in Options, and Help in the menu lists them.")

    # --- playing together -------------------------------------------------------------
    fj_head("Playing with others, and bots")
    if(target STREQUAL "ps2")
        fj_line("Multiplayer > Split screen: two players on one screen, co-op or deathmatch."
            "Multiplayer > Play with bots: the same against the machine's players."
            "This version has no network play.")
    elseif(target STREQUAL "web")
        fj_line("Multiplayer joins a game hosted on a computer, by its address, or plays with"
            "bots in the browser alone. A browser cannot host.")
    else()
        if(family STREQUAL "dos")
            fj_line("Multiplayer: co-op or deathmatch over a network (IPX) or a null-modem cable,"
                "with bots to fill the places, or to play alone with.")
        else()
            fj_line("Multiplayer: host or join a co-op game or a deathmatch over a network, with"
                "bots to fill the places, or to play alone with.")
        endif()
        fj_line("Everybody needs the same version of the game.")
        if(target MATCHES "^(linux|macos|freebsd|switch|wii|gamecube|dreamcast|ps3)" OR target STREQUAL "windows")
            fj_line("Multiplayer > Split screen puts two to four players on one screen, each with"
                "a gamepad (one may use the keyboard and mouse where there are any).")
        endif()
    endif()

    # --- the rest ---------------------------------------------------------------------
    fj_head("Language")
    fj_line("English, Spanish, Portuguese, French, German and Italian, with voices, and"
        "Dutch, Polish and Catalan, as text only. The system's language is used until"
        "another is chosen in Options > Language.")
    if(family STREQUAL "dos")
        fj_line("On DOS: SET LANG=es, the COUNTRY= of CONFIG.SYS, or FJONES -lang es.")
    elseif(family STREQUAL "pc")
        fj_line("From the command line: -lang es (or en, pt, fr, de, it, nl, pl, ca).")
    endif()

    if(family MATCHES "^(pc|dos)$" OR target MATCHES "^(psp|3ds|switch|wii)$")
        fj_head("Mods")
        fj_line("Put each mod in a folder of its own inside \"mods\" and turn it on in"
            "Options > Mods. mods/example shows how one is made.")
    endif()

    if(family STREQUAL "dos")
        fj_head("Sound and music")
        fj_line("Music: AWE32/AWE64, OPL3, OPL2 (AdLib, Sound Blaster) or a General MIDI device"
            "on an MPU-401. The best card found is used, or pick one in Options > Sound"
            "setup. Sound effects: any Sound Blaster (1.0, 2.0, Pro, 16, AWE). Port, IRQ"
            "and DMA come from the BLASTER variable.")
    endif()
    if(extra)
        fj_head("3dfx Voodoo")
        string(APPEND text "${extra}\n")
    endif()

    if(family STREQUAL "pc" OR family STREQUAL "dos")
        fj_head("Saves")
        if(family STREQUAL "dos")
            fj_line("Saves, high scores and settings are kept next to FJONES.EXE.")
        elseif(target MATCHES "^windows")
            # (not fj_line: a macro reads a backslash again)
            string(APPEND text "Saves, high scores and settings are kept in %APPDATA%\\Frankie Jones 3D.\n")
        elseif(target MATCHES "^macos")
            fj_line("Saves, high scores and settings are kept in"
                "~/Library/Application Support/Frankie Jones 3D.")
        else()
            fj_line("Saves, high scores and settings are kept in"
                "~/.local/share/Frankie Jones 3D.")
        endif()
    endif()

    fj_head("Licences")
    fj_line("Free software under the GNU GPL v3 (see the LICENSE file)."
        "Manual and source code:"
        "${source_url}")
    if(family STREQUAL "dos")
        fj_line("Fonts from Freedoom, CWSDPMI by Charles W. Sandmann: see CREDITS.TXT.")
    elseif(target MATCHES "^(switch|wii|gamecube|dreamcast|ps3)$")
        fj_line("Uses emu8950 (MIT), fonts from Freedoom and music samples from TimGM6mb"
            "(GPL v2), see CREDITS.txt.")
    else()
        fj_line("Uses SDL3 (zlib license), emu8950 (MIT), fonts from Freedoom and the TimGM6mb"
            "SoundFont (GPL v2), see the CREDITS file.")
    endif()
    if(family STREQUAL "pc")
        fj_line("Also TinySoundFont (MIT) and SDL_GameControllerDB (zlib, see"
            "GAMECONTROLLERDB-LICENSE.txt).")
    endif()
    if(target STREQUAL "dreamcast")
        fj_line("Built with KallistiOS: https://github.com/KallistiOS/KallistiOS")
    elseif(target STREQUAL "ps2")
        fj_line("Built with ps2dev's ps2sdk and gsKit: https://github.com/ps2dev")
    elseif(target STREQUAL "3ds-cia")
        fj_line("Packed with makerom and bannertool (MIT). res/n3ds.rsf is based on"
            "Steveice10's buildtools (MIT).")
    endif()

    file(CONFIGURE OUTPUT "${out}" CONTENT "${text}" @ONLY NEWLINE_STYLE ${eol})
endfunction()

# On its own.
if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
    if(NOT FJ_SOURCE_URL)
        set(FJ_SOURCE_URL "https://github.com/axelei/fjones")
    endif()
    get_filename_component(fj_out "${FJ_OUT}" ABSOLUTE)
    fj_readme("${fj_out}" "${FJ_TARGET}" "${FJ_VERSION}" "${FJ_SOURCE_URL}" LF "")
endif()
