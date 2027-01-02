# How it fits together

(Part of the technical documentation of Frankie Jones 3D: [README](../README.md) has the player's side.)

## How it fits together

```
src/
  main.c          the command line and the fixed-timestep loop
  zone.c          memory for the level, in one block
  music.c         plays the MIDI songs
  sound.c         mixes the sound effects
  opl_synth.c     the FM music: drives an OPL chip, real or emulated
  frankie.c       when Frankie speaks, and which line
  game.c          title, levels, intermission and win screens, input,
                  settings, the saves behind the menu
  game_local.h    what game.c shares with the tests, and nobody else
  menu.c          main menu, load/save slots, options, help and story pages,
                  high scores
  input.c         keys, mouse, gamepad and what they are bound to
  split.c         several players on one screen: their pads and views (SPLIT_SCREEN.md)
  scores.c        the best of each level, kept in a file
  achievements.c  the 21 achievements and their file
  profile.c       what each platform's settings start as
  textpad.c       typing with a d-pad; padicons.c: the pads' buttons as pictures
  gfx.c           320x200 8-bit framebuffer + 256-color palette, 8x8 text
  font.c          small and medium fonts: UTF-8/Latin-1 text, tints, wrapping
  font8x8.c       public-domain 8x8 font (debug output only)
  lang.c          texts per language (lang/<code>.ini), language choice
  pak.c           reads resources from DATA.PAK
  image.c         loads converted images (*.img) from DATA.PAK
  fixed.h         16.16 fixed point (inline asm on DOS)
  tables.c        sine/tangent/arctangent tables, angles as 32-bit BAM
  level.c         loads maps (.map): vertices, sectors, lines, BSP nodes
  r_main.c        renderer: view setup, projection, light tables
  r_bsp.c           BSP walk front to back, solid-wall occlusion list
  r_segs.c          walls, drawn as textured columns
  r_plane.c         floors/ceilings (visplanes to spans) and sky
  r_things.c        sprites, sorted and clipped against walls
  r_draw.c          column/span inner loops per detail level, in C
  r_draw_x86.S      the same loops in x86 assembly
  r_data.c          textures, flats and sprites, loaded on demand
  r_scene.c         what the hardware renderers draw, gathered from the level
  wave_synth.c      the music on a console's sound chip
  p_mobj.c        things: spawning, sector links, level setup
  p_map.c           collision against lines and things
  p_user.c          player movement, view bob, step smoothing
  p_spec.c          doors, lifts, the use key
  p_saveg.c         saved games: the whole level, in a portable format
  p_weapon.c        weapons: switching, firing, ammo, pickups
  p_shoot.c         shots: hitscan traces, bullets, pellets, knife swings;
                    line of sight
  p_enemy.c         monsters: wandering, noticing, chasing, attacking, dying;
                    missiles
  p_fx.c          effects (debris, casings, shaking); p_marks.c: holes and stains
  p_ambient.c     critters; r_weather.c: rain and snow; r_marks.c: marks on floors
  p_antilag.c     judges a guest's shot against what the guest saw
  bots.c          computer players in a hosted game
  net_*.c         network games: the host (net_server.c, net_world.c, net_frame.c,
                  net_events.c), the guest (net_client.c, net_guest.c), the channel and
                  messages under them, finding games (net_browse.c), browsers (net_ws.c)
                  and asking the router for the port (net_upnp.c)
  automap.c       the map (Tab): seen walls from above, stats, inventory
  hud.c           status bar (ammo, health, face, weapon slots, score),
                  first-person weapon, messages
  test/           code that only tests and measures (docs/TESTING.md)
    test_main.c   the tests' command line options and what each runs
    game_tests.c  the tests that drive the game, and the benchmark
    net_test.c      tests of the network code (net_sim.c: a simulated network)
    playbot.c       the play-test bot (botnav.c: its paths), developer builds
  platform.h      the host interface: input, timing, palette, present
  platform/
    caps.h        what this machine can do (caps/<platform>.h): the game asks
                  these, never which machine it is
    plat_none.h   the answers of a machine that hasn't got something
    plat_sdl3.c   Windows, Linux, the BSDs, macOS, web, Android, PSP, Vita, 3DS, PS2 (SDL3)
    plat_dos.c    MS-DOS (DJGPP): VGA mode 13h, INT 9 keyboard, uclock timer
    plat_switch.c Nintendo Switch (libnx)
    plat_ps3.c    Sony PS3 (PSL1GHT); ps3/ has a header its C library lacks
    plat_dc.c     Sega Dreamcast (KallistiOS); dc_vmu.c is its memory unit (card_files.h)
    plat_ogc.c    Nintendo Wii and GameCube (libogc)
    plat_ps4.c    PS4 (OpenOrbis)
    gc_card.c     the GameCube memory card as a small file system (lz.c packs it)
    gc_disc.c     the GameCube disc's files (tools/make_gcm.py writes the image,
                  gc_apploader/ starts the program from it)
    audio_*.c     the Switch's, Wii's, GameCube's, PS3's, PS4's and Dreamcast's sound output, under audio_mixed.c,
                  which mixes snd_mixed.c's effects and mus_mixed.c's music
    crash_*.c     crash reports, one per system (Windows, POSIX, DOS, PSP, 3DS)
    mus_*.c       music devices (SoundFont, Windows MIDI; AWE32, OPL, MPU-401)
    wave_*.c      each console's sound chip, under wave_synth.c (ps2iop/: the PS2's module)
    net_*.c       the other transports: IPX and the cable (DOS), the browser's WebSocket,
                  and bringing a console's network up (net_hh.c)
    snd_*.c       sound output (SDL; Sound Blaster)
    gpu.c         the desktop and Android hardware renderer (SDL_GPU)
    hw_scene.c    the plainer hardware renderer's triangles, drawn by
                  hw_psp.c, hw_vita.c, hw_3ds.c, hw_ps2.c (also its screen), hw_ogc.c (Wii, GameCube),
                  hw_dc.c (Dreamcast), hw_ps3.c (PS3), hw_ps4.c (PS4), hw_gl1.c (Windows XP) and hw_voodoo.c (DOS)
    hw_switch.c   the Switch's hardware renderer (deko3d)
    dos_banner.c  the title's big letters on the DOS exit screen (generated)
data/             game resources, packed into DATA.PAK at build time
art/              sources that tools/build_art.py turns into data/ (faces,
                  weapons, props), and the program icon (art/icon/)
res/              program icon: fjones.ico and fjones.rc (Windows, linked
                  into the executable), fjones.icns (macOS app bundle)
tools/
  mkpak.py        the packer and converters
  mapbuild.py     level compiler: sector polygons to lines and BSP
  levelpreview.py             draws a level as a PNG plan with coordinates (not kept in git)
  wad2json.py     converts a Doom-format map to a level (wadtex.py: its textures)
  levelgen/       makes the levels: converting, filling, checking, decorating
  compose_music.py         writes the songs (data/music/*.mid)
  build_awe_bank.py        cuts the AWE32 bank from the SoundFont
  make_sounds.py           synthesises stand-in sound effects
  gen_placeholder_art.py   generates the palette and placeholder art
  test_game.py             plays every level on Windows, DOSBox-X and 86Box (see Testing)
  test_*.py                the other tests (docs/TESTING.md)
  gen_dos_banner.py        writes dos_banner.c (needs pyfiglet)
  test_hardware.py         compares the hardware renderers with the software one, view by view
  glidetest/               GLIDETST.EXE: the 3dfx start-up step by step, for telling a card,
                           a driver and an emulator apart (its README says how)
  bump_version.py          sets the version everywhere (CMakeLists.txt and docs/BUILDING.md's examples)
  build_art.py             builds faces, weapon frames and props from art/
  build_icon.py            builds res/fjones.ico and res/fjones.icns
  import_freedoom_fonts.py imports the Freedoom fonts into data/fonts/
  gen_font_latin1.py       adds the Latin-1 characters to those fonts
```

The game draws into an indexed framebuffer exactly like mode 13h. On DOS
that is copied straight to video memory; with SDL3 it is converted through
the palette and shown at 4:3 with the largest integer scale that fits,
letterboxed. The 3D view is 320x168, above a 320x32 status bar.

The game logic runs at 35 tics per second. The renderer follows Doom's
design: the BSP gives front-to-back order, so each wall column is drawn
once; floors and ceilings are collected per column and drawn as horizontal
spans of constant depth; lighting uses 32 precomputed light tables
(`colormap.lmp`) indexed by sector light and distance. Low and potato detail
render half or a quarter of the columns and widen each pixel.

### The assembly drawing loops

The loops that paint walls, sprites and floors are where most of the time
goes, so there is a second version of them in assembly, `src/r_draw_x86.S`:

| Build | Draws with |
|-------|------------|
| DOS (all three) | assembly |
| Windows, Linux or BSD on x86-64, GCC or Clang | assembly |
| macOS, ARM, Android, Windows built with MSVC (the released one) | C |

CMake picks; `-DFJ_ASM=OFF` forces C. On a build with assembly, `-noasm`
draws with the C loops, to compare speed or to rule the assembly out when
chasing a drawing bug.

On a 486 or Pentium it takes a fifth to two fifths off the drawing time,
because GCC for DOS runs short of registers and keeps the loop's variables in
memory. On a modern PC it makes little difference: the C is compiled well
there, and a frame takes under a millisecond either way.

**The C is the reference.** To change how a column or span is drawn, change
`r_draw.c`, then make `r_draw_x86.S` do the same, then run

    fjones -drawtest

which draws thousands of random columns and spans with each pair, including
empty, single-pixel and odd-length ones, and checks that every byte of the
two screens matches. It writes the result to `FJBENCH.TXT` and exits with 1
if any loop differs. Run it on DOS and on x86-64 if both matter: they share
the loops but not all the instructions. The recoloured-sprite loops are only
in C.

### Performance

These figures were taken before later speed work on DOS (the palette no longer makes every frame wait for the
retrace, the weapon draws faster, and the mixer is about 2.9 times faster on an emulated 486 DX2-66 in 86Box), so
they err on the slow side. Measured in DOSBox-X with `-bench` (below): a full turn at the start of the
first level, with the assembly loops. Each figure is drawing + copying to the
screen, and the frames per second that gives.

On the 486DX2-66 profile (`scripts/dosbox-486.conf`), at 320x200:

| Detail | ms per frame | frames per second |
|--------|--------------|-------------------|
| high   | 30 + 13      | ~23               |
| low    | 20 + 8       | ~35               |
| potato | 15 + 13      | ~35               |

With the C loops (`-noasm`) drawing takes 45, 28 and 19 ms: ~17, ~23 and
~35 fps.

On the Pentium 133 profile (`scripts/dosbox-pentium.conf`, PCI S3 Trio64V+):

| Resolution | high | low | potato |
|------------|------|-----|--------|
| 320x200    | 12 + 5 ms, ~61 fps | 8 + 6 ms, ~69 fps | 6 + 9 ms, ~69 fps |
| 320x240    | 14 + 20 ms, ~29 fps | 9 + 11 ms, ~51 fps | 7 + 10 ms, ~59 fps |
| 640x400    | 46 + 12 ms, ~17 fps | 32 + 12 ms, ~23 fps | 25 + 8 ms, ~30 fps |
| 640x480    | 53 + 12 ms, ~15 fps | 36 + 7 ms, ~23 fps | 27 + 16 ms, ~23 fps |
| 800x600    | 76 + 12 ms, ~11 fps | 48 + 11 ms, ~16 fps | 35 + 10 ms, ~22 fps |

So the higher resolutions want a fast Pentium or better, and low or potato
detail. With V-SYNC on (the default) the DOS build waits for vertical retrace before copying a frame, so
the frame rate moves in steps (70/n at 320x200: 70, 35, 23.3, 17.5, ...).

**Defaults by processor.** With no `FJONES.CFG` (or none that sets them) the
DOS build starts, by the processor's CPUID family, at 320x200 with the *normal*
detail amount on a 386, 486 or Pentium, and 320x240 with *high* on a Pentium
Pro or later. Detail stays high: low halves the columns.

They come from `-bench`, which after the turn and the simulation plays a fight:
every monster awake and after the player, who fires the submachine gun, the
shotgun and the grenade launcher in turn for 350 tics, each tic simulated,
drawn and copied to the screen. Milliseconds per tic on average (35 frames per
second is 28.6 ms; the retrace steps frames to 14, 29, 43, 57 ms), by detail
and detail amount (low / normal / high; the 486's also off):

| Machine (DOSBox-X cycles) | Setting | amount low | normal | high |
|---------------------------|---------|-----------|--------|------|
| 486 DX2-66 (26800) | 320x200 high | 52 | 54 | 56 (off: 46) |
|                    | 320x200 low | 39 | 40 | 42 (off: 35) |
|                    | 320x200 potato | 31 | 31 | 33 (off: 31) |
| Pentium 75 (40000) | 320x200 high | 38 | 39 | 41 |
|                    | 320x200 low | 29 | 30 | 30 |
|                    | 320x240 high | 51 | 52 | 54 |
| Pentium 133 (71240) | 320x200 high | 28 | 28 | 28 |
|                    | 320x240 high | 33 | 33 | 34 |
|                    | 640x400 high | 65 | 66 | 68 |
| Pentium 200 (130000) | 320x240 high | 17 | 18 | 19 |
|                    | 640x400 low | 29 | 29 | 29 |
|                    | 640x400 high | 42 | 42 | 43 |
| Pentium II 300 (300000) | 640x400 high | 28 | 28 | 28 |
|                    | 640x480 high | 29 | 29 | 29 |
|                    | 800x600 high | 29 | 32 | 34 |

So full speed (about 35 fps) in a fight: a 486 can't at high or low detail
(only potato is near), a Pentium 75 needs low detail, a Pentium 133 holds it at
320x200 and about 30 fps at 320x240, a Pentium 200 has plenty at 320x240 and
reaches 35 fps at 640x400 only with low detail, and a Pentium II 300 or better
does 640x480 at high detail. The detail amount costs 2 to 4 ms from low to high
on a 486 and about 1 to 3 ms on a Pentium. A 486 keeps high detail and the
normal amount (19 fps in a fight); low detail with low amount (25 fps) is the
choice there if the picture matters less than the speed. A machine of the speed of the last row can raise the
resolution in the Options menu. These are emulator figures, for level 1 with
whatever monsters are near; an ISA video card copies frames more slowly than
the PCI one emulated.

**When the hardware probing fails (DOS).** While the game looks for sound cards,
music chips and a Voodoo it keeps `FJDETECT.LCK` next to the saves, and removes
it once everything it found is open. If a probe hangs the machine, the lock is
still there at the next start: the game then probes nothing (sound and music
say "skipped"), and `FJONES -detect` tries again. `-nodetect` skips the
probing for good. `FJDETECT.LOG` lists what was found and what happened to
each card. A Sound Blaster or Windows Sound System card that opens but sends
no interrupts (a wrong IRQ in `BLASTER`) is retried on the other usual IRQs
(7, 5, 10, 9); if none answers it is left off, and the exit screen says so.
The sound and music hardware is stopped at exit and in a crash, so that a card
isn't left playing its buffer over and over.

**Sound by processor.** On a Sound Blaster (or any card the game mixes for)
the mixer runs in the card's interrupt: per second of sound it costs the same
for each sound playing, more for stereo (a third more than mono) and for each
doubling of the rate, and it only works on the sounds that are playing. The
sounds are recorded at 22050 Hz, so 44100 Hz only repeats samples: it costs
twice as much and sounds the same. `-bench` times it, milliseconds to mix one
second with that many sounds playing all the time (DOSBox-X, 8-bit):

| Machine | 11025 Hz stereo, 4 / 8 / 16 | 22050 Hz stereo, 4 / 8 / 16 | 22050 Hz mono, 8 | 44100 Hz stereo, 8 |
|---------|-----------------------------|-----------------------------|------------------|--------------------|
| 486 DX2-66 | 52 / 92 / 185 | 102 / 181 / 375 | 138 | 366 |
| Pentium 75 | 36 / 65 / 129 | 74 / 130 / 261 | 100 | 264 |
| Pentium 133 | 20 / 35 / 69 | 40 / 74 / 137 | 55 | 143 |
| Pentium 200 | 11 / 19 / 36 | 22 / 38 / 73 | 29 | 78 |
| Pentium II 300 | 4 / 9 / 15 | 10 / 16 / 31 | 12 | 34 |

(10 ms is 1% of the processor. The table was measured when the mixer multiplied each sample by its volume;
it now looks it up in a table and costs much less.) In the fight above
the whole game slows by 1.6 ms a tic on a 486 with the default 11025 Hz and
four sounds, and 4.4 ms with 22050 Hz and eight; by 3.2 ms on a Pentium 75
with 22050 Hz and four (3.8 with six), and by 0.4 ms on a Pentium 133, 1.3 ms
on a Pentium 200 and 0.2 ms on a Pentium II 300 with 22050 Hz and sixteen.
So the defaults with no config are 11025 Hz stereo with four sounds on a 386
or 486 (as before), 22050 Hz stereo with six on a Pentium and with sixteen on a
Pentium Pro or later. The card still caps the rate and stereo, as ever.

The Pentium DOS build copies each frame to the screen 8 bytes at a time through
the FPU (320x200 and the linear framebuffer modes).
