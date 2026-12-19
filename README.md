# Frankie Jones 3D

![Frankie Jones 3D](docs/images/title.png)

**Frankie Jones 3D** is a first-person 3D game in 320x200 and 256 colors for MS-DOS, Windows, Linux
(x86-64 and ARM64), macOS, FreeBSD, the web browser, Android, and the PSP, PS Vita and
Nintendo 3DS, with a Doom-style BSP software renderer. The target machine is a
486DX with 8 MB of RAM and VLB graphics. In the code, files and executables
it goes by the short name `fjones` (`FJONES.EXE` on DOS).

It has 32 levels in eight themed wings, a dozen kinds of monster and a final
boss, six weapons, its own soundtrack, and is in English, Spanish, Portuguese,
French, German and Italian (Frankie speaks all six), with Dutch, Polish and Catalan as text only.

## Screenshots

From the Windows version at 800x600.

| | |
|---|---|
| ![Screenshot](docs/images/shot1.png) | ![Screenshot](docs/images/shot2.png) |
| ![Screenshot](docs/images/shot3.png) | ![Screenshot](docs/images/shot4.png) |
| ![Screenshot](docs/images/shot5.png) | ![Screenshot](docs/images/shot6.png) |

## Download and play

Get the package for your system from the
[Releases page](https://github.com/axelei/fjones/releases), unpack it and run
the game:

| System | Package | Run |
|---|---|---|
| Windows | `fjones-<ver>-windows.zip` | `fjones.exe` |
| Linux | `fjones-<ver>-linux.AppImage` (`-linux-arm64` for ARM) | `chmod +x` it, then run it (`--appimage-extract-and-run` if there is no FUSE) |
| FreeBSD | `fjones-<ver>-freebsd.tar.gz` | `./fjones` |
| macOS | `fjones-<ver>-macos.tar.gz` (`-macos-arm64` on Apple Silicon) | `Frankie Jones 3D.app` (see below) |
| MS-DOS, 486DX or better | `fjones-<ver>-dos-486dx.zip` | `FJONES` |
| MS-DOS, Pentium or better | `fjones-<ver>-dos-pentium.zip` | `FJONES` |
| MS-DOS, 386 (best effort, no guarantees, atrociously slow: see [The 386 build](#the-386-build)) | `fjones-<ver>-dos-386.zip` | `FJONES` |
| Android | `fjones-<ver>-android.apk` (signed with a debug key: sideload it) | touch controls |
| PS Vita | `fjones-<ver>-vita.vpk` | install with VitaShell |
| PSP | `fjones-<ver>-psp.zip` | unzip in `ms0:/PSP/GAME/` |
| Nintendo 3DS | `fjones-<ver>-3ds.zip` | unzip in `sdmc:/3ds/`, start from the Homebrew Launcher |
| Nintendo 3DS, installable | `fjones-<ver>-3ds-cia.zip` | install `fjones.cia` with FBI; it appears on the HOME menu |

On DOS the game starts on a text screen, as Doom does: it looks for the hardware (processor,
memory, mouse, video modes, 3D card, sound and music devices), shows what it found, and loads the
game's fixed data before switching to graphics. The report only lists things; the devices used
are chosen as before, and can be changed in the options.

On the 3DS, **sound needs the console's DSP firmware** in `sdmc:/3ds/dspfirm.cdc`: without
it the game runs silent. To make it, open the Rosalina menu (L + Down + Select), choose
*Miscellaneous options* and then *Dump DSP firmware*.

The 3DS also has **stereoscopic 3D**: with the hardware renderer on, the 3D view is drawn for each eye
and follows the console's depth slider (slider at zero: one picture; the *3D effect* option in the
video menu turns it off).

The web version is `fjones-<ver>-web.zip` (serve its files from any web server), and
it is also put online as a page, see [Releases](#releases); see [Building](#building). The Android, Vita, PSP and 3DS
ports, and macOS and FreeBSD, have not all been run on real hardware: see
[Building](#building) for what has been tested.

### Opening it on macOS

The app isn't signed with an Apple developer certificate, so recent versions
of macOS refuse to open it, saying that it is damaged or that it can't be
checked for malware. Remove the quarantine mark that macOS puts on
downloads: open Terminal, go to the folder you unpacked it in, and run

```sh
xattr -dr com.apple.quarantine "Frankie Jones 3D.app"
```

Then open it as usual. (You can also type `xattr -dr com.apple.quarantine `,
with the space at the end, and drag the app onto the Terminal window.) This
is needed once for each version you download.

## Quick start

To build it from source:

```bat
scripts\run.cmd            :: Windows: build and play
scripts\run.cmd dos        :: build the DOS version and play it in DOSBox-X
```

```sh
scripts/run.sh             # Linux, macOS (or Git Bash on Windows)
scripts/run.sh dos
```

The run scripts configure on first use, compile, pack `DATA.PAK` and start
the game. Add `debug` for a Debug build, or `art` to regenerate the
placeholder art first. See *Requirements* below for the tools they need.

## Controls

These are the controls to begin with. Options > Controls > Key bindings
changes any of them: up to three keys or mouse buttons for each action, and a
gamepad button. Enter on an action adds the next key or button pressed,
Delete clears it. (Esc, F5, F6, F9, F11, F12 and Print Screen keep their jobs.)

| Key | Action |
|-----|--------|
| Up / W, Down / S | move forward / back |
| Left, Right | turn (strafe while Alt is held) |
| A / `,`, D / `.` | strafe left / right |
| Shift | run (walk, with *always run* on) |
| Space / E | use (open doors, call lifts, press the exit) |
| Ctrl | fire (hold to keep firing) |
| 1-6 | select weapon: 1 knife, 2 pistol, 3 double-barrel shotgun, 4 submachine gun, 5 grenade launcher, 6 plasma blaster |
| Mouse wheel | next / previous weapon |
| F5 | detail: high (320 columns), low (160), potato (80); also in Options |
| F6 / F9 | quick save / quick load, as in Doom: the slot is the one you last saved to or loaded from (F6 with none yet lets you pick one); both ask for Enter first |
| F12 | frame counter on/off |
| Print Screen | saves the screen as `FJSHOT1.BMP`, `FJSHOT2.BMP`... next to the saves (SDL and DOS, with the hardware renderer too: the whole picture, 3D view included) |
| Pause | no job (on DOS its extra scancodes are ignored, so it does not fire) |
| Page Up / Page Down | look up / down |
| End | look straight ahead |
| Mouse | turn, and look up and down; left button fires, right button uses, middle button looks straight ahead |
| Esc | menu (the game waits); Esc again closes it |
| Tab | map (the game waits): see below |
| Alt+Enter / F11 | fullscreen (Windows, Linux, macOS) |

**Gamepad**: the left stick moves and strafes, the right one turns and
looks. RT fires, A uses, LT runs, LB / RB change weapon, clicking the right
stick looks ahead, Back shows the map, Start opens the menu; in the menus the
stick or d-pad moves, A chooses and B goes back. A pad that can rumble kicks
with each shot (not the knife), jolts when you are hurt or land hard, and
shakes with nearby explosions. Options > Controls > Gamepad setup has the
turning and looking speeds, inverted look, swapped sticks (right one moves),
the sticks' dead zone (5-40%) and rumble on or off. With more than one pad
plugged in, the last one to have a button pressed is the one that plays.
Key bindings shows the buttons as the pad has them: PlayStation shapes and
L1/R2, Nintendo letters, or Xbox ones for any other pad. Pads SDL doesn't
know are looked up in `gamecontrollerdb.txt`, next to the game; a newer copy
from [SDL_GameControllerDB](https://github.com/mdqinc/SDL_GameControllerDB)
can replace it. On DOS, a joystick on the
game port works once *Gamepad* is turned on: its stick moves and turns, and
buttons 1-4 are fire, use, previous and next weapon; holding 1 and 2
together for a moment opens the menu.

The mouse is held by the window only while playing; the menus and the map
let it go. On DOS it needs a mouse driver loaded (DOSBox has one built in).

Looking up and down slides the horizon up or down the screen (y-shearing, as
in Heretic and Duke Nukem 3D), up to about 29 degrees: walls stay upright
and it costs nothing noticeable on a 486. Looking level, auto-aim works as
in Doom; looking up or down, it only helps near where you look, and
otherwise shots go where you point.

### Network games

*Multiplayer* in the main menu hosts a game (co-op, up to 4 players, or deathmatch on one of eight
maps from Doomkid's deathmatch packs, up to 16 on desktop, Android and the web, 8 on DOS and the handhelds) or joins one by address
(UDP, port 27960; on DOS, IPX: the host's node, e.g. `00000000.7F000001FD1E`, or just find it), or lists the games answering on the local network (*Find games*). The name and uniform colour are set there too. In a network game, hold **Caps Lock**
(the *Scoreboard* control, a gamepad's left-stick click) for the scoreboard: frags or kills, deaths, score
and each player's ping. **T** opens a chat line: type, **Enter** says it, **Esc** drops it.

On DOS a network game runs on the 8 MB the game needs anyway, as host or guest. **16 MB is recommended for the host**: measured with a host and seven guests, each in an 8 MB 486, on the tightest level (24), the host's heap peaked at 7.26 MB, about 40 KB under the test's limit for an 8 MB machine, and it grows by some 150 KB for each guest. A guest peaks near 5.2 MB. The detect screen says so when the PC has less than 16 MB.

#### Handhelds and phones

PSP, Vita and 3DS have UDP sockets in the build (the console's network is brought up when a game is
hosted or joined; the PSP uses its first saved Wi-Fi connection, and only dotted addresses are looked
up). **They have never run on a device**: they are compile-checked only. With no keyboard, names,
addresses and chat are typed with the d-pad: up and down pick a character (shown in brackets), right adds it, left
takes the last one away, A is done, B gives up. In a network game the scoreboard is the d-pad's up
(held) on handhelds, and chat opens with its down; on a touch screen the buttons are on the top row.

#### Playing from a browser

The web build can join games, not host them (a browser cannot open UDP sockets). A desktop host
also listens for browsers on TCP port **27961**, speaking WebSocket; nothing else has to run. A bare
address on the Multiplayer page, or `?connect=` on the game's URL, joins:
`https://your.page/fjones.html?connect=203.0.113.5` (or `host:port`, `ws://...`, `wss://...`).
`tools/test_ws.py` checks the host's WebSocket side (handshake, packets, ping) without a browser.

**From an `https://` page** the browser only allows `wss://` (TLS), and the game does not do TLS itself.
Put a reverse proxy that does in front of the host's port 27961. With [Caddy](https://caddyserver.com)
(it gets its certificate by itself; the name must point at the host's machine, ports 80 and 443 open):

    caddy reverse-proxy --from game.example.com --to 127.0.0.1:27961

Then `https://your.page/fjones.html?connect=game.example.com` joins it (on an https page a bare host
means `wss://host`, port 443). nginx works too: a `location /` with `proxy_pass http://127.0.0.1:27961;`,
`proxy_http_version 1.1;` and the `Upgrade`/`Connection` headers passed on. UDP players join the same
game on port 27960 as ever. (Only the Caddy route is described here; I have not run either.)

## The map

Tab shows the level from above, north up, with the player as an arrow.
The game waits meanwhile. Only walls the player has seen are drawn, as in
Doom: a wall goes on the map the first time it is on screen, and saved
games keep the map. Solid walls are light grey, steps brown, changes in
ceiling height dark grey; what can be used is green (doors, lifts, the
exit), and doors locked by a keycard are red, yellow or blue.

| Key | On the map |
|-----|------------|
| W, A, S, D | move the map (faster with Shift) |
| up, right, +, PgUp / down, left, -, PgDn, or the mouse wheel up / down | zoom in / out |
| Home | back to the player |
| End | the whole level |
| Tab, Esc | back to the game |

Over it are the level's name, kills and items (out of those in the level;
pickups that monsters drop don't count), the time spent in the level, the
score, and the weapons and keycards carried.

## Menus and saved games

Esc (or Enter on the title screen) opens the menu: Resume (in a game), New
game, Load game, Save game, Options, Help, Story, High scores, Quit.
Up/Down and Enter choose, Esc goes back.

- **New game**: asks for a **difficulty** first, with a few lines on what
  each does. A saved game remembers it. Against normal (every monster, as
  the levels are made):

  | | Easy | Hard |
  |---|---|---|
  | Monsters | a third fewer | a third more: some have a second of their kind beside them |
  | Speed | -10% | +15% |
  | Damage to the player | -40% | +35% |
  | Items | ammo pickups give double | a third of the health and ammo pickups are missing |

  Weapons, keys, treasure, barrels and the boss are the same on all three.
- **Save game**: six slots. Pick one and type a name (it starts as the
  level's number, name and the time spent on it, like `27 Wave Pool 12:34`)
  and press Enter. On the handhelds and phones, which have no keyboard, it
  is saved at once with that name. A save holds the whole level as it is: every
  monster mid-stride, barrels mid-fuse, doors on the move, the random seed,
  so playing on from a loaded game goes exactly as it would have.
- **Level start**: entering a level also saves to a hidden slot. Dying
  loads it, so the level starts again with what the player had on
  entering it.
- **Options**: **Video setup** (below), **Controls**, **Game setup**,
  language and **Sound setup**: music device and volume, sound effects on or
  off, their volume, how many play at once, mixing rate, stereo, whether
  Frankie talks, the volume of his voice and subtitles for what he says.
  They are kept in `FJONES.CFG`.
- **Help** and **Story** are pages of text that scroll (Up/Down,
  PgUp/PgDn, Home/End).
- **High scores**: on an arcade monitor, a table for each difficulty
  (Left/Right) with the best of each of the 32 levels: points made in it, enemies killed, treasure and secrets found, and the
  fastest time. Each is a record of its own, updated whenever a finished
  level beats it (the screen between levels says so). A game where a cheat
  was used sets none. Scrolls with Up/Down, PgUp/PgDn, Home/End.
- **Quit** asks with one of 16 taunts, as Doom did (`quit.01`-`quit.16`
  in the language files); Enter quits, Esc stays.
- **Controls**: key bindings, always run, mouse on or off, mouse look,
  sensitivity (1-10), inverted mouse, and the gamepad setup.
- **Game setup**: auto-aim (off: shots go exactly where you look; the knife
  still finds what is in reach), auto-switch to a weapon just picked up,
  crosshair (off to begin with; a cross, a dot, a ring or an X, in five
  colors) and blood.
- **Video setup**: resolution, HUD scaling, detail level, floor textures (off:
  floors and ceilings in one colour each, still darker with distance, which is
  faster on slow machines), detail amount
  (bullet holes, blood, debris and other effects: off, low, normal or high;
  see [Detail amount](#detail-amount)), full screen (not
  on DOS), show FPS, field of view (60-110 degrees; 90 is what the game is
  made for), gamma correction (brighter dark tones), v-sync and a frame rate
  limit. The game itself runs at 35 tics a second whatever the frame rate.

### Resolutions

The game is made for **320x200**: that is the resolution it is designed,
drawn and tuned for. The others are offered on a **best-effort** basis and
are not a priority; they may look or run worse, and fixes for them come
after 320x200's.

| Resolution | DOS | Windows, Linux, macOS, BSD |
|------------|-----|-----------------------|
| 320x200    | VGA mode 13h, always | always |
| 320x240    | VGA Mode X (square pixels), always | always |
| 640x400, 640x480, 800x600 | VESA (VBE 2.0) 8-bit modes the card reports, if it has the memory; slow on a 486 | if the screen can show them 1:1 |
| Adaptive   | - | the whole window or screen, at its size |
| 480x272    | - | half the Vita's screen; the PSP's screen is this size |

With a Voodoo card drawing (DOS) the list is 640x480 and 800x600, the latter
only if the card has the memory; going back to software drawing brings back
the resolution it had.

Only the modes found to work on the machine are listed. The 3D view fills
the screen at the chosen resolution (always a 90-degree field of view; the
picture is not corrected for aspect). Menus, the status bar and the weapon
are drawn for a 320x200 page and scaled up by **HUD scaling**:

- **None**: 1:1, small in the middle of a large screen.
- **Integer**: by the largest whole number that fits; crisp.
- **Exact**: by as much as fits; bigger, with uneven pixels.

What a platform starts with (`src/profile.c`; the saved settings change it):

| Platform | Resolution | Detail / amount | HUD scaling | Sound |
|---|---|---|---|---|
| DOS | 320x200; 320x240 on a Pentium Pro or later | high / normal; high on a Pentium Pro or later | integer | 11025 Hz, 4 channels; 22050 Hz with 6 on a Pentium, with 16 on a Pentium Pro or later (see [Performance](#performance)) |
| PSP, 3DS | the screen's own (480x272, 400x240) | high / high | integer | 22050 Hz, 8 channels |
| Windows, Linux, macOS, BSD, web, Android, Vita | adaptive (the window's or screen's size) | high / high | exact | 44100 Hz, 16 channels |

The status bar sits centred at the bottom, its sides filled in. On Windows,
Linux and macOS the fixed resolutions are shown at the largest whole
multiple that fits the window (320x200 and 640x400 stretched to 4:3), and
choosing one in a window resizes it. On DOS a new mode must be confirmed:
the game asks to keep it and goes back to the previous one after 10
seconds, or on Esc, so a mode the monitor can't show is never kept.
VESA modes use the linear framebuffer when the card offers one, otherwise
64 KB banks.

**Page flipping.** Where the card's memory holds the screen twice (Mode X, and
the VESA modes of a card with room: 640x480 takes 600 KB of it, 800x600 about
940 KB), with V-SYNC on the game draws on the page that isn't shown and moves
the display start to it at the next vertical retrace: no frame is torn, and the
game goes on while the retrace comes (it waits only if it is ready for the next
frame before that). Mode 13h has no room for a second page and is copied as
before, and with V-SYNC off every mode is. A card that refuses the flip is
given one page from then on.

### Saved games and settings

Saves (`FJSAVE0.SAV`..`FJSAVE5.SAV`, `FJAUTO.SAV`), the high scores
(`FJSCORES.DAT`) and `FJONES.CFG` go in
the user's data folder (`%APPDATA%\Frankie Jones 3D` on Windows,
`~/.local/share/Frankie Jones 3D` on Linux,
`~/Library/Application Support/Frankie Jones 3D` on macOS), and next to
`FJONES.EXE` on DOS. Saves are the same on every system and can be copied between them.

On the **PS Vita** the saves and settings are also kept in the system's own save data
(Saved Data Management in its settings): an entry for the settings and high scores, and
one for each saved game, named after it. `src/platform/save_vita.c` mirrors each file
there when it is written, and brings the system's copies back at the start. The plain
files in the save folder stay the working copy, so if the system's save data can't be
used, the game carries on with them. Because that code has never run on a Vita, it also
guards itself: if a start finds that the last try never came back, it writes `NOSYSSAVE` in
the save folder and doesn't try again (delete the file to allow it). The PSP and the 3DS
have no such mirror: the PSP's save dialog is drawn by the system over the game's own
frames, which the SDL graphics there don't allow for, and the 3DS has nothing for homebrew.
Saves made before the levels were converted again (save format 7) are of the old
levels and no longer load.

### Crashes

If the game crashes it says so and appends the details to `fjones-crash.log`
in that same folder (`FJCRASH.LOG` next to `FJONES.EXE` on DOS): the error, the
chain of calls, and the level and position being played. It works on Windows,
Linux, macOS, the BSDs, Android, DOS, the PSP and the 3DS, each in the way its
system allows: a message box (desktop), the text screen (DOS, with DJGPP's own
report after it), the screen until a button is pressed (PSP) or the system's
error screen (3DS). In the browser a page shows the report to copy, and keeps
it in the browser's storage. The Vita's system writes its own crash dump.

Addresses are `module+offset` (plain addresses on DOS and the 3DS): with the
same executable, `addr2line -f -e fjones 0xoffset` names the function
(Windows: `addr2line -f -e fjones.exe 0x140000000+offset`, or `nm -n`; on the
PSP, `psp-addr2line` with the `.prx`; on the 3DS, `arm-none-eabi-addr2line`
with the `.elf`). The DOS chain of calls follows the frame pointers, so with
the optimiser on, frames in the middle can be missing.

## Music

Each level has its own song, plus the title, the intermission between
levels and the ending: 90's rock, from the title's Duke-style blast to
slow doom riffs, about two hours in all (a song for each of the 32 levels:
the first 15 and the last written by hand, 16-31 built from a style per wing). They are General MIDI files in
`data/music/`, written by `tools/compose_music.py` (a small riff and drum
notation in Python; run it to regenerate them). Each file carries its title (a
level's song has the level's name), the game's name, the composer and the
copyright, which MIDI players show.

The song is played by whatever the machine has. Options > Sound setup picks one;
AUTO takes the first one found, in this order:

| System | Devices |
|---|---|
| Windows | Windows MIDI (the system synth, normally the Microsoft GS Wavetable Synth), SoundFont, OPL3, OPL2 |
| Linux, macOS, BSD, Android | SoundFont, OPL3, OPL2 |
| Web | SoundFont, OPL3, OPL2 |
| PS Vita | SoundFont, OPL3, OPL2 |
| PSP, 3DS | OPL2, OPL3 |
| DOS | AWE32/AWE64, Gravis Ultrasound, OPL3, OPL2; MPU-401, MT-32, OPL2LPT and OPL3LPT only when picked |

- **SoundFont**: [TinySoundFont](https://github.com/schellingb/TinySoundFont)
  plays `TIMGM6MB.SF2` (TimGM6mb, an AWE32-like 6 MB General MIDI bank),
  which must be next to the program.
- **AWE32/AWE64**: the game uploads its own bank, `music/awe32.bnk`, into
  the card's sample RAM and drives the EMU8000 directly. The bank holds only
  the instruments and drums the songs use, cut from TimGM6mb by
  `tools/build_awe_bank.py` (run it after changing the songs' instruments).
  Uploading takes about a second on a 486. It needs about 500 KB of RAM on
  the card. **A card with less, or none** (some Sound Blaster 32s), plays the
  same songs with the General MIDI instruments in its ROM, as Creative's
  `SYNTHGM.SBK` sets them up: the game looks for that file beside itself,
  then in `%SOUND%\SFBANK` (where Creative's installer puts it) and
  `C:\SB16\SFBANK`. The file is Creative's and isn't included. Without it
  such a card gets FM music.
- **Gravis Ultrasound** (DOS): the AWE32's bank, turned into 8-bit samples
  on the way into the card (about 250 KB; every other sample on a 256 KB
  card), played on 16 of its voices. The card is found through `ULTRASND`,
  which its installer sets; no IRQ or DMA channel is used.
- **OPL3 / OPL2** (AdLib, Sound Blaster, ...): FM with the DMXOPL instrument
  bank (`music/genmidi.op2`), 18 or 9 voices. The player (`src/opl_synth.c`)
  only writes the chip's registers, so on DOS it drives the sound card, and
  everywhere else emulated chips: [emu8950](https://github.com/digital-sound-antiques/emu8950),
  one for OPL2 and two (with the OPL3's left/right panning) for OPL3; the
  bank only uses what the OPL2 has, so nothing is lost, and emu8950 is far
  lighter than an exact OPL3 emulation. They need no sample bank (a few KB of instruments instead of the 6 MB
  SoundFont) and little processor, which makes them the music for
  handhelds; the sound is the AdLib one. On the older 3DS
  models the emulated chips calculate only every other sample (half rate, a local
  change to emu8950): the same pitch and timing for much less work.
- **MPU-401**: MIDI to an external or daughterboard synth (Sound Canvas,
  Wave Blaster, ...) in UART mode.
- **MT-32** (DOS): a Roland MT-32 or CM-32L behind the MPU-401. It isn't
  General MIDI and can't be told apart from other synths, so pick it by hand.
  The game loads its patch memory with the MT-32 instruments closest to the
  songs' and mirrors the pan, which runs the other way there; the unit is
  reset when the music is closed.
- **OPL2LPT / OPL3LPT** (DOS): the FM music on an adapter that plugs into the
  printer port. They can't be detected, so say which port it is on before
  starting the game (`set OPLLPT=1` for LPT1); they are then offered in
  Sound setup. Don't set it with a printer on that port.

On DOS the ports come from the `BLASTER` variable (`E620` for the EMU8000,
`P330` for the MPU-401), and the song is timed by the real-time clock's
interrupt at 256 Hz, which leaves the PC timer alone. To try the AWE32 in
DOSBox-X, set `sbtype = awe32`; DOSBox-X only turns the EMU8000 on when it
finds a ROM dump (`rompath` in `[emu8k]`), but since the game uses only
its own samples, any 1 MB file does for testing.

## Sound effects

Guns, the knife, doors, lifts, switches, buttons and moving floors, pickups, the barrels, the player's grunts,
the zombie's, the cop's, the zombie dog's, the gazer's, the cyborg's and the beast's voices (sighting, growling or radio chatter
while hunting, attacking, pain, death), the beast's claws and spitting, the energy ball's, the plasma bolt's and the acid's bursts,
treasure, the teleporters, smashed scenery, the critters, thunder, plus the menu and more: 87 sounds in
`data/sounds/`, generated with ElevenLabs' sound-effects model and trimmed
to game length. Any 8- or 16-bit WAV dropped there is packed, converted to
22 kHz mono. `tools/make_sounds.py` still synthesises stand-ins for all but
the critters and thunder (oscillators, noise and filters; the voices from a small vocal-tract
model) into `build/synth_sounds/`, or over the real ones with `--install`.

The game mixes them itself, the same way on every system: up to 32 at
once (4 by default), at 11 kHz (default), 22 kHz or 44 kHz, in stereo
(default) or mono. Stereo comes from where a sound is: things to the left
sound on the left, and farther things are quieter. The mix goes to SDL on
Windows, Linux and macOS, and to the Sound Blaster on DOS, found through
`BLASTER` (`A220 I7 D1 H5`). Where it doesn't give the IRQ or the DMA
channel, an SB16 is asked for them and older cards are tried one channel at a
time. Options > Sound setup only offers what the card can do:

| Card (DSP version) | Mixing |
|---|---|
| Sound Blaster 1.0/1.5 (1.xx) | 8-bit mono, 11 or 22 kHz |
| Sound Blaster 2.0 (2.00 / 2.01+) | 8-bit mono, up to 22 / 44 kHz |
| Sound Blaster Pro (3.xx) | 8-bit, mono up to 44 kHz, stereo up to 22 kHz |
| Sound Blaster 16, AWE32/64 (4.xx) | 16-bit, mono or stereo up to 44 kHz |
| ESS AudioDrive (ES688, ES1688, ES18xx) | 16-bit, mono or stereo up to 44 kHz, in its own mode |
| Windows Sound System (AD1848, CS4231 codecs) | 16-bit, mono or stereo up to 44 kHz |
| Pro Audio Spectrum 16 (16, 16D) | 8-bit mono or stereo up to 44 kHz; 16-bit if its DMA channel is 5 to 7 |

A **Windows Sound System** card, or one with such a mode beside its Sound
Blaster one, is looked for at 530h, 604h, E80h and F40h and preferred to the
Sound Blaster mode, which is only 8-bit on most of them. Its IRQ and DMA
channel are found by trying. It has not been tried on a card yet.

A **Pro Audio Spectrum 16** is looked for at 388h, 384h, 38Ch and 288h, and preferred
to the Sound Blaster mode it imitates. Its DOS driver (`MVSOUND.SYS`) has to have set the
card up: the IRQ and DMA channel are read back from the card's registers, not found by
trying, and a card that has not been set up is passed over. The volumes are whatever the
driver or the PAS mixer program left. It has **not been tried** on a card or in an
emulator, and is written from the Linux driver's register list: if it is silent or
the game stops, choose the Sound Blaster entry (OPTIONS, SOUND) and report it.
An ESS AudioDrive's own 16-bit mode is the one above (`snd_sb.c`).

A **Gravis Ultrasound** (found through `ULTRASND`, and preferred to a Sound
Blaster) mixes the sounds itself, on 8 voices. A card with 1 MB holds them all
beside the music, which frees about 700 KB of RAM; a smaller one is given them
as they are wanted. Options > Sound steps through off and each card found.

With no sound card, DOS plays short tunes on the **PC speaker** for the sounds
that matter: weapons, explosions, your pain and death, monsters seeing you or
attacking, keys, weapons, secrets, locked doors, doors and switches. It plays
one at a time, the more important one winning, and runs beside FM or MIDI
music; Options > Sound can also pick it over a card. The tunes are written in
`data/sounds/pcspeaker.txt`, one line a sound.

On a 486, 11 kHz and a few channels leave the most time for drawing.

## Frankie's remarks

After levels 8, 16 and 24 a page of comic tells how the day is going.

Frankie has something to say at the start of every level and when he
finishes one (ten lines for each, taken in turn), and now and then in
between: on picking up a weapon for the first time or a power-up, finding a
secret, killing three in a row, smashing the scenery, getting badly hurt,
and meeting (and finishing) the boss. He doesn't talk all the time, and
Options > Sound setup can shut him up.

Everything he says is written down in `art/voice/<code>.txt` (`en`, `es`,
`pt`, `fr`, `de`, `it`), one line each with its name. The recordings
(ElevenLabs voices) are `data/sounds/vo_<name>.wav` in English and
`data/lang/<code>/sounds/vo_<name>.wav` in the others. To add a language,
translate `en.txt` into `art/voice/<code>.txt` and put its recordings in
`data/lang/<code>/sounds/` under the same names; a line without one is heard
in English.

**Making the recordings.** [`art/voice/settings.json`](art/voice/settings.json)
keeps what is needed to make more of them: the ElevenLabs model, the voice of
each language (name and id), the tag that sets the delivery, the separator
between lines and how the audio is cut and processed. It holds no API key:
the generation goes through the ElevenLabs connector (or the web app), which
holds the account. The recipe, per language:

1. One generation (one take) with the model and voice of the language, whose
   text is the prefix tag and every line of `art/voice/<code>.txt` in file order,
   joined by the separator. About 1,700 credits per language.
2. Transcribe the result with ElevenLabs' speech to text (about 500 credits) to
   get the time of each word. The pauses of a long generation are too uneven to
   cut at the silences alone.
3. `python tools/split_voice.py <code> voice.mp3 --words voice.words.json --install`
   cuts the lines by counting words, processes them (high-pass, trim, normalise,
   soft clip, fades; mono 22050 Hz 16 bit) and writes
   `data/lang/<code>/sounds/vo_<name>.wav`. Without `--install` the files go to
   `build/voice/<code>/` to listen first.

They are packed at 11 kHz and not kept in memory: each is read from disk
when he says it, into a buffer of about 40 KB.

## Language

The game is in English, Spanish, Portuguese (Brazilian), French, German and
Italian, with voices, and in Dutch, Polish and Catalan, with text only (Frankie
keeps speaking English there, subtitles included). Options > Language switches between them at once (texts, status bar, pictures, help) and is remembered in
`FJONES.CFG`. Until one is chosen there, the game uses the system's
language (on DOS: `SET LANG=es`, or the country set with `COUNTRY=` in
`CONFIG.SYS`) and falls back to English. Where the system has a list of preferred
languages (everywhere but DOS), the first one with a translation is used. `-lang CODE`
overrides both for that run, e.g. `fjones -lang es`, `FJONES -lang en` or
`fjones -lang ca,pt` (the first of the list that exists).

## How it fits together

```
src/
  main.c          fixed-timestep loop
  zone.c          memory for the level, in one block
  music.c         plays the MIDI songs
  sound.c         mixes the sound effects
  frankie.c       when Frankie speaks, and which line
  game.c          title, levels, intermission and win screens, input,
                  settings, the saves behind the menu
  menu.c          main menu, load/save slots, options, help and story pages,
                  high scores
  input.c         keys, mouse, gamepad and what they are bound to
  scores.c        the best of each level, kept in a file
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
  automap.c       the map (Tab): seen walls from above, stats, inventory
  hud.c           status bar (ammo, health, face, weapon slots, score),
                  first-person weapon, messages
  platform.h      the host interface: input, timing, palette, present
  platform/
    plat_sdl3.c   Windows, Linux, the BSDs, macOS, web, Android, PSP, Vita, 3DS (SDL3)
    plat_dos.c    MS-DOS (DJGPP): VGA mode 13h, INT 9 keyboard, uclock timer
    crash_*.c     crash reports, one per system (Windows, POSIX, DOS, PSP, 3DS)
    mus_*.c       music devices (SoundFont, Windows MIDI; AWE32, OPL, MPU-401)
    snd_*.c       sound output (SDL; Sound Blaster)
    gpu.c         the desktop and Android hardware renderer (SDL_GPU)
    hw_scene.c    the plainer hardware renderer's triangles, drawn by
                  hw_psp.c, hw_vita.c, hw_3ds.c and hw_voodoo.c (DOS)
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
  gen_dos_banner.py        writes dos_banner.c (needs pyfiglet)
  test_hardware.py         compares the hardware renderers with the software one, view by view
  glidetest/               GLIDETST.EXE: the 3dfx start-up step by step, for telling a card,
                           a driver and an emulator apart (its README says how)
  bump_version.py          sets the version everywhere (CMakeLists, README)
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

Measured in DOSBox-X with `-bench` (below): a full turn at the start of the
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
detail. The DOS build waits for vertical retrace before copying a frame, so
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

(10 ms is 1% of the processor; multiplies cost more on a real 486 or Pentium
than the emulator counts, so take these as a lower bound.) In the fight above
the whole game slows by 1.6 ms a tic on a 486 with the default 11025 Hz and
four sounds, and 4.4 ms with 22050 Hz and eight; by 3.2 ms on a Pentium 75
with 22050 Hz and four (3.8 with six), and by 0.4 ms on a Pentium 133, 1.3 ms
on a Pentium 200 and 0.2 ms on a Pentium II 300 with 22050 Hz and sixteen.
So the defaults with no config are 11025 Hz stereo with four sounds on a 386
or 486 (as before), 22050 Hz stereo with six on a Pentium and with sixteen on a
Pentium Pro or later. The card still caps the rate and stereo, as ever.

The Pentium DOS build copies each frame to the screen 8 bytes at a time through
the FPU (320x200 and the linear framebuffer modes).

### Hardware rendering

The desktop and Android builds (not the web; for DOS see the Voodoo cards below) draw the 3D view with the
graphics card through SDL_GPU, which is Vulkan on Linux and Android, Metal on macOS and,
on Windows, Vulkan or Direct3D 12. It is on by default; turn it off in OPTIONS,
VIDEO SETUP, RENDERER (it switches at once; the setting is saved). Where the machine can
use more than one graphics API (on Windows, Vulkan and Direct3D 12), GRAPHICS API picks
one (AUTO tries Vulkan first, then Direct3D 12, so a PC without a Vulkan driver still gets
the card); it restarts the hardware renderer on the new one at once, and `-gpuapi vulkan`,
`-gpuapi d3d12` or `-gpuapi metal` starts the game on that one (the command line wins over the
saved choice). There you also find, for the desktop (and, for TEXTURES and MIPMAPS, a Voodoo card: see below), TEXTURES (crisp, as the software renderer looks; balanced, which keeps the square
pixels but softens their edges so they do not shimmer; or smooth), MIPMAPS
(smaller sizes of the textures at a distance, made when the level loads, not
kept in DATA.PAK, which is the same as the DOS one; with them on, surfaces seen
at a slant are filtered anisotropically), EFFECTS (ambient occlusion in corners
and where things meet the floor, a glow round very bright things, a vignette) and
ANTI-ALIASING (4 samples a pixel, if the card can) and MOTION BLUR (off by default: a smear
along quick turns of the view). Floors that hurt (lava, sludge) also shimmer, as part of EFFECTS. `-gpu` and `-gpusmooth`
start the game with it on. If the machine has no usable GPU the ordinary
renderer stays.
The PSP, PS Vita and 3DS builds have a plainer renderer of their own
(`src/platform/hw_scene.c` with `hw_psp.c`, `hw_vita.c` and `hw_3ds.c`), also
on by default: the same walls, floors, sky, sprites, decals, marks and
weather, lit with the software renderer's distance fade, but no moving lights,
mipmaps, shimmer, effects, anti-aliasing or motion blur. It has only been run
in emulators (PPSSPP, Vita3K and Azahar); if it misbehaves on a real machine,
choose the software renderer in the same menu.

The status bar, menus, fonts, automap and the weapon are still drawn in
software and laid over the 3D view, so everything in the game looks as it
does.

What the GPU draws: walls, floors and ceilings (lit with the software
renderer's light tables, distance fade included), the sky, every sprite
(things, particles, critters) as upright billboards, wall decals, blood and
other marks on walls and floors, grates, rain and snow (real drops in the world, hidden
by walls), and the red hurt flash. Things that glow are see-through (plasma
balls, acid, teleporter orbs, blasts, sparks and smoke: `alpha` in the monster
table of `p_mobj.c`) and light what is round them (shots, blasts, flames, the
muzzle flash; the nearest 16), on top of the sectors' own light. Such a light only
reaches the rooms joined to its own by openings within its radius, so a blast does not
light the room behind the wall.

### 3dfx Voodoo cards (DOS)

The 486 and Pentium builds (not the 386 one) can draw the 3D view on a 3dfx
Voodoo card, with the same renderer as the consoles'. It is the same
`FJONES.EXE` with or without one.

**What you need**

- A PC with a Voodoo card and **16 MB of RAM**. On 8 MB there is no room for
  the driver and the textures, so the game draws in software there. (What it
  checks is that DOS gives it 10 MB or more.)
- The `GLIDE` folder next to `FJONES.EXE`. The 486 and Pentium packages come
  with it: unzip and play. The card is found on the PCI bus and the driver for
  it is loaded:

  | Card | File |
  | --- | --- |
  | Voodoo Graphics (Voodoo 1) | `GLIDE\VOODOO1.DXE` |
  | Voodoo2 | `GLIDE\VOODOO2.DXE` |
  | Banshee, Voodoo3 | `GLIDE\VOODOO3.DXE` |
  | Voodoo4, Voodoo5 | `GLIDE\VOODOO4.DXE` |

**The drivers** are [Glide](https://github.com/sezero/glide), in the
`third_party/glide` submodule, under 3dfx's own licence (`GLIDE\COPYING`); the
release publishes their source next to the packages (`GLIDE\SOURCE.TXT` says where;
anyone passing the drivers on has to offer it too), and `CREDITS.txt` has the
permission that lets the GPL game be combined with them. To build them yourself,
on Linux or in WSL, with DJGPP, `nasm` and a `gcc` that makes 32-bit programs:

```sh
git submodule update --init third_party/glide
scripts/build_glide.sh        # into build/glide, where the packaging looks
```

**Turning it on and off.** OPTIONS, VIDEO SETUP, RENDERER switches between
hardware and software at once, and the choice is saved. A new installation
starts in hardware. If you had already played without the card or the driver,
software is what was saved: turn it on there.

**If RENDERER is not in the menu**, the game did not find a 3dfx card, or the
file for it in `GLIDE`, or enough memory; or the driver did not load or could
not open the screen, in which case the game stays in software until it is
started again. Check that the file is the one for your card.

**What you get.** Walls, floors, sky, sprites, decals, marks and weather are
drawn by the card, lit as in software; there are no moving lights. The weapon,
status bar and menus are drawn as always and copied to the card, with the menu's
fade applied to the 3D view behind it while the text stays bright. The picture is
640x480 whatever RESOLUTION says (on a Voodoo 1 or 2 the monitor is switched to
the card, through its pass-through cable).

The sky is a far cylinder drawn first, so a pixel no polygon covers shows sky in the
middle of a wall. Two things keep that from happening: every opaque triangle is grown
by 0.6 pixel from its centre (the card's sub-pixel precision leaves hairline cracks
between neighbours, and the depth test hides the overlap), and each wall piece
overlaps the next by one map unit (the BSP splits walls into pieces that otherwise
leave a thin slit).

**Texture options.** OPTIONS, VIDEO SETUP, TEXTURES and MIPMAPS work on the card too.
Crisp, the default, samples by points as the software renderer does; balanced
filters bilinearly what is shrunk (surfaces that are farther than a pixel a
texel) and keeps the square pixels close up; smooth filters everything. The 3D view is
also dithered when it is not crisp, which takes the bands out of the gradients of
light that 16-bit colour makes. Mipmaps give the card smaller sizes of each wall and
floor texture to choose from by the distance, which stops the shimmer of far
brick: they take a third more of the card's texture memory, so fewer
textures stay on it and more are sent again, and the nearest palette colour of
each average is found as the first one is made (a 36 KB table, made then). Sprites, decals and grates have see-through
pixels and are always sampled by points, or their edges would blur into the key
colour. A new installation starts crisp and without mipmaps; a settings file saved
before these options worked has the desktop's defaults in it (smooth, mipmaps on).

**How far it has been tried:** only a Voodoo Graphics, emulated by DOSBox-X and
DOSBox Staging. No real card or other model yet: the other three drivers are built
but untried. In DOSBox-X an automated test that jumps from level to level has
sometimes stopped dead, which it has not done in DOSBox Staging; if the game
freezes, try Staging, or choose the software renderer. To try it in DOSBox-X, use
`scripts/dosbox-pentium.conf` (the 486 profile has no PCI bus) with
`voodoo_card = software` in a `[voodoo]` section.

**Other emulators.** 86Box 6.0 emulating a Voodoo3 (card `voodoo3_2k_pci`) runs the game on the hardware renderer. With an emulated Voodoo 1 (86Box, PCem 17) or Voodoo 2 (PCem) the game stops inside the driver's start-up, in a loop that waits for the card to go idle; a rebuilt driver with extra counters in those loops did get through once, so it looks timing-dependent and is probably the emulators, not the game. `tools/glidetest` builds `GLIDETST.EXE`, a small program that does the same start-up step by step and logs each one to `GLIDETST.TXT`, for telling a card, a driver and an emulator apart (run it with a `GLIDE` folder next to it; `SET SST_INITDEBUG=1` makes the Voodoo 1 driver print its own steps). It has not been tried on a real card.

The shaders are in `shaders/` and are compiled by `python tools/build_shaders.py`
(needs `glslangValidator` and `spirv-cross`; on Windows it runs them through
WSL, and uses the Windows SDK's `fxc.exe` for the Direct3D 12 shaders) into
`src/platform/gpu_shaders.h` as SPIR-V, Metal source and DXBC (shader model 5.1,
made from the HLSL that `spirv-cross` writes). That header
is committed, so a normal build needs neither tool; CMake warns when the
shaders are newer than it. With `FJ_GPUSHOT=<folder>` in the environment the
first 40 frames are saved there as BMPs (`shotNN`: the 3D view, `compNN`: with
the status bar), which is how the renderer is tested without looking at a
window.

### Developer options

| Option | Effect |
|--------|--------|
| `-bench [frames]` | loads the first level, turns a full circle over that many frames (default 140), then times 350 tics of the simulation, and appends both (and, on DOS, the heap size) to `FJBENCH.TXT` (next to the saves) and quits |
| `-checkmaps` | loads every level to see that they are sound (startup only reads their names), writes the result to `FJBENCH.TXT` and quits |
| `-res N` | resolution for the run: 0 320x200, 1 320x240, 2 640x400, 3 640x480, 4 800x600, 5 adaptive |
| `-detail N` | detail for the run: 0 high, 1 low, 2 potato |
| `-lang CODE` | language (`en`, `es`) |
| `-skill N` | difficulty for `-bench`: 0 easy, 1 normal (default), 2 hard |
| `-testlevels [places [tics]]` | plays every level for the tests: draws it from `places` points (default 40), runs `tics` tics asleep and awake (350), saves and loads it, and logs the memory to `FJTEST.TXT` (see [Testing](#testing)) |
| `-testmulti [players]` | every level with that many players in the game (default 4, from 1 to the most the platform has: 16, or 8 on DOS and the handhelds): checks that each has a place of its own, draws the view of each, plays `-testlevels`-style tics, and logs to `FJTEST.TXT` |
| `-testnet [guests [loss% [ms]]]` | the network code on a simulated network (default 3 guests, no loss): messages and the reliable channel under bad lines, then every level with guests joining the host, playing, and (on every 4th level) following it to another one; checks that what each guest is told matches what the host holds (things, the guest's own player, doors and lights, sounds and effects). Logs to `FJTEST.TXT`; use `FJ_SAVE_DIR` like the other tests |
| `-host [port]` | hosts (the menu does too) a co-op game on that UDP port (default 27960) and starts it; the host plays too. With `-respawn key\|delay [seconds]\|level`: a dead player starts again on a key, after a delay, or only with the next level |
| `-connect host[:port]` | joins a game hosted with `-host` |
| `-deathmatch [minutes [frags]]`, `-friendlyfire` | with `-host`: a deathmatch (no spawn protection, arriving on a player kills them, taken pickups come back, shots judged against what the shooter saw) that ends at the time or frag limit (0 or left out: none) and starts again; `-friendlyfire` lets co-op players hurt each other |
| `-dmmap N`, `-players N` | with `-host -deathmatch`: start on deathmatch map N (1-8, then they rotate after each match), and the most players allowed |
| `FJ_NET_LOSS=percent`, `FJ_NET_DELAY=ms` | (environment, development) make the UDP sockets a bad line: that share of arriving packets is dropped, the rest held back that long (plus some jitter). `python tools/test_net.py --guests 3 --loss 10 --delay 60` runs a host and guests as separate programs on the loopback and compares what each side saw |
| `-testnet`, `-testhost`, `-testguest`, `-testlink`, `-testdm`, ... (DOS) | the network tests are **not in the ordinary DOS program**: it has 8 MB and the multiplayer code already cost it some 100 KB. `python tools/test_net_dos.py [--serial] --build` makes its own DOS build (`build/dos-nettest`, `-DFJ_DOS_NET_TESTS=ON`) and runs a host and a guest in two DOSBox-X instances (IPX, or the cable with `--serial`) |
| `-com N` | (DOS) play over a null-modem cable on COM1..4 instead of IPX (two players; the menu's *Connection* row does the same). 115200 baud, 8N1, interrupt-driven 16550, SLIP framing with a CRC-16 on each packet. `tools/test_net_dos.py --serial` runs a host and a guest in two DOSBox-X windows joined by its `nullmodem` (TCP 25000) |
| `-testlink listen\|send` | two programs on the machine's link (UDP, or IPX on DOS) for finding out why they do not hear each other: one answers what reaches its socket, the other broadcasts and counts the answers, to `FJLINK.TXT` |
| `FJ_IPX_DEBUG=1` | (DOS, environment) writes what the IPX driver did to `FJIPX.LOG`: the address, packets sent and received, errors |
| `-testbrowse` | asks the local network for games (broadcast; with `FJ_NET_LOCAL=1` it asks this machine) and lists what answered, to `FJBROWSE.TXT`; `tools/test_net.py --browse` runs it against a host |
| `-testdm [players [tics]]` | the eight deathmatch maps (`tools/levelgen/build_dm.py`): no monsters, every weapon, armour, health and ammunition to pick up, players start apart, and two runs of the same tics give the same state. Logs to `FJDM.TXT`; use `FJ_SAVE_DIR` |
| `-testcoop` | the co-op rules on every level: starts of players 2 to 4, backpacks, the three respawn modes, carrying each player's things to the next level, players standing on one another walking apart, and the deathmatch rules (no protection, arriving on a player kills them). Logs to `FJCOOP.TXT`; use `FJ_SAVE_DIR` |
| `-testhost port [guests [tics [level]]]`, `-testguest host:port [tics]` | two programs playing together over UDP on this machine (loopback only): the host logs what it sent, the guest what it took in and how far its prediction was off. Logs to `FJHOST.TXT` / `FJGUEST.TXT`; use `FJ_SAVE_DIR` |
| `-gpu`, `-gpusmooth` | draws the 3D view on the graphics card instead of in software (see [Hardware rendering](#hardware-rendering)); `-gpusmooth` is the same (the hardware renderer starts with smooth textures and the enhancements on except motion blur; change them in the video menu) |
| `-gpuapi NAME` | the graphics API of the hardware renderer: `vulkan`, `d3d12` (or `direct3d12`) or `metal`; also turns the hardware renderer on. One the machine lacks falls back to the best it has |
| `-drawtest` | checks that the assembly and C drawing loops give the same pixels, writes the result to `FJBENCH.TXT` and quits (builds with assembly only) |
| `-noasm` | draws with the C loops (builds with assembly only) |
| `-nodetect` | DOS: looks for no sound card, music chip or Voodoo (for a machine where probing hangs); also `FJ_NODETECT` in the environment |
| `-detect` | DOS: looks again after a start that never finished its probing (see [Performance](#performance)) |

On Windows, Linux and macOS, `-bench`, `-checkmaps` and `-drawtest` play any
music with TinySoundFont, so a run with `SDL_VIDEO_DRIVER=dummy` and
`SDL_AUDIO_DRIVER=dummy` in the environment shows and plays nothing.

For example `FJONES -bench 140 -res 3 -detail 1`. In a DOSBox-X batch file,
end with `EXIT` so the window closes by itself.

### Testing

`python tools/test_game.py [windows] [dosbox] [86box]` plays all 32 levels through
(`-testlevels`): each is loaded, drawn from many places both ways round, run asleep and with
every monster awake, saved, loaded and compared, and freed, and the memory is logged at every
step. It checks that nothing crashed, that the renderer's limits (visplanes and drawsegs; the
log says how many a view used at most) were never hit, that memory is given back between
levels, and, on DOS, that the heap stays inside 8 MB with room to spare. Every run goes in a new
folder of `build/test-runs/`, and the player's own saves are never touched (`FJ_SAVE_DIR`
sets the folder for saves and logs, `FJ_TEST=1` turns off message boxes). The targets are
Windows (silent, SDL's dummy drivers), the 486 profile of DOSBox-X and the 486 machine of 86Box.
The emulator runs take a while. The same steps are in `.claude/skills/test-game`.

The renderer's limits are 384 visplanes (their column arrays are made when a view first needs
them, and given back between levels, so DOS doesn't pay for views it never sees) and 1280
drawsegs, 768 on DOS. The biggest views (level 27 across its water) need about 310 and 810
at 800x600. Past a limit the game draws what it can: some far walls, props or floors go missing,
but it doesn't crash.

## Resources: DATA.PAK

Everything the game loads comes from `DATA.PAK`, which must sit next to the
executable. The build packs every file under `data/` into it (rerunning
whenever a file there changes) and copies it into the output directory.

The format is a WAD-like archive. All integers are little-endian:

| Part      | Size         | Contents |
|-----------|--------------|----------|
| Header    | 16 bytes     | `char magic[4] = "FJPK"`, `u32 version = 1`, `u32 count`, `u32 dir_offset` |
| Directory | count × 64   | per entry: `u32 offset`, `u32 size`, `char name[56]` |
| Data      | rest of file | the files, uncompressed, one after another |

Entry names are paths relative to `data/`: lowercase, `/` separators, at
most 55 ASCII bytes, NUL-padded. The directory is sorted by name so the game
can binary-search it. At startup the game reads only the header and
directory; each resource is read from disk when the game asks for it.

```sh
python tools/mkpak.py build DATA.PAK data   # what the build runs
python tools/mkpak.py list DATA.PAK         # show the directory
```

Some source formats are converted while packing, so the game only ever reads
data it can use directly. The full formats are documented at the top of
`tools/mkpak.py` and `tools/mapbuild.py`.

| Source in `data/`    | Entry in DATA.PAK | Contents |
|----------------------|-------------------|----------|
| `gfx/*.png`          | `.img`            | image with a palette (title, logo and win screens); an indexed PNG keeps its own palette |
| `textures/*.png`     | `.tex`            | wall texture, column-major; sizes must be powers of two |
| `flats/*.png`        | `.flt`            | 64x64 floor/ceiling texture |
| `sprites/*.png`      | `.spr`            | sprite as columns of opaque runs; pixels with alpha below 128 are skipped; origin bottom centre |
| `hud/*.png`          | `.pic`            | status bar graphics |
| `colormap.cmap`      | `colormap.lmp`    | 32 light tables computed from `palette.pal` |
| `translations/*.trans` | `translations/*.lmp` | a 256-byte colour swap computed from `palette.pal` |
| `maps/*.json`        | `.map`            | level, compiled to lines, sides, sectors and a BSP |
| `sounds/*.wav`       | `.snd`            | sound effect: 22 kHz, 8-bit mono |
| `fonts/<name>/`      | `fonts/<name>.fnt` | a font: `font.json` plus one `uXXXX.png` per character |
| `lang/<code>.ini`    | `lang/<code>.ini` | the texts of one language, checked against `en.ini` |
| `lang/<code>/<path>` | `lang/<code>/<entry>` | `<path>` in that language, converted like the original |

Source PNGs can be any kind: grayscale, RGB, RGBA or indexed, 1 to 16 bits
per channel, interlaced or not. Colors already in the game palette
(`data/palette.pal`, 16 ramps of 16 shades) are used as they are; any other
color is dithered to the game palette (Floyd-Steinberg). Art drawn with the
game palette therefore packs exactly, and any other art is converted
automatically. The one exception is an indexed PNG in `gfx/`, which keeps
its own palette. Only sprites can be transparent; other images are opaque,
with partly transparent pixels blended onto black.

`tools/gen_placeholder_art.py` regenerates `palette.pal` and all the
placeholder textures, flats, sprites and the status bar. Replace any of
those PNGs with real art: the script only writes indexed PNGs, and leaves
any existing PNG that is not indexed (truecolor, as most tools save) alone,
so rerunning it keeps real art. `--force` puts the placeholders back.
`gen_placeholder_art.py --text-images` redraws only the images with words in
them (status bar labels, exit sign) in every language, leaving
the rest alone.

### Generated art

Much of the art is generated with PixelLab, in a 90s action / rock'n'roll
style. Single pictures (textures, flats, pickups) go straight into `data/`.
Art that needs arranging has its sources in `art/`, and
`python tools/build_art.py` builds it into `data/`:

- `art/icon/icon.png`: the hero's face at 128x128 for the program icon.
  `python tools/build_icon.py` turns it into `res/fjones.ico` and
  `res/fjones.icns`, using the status bar face (`art/faces/base.png`,
  without its background) for 16 to 32 pixels, where it reads better, and
  whole-number enlargements for the large sizes.
- `art/faces/`: the hero's 32x32 portrait (`base.png`), grin, rage, four
  injured versions and dead, made by editing the portrait so he stays the
  same. The script builds the 26 status bar frames: looking left and right
  by moving pupils and head, and grin and rage at each pain level by laying
  that level's injuries over them.
- `art/weapons/`: first-person knife, pistol, shotgun, submachine gun,
  grenade launcher and plasma blaster (plus the shotgun and the launcher
  broken open and being loaded). The submachine gun's pickup is
  `art/props/p_smg.png`, the plasma blaster's `p_plasgun.png` and the plasma
  pack `p_plasma.png`; the plasma bolt is `art/effects/plas1-2.png` and its
  blast `pboom1-4.png`. The launcher's pickup is `art/props/p_glaunch.png`, the grenade crate
  `p_grenades.png`, the roast turkey `turkey.png` and the can of beer `beer.png` (health), the berserker orb `p_berserk.png` and the life force `p_lifeforce.png` and the boots `p_boots.png` (the orbs float: `HOVER` in `build_art.py` adds air under it), the treasures `bills.png`, `coins.png`, `moneybag.png` and `goldbar.png`, and the grenade in flight `art/effects/grenade.png`,
  which the script turns a quarter at a time into `gren1-4`; the status
  bar's slot 4 icon (`data/hud/arms.png`) is drawn from the pickup. The script makes the swing and recoil
  frames by moving them, draws the muzzle flashes, and extends arms that
  the picture cuts off at a side, so they reach the edge of the screen.
- `art/effects/`: bullet puff and knife spark, three frames each, halved
  to 16x16; the script fades the third frame out for a fourth. Blood (four
  frames) is halved too. The barrel explosion (`boom1-5`) is kept at 64x64.
  The beast's acid glob is `acid1-2.png` (each also mirrored: four frames of
  wobbling, 12 high) and its splash `asplash1-4.png`.
- `art/monsters/<name>/<animation>/<direction>/frame_NNN.png`: monster
  animations as PixelLab exports a character (`idle`, `walk`, `attack` in
  eight directions, and the beast's `spit`; `death` facing south only).
  The beast is drawn 15% larger than the others, a head taller than a man. The script cuts every frame
  to one box centred on the feet, so the monster doesn't jump about as it
  turns, and drops each death frame to the floor. The sprites are
  `<prefix>_<animation><frame>_<rotation>` (rotation 0 facing the viewer,
  1 its front turned to the viewer's left, round to 7) and
  `<prefix>_die<frame>`; prefixes are in `MONSTERS` in the script.
- `art/title/`: the title picture (`title.png`, 320x200 with no text: the
  hero grinning as he shotguns zombies) and the game's name (`logo.png`,
  "Frankie Jones 3D" over an explosion, transparent). They become `gfx/title.png` and `gfx/logo.png` with one
  256-color palette made for them, color 0 black and transparent in the
  logo; the game draws the logo over the picture. A language can have its
  own name: `art/title/lang/<code>/logo.png` becomes
  `lang/<code>/gfx/logo.png`, in the same palette.
  `art/title/unused/` keeps earlier versions (a close-up of the scene, the
  old FJONES logo, another take on the new one).
- `art/menu/skull.png`: the menu cursor, a skull in sunglasses (PixelLab).
  It keeps its own colors; the game matches them to the palette showing.
- `art/ui/disk.png`: a red 3.5" diskette (PixelLab), shown in the bottom
  left corner while the game loads: at startup (the screen comes up first,
  before the sprites and the level names load behind it) and on entering a
  level, new or loaded (the screen is black then: scenes change behind a star-shaped curtain that closes and opens again). It
  is cropped to its 26 pixels and kept with its own colors like the menu
  cursor, scaled with the HUD on larger screens.
- `art/skies/`: the four skies (day, afternoon, sunset, night), sky and
  clouds only, drawn 320 wide. The script makes 256x128 textures that wrap
  without a visible seam: the 64 extra columns overlap the first ones, and
  each row switches from one to the other where they look most alike,
  along a line that winds between the clouds ("image quilting").
- `art/props/`: lamp, column and barrel, cropped (the barrel scaled to
  barrel height). `art/props/unused/` has props with no thing type yet
  (amplifier stack, jukebox, arcade cabinet).
- `art/switches/`: a lever switch and a push button, each off and on
  (`lever.png`, `lever_on.png`, `button.png`, `button_on.png`). The script
  makes them the decals `dc_lever`, `dc_button` and their `_on` versions
  (off and on cropped alike, so they line up), and also sets them into
  five walls (`tech1`, `metal1`, `stone1`, `brick1`, `concrete1`) as the
  textures `sw<wall>` and `bt<wall>` with their `_on` versions (`swtech`,
  `swtech_on`, `btconc`, ...), the panel's centre 48 units above the floor,
  with a soft shadow.
- `art/decals/`: wall decals (PixelLab), cropped into
  `data/sprites/dc_<name>.png`.
- `art/player/`: the player as seen by the others in a network game (PixelLab): Frankie in his blue Hawaiian shirt, `<animation>/<direction>/frame_NNN.png` as PixelLab exports a character (92x92; idle, walk and attack in south, south-east, east, north-east and north, death in south) and `rotations/`. `python tools/build_player_art.py` makes `pl_*` sprites of them: it picks the frames, mirrors the east side for the west, cuts one box about the feet, fits the colours to the game palette and drops the death frames to the floor. Only the shirt's blues change with the 16 player colours (a 256-byte remap table each, no extra sprites; `src/r_main.c`, chosen by `tools/pick_player_colors.py --min-val 0.7`); `build_player_art.py --swatch out.png` draws all 16. The dead player's backpack is `tools/gen_player_art.py`.

Wall textures, flats: `brick1`, `door1`, `lift1`, `metal1`, `stone1`,
`tech1`, `wood1` and the newer `concrete1` (cracked bunker concrete),
`bathtile` (grimy white tiles), `pipes1` (rusty pipes and valves),
`computer1` (mainframe panels and tape reels), `marble1` (green marble),
`cave1` (dark rock), `neon1` (black tiles with a blue neon strip),
`crates1` (stacked crates), `sandstn1` (sandstone blocks) and `leather1`
(padded leather) are walls; the floors and ceilings are `floor1`, `floor2`,
`ceil1`, `ceil2`, `dirt1`, `grass1`, `slime1`, `liftflr`, the hazards `lava1`, `sludge1` and `hotrock1` and the newer
`concflr` (concrete with yellow lines), `grate1` (steel grate), `lino1`
(green and cream linoleum), `cobble1` (wet cobblestones), `lightpnl`
(fluorescent light panels) and `rustceil` (rusty riveted plates). The
PixelLab ones are 64x64 tiles; walls repeat theirs twice to 64x128.

### Texts and languages

Every text the player sees lives in `data/lang/<code>.ini`: `en.ini`
(English, the reference), `es.ini`, `pt.ini`, `fr.ini`, `de.ini`, `it.ini`, `nl.ini`, `pl.ini` and `ca.ini`. Lines are `key = value`,
UTF-8, `#` for comments, `\n` for a line break:

```ini
door.need_red = NECESITAS UNA TARJETA ROJA
intermission.stats = SALUD %d%%   PUNTOS %ld
level.01.name = Puerta del Puesto
```

- Values may use any Latin-1 character and the Polish letters (what the fonts have).
- printf placeholders (`%d`, `%02d`, `%ld`, `%s`) must stay, in the same
  order as in `en.ini`; the packer and the game both check.
- A key missing from a language falls back to English (the packer lists
  them); an unknown key is an error, which catches typos.
- `level.NN.name` names the levels; without it the name in the map is used.
- The keys the code uses are listed in `src/lang.h` (`TEXT_LIST`).

**Translated resources.** Any file in DATA.PAK can have a per-language
version: put it under `data/lang/<code>/` with the same path. While Spanish
is active, `data/lang/es/hud/stbar.png` replaces `data/hud/stbar.png`, and
so on for images, sprites, textures, anything. Spanish has its own status
bar labels and exit sign this way (and its own ending text, `text/ending.txt`). The packer rejects a
translation whose original does not exist.

**Longer texts.** `data/text/help.txt` and `data/text/story.txt` are the
Help and Story pages: plain UTF-8, wrapped to the screen, a blank line
between paragraphs. Translate them as `data/lang/<code>/text/...`.

**Adding a language:** copy `en.ini` to `<code>.ini` (ISO 639 code, e.g.
`fr.ini`) and translate it (`language.name` is what the options show for
it; every `lang/<code>.ini` in DATA.PAK is offered there), add translated images under `data/lang/<code>/`
(for the placeholders, add the language to `IMAGE_TEXTS` in
`tools/gen_placeholder_art.py` and run it with `--text-images`), and
rebuild. On DOS, detection by country code knows the countries of the six
languages above; extend `plat_language()` in `src/platform/plat_dos.c` for
others (`-lang` and `SET LANG=` work regardless). The cover page of the web build
has its own texts in `web/shell.html` (`TEXT` and `NOTE`): add the language there
too.

**Which voices go into DATA.PAK.** The texts and pictures of every language are always
in the pack (they are small), but the spoken lines of Frankie, `lang/<code>/sounds/`, are the
bulk of a language (about 0.8 MB each, packed at 11 kHz), so they can be left out. By
default every platform's pack has every language's voices. A language whose voices are
not in the pack is still offered, and Frankie speaks English in it (the sound falls back
like any other translated file). For a smaller download or disk image, pass the list of
the languages to keep (English's are always in):

```sh
python tools/mkpak.py build DATA.PAK data --voices es,fr     # these
python tools/mkpak.py build DATA.PAK data --voices all       # all of them
cmake -S . -B build/web -DFJ_VOICES=es,fr ...                # a CMake build of any platform
FJ_VOICES=es,fr cmake -P scripts/package.cmake web android   # the package script
```

`FJ_VOICES` (an environment variable, or the CMake variable of that name) is read by the
build and by `scripts/package.cmake`, which otherwise makes one pack for every platform
(`build/pak/DATA-all.PAK`). The CI makes it once (`data-pak`) and each job downloads it;
edit the `pak` job in `.github/workflows/ci.yml` to change the list.

### Fonts

Text uses two bitmap fonts, both based on Freedoom's (BSD license; see
`CREDITS.txt`):

- **small** (`data/fonts/small/`): 7-pixel capitals, red by default.
  Messages, stats and prompts. It has no lowercase; lowercase prints as
  capitals.
- **medium** (`data/fonts/medium/`): "Denex", 15 pixels, chrome by default,
  lowercase as small capitals. Headings and the status bar numbers.

Each character is its own PNG, named by its code in hex (`u0041.png` is
`A`, `u00f1.png` is `ñ`), all as tall as the font's cell: `ascent` rows for
accents, the `cap` rows of the capitals, `descent` rows for cedillas (see
`font.json`, which also sets the letter spacing, the space width and the
default tint). To change a character, edit or replace its PNG and rebuild.
Draw in grays: only brightness is kept (16 shades), and the game colors
text with a tint (chrome, red, gold, green, blue, gray) mapped onto the
palette in use, so any text can take any tint, even on the title and win
screens with their own palettes.

Text in the code and in level names is UTF-8 and covers Latin-1 (ASCII plus
accented letters, `¡ ¿ « » ß Æ Ø ©` and the like) and the sixteen Polish letters
(`Ą Ć Ę Ł Ń Ś Ź Ż` and their lowercase), which sit in the spare slots 0x80-0x8F of
each font (`EXTRA_LETTERS` in `tools/mkpak.py`, the same table in `src/font.c`);
anything else prints as `?`. The 8x8 font is kept only for debug output (the frame counter).

`tools/import_freedoom_fonts.py` fetched the originals from a pinned
Freedoom commit, and `tools/gen_font_latin1.py` made the Latin-1
characters (accents placed on the base letters; symbols drawn as masks and
shaded in each font's style). Both keep existing glyphs unless run with
`--force`, so hand edits are safe.

### Levels

The game has 32 levels (`NUM_LEVELS` in `src/game.h`), played in order:
`data/maps/level01.json` to `level32.json`. Each level ends when the player
uses (Space/E) the `exit` thing, a terminal; then a summary screen shows
health, score, the share of the level's enemies killed and of its treasure
found (100% when the level has none), and names the next level. After the last one comes the ending: a picture (`art/ending/ending.png`,
from PixelLab, made into `gfx/win.png` by `build_art.py`) of Frankie shaking
hands with the President, a caricature of a certain real politician, under
which the ending text (`text/ending.txt`, one file a language) scrolls up,
7 pixels a second, with the number of levels and the final score at the
end; Enter skips it. Health carries over
between levels. At startup only each level's name is read (from the
map's header); `-checkmaps` loads every level to report a missing or broken
map.

They climb in size from level 1 to level 31, and level 32 is the finale: it
has the only boss, the demon, and killing it ends the game. They come in eight
themed wings of four (a strip
mall, an arcade, a shopping mall, a TV studio, a dot-com office, a rave
warehouse, a drive-in and waterpark, the Core bunker).

The *geometry* of levels 1-31 (rooms, outdoor areas,
caves, stairs, lifts, doors, switches, teleporters, scrolling walls) comes from the
maps of freely licensed community WADs from the idgames archive (CC BY, CC BY-SA or
"authors may use as a base"; the source map, authors and license of each level are in
`CREDITS.txt`), converted by `tools/levelgen/from_wad.py` (`python tools/levelgen/from_wad.py a.wad b.wad
--auto 31`: it takes the maps of the given WADs, leaves out boss maps, maps with more
than 1300 sectors and maps that cannot be finished, orders the rest by size and turns them into
levels 1..31; any Doom-format WAD works, whose author's license allows it). `tools/wad2json.py` does
the conversion proper (textures and flats become the wing's, Doom decoration becomes
our props; every line that moves something keeps what it does, how fast and which key it
needs, Boom's generalized types included; monster teleporters and the sectors that carry
sound into the rooms where monsters wait for them come across too); `levelgen/populate.py` then adds keys (where the map had them, if the player can get there, else as near
as they can), the exit (where the map's own is, if the player
can be got there), monsters, ammo,
health and treasure for that level number, and `levelgen/reach.py` plays the level out
(keys, switches, teleporters, steps) to repair what cannot be finished (pits the player
could not climb out of are raised into stairs, switches out of reach get a new one,
`check.playability_check` verifies the result, including that no door can close for good behind the player
with nothing on their side to open it again: `python tools/levelgen/test_lockin.py` tests that check). Level 32 (the boss arena) is still made by
the generator below.

Three more passes keep converted levels fair. `levelgen/telecheck.py` takes out any
teleporter that would not land the player inside the map, with room to stand and a way on
to the exit. `levelgen/fit.py` moves monsters that don't fit where the original had them,
and any that could see the player's start to the nearest spot out of sight. It also adds
any weapon met by that level which the map would otherwise lack.
`levelgen/squads.py` turns about 30% of each group of zombies (any within 512 map units of
each other, chained; never more than half of a group, and lone zombies are left) into
cops, who shoot: a zombie out of reach is no danger, a cop is. They have the same
health, size and speed, so the ammo and health balance does not move, and each drops
a clip. Level 1 is left alone: cops come in from level 2. `populate.py` and `generate.py`
call it for new levels; it can also be run on the files in `data/maps`, **once**
(`python tools/levelgen/squads.py`, `-n` to only report): a second run swaps some more.

Last, `levelgen/decorate.py` gives each level its looks, by its wing's theme: up to 90
wall decals, a mix of scenery objects instead of the same few, and more of them against
the walls of levels that have little (never leaving less room than the player needs to
pass). Both generators run it. It can also be run on maps already made
(`python tools/levelgen/decorate.py`, `--out DIR` to try it on copies); a map it has
done is left alone.

Level 32 comes from the generator, `python tools/levelgen/generate.py 32`.
It can make any level from its number (`--preview` draws the plan too), but
**without a number it writes all 32, replacing the converted ones**. Each
comes from its number alone (a fixed seed), so a rerun gives the same map; edit the
curve in `tools/levelgen/themes.py` (size, monsters, secrets, gates, the look of
each wing) and the rules in `build.py`. How a level is made: the map is cut
by BSP into cells, each holding a room (rectangle, L, cross, octagon, or a
Perlin-noise cave from level 8), joined by routed corridors into a spanning
tree plus loops; then pillars, raised platforms, cave terraces and
lava or sludge pools (from level 10, with boots lying upstream), floors of
different heights (stairs or lifts between them), plain doors, keycard doors
(red from 3, yellow from 7) and switch-opened doors (from 10) on bridges of the
path to the exit, with every key or switch on the near side (the generator floods
the map to check), crusher corridors (from 14), 3 secrets growing to 12 (hidden
and breakable doors to closets holding treasure and power-ups; converted levels can also have
illusory walls: edge attribute `illusory`, a wall that looks, shoots and maps as solid but can be
walked through), monsters by
tier, and pickups. In every level with secrets, converted or generated, the
gold and money bags are in the secret sectors, and only a little loose change
lies in the open. A level grows from about 3000x3000 units at level 1 to
9000x9000 at 31; level 32 puts the demon in the biggest far room, with its ammo
around it, and no exit: killing it ends the game. `tools/levelgen/check.py`
verifies, for each level, that the ammo lying in the open (secrets and drops
not counted) is worth more than the health of all its monsters, at pessimistic
yields (bullet 6, shell 20, plasma 9, grenade 60 damage), that every thing is inside a
room, and that no key or switch lies behind its own gate. `tools/levelpreview.py`
draws any level to a PNG for review.

A level is a JSON file of sectors, each a polygon with floor/ceiling
heights, textures and light, plus things. The builder finds which edges are
shared (two-sided lines) and which are walls, splits T-junctions, picks
sensible upper/lower textures, and builds the BSP. A trimmed example:

```json
{
  "name": "Outpost Gate",
  "sky": "sky1",
  "defaults": {"floortex": "floor1", "ceiltex": "ceil2", "wall": "tech1", "light": 160},
  "sectors": [
    {"floor": 0, "ceil": 128, "light": 192,
     "poly": [[0, -256], [0, 224], [640, 224], [640, -256]]},
    {"type": "door", "floor": 0, "ceil": 128, "upper": "door1", "wall": "doortrak",
     "poly": [[256, 224], [256, 256], [384, 256], [384, 224]]}
  ],
  "things": [{"type": "player", "x": 320, "y": -128, "angle": 90},
             {"type": "exit", "x": 320, "y": 160}]
}
```

`name` (up to 31 characters) is shown when the level starts and on the
summary screen. Sector `type` can be `door` (opens on use, closes after a
few seconds) or `lift` (lowers to its lowest neighbour, waits, comes back).
A door with `"lock": "red"` or `"lock": "yellow"` opens only for a player
holding that keycard (otherwise it says which card is needed); it gets
red/yellow banded door and track textures unless the sector names its own.

Switches and buttons move sectors from afar. A sector with `"tag": N` is
moved by every edge with `"switch": N` or `"button": N` (an edge
attribute, on a solid wall or on a ledge, a window or a door's face). A switch works once and stays on; a button
springs back after a second and works again. Using one shows it switched
on and moves each sector of its tag: a door
opens (for good from a switch; from a button it closes again after a while,
lock or not), a lift lowers and comes back, and two more sector types move
only this way: `"type": "floor"` moves its floor to `"to"` and back the next
time, `"type": "ceiling"` its ceiling. A door or lift with `"remote": true`
can't be opened by using it, only from a switch or button.

A switch, button or trigger can also say what it does (map format version 9):
`"action": "floor_lowest"`, `"door_open_fast"`, `"light_off"` and so on, applied to
every sector of its tag whatever its type, so one sector can be moved in different
ways by different switches. `"lock": "red"` makes a switch need that card. The full
list is in `tools/mapbuild.py`. `"monsterteleport": TAG` is a teleporter only
monsters use; a sector with `"closet": true` holds monsters waiting for one, and
sectors with the same `"sound": N` hear each other's noise without touching.

Things caught between moving planes get hurt, the player, the monsters and
the barrels alike (anything shootable): a door closing on someone pinches
them for 5 and opens again; a floor or ceiling of the moving types that
can't go on because something is in the way waits for it to move, unless it is a
crushing one (or has no `"action"`): that presses on and crushes it,
10 every 8 tics (about 3 seconds for the player), so it gets through
once the thing is dead. Lifts just
open again, as in Doom, without hurting.

A floor or ceiling can also move by itself: `"cycle": true` on a
`"type": "floor"` or `"ceiling"` sector (with `"to"`, the other height)
makes it go back and forth for ever, resting 2 seconds at each end, the
first one at the start of the level a little out of step with the next. It
comes down (a ceiling) or up (a floor) at 3 units a tic, the squeezing way, and
goes back at 1; with the crushing above, that is a crusher, or a platform
that carries you (and crushes you against the ceiling). Switches and
buttons of its tag leave it alone. Saved games keep where it was. A barrel that is crushed goes off.
A sample:

```json
{"type": "door", "remote": true, "tag": 1, "floor": 0, "ceil": 128, "poly": [...]},
{"type": "floor", "tag": 2, "floor": 0, "to": 64, "ceil": 128, "poly": [...]},
{"poly": [[0, 512], [128, 512, {"switch": 1}], [192, 512],
          [320, 512, {"button": 2, "tex": "btconc"}], [384, 512], ...]}
```

Triggers move sectors without being used, as in Doom. An edge attribute `"walk": TAG`
fires the first time the player crosses the line, `"rewalk": TAG` every time, and
`"shoot": TAG` the first time the player shoots it. A floor or ceiling a trigger moves
goes to `"to"` and stays there. A sector with `"cycle": true` and `"remote": true` is a
crusher that waits until a switch or trigger sets it off. `tools/wad2json.py` converts
Doom's line types for doors, lifts, moving floors and ceilings, stair builders, crushers,
platforms, lights and teleporters, and Boom's generalized types and conveyors.

Grates, fences and death events (map format version 8). `"mid": "mid_bars"` on a shared
edge hangs a see-through picture across the opening (`mid_bars`, `mid_chain`,
`mid_grate`, `mid_rail`, `mid_vine`, in `data/sprites/`). `"block": true` stops the
player and the monsters there, `"blockmonsters": true` only the monsters. The map's
`"lines"` lists such lines and triggers that lie inside a room. A monster with
`"tag": N` is part of a group: when the last of them dies, the sectors with that tag
move. Each teleporter gets a floating light by itself.

A Doom map's fence is a middle texture on a line, and the line stops no one unless its
author ticked "impassable", which many did not. So the converter decides by the texture's
name (`fence_kind` in `tools/wad2json.py`): bars, grates, chain-link, windows and rails
always block; vines and hanging cables are left to walk through; anything else (posters,
lasers, waterfalls) gets no fence picture, but a line the map marks impassable is a fence
whatever its texture. `tools/levelgen/fences.py` did the same once to the levels already
made (19 of them): it finds each open fence's original texture in the source WAD, makes it
solid or takes its picture off, and plays the level out again, taking the picture off
instead where a solid fence would cut something off. A fence hung from a ceiling taller
than its 128-unit picture repeats down to the floor.

A converted map keeps its author's monsters (as ours, at most 40 + 3 per level number),
keys, barrels and pickups. `tools/levelgen/from_wad.py --own-textures` also uses the
WAD's own wall and floor pictures (`tools/wadtex.py`); use it only where the WAD's
license covers them, since many WADs carry art borrowed from other games.

Scrolling and teleporters (map format version 7). An edge attribute
`"scroll": [x, y]` makes that wall's texture slide, in eighths of a unit a tic:
positive x moves it to the left as seen from the room (as Doom's scrolling
walls do), positive y moves it up. A sector's `"scroll": [x, y]` slides its
floor and carries whatever stands on it (the player, monsters, barrels: a
conveyor); east is +x and north +y, 8 is one unit a tic. `"teleport": TAG` on an edge
(solid or two-sided) sends whoever walks across it from that side (the sector whose
edge names it, so stepping back off a pad does nothing), the player or a monster, to the
`teleportdest` thing (not drawn; its angle is the way you face) standing in the sector
whose `"tag"` is TAG, with a flash at both ends.

A sector can be a hazard: `"damage": 5` hurts whoever stands on its floor
(in the air above it is safe), 5 health a second, in a hit a second, at
any rate up to 255; the damage is halved for the berserker and still
counts as the player's own wounds (it can kill). A hazard also glows: its sector and the next ones are lit like a fire's
(2 light steps for a slow burn, up to 4 for 10 a second or more). The floors `lava1` (molten
lava), `sludge1` (toxic sludge) and `hotrock1` (cracked, glowing rock) were
drawn for it, but any floor will do. Asbestos boots (`boots`, 40 seconds or
to the end of the level, kept in saves) turn the damage away, and show an
icon at the top right of the view, blinking for the last 5 seconds. The
hazard hurts the monsters too, each a hit a second on its own beat (they don't avoid it, and a kill counts as yours): only the gazer, which hovers, is safe. The boots are the player's only. Converted maps keep their pickups where the original WAD had them (health bonus and armour shard: beer; stimpack and medikit: turkey; armour: armour, at most two green and one blue a level), thinned: health is scarce (at most one turkey per 220 points of monster health, 24 a level, and 20 beers). Level rule: boots are only placed near a hazard, within 512 units of a damaging floor (the generators follow it and `check.py` reports any that don't).

Armour works as in Doom, without the shards: it wears out as it takes its share of the damage, you only pick one up if it has more points than you have left, and what is left goes with you to the next level. How much is left is not shown: its icon stays at the top right of the view while there is any, and blinks below 25 points. Level 32 has a heavy armour in the room before the boss, and every weapon, with ammo, waiting at its start. Every other level also holds each weapon met so far, so one you missed turns up again. For three seconds after a level starts (or restarts after dying) nothing can hurt you, shown by a shield icon that blinks in the last second.

Any sector can have a pulsing light: `"pulse": 40` makes its light swing 40
levels up and down (light levels run 0-255; 16 is one step of the shading),
a cycle every 2 seconds, each sector out of step with the others. The
lamps, fire barrels and candles that light up their room also come in
throbbing versions, `lamppulse`, `firebarrelpulse` and `candlespulse` (same
sprites), and the berserker and the life force pulse as they are.

A switch or button is normally a decal on whatever wall it is on (below):
`lever` for a switch and `button` for a button, or another one named by
`"decal"`, in the middle of the edge at chest height unless `"x"` and `"z"`
say otherwise, showing its `_on` picture while it is on. Or the wall
texture itself can be the switch: when `"tex"` names a texture with an
`_on` version (`swconc` and `swconc_on`, `btconc`...), that one is shown
while it is on, and the wall is pegged to the floor so the panel stays at
chest height. Floors and ceilings move one unit a tic, waiting while
something is in the way. Saved games keep each switch and button as it was.

Decals are pictures over a wall: cracks, stains, signs, the switches. The
cracks mean a wall that a blast can bring down, so they are used for nothing
else. An
edge's `"decals"` lists them (or gives one):

```json
[512, 0, {"decals": [{"pic": "blood1", "x": 60}, {"pic": "vent1", "x": 420, "z": 100}]}]
```

`pic` is `data/sprites/dc_<pic>.png`; `x` is where its centre is along the
edge, from the edge's left end as seen facing the wall (default: the
middle), and `z` the height of its centre above that side's floor (default
48), so it rides a moving floor. They are drawn as part of the wall, lit
like it, and cut off where the wall ends: on a two-sided line they show on
the step or the wall above the opening, never in the opening. A decal past
the end of its edge is an error. The decals: `crack1`, `crack2`, `smash1`
(a smashed hole), `stain1`, `stain2` (water running down), `oil1`,
`blood1`, `blood2`, `bullets1`, `scorch1`, `rust1` (rust running down),
`graffiti1`, `graffiti2`, `skull1` (a graffiti skull), `poster1`,
`vent1`, `hazard1` (warning sign), `exitsign1`, `arrow1` (a laughing green skull; it was a painted arrow, which looked like directions),
`fusebox1`, and the switches `lever` and `button` with their `_on`
versions. They cost nothing on walls without any; a wall with decals
draws each of its columns once more for the decals over it.

Thing types: `player` (exactly one), `exit`, `teleportdest`, `lamp`, `column`, `barrel`,
the decorations `skeleton`, `bones` (the only one that doesn't block), `skullpole`,
`tombstone`, `gravecross`, `candles`, `cage`, `coffin`, `trashcan`, `garbage`,
`firebarrel`, `cone`, `hydrant`, `crate`, `tires`, `newsbox`, `flamingo`,
`micstand`, `guitar`, `drums`, `tv`, `plant`, `cooler` and the trees `deadtree`,
`deadtree2`, `oak`, `palm` (about 110-120 units tall: for outdoor areas),
the monsters `zombie`, `cop`, `dog`, `gazer`, `cyborg`, `cyborgred`, `beast`, `beastgrey`, `goblin`, `goblinred`, `charger`, the turrets `turret`, `turretsmg` and `turretgren` and the final boss `demon` (their `angle` is the way it first faces), and pickups: `turkey` (a roast turkey, +25 health; `medkit`, its old name, still works), `beer` (a can, +1 health), the treasures `bills` (a wad of bills, 50 points), `coins` (a heap of gold coins, 100), `moneybag` (a sack of money, 250) and `goldbar` (a gold bar, 500), which only add score, `clip` (10 bullets), `shells` (4
shells), `shotgun` (the weapon plus 8 shells, or just the shells if already
owned), `smg` (the submachine gun plus 20 bullets, or just the bullets),
`glauncher` (the grenade launcher plus 5 grenades, or just the
grenades), `grenades` (5), `plasmagun` (the plasma blaster plus 40 plasma,
or just the plasma), `plasmapack` (20 plasma), `boots` (asbestos boots, 50 points: floors that hurt do no harm for 40 seconds), `armor` (green body armour, 50 points: 100 points of armour that take a third of each hit) and `megaarmor` (blue heavy armour, 100 points: 200 points that take half), `lifeforce` (a floating green orb, rare: health to 200%, the only way above 100; 250 points; taking it plays the weapon pickup sound, lights the room and sends up sparkles), `berserker` (a floating red orb: for 20 seconds, or to the end of the level, you run half as fast again, swing the knife three times as fast, do double damage with it and take half the damage, the picture is tinted red, and the knife is drawn; 50 points), `redcard`, `yellowcard`, `bluecard`. See `data/maps/level01.json` and the
docstring of `tools/mapbuild.py` for all options.

`sky` picks the sky shown over sectors whose ceiling is `"sky"`: any
texture, normally one of the four skies, a day passing through the game.
Levels 1-8 use `sky1` (day), 9-16 `sky2` (late afternoon), 17-24 `sky3`
(sunset) and 25-32 `sky4` (night); `levelgen` follows the
same rule. A sky is 256 texels for a quarter turn, so a 256-wide one shows
four times around the player.

### Player and weapons

A new game starts with the knife and the pistol and 50 bullets. The
shotgun, the submachine gun, the grenade launcher and the plasma blaster
are found in the levels. Health, weapons,
ammo (max 200 bullets, 50 shells, 50 grenades, 300 plasma) and score carry over from level to level. Switching weapons lowers
the current one out of view and raises the new one; firing with no ammo
switches to the best weapon that has some (never the grenade launcher,
which is only taken up on purpose). Weapons, ammo and frame timings are
defined in `src/p_weapon.c`.
Pickups add to the score. Keycards only count for the level they are found
in: a new level starts without any.

Cheats are typed during play, as in Doom (`check_cheats` in `src/game.c`):
`krsgod` turns god mode on or off (no damage; health back to 100),
`krsarms` gives every weapon and full ammo, `krsmapNN` (two digits, 01 to 32) goes
to that level keeping what you carry, and `krsghost` turns no-clip on
or off (walking through walls and things). Each shows a message. Using any
of them sets the score to 0 for the rest of the game: the flag is kept with
the player's stats, in saves too, and survives dying; only a new game, or
loading a save made before cheating, clears it. God mode and no-clip last
until switched off, a new game or a load.

On platforms with no keyboard (PSP, Vita, 3DS, Android) there is nothing to type,
so the same cheats are button sequences, pressed during play, and only there
(`check_pad_cheats` in `src/game.c`; where there is a keyboard, they do nothing).
U, D, L, R are the d-pad and A, B, X, Y the face buttons. Every sequence begins
with Down, a button that does nothing while playing (Up and Down are bound to
nothing on any pad), so playing normally can't start one by accident:

| Cheat | Sequence |
|-------|----------|
| God mode (`krsgod`) | D U U D D L R L R |
| All weapons and ammo (`krsarms`) | D X X Y Y A B A B |
| No-clip (`krsghost`) | D L L R R U D U D |
| Go to a level (`krsmapNN`) | D A B X Y U D L R |

The level cheat pauses the game and shows a list of the 32 levels: Up and Down
choose, Left and Right move a page, Enter or A goes there, Escape or B goes
back. Going to a level counts as cheating like the rest. There are no touch
sequences or taps: on Android the on-screen pad has no d-pad in play, so the
sequences need a gamepad connected there.

Weapons are drawn sideways at rest and swing to aim straight ahead, in the
middle of the view, while firing. A muzzle flash lights the room up as
Doom's does (`r_extralight`): one light level for the pistol and the
submachine gun, two for the shotgun, the grenade launcher and the plasma
blaster.
Light sources light up the sector they are in by some light levels, and
the sectors next to it by half as much, while they last (`light_glows` in
`src/game.c`, the `glow` of each thing type): fireballs 5, fading as they
burn out, plasma blasts 3, flying plasma bolts, grenades (the player's and
the goblins') and the gazer's energy balls
2, and, all the time, lamps and fire barrels 4 and candles 3.

Shots are traced from gun height (`src/p_shoot.c`) to the first wall,
floor, ceiling or solid thing within range. The pistol fires one bullet,
accurate when tapped and wandering a little when the trigger is held; the
submachine gun (inspired by the MP5) is the same with the same bullets, but
fires one every 4 tics (almost 9 a second) where the pistol manages 2; the
shotgun fires 10 pellets spread sideways and a little up and down. Each
bullet or pellet leaves a puff of smoke where it hits (nothing in the sky).
The knife reaches 64 units and strikes a spark on whatever it hits. Puffs
and sparks are short animated things (`puff1-4`, `spark1-4`) that remove
themselves. A shotgun blast takes up to about 5 ms on the 486 profile.
Bullets, pellets and the knife hurt monsters instead, with a splat of blood
(`blood1-4`). Aiming up and down is automatic, as in Doom: each shot is
tilted towards the middle of the first thing that can be hurt along its
line, if one can be seen, so short targets like barrels are hit too.
Monsters' shots are aimed the same way, at the player's direction: a
barrel standing in between takes the bullet.

### Detail amount

**Detail amount** in the video setup sets how much the fighting leaves
behind, and how much else goes on around you:

| | Off | Low | Normal (default) | High |
|---|---|---|---|---|
| Marks kept (the newest replace the oldest) | none | 32 | 64 | 128 |
| Marks on | | walls | walls and floors | walls and floors |
| Smoke or blood from a shotgun blast | 3 puffs | 3 puffs | all 10 | all 10 |
| Far-off bones and wreckage | hidden | hidden | drawn | drawn |
| Debris when scenery or a wall bursts | | | a little | a lot |
| Smoke after explosions | | | brief | lingering |
| Sparks when bullets hit metal | | | yes | yes |
| Explosions light up the room | | | yes | yes, and energy bolts |
| Explosions shake the view | | | yes | yes |
| Casings hop out of guns, yours and the enemies', and stay on the floor | | | | yes |
| Bloody footprints after walking through a pool | | | | yes |
| Blood flying in an arc off whatever is shot | | a few drops | more | lots, staining the floor |
| A red bar on the side you are being hit from | | yes | yes | yes |
| Critters: chickens and rats | | | up to 8 | up to 16 |
| Rain or snow under the open sky | | | light | heavy, with lightning |

At every setting, dying tells you what did it. With blood turned off there
is none of it anywhere, the stains painted into the maps included.

Chickens (mostly out of doors) and rats (mostly in) wander about, run when
you come near and burst when shot or caught in a blast. They block nothing
and count for nothing. It rains on levels 2, 3, 7, 11, 17, 21, 23 and 27
and snows on 15, 29 and 30. The pictures of the critters are provisional.
That code is `src/p_ambient.c` and `src/r_weather.c`.

The marks are bullet holes where bullets and pellets hit walls and floors,
blood on the floor and walls around whatever is shot (and a pool where it
dies; not with blood turned off), and scorching from barrels, grenades and
energy balls. Whatever blocks the way is drawn at every setting.

The casings are a brass one from each pistol or SMG shot and red shells
from shotguns (two from yours); cops, cyborgs and the bullet turrets throw
them too. The last 48 are kept, apart from the other marks.

A few marks on screen cost next to nothing. With as many as Normal keeps all
in view at once, a frame on the 486 profile took 66 ms instead of 60; with
High's 128, 74 ms.

On level 2 on the same profile, a frame took about 30 ms standing in the
rain at any setting (High adds 1 ms). In a scripted fight, with the shotgun
firing, blood flying and explosions, it took 31 ms with the effects off or
on Low, 34 ms on Normal and 46 ms on High.

They are only looks: saved games don't keep them. A mark on a wall that
moves (a door, a lift) is not drawn while the wall is out of place, and
there are none on fake walls, sliding textures or lava. The pictures are
`mk_*.png`, drawn by `tools/build_art.py`; the code is `src/p_marks.c`
(where they go), `src/r_segs.c` (drawing them on walls) and `src/r_marks.c`
(on floors). The rest (what flies, the light, the shaking, the footprints)
is `src/p_fx.c`; none of it changes how the game plays.

Some of the scenery can be smashed: TVs, water coolers, crates, neon
flamingos, hydrants, newspaper boxes, trash cans, potted plants, drum kits,
guitars, traffic cones and tombstones. It bursts and leaves wreckage that
can be walked over. Auto-aim picks it only when there is nothing alive
behind it, doors and conveyor floors ignore it, and blasts break it without
throwing it around, so it can't end up in the way. Saved games keep what
has been broken.

Barrels have 20 health. A barrel shot to nothing (by anyone) blows up 3
tics later in a fireball (`boom1-5`): the blast hurts everything that can
be hurt and that it can see, 128 points at its centre and one less per
unit away (measured to the edge of the thing), so it ends at about 128
units. It also throws them away from it, an eighth of a unit per tic for
each point of damage: the player, monsters, and other barrels, which may
blow up in turn. Monsters killed by a barrel the player set off count for
the player's score.

The plasma blaster fires a bolt of plasma every 3 tics (almost 12 a
second), one plasma each: a missile flying 25 units a tic (much faster than
the gazer's ball), tilted up or down by auto-aim. It bursts like the
gazer's ball, hurting what it hits by 5-20, and the burst (`pboom1-4`) is a
small blast like a barrel's, 32 points at its centre and gone at 32 units,
which can hurt the player too. Plasma packs give 20; gazers drop one.

The grenade launcher throws a grenade on an arc, as in Quake (in map
units: 600 a second forward, 200 up, gravity 800), one every 0.6 s; it lands
about 390 units ahead on level ground. Auto-aim tilts the throw towards a
target in line. The grenade (`src/p_enemy.c`, moved by `p_grenade_move` in
`src/p_map.c`) bounces off walls, ledges, ceilings and solid things,
keeping its speed along the surface and half of it into it, and rolls to a
stop once it lands slowly. It blows up like a barrel, the player getting
the blame, 2.5 s after it was fired, or at once when it touches anything
that can be hurt: a monster, a barrel, or the player, once it has left the
player who fired it (so a grenade bounced back hurts its owner). One lying
on the floor goes off when something that can be hurt walks into it.

Gunshots are heard (the knife is silent): they wake every monster within 768
units that the sound can reach: through openings and round corners, not
through walls or closed doors. Some maps have lines a noise gets through
only once (`"soundblock"`). A monster marked deaf in the map (`"deaf": true`,
Doom's ambush flag) hears it but waits until it also sees the player, from any
side. Those waiting in a monster closet to be teleported in hear from any
distance, the map's sound links included. When the player is hurt the screen flashes red, more for more damage.
At 0 health the view sinks to the floor and the weapon drops; a key
(Space, Enter or fire) then restarts the level with what the player had on
entering it.

### Monsters

Monsters are defined in `src/p_enemy.c` (health, speed, damage, animations)
and `src/p_mobj.c` (size, score). Each one is idle, wandering, chasing,
attacking or dead:

- Idle, it stands for 1-3 seconds, then wanders to a random spot within
  160 units of where it started, and so on. Either way it is looking:
  every 8 tics it notices the player if they are within 1024 units, in
  front of it (or close behind) and in plain sight. A gunshot it can hear,
  or being hurt by the player, also sets it on the player.
- Chasing works like Doom's: it heads for the player in one of eight
  directions, trying another when blocked and keeping one for a few steps.
  It moves a whole step on each walking frame.
- A melee attacker swings when within reach, and the blow lands on the
  attack's fourth frame if the player is still in reach. A shooter decides
  to fire now and then while chasing (as Doom's P_CheckMissileRange: only
  in sight, more readily the closer it is, and not again straight away);
  the bullet is an instant trace aimed at the player with up to about 20
  degrees of spread, so it can miss, and it hits whatever is in the way.
- The gazer fires an energy ball instead: a missile that flies 10 units a
  tic (a bit slower than the player runs) straight at where the player was,
  so stepping aside dodges it. It bursts on the first wall, floor, ceiling
  or solid thing it touches, hurting it if it can be hurt (a barrel, another
  monster, the player); it passes over corpses and pickups.
- The beast claws when within reach (the blow lands on the fourth of its
  swipe's six frames), and from mid range, 160 to 448 units away,
  it may spit acid instead, about every two seconds while it sees the
  player. The glob is lobbed along a grenade's arc but slower, 11 units
  a tic across the ground, thrown up
  just enough to come down on the middle of the player where they stood.
  Unlike a grenade it doesn't bounce: it bursts on the first wall, floor,
  ceiling or thing it touches, hurting what it hits by 4-9 and splashing
  everything within 24 units (24 damage at the centre, as a small blast,
  which pushes too). Stepping aside dodges it; nearer than 160 units or
  farther than 448 it doesn't spit, it comes for you. Out to 448 units the
  arc stays under about 120 units, so it clears a 128-unit ceiling.
- Monsters that have noticed the player fight each other. One hurt by
  another (a stray bullet, a missile, an acid splash, a barrel it set off)
  turns on that one, turning
  right round if need be, and leaves the player alone until the player
  hurts it again or its enemy is dead; then it goes back to the player.
  One that hasn't noticed the player just takes the damage: it neither wakes
  nor fights back. And rarely,
  unprovoked, one of two monsters hunting the player within 160 units of
  each other and in sight turns on the other (a chance of 48 in 65536 each
  walking step: about every 100 seconds for a pair side by side), which
  will fight back once hit. Monsters killed by monsters still count for
  the player's score and kills.
- A monster opens a plain door in its way (not a locked, hidden, remote or
  secret one) and sets off walk-over lifts and doors. It doesn't step off a
  drop of more than 24 units unless it floats. A monster's missile does
  nothing to its own kind; grenades and barrels hurt everyone. Arriving by
  teleporter, the player kills whatever stands there.
- Dead, it plays its death frames (seen from the front only), lies there,
  and no longer blocks or takes shots. Some leave an item.

| Monster | Type | Health | Attack | Damage | Score | Drops |
|---------|------|--------|--------|--------|-------|-------|
| Zombie | `zombie` | 20 | melee | 3-15 | 100 | - |
| Mutant policeman | `cop` | 20 | pistol, any range | 3-15 | 150 | `clip` |
| Zombie dog | `dog` | 20 | melee (bite) | 3-15 | 100 | - |
| Gazer | `gazer` | 200 | energy ball, any range | 5-20 | 150 | `plasmapack` |
| Cyborg | `cyborg` | 60 | pistol, any range | 3-15 | 200 | `clip` |
| Red cyborg | `cyborgred` | 60 | shotgun, any range: 3 pellets | 2-10 each | 250 | `shells` |
| Beast | `beast` | 250 | claws; acid lobbed from 160-448 units | 7-20; acid 4-9 + splash up to 24 | 400 | - |
| Grey beast | `beastgrey` | 250 | claws only | 6-18 | 400 | - |
| Goblin | `goblin` | 40 | hand grenades from 160-768 units, poor aim; now and then at other monsters | blast up to 32 | 150 | `grenades` |
| Red goblin | `goblinred` | 40 | hand grenades from 160-768 units, poorer aim | blast up to 32 | 150 | `grenades` |
| Charger | `charger` | 90 | claws; a charge from 192-704 units | 5-14; charge 10-28 | 250 | - |
| Pistol turret | `turret` | 80 | pistol rounds, any range, never moves | 3-15 | 150 | - |
| Red turret | `turretsmg` | 100 | bursts of 4 shots a second or so, any range | 2-6 each | 200 | - |
| Green turret | `turretgren` | 120 | grenades from 160-768 units | blast up to 32 | 250 | - |
| Demon (boss) | `demon` | 8000 | plasma volleys, any range; acid lobbed from 160-512 units | 5-14 a ball; acid 5-11 + splash up to 24 | 5000 | - |

The red cyborg has no sprites of its own: it is the cyborg drawn with a
colour swap. The swap is a precomputed 256-byte table: mkpak.py builds
`translations/red.lmp` from `data/translations/red.trans` and the palette,
turning each blue into the red of the same brightness (a pure red for a
strong blue, a brick red for a greyish one) and keeping every other colour.
The game loads it at startup; a thing type's `translation` picks the table, and its sprites go through a
column drawer of their own with one more lookup a pixel. So the second
cyborg costs 256 bytes instead of about 230 KB of sprites, and every other
sprite draws exactly as before. The grey beast is the beast drawn the same
way through `translations/grey.lmp` (`data/translations/grey.trans`): its
brown fur turned a grizzled slate grey of the same brightness, its eyes,
wounds and drool kept.

20 health is a shotgun blast or two to four pistol shots; the gazer's 200
is about ten blasts, twenty pistol shots or fourteen plasma bolts; the cyborgs'
60 about three blasts or six pistol shots; the beast's 250 about twelve
blasts or twenty-five pistol shots. The beast is bigger, too (radius 24,
64 tall), walks 9 units a step and claws every 30 tics or so: up close it
is as deadly as anything in the game. The grey beast is the same beast
without the acid, and quick: it runs like the dog (10 units a step, a step
every 3 tics, more than twice the beast's pace, which also stops to spit)
and claws faster (every 23 tics or so), so it has to be stopped before it
arrives.

The demon is the final boss: a red giant with wings and horns, twice a
man's height (radius 40, 120 tall, drawn on PixelLab's 128-pixel canvas
instead of the usual 64). Its sprites are big, so it breathes in two
frames instead of four. It walks 12 units a step, a step every 6 tics,
and shoots big, slow (13 units a tic) balls of red plasma in volleys,
picking one pattern each time: a fan of five spread 11.25 degrees apart,
three aimed one after the other (each at where you are then), or a ring
of 16 all around it, one of them straight at you. It volleys about every
three seconds at any range and from mid range sometimes lobs the beast's
acid instead. Blasts don't push it, and it groans only at one hit in six.
8000 health is about 230 bolts of the plasma blaster (20 seconds of
fire, most of a full load). Five seconds after it dies the level is over
(`boss` in its monster info; the countdown is kept in saves), and on the
last level that is the end of the game.

The goblins are grinning rockers in sunglasses who throw hand grenades,
the same ones as the player's launcher (they bounce, roll and go off alike), not very well:
each throw is aimed to land at its target, but the way is off by up to
16 degrees either way and the distance by up to 32% short or long (the
red goblin, `goblinred`, a colour swap of the green one with no sprites
of its own: 24 degrees and 48%). They throw from 160 to 768 units away,
half the time they could, and keep to a middle distance: closer from
beyond 448 units, backing straight off when nearer than 224, and in
between sidestepping, a few seconds one way and then the other. The green
one doesn't care much who it hits: one throw in four goes at some other
monster that is up and about (chasing or attacking, not idle), if one is
in range and in sight; the red one only throws at you. Both leave their
spare grenades when they die. PixelLab's throw has a frame with the
goblin lying almost flat, which is left out (`KEEP_FRAMES`).

The charger is a horned, scaly beast that crawls on all fours, its forelegs
ending in huge claws (PixelLab's quadruped, 80-pixel canvas, drawn at 0.8). It
crawls after you and claws what is in reach, but seen from 192 to 704 units away it may rear
up for a third of a second, aiming all the while, and then run: straight
along the way it was facing, 10 units a tic for up to 60 tics, with no
turning and no stopping. It runs you over for twice its claw damage and
throws you clear. Anything else in the way stops it dead, hurting both by
25: a barrel (which goes off), another monster, or a wall; a breakable wall
comes down. Then it is dazed for 2 seconds (1 after hitting you or running
out of breath). So step aside and let it run into something. The turrets
are guns on tripods that never move: they see all round, turn to follow
you and shoot while they can see you; blasts don't push them.

Every monster is drawn from the front, the back and its left side only
(rotations 0-4): its right side (5-7) is the left one shown mirrored
(`SPR_FLIP` in the renderer), as in Doom. That saves three sprites in
eight: 541 monster sprites instead of 860, about 1.1 MB less in memory. A
monster that doesn't look right mirrored can be drawn all round instead
(`ALL_SIDES` in `tools/build_art.py`, `all_sides` in its animations); none
needs it so far (the cop and the cyborgs just hold the pistol in the other
hand on their right side). The goblins, added since, are another 77.

The zombie, the cop, the cyborgs and the gazer (which floats, but over the same ground) walk 8 units a step, a step every 5 tics; the dog runs 10 units a
step, a step every 3 tics (about twice as fast), and bites a little quicker. On the 486 profile
a level with some 350 things takes about 2 ms per tic to simulate, and 3 ms
with every monster in it awake and chasing.

The status bar shows ammo for the weapon in hand, health, the player's face
(five stages of injury, glancing around, grinning after a new weapon,
gritting teeth while firing for long), the six weapon slots (owned, missing,
selected), the score (up to six digits) and the keycards held.

## Requirements

- CMake 3.25+ and Ninja
- Python 3.8+ (builds DATA.PAK)
- Windows, Linux, macOS: a C99 compiler. SDL3 (3.4.20) is downloaded and
  built automatically on first configure.
- The web, Android, PSP, Vita and 3DS builds need their own toolchains (Emscripten, the
  Android SDK and NDK, pspdev, vitasdk, devkitPro): see [Building](#building).
- DOS: the DJGPP cross-compiler (`i586-pc-msdosdjgpp-gcc`), found through
  `DJGPP_PREFIX`, the `PATH`, or `C:\djgpp`, `/usr/local/djgpp`, `/opt/djgpp`.
  Prebuilt toolchains: <https://github.com/andrewwutw/build-djgpp/releases>.
  `CWSDPMI.EXE` (the DPMI host) is downloaded and copied next to the
  executable by the build.

### Windows with MSYS2

From the *MSYS2 UCRT64* shell:

```sh
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja
```

or add `C:\msys64\ucrt64\bin` to the `PATH` of your usual shell. For DOS,
unpack `djgpp-mingw-gcc1220-standalone.zip` to `C:\djgpp`.

### Linux

SDL3 needs the usual X11/Wayland/audio development packages. On Debian or
Ubuntu (the list the CI uses):

```sh
sudo apt-get install -y cmake ninja-build python3 \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev \
    libxi-dev libxss-dev libxtst-dev libxkbcommon-dev \
    libwayland-dev wayland-protocols libdecor-0-dev \
    libegl1-mesa-dev libgl1-mesa-dev libgles2-mesa-dev libdrm-dev libgbm-dev \
    libasound2-dev libpulse-dev libpipewire-0.3-dev \
    libdbus-1-dev libudev-dev libibus-1.0-dev
```

### macOS, FreeBSD

macOS: Xcode's command line tools (`xcode-select --install`) and
`brew install cmake ninja`. FreeBSD (the OpenBSD and NetBSD packages have other
names):

```sh
pkg install -y cmake ninja python3 pkgconf git \
    libX11 libXext libXrandr libXcursor libXfixes libXi libXScrnSaver libxkbcommon \
    wayland wayland-protocols libdecor evdev-proto mesa-libs sndio
```

### Windows and the Linux-only toolchains (WSL)

The web, PSP, Vita and 3DS toolchains only exist for Linux (or in containers). On
Windows, install a WSL distribution (`wsl --install -d Ubuntu` in an
administrator PowerShell) and, inside it:

```sh
sudo apt-get update && sudo apt-get install -y cmake ninja-build python3 zip rsync curl git
```

`scripts/package.cmd` and `scripts/package-wsl.sh` then build those platforms
there. They copy the sources to `~/fj-src/fjones` (building on Windows' disk from
WSL is several times slower) and look for each toolchain in its usual
environment variable (`EMSDK`, `PSPDEV`, `VITASDK`, `DEVKITPRO`) and else in
`~/fj-toolchains/<name>` (`emsdk`, `pspdev`, `vitasdk`, `devkitpro`), and for a
newer CMake in `~/fj-toolchains/cmake`. A toolchain that is missing is skipped. The
same steps work on a Linux machine, with the commands below.

### The toolchains of the other platforms

- **Web:** the Emscripten SDK; the CI uses 7.0.5.

  ```sh
  git clone https://github.com/emscripten-core/emsdk ~/fj-toolchains/emsdk
  cd ~/fj-toolchains/emsdk && ./emsdk install 7.0.5 && ./emsdk activate 7.0.5
  source ./emsdk_env.sh      # puts emcmake on the PATH, in each new shell
  ```

- **PSP:** pspdev. Unpack a release of <https://github.com/pspdev/pspdev/releases>
  (`pspdev-ubuntu-latest-x86_64.tar.gz`) into `~/fj-toolchains`, then
  `export PSPDEV=~/fj-toolchains/pspdev` and add `$PSPDEV/bin` to the `PATH`. The
  CI uses the `ghcr.io/pspdev/pspdev` container instead.
- **Vita:** vitasdk, with its installer:

  ```sh
  export VITASDK=~/fj-toolchains/vitasdk
  git clone --depth 1 https://github.com/vitasdk/vdpm.git ~/fj-toolchains/vdpm
  cd ~/fj-toolchains/vdpm && ./bootstrap-vitasdk.sh && ./install-all.sh
  export PATH=$VITASDK/bin:$PATH
  ```

  The CI uses the `vitasdk/vitasdk` container (Docker Hub).
- **3DS:** devkitPro. Install its package manager as described in
  <https://devkitpro.org/wiki/Getting_Started> (it puts everything in
  `/opt/devkitpro`), then `sudo dkp-pacman -S 3ds-dev` and
  `export DEVKITPRO=/opt/devkitpro`. The CI uses the `devkitpro/devkitarm`
  container and runs `dkp-pacman -Sy 3ds-dev` in it. The game's SDL3 for the 3DS
  is built from source by `cmake/N3DS.cmake`. For the CIA, `tools/make_cia.py`
  downloads makerom and bannertool itself.
- **Android:** a JDK (8 or later), the Android SDK with a platform, build-tools and
  the NDK, found through `ANDROID_HOME`, `ANDROID_NDK_HOME` and `JAVA_HOME`, or in
  the usual places. With the SDK's command line tools, for example:

  ```sh
  sdkmanager "platforms;android-34" "build-tools;34.0.0" "ndk;<version>"
  ```

  (`sdkmanager --list` shows the NDK versions; the script takes the newest
  platform, build-tools and NDK it finds, and which NDK versions work has not
  been checked). The CI builds it on GitHub's Ubuntu runner, which already has all of
  this; the script has not been run here on a machine without it.
- **DOS** (from Linux): unpack the `djgpp-linux64-gcc1220.tar.bz2` of
  <https://github.com/andrewwutw/build-djgpp/releases> (v3.4) into `/opt`, and set
  `DJGPP_PREFIX=/opt/djgpp`.

Emscripten 7.0.5 and DJGPP 3.4 are the versions the CI uses; the others are whatever was current. The
toolchains of the PSP, Vita and 3DS builds have only been installed in WSL
(Ubuntu), and Android's only on the CI.

## Building

| Platform | Configure              | Build                                  | Output                              |
|----------|------------------------|----------------------------------------|-------------------------------------|
| Windows  | `cmake --preset windows` | `cmake --build --preset windows-release` | `build/windows/Release/fjones.exe` |
| Linux    | `cmake --preset linux`   | `cmake --build --preset linux-release`   | `build/linux/Release/fjones`       |
| macOS    | `cmake --preset macos`   | `cmake --build --preset macos-release`   | `build/macos/Release/Frankie Jones 3D.app` |
| DOS, 486DX | `cmake --preset dos-486dx` | `cmake --build --preset dos-486dx-release` | `build/dos-486dx/Release/FJONES.exe` + `CWSDPMI.EXE` |
| DOS, Pentium | `cmake --preset dos-pentium` | `cmake --build --preset dos-pentium-release` | `build/dos-pentium/Release/FJONES.exe` + `CWSDPMI.EXE` |
| DOS, 386 (best effort) | `cmake --preset dos-386` | `cmake --build --preset dos-386-release` | `build/dos-386/Release/FJONES.exe` + `CWSDPMI.EXE` |
| FreeBSD, OpenBSD, NetBSD | `cmake --preset freebsd` (`openbsd`, `netbsd`) | `cmake --build --preset freebsd-release` | `build/freebsd/Release/fjones` |
| Web (browser) | `emcmake cmake -S . -B build/web -G Ninja -DCMAKE_BUILD_TYPE=Release` | `cmake --build build/web` | `build/web/fjones.html` (+ `.js`, `.wasm`, `.data`) |
| Android | | `python scripts/build-android.py` | `dist/fjones-<ver>-android.apk` |
| PS Vita (vitasdk) | `cmake -S . -B build/vita -G Ninja -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake` | `cmake --build build/vita` | `build/vita/fjones.vpk` |
| PSP (pspdev) | `cmake -S . -B build/psp -G Ninja -DCMAKE_TOOLCHAIN_FILE=$PSPDEV/psp/share/pspdev.cmake` | `cmake --build build/psp` | `build/psp/EBOOT.PBP` + `DATA.PAK` |
| Nintendo 3DS (devkitPro) | `cmake -S . -B build/3ds -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/3DS.cmake` | `cmake --build build/3ds` | `build/3ds/fjones.3dsx` + `DATA.PAK` |

**How far each one has been tested:** Windows, DOS (DOSBox-X's 486 and Pentium profiles, and
86Box, where Print Screen and Pause were also pressed for real) and Linux x86-64 are played and tested level by level (see Testing); the web build was
driven in headless Chrome, and Linux ARM64 only ran its checks under QEMU. macOS and FreeBSD
are built by the CI but nobody has run them; PSP, Vita and 3DS compile and link but have not
run on a console or an emulator; Android's first CI build failed and was fixed, and has not
been seen to build since.

The same SDL3 backend serves every one of them except DOS. The **BSDs** and
**ARM Linux** (Raspberry Pi, Steam Deck-like handhelds) need nothing special:
install SDL3's development packages and use the Linux or BSD preset.

The **web** build needs the Emscripten SDK (`emcmake` on the `PATH`). Serve the
files from any web server (`python -m http.server` will do) and open
`fjones.html`; `?lang=es` picks the language. Saved games and settings are
kept in the browser's storage, and the game's files travel in `fjones.data`.
The picture is drawn at the page's proportions with at most 960x540 pixels
(about 800x600) and scaled to the page; `?res=1280x720` allows more. A browser
would use some keys for itself, so the page keeps them (arrows, Space, Tab,
the function keys, Alt) and the cover page lists the keys, in the browser's
language (the six of the game): fire is the mouse, Ctrl or F, and strafing is
Alt or C, because Ctrl+W closes the tab and Alt opens the browser's menu
(the page can't stop Ctrl+W, Ctrl+T and Ctrl+N, so F is the safer fire key).
Keys a browser takes have a letter instead: the menu is Esc, F10 or the key under Esc (`),
the map Tab or M, quick save F6 or K, quick load F9 or L, detail F5 or H, frame
rate F12 or G. When the browser takes the mouse back with Esc, the game opens its menu.

The **Android** app is plain native code: CMake and the NDK build it, SDL's
Java files are compiled with `javac` and `d8`, and `aapt2`, `zipalign` and
`apksigner` pack and sign it, with no Gradle (see the top of
`scripts/build-android.py` for what it needs). It runs in landscape and draws
an on-screen gamepad: touch the left half to get a stick, drag the right half
to look, and use the buttons for fire, use, weapons, map and menu (they press
the gamepad's own buttons, so the bindings apply). In menus the screen shows a
D-pad and OK / Back. The same controls appear on any touch screen, and go
away when a key or a gamepad is used. The Back button is Esc.

The **handhelds** (PSP, Vita, 3DS) are built from the same sources with their
toolchains' own SDL3 (the 3DS one is built from source). The Vita plays the
music with the SoundFont, carried in its VPK; the PSP and 3DS with the FM
emulation (see Music), as there is no room for it there. The
PSP's `EBOOT.PBP` and `DATA.PAK` go in `ms0:/PSP/GAME/fjones/`, the 3DS's
`fjones.3dsx` and `DATA.PAK` in `sdmc:/3ds/fjones/`; the Vita's VPK installs
with VitaShell and carries its data. The 3DS also comes as a CIA to install with FBI,
with `DATA.PAK` inside it (the game looks in its own romfs first); its saves and
settings go to `sdmc:/3ds/fjones/` either way. `tools/make_cia.py` makes it (downloading
makerom and bannertool, pinned and checked), from `res/n3ds.rsf`, `res/n3ds_banner.png`
and `res/n3ds_banner.wav`; the package script does it after the 3DS build. The title
version has room for the minor number only, so 0.4.0 is 4. These three builds compile and link but
have not been run on a console or an emulator.

On the 3DS the upper screen (400x240) shows the whole view and the lower one the
status bar and a small map round the player, redrawn twice a second (there are
no touch buttons there). That part was checked by drawing both screens on a PC,
not on a 3DS.

Their buttons are set for what the handhelds have, shoulders and no triggers:
the stick moves (and, on the PSP and 3DS, which have one, turns), R fires, L
runs, the bottom face button (Cross on the PSP and Vita, B on the 3DS) uses,
the left and top ones change weapon, the right one centres the view, Select is
the map, Start the menu and the d-pad strafes. The menus' hints show the
buttons as pictures, in the PlayStation (PSP, Vita) or Nintendo (3DS) style, and
on any platform whenever a gamepad was the last thing used (the keys' names come
back as soon as a key is pressed). In the language files a hint has `{ok|ENTER}`
where a picture can go: its words are shown if no pad is in use.

DATA.PAK does not depend on the platform, so it is built once and kept in
`build/pakcache/` (or `$FJ_PAK_CACHE`), keyed by a hash of `data/` and the
tools: every other build directory or platform reuses it. The packing itself
runs on all the processors. The package scripts go further and make it the
first step: `scripts/package.cmake` builds `build/pak/DATA.PAK` once and every
platform's build copies that file (set `FJ_PAK` to a DATA.PAK to do the same by
hand); the CI does it too, with a first job that builds and caches the pack and
the others downloading it.

`scripts/package.cmd` / `package.sh` (all of `all`) builds every package this
machine can: Windows, the three DOS builds, and, with their toolchains, web,
PSP, Vita, 3DS and Android; on Windows, Linux and the Linux-only toolchains
are built in WSL (`scripts/package-wsl.sh`). A platform that fails (no NDK, a
missing library) is skipped, and the summary at the end says which.

### The 386 build

There for the fun of it, **on a best effort basis: no guarantees** that it
works, keeps working or gets fixed. It runs on a 386SX or DX, with or without
a maths coprocessor (without one, DJGPP's emulator does that work), still
needs 8 MB, and is **atrociously slow**. On a 386SX at 25 MHz it takes about a
minute and a half to reach the title screen. The sine, tangent, gamma and
FM-synthesiser tables are computed when it is built, and there is no star
transition between screens, as they would take minutes on the emulator. The
rest of the floating point is gone too: the map, the bullet and blood marks and
the "use" and line tests work in 16.16 fixed point and 64-bit integers on every
platform, as Doom did (`fixed.h`), so no frame of the map waits for the emulator. It has been tried briefly in 86Box
(DOSBox-X can't stand in for a machine without a coprocessor: with
`fpu=false` it shows a black screen). The releases include it, as
`fjones-<ver>-dos-386.zip`, with the same warning in its `README.TXT`.

`DATA.PAK` is placed next to each executable (inside the app bundle's
`Contents/Resources` on macOS, with the SoundFont). The Windows executable
and the macOS app carry the hero's face as their icon. Use the `-debug`
build presets for debug builds.

## Packaging

The package scripts do a Release build and create distributable archives in
`dist/`:

```bat
scripts\package.cmd [dos-486dx|dos-pentium|dos-386|windows|web|psp|vita|3ds|android|all]
```

```sh
scripts/package.sh [dos-486dx|dos-pentium|dos-386|windows|linux|macos|freebsd|web|psp|vita|3ds|android|all]
```

Both call `cmake -P scripts/package.cmake`. With no target (or `all`) they
package the platform you are on, plus the three DOS builds if DJGPP is installed, plus
the web, PSP, Vita, 3DS and Android packages when their toolchains are found. Linux, macOS and
BSD packages have to be built on those systems; packages built on an ARM machine say `-arm64`.

| Target  | Archive                         | Contents |
|---------|---------------------------------|----------|
| DOS, 486DX | `fjones-<ver>-dos-486dx.zip` | `FJONES\` with `FJONES.EXE`, `CWSDPMI.EXE`, `DATA.PAK`, `README.TXT`, `LICENSE.TXT` |
| DOS, Pentium | `fjones-<ver>-dos-pentium.zip` | the same, compiled for the Pentium |
| DOS, 386 | `fjones-<ver>-dos-386.zip` | the same, for the 386 (best effort; the warning heads `README.TXT`) |
| Windows | `fjones-<ver>-windows.zip`      | `fjones.exe`, `DATA.PAK`, `TIMGM6MB.SF2`, `README.txt`, `LICENSE.txt` |
| Linux   | `fjones-<ver>-linux.AppImage`   | one file: the same files inside, plus a desktop entry and icon; also `.tar.gz` when built by hand without appimagetool |
| Linux, ARM | `fjones-<ver>-linux-arm64.AppImage` | the same, built on an ARM machine |
| macOS   | `fjones-<ver>-macos.tar.gz` (`-macos-arm64` on Apple Silicon) | `Frankie Jones 3D.app`, `README`, `LICENSE` |
| FreeBSD | `fjones-<ver>-freebsd.tar.gz`   | like Linux (OpenBSD and NetBSD likewise) |
| Web     | `fjones-<ver>-web.zip`          | `fjones.html`, `.js`, `.wasm`, `.data`: serve the folder |
| Android | `fjones-<ver>-android.apk`      | arm64-v8a, armeabi-v7a and x86_64, signed with a debug key |
| PS Vita | `fjones-<ver>-vita.vpk`         | install with VitaShell |
| PSP     | `fjones-<ver>-psp.zip`          | `fjones/EBOOT.PBP`, `DATA.PAK` |
| 3DS     | `fjones-<ver>-3ds.zip`          | `fjones/fjones.3dsx`, `DATA.PAK` |
| 3DS, CIA | `fjones-<ver>-3ds-cia.zip`     | `fjones-cia/fjones.cia` (`DATA.PAK` is inside it) |

`<ver>` is `$FJ_VERSION` if set, otherwise `git describe --tags`.

### Releases

CI (`.github/workflows/ci.yml`) runs only when a tag is pushed (a push to `main` does
nothing). It builds the data pack once, then packages Windows, Linux (x86-64 and ARM64),
macOS, FreeBSD (in a virtual machine), the three DOS builds, Android, and the PSP, Vita and 3DS
builds (in the toolchains' own containers; the 3DS comes twice, as a `.3dsx` and as a CIA), and publishes them as a GitHub Release named
after the tag. A platform whose build fails is left out and the release notes say which. The web
build goes in the release as a zip and is also published as a GitHub Pages site (the page of
the latest tag, at `https://<owner>.github.io/fjones/`); that needs **Settings > Pages > Source:
GitHub Actions** in the repository, and the `github-pages` environment (Settings > Environments)
to allow deployments from tags, once:

```sh
git tag 0.5.0
git push origin 0.5.0
```

The tag also becomes the version the game shows (on the title screen, and on
DOS when quitting), so there is nothing to edit first: a leading `v` is
dropped, so `v0.5.0` shows as 0.5.0. Other builds show the version in
`CMakeLists.txt`, unless `FJ_VERSION` is set when configuring. To change that
version (and the Vita's and Android's, which follow it) run
`python tools/bump_version.py 0.4.0`, then commit and tag.

## Running the DOS build

For a 3dfx Voodoo card, see [3dfx Voodoo cards](#3dfx-voodoo-cards-dos).

The run scripts build the DOS target and launch it in
[DOSBox-X](https://dosbox-x.com/):

```bat
scripts\run-dos.cmd            :: debug, keep (stay at DOS prompt), nobuild, conf FILE
```

```sh
scripts/run-dos.sh             # --debug, --keep, --no-build, --conf FILE
```

By default they use `scripts/dosbox-486.conf`, which approximates a 1993-94
VLB machine: a 486DX2-66 (fixed 26800 cycles, normal core) with FPU, 8 MB
RAM and no PCI bus, plus an S3 86C928 VLB card with 1 MB and video memory
slowed to roughly VLB speed (`vmemdelay`), and a hard disk limited to the
1.2 MB a second of an IDE drive of the time (seek times are not emulated):
starting the game takes about 4 seconds, and loading a level from half a
second to 2. It replaces your personal
`dosbox-x.conf` for the run, so settings kept there (language, window
size, ...) are not applied.

`scripts/dosbox-pentium.conf` approximates a 1996 PCI machine, for the
higher resolutions: a Pentium 133 (fixed 71240 cycles, DOSBox-X's own
preset, normal core) with 16 MB RAM and a PCI bus, plus an S3 Trio64V+
PCI card with 2 MB (VESA BIOS 2.0 with a linear framebuffer, room for two
800x600 pages) and video memory slowed to roughly PCI speed, SVGA modes
included. Use it with `--conf scripts/dosbox-pentium.conf` (`conf
scripts\dosbox-pentium.conf` on Windows).

DOSBox-X is looked up through the `DOSBOX_X` environment variable, then the
`PATH`, then `C:\DOSBox-X\dosbox-x.exe`.

On quitting, the DOS version leaves the title in the title in big letters (figlet's Colossal
font, shaded from yellow to dark red) on the text
screen (`dos_banner.c`, made by `tools/gen_dos_banner.py`), with a thank-you (translated:
`bye.thanks`) and the version and author.

On real hardware or another emulator, copy `FJONES.EXE`, `CWSDPMI.EXE` and
`DATA.PAK` to the same directory and run `FJONES`. It needs VGA and a 486DX or
later (a 486SX has no maths coprocessor, which the game uses).

**Memory:** it needs 5,000 KB free when it starts, which an 8 MB PC has with
a plain setup (`HIMEM.SYS`, a CD-ROM driver and sound card utilities are
fine). **Don't load SMARTDRV** or other disk caches on 8 MB: they take up to
2 MB, and the game then says there isn't enough memory and quits. Under 8 MB
it won't run. The 640x400 and higher resolutions are only offered on a
Pentium or better.

There are two DOS builds of the same game to play: `dos-486dx`, compiled for the 486
(`-march=i486`), and `dos-pentium` (`-march=pentium`), which orders its
instructions for the Pentium's two pipelines and needs one. A third,
`dos-386`, is a best-effort curiosity (see [The 386 build](#the-386-build)). DOSBox-X counts
instructions without modelling pipelines, so it can't show what the Pentium
build gains on real hardware.

## Third-party

- [SDL3](https://libsdl.org/) — zlib license.
- [font8x8](https://github.com/dhepper/font8x8) by Daniel Hepper — public domain.
- The renderer follows the design of id Software's Doom engine (GPL) and
  borrows ideas from [FastDoom](https://github.com/viti95/FastDoom); the code
  and the art here are original.
- Levels 1-31 are built from freely licensed community Doom maps; each one's
  authors and license are in [`CREDITS.txt`](CREDITS.txt).
- The fonts are based on those of [Freedoom](https://freedoom.github.io) (BSD).
- [CWSDPMI](http://sandmann.dotster.com/cwsdpmi/) by Charles W. Sandmann —
  free to redistribute unmodified with programs.
- [TinySoundFont](https://github.com/schellingb/TinySoundFont) by Bernhard
  Schelling — MIT (`src/third_party/`).
- [emu8950](https://github.com/digital-sound-antiques/emu8950) by Mitsutaka
  Okazaki — MIT (`src/third_party/`).
- [SDL_GameControllerDB](https://github.com/mdqinc/SDL_GameControllerDB) by
  its contributors — zlib (`controllers/`).
- TimGM6mb SoundFont by Tim Brechbill — GPL v2 (`soundfont/`). The AWE32
  bank `data/music/awe32.bnk` is cut from it, so it is GPL v2 too.
- [DMXOPL](https://github.com/sneakernets/DMXOPL) OPL instrument bank by
  sneakernets — MIT (`data/music/genmidi.op2`).
- The EMU8000 start-up tables come from Creative's AWE32 developer
  information, as used by every AWE driver; the register usage follows the
  Linux kernel's EMU8000 driver.
