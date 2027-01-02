# Frankie Jones 3D

![Frankie Jones 3D](docs/images/title.png)

**Frankie Jones 3D** is a first-person 3D game in 320x200 and 256 colors for MS-DOS, Windows, Linux
(x86-64 and ARM64), macOS, FreeBSD, the web browser, Android, the PSP, PS Vita, PS2 and PS3, the
Nintendo GameCube, Wii, 3DS and Switch and the Sega Dreamcast and, untested, the PS4,
with a Doom-style BSP software renderer. The target machine is a
486DX with 8 MB of RAM and VLB graphics. In the code, files and executables
it goes by the short name `fjones` (`FJONES.EXE` on DOS).

It has 32 levels in eight themed wings, a dozen kinds of monster and a final
boss, six weapons, co-op and deathmatch for up to 16 players over a network (or a null-modem cable on DOS), with bots to
fill the places or to play alone with, 21 achievements, its own soundtrack, and is in English, Spanish, Portuguese,
French, German and Italian (Frankie speaks all six), with Dutch, Polish and Catalan as text only.

All 32 levels have been played through. The game is young, though: if you get stuck or find
no way on to an exit, please [report it](https://github.com/axelei/fjones/issues).

## Screenshots

From the Windows version at 800x600.

| | |
|---|---|
| ![Screenshot](docs/images/shot1.png) | ![Screenshot](docs/images/shot2.png) |
| ![Screenshot](docs/images/shot3.png) | ![Screenshot](docs/images/shot4.png) |
| ![Screenshot](docs/images/shot5.png) | ![Screenshot](docs/images/shot6.png) |

## Download and play

The game's page on itch.io: [axelei.itch.io/fjones](https://axelei.itch.io/fjones).

Get the package for your system from the
[Releases page](https://github.com/axelei/fjones/releases), unpack it and run
the game:

| System | Package | Run |
|---|---|---|
| Windows | `fjones-<ver>-windows.zip` | `fjones.exe` |
| Windows XP, or old graphics cards | `fjones-<ver>-windows-xp.zip` | `fjones.exe` (32-bit; not tried on Windows XP itself yet) |
| Linux | `fjones-<ver>-linux.AppImage` (`-linux-arm64` for ARM) | `chmod +x` it, then run it (`--appimage-extract-and-run` if there is no FUSE) |
| FreeBSD | `fjones-<ver>-freebsd.tar.gz` | `./fjones` |
| macOS | `fjones-<ver>-macos.tar.gz` (`-macos-arm64` on Apple Silicon) | `Frankie Jones 3D.app` (see below) |
| MS-DOS, 486DX or better | `fjones-<ver>-dos-486dx.zip` | `FJONES` |
| MS-DOS, Pentium or better | `fjones-<ver>-dos-pentium.zip` | `FJONES` |
| MS-DOS, 386 (best effort, no guarantees, atrociously slow: see [The 386 build](docs/BUILDING.md#the-386-build)) | `fjones-<ver>-dos-386.zip` | `FJONES` |
| Android | `fjones-<ver>-android.apk` (signed with a debug key: sideload it) | touch controls |
| PS Vita | `fjones-<ver>-vita.vpk` | install with VitaShell |
| Nintendo Wii | `fjones-<ver>-wii.zip` | unzip onto the SD card (it makes `apps/fjones/`), start from the Homebrew Channel |
| Nintendo GameCube | `fjones-<ver>-gamecube.zip` | `fjones.iso`, a disc image (Swiss, or the Dolphin emulator); saves to a memory card (or an SD card); only tried in an emulator so far |
| Sega Dreamcast | `fjones-<ver>-dreamcast.zip` | `fjones.cdi`, a self-booting disc image (CD-R, a disc drive emulator, or the Flycast emulator); saves to the memory unit; only tried in an emulator so far |
| Sony PlayStation 2 (homebrew) | `fjones-<ver>-ps2.zip` | `fjones.iso`, a disc image (the PCSX2 emulator, or a console that runs homebrew); saves to the memory card; only tried in an emulator so far |
| Sony PlayStation 3 (homebrew) | `fjones-<ver>-ps3.zip` | `fjones.pkg`, to install on a console that takes homebrew; only tried in an emulator so far |
| Sony PlayStation 4 (homebrew), **untested** | `fjones-<ver>-ps4.pkg` | to install on a console that takes homebrew; it has never run |
| PSP | `fjones-<ver>-psp.zip` | unzip in `ms0:/PSP/GAME/` |
| Nintendo 3DS | `fjones-<ver>-3ds.zip` | unzip in `sdmc:/3ds/`, start from the Homebrew Launcher |
| Nintendo 3DS, installable | `fjones-<ver>-3ds-cia.zip` | install `fjones.cia` with FBI; it appears on the HOME menu |
| Nintendo Switch (homebrew) | `fjones-<ver>-switch.zip` | unzip in `sdmc:/switch/`, start from the Homebrew Launcher |

**Making levels:** the level editor is a download of its own for Windows, Linux and macOS
(`fjones-<ver>-windows-editor.zip`, `-linux-editor.tar.gz`, `-mac-editor.tar.gz`); see
[tools/editor](tools/editor/README.md).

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
it is also put online as a page, see [Releases](docs/BUILDING.md#releases); see [Building](docs/BUILDING.md#building). The Vita, PSP and 3DS
ports, and most of the other consoles, have only been run in emulators, and macOS and FreeBSD have only been
built. The Switch and Android versions have been tried on real hardware: see
[Building](docs/BUILDING.md#building) for what has been tested.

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
placeholder art first. See [Requirements](docs/BUILDING.md#requirements) for the tools they need.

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
| F5 | detail: high (320 columns), low (160), potato (80); also in Options; software renderer only |
| F6 / F9 | quick save / quick load, as in Doom: the slot is the one you last saved to or loaded from (F6 with none yet lets you pick one); both ask for Enter first |
| F12 | frame counter on/off |
| Print Screen | saves the screen as `FJSHOT1.BMP`, `FJSHOT2.BMP`... next to the saves (SDL and DOS, with the hardware renderer too: the whole picture, 3D view included) |
| Pause | no job (on DOS its extra scancodes are ignored, so it does not fire) |
| Page Up / Page Down | look up / down |
| End | look straight ahead |
| Mouse | turn, and look up and down; left button fires, right button uses, middle button looks straight ahead |
| Esc | menu (the game waits, unless other people are playing); Esc again closes it |
| Tab | map (likewise): see below |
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

**PSP and 3DS** (one stick) are played as Doom was on the SNES: the stick or the d-pad walks and
turns, L and R strafe, and the face buttons are fire (bottom), use (right), run (left) and next weapon
(top). Select shows the map. The **New 3DS**, with its second stick, is played as any gamepad instead
(below): ZR fires, ZL runs, L / R change weapon, A uses, B looks ahead, and the d-pad strafes. Anyone with saved settings keeps the controls they had.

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
(UDP, port 24700; on DOS, IPX: the host's node, e.g. `00000000.7F000001FD1E`, or just find it), or lists the games answering on the local network (*Find games*). The name and uniform colour are set there too. In a network game, hold **Caps Lock**
(the *Scoreboard* control, a gamepad's left-stick click) for the scoreboard: frags or kills, deaths, score
and each player's ping. **T** opens a chat line: type, **Enter** says it, **Esc** drops it. What people
say shows in yellow. While other people are in the game it goes on behind the menu and the map;
a guest sees the screens between levels with the host, and is told when it is waiting.

**Bots.** *Host game* has *Bots* and their skill: they fill free places, as companions in co-op or opponents
in a deathmatch, and a person joining a full game takes a bot's place. In co-op a bot never stops a person (it
is shoved aside) and leaves a gun or ammunition to whoever misses it. With *Bot talk* on (it is to begin
with) they have things to say, in writing. A game with only bots pauses and saves like a single-player one.

**Password, kicking, and what the host listens on.** The host can set a *Password* in the Multiplayer menu (up to 12
characters, capitals or not; the same row is the one a guest fills in before joining): a guest without it is turned away ("wrong password"). It is sent as plain text, so it keeps
casual visitors out and nothing more. A machine that gets it wrong is not listened to for two seconds. The host can put a player out with *Kick player* in the menu (it shows when a guest is in): the player is also banned, by
address (the port does not count), until the host's game ends (cable guests have no address to ban, nor do browsers that come through a proxy on the host's own machine). A hosted game listens on every network interface (IPv4: UDP 24700, and
TCP 24701 for browsers); behind a router those two ports have to be forwarded. On Windows, Linux, macOS,
the BSDs and Android, *Open router port* in *Host game* (off to begin with) asks the router to do it (UPnP) and
shows the address to give friends; a router with a port-forwarding rule of its own for that port, or with
UPnP off, refuses. **Everybody needs the same version of the game** (the one on the title screen):
a guest with another is turned away ("the host has another version of the game"), and *Find games* doesn't list its
games. Connections that send nothing are dropped, and chat is rationed. A guest that hears nothing from the host gives up
after 20 seconds ("Lost contact with the host"), or after 30 when the host never answers at all, and goes back to the title screen; loading a saved game
is not offered in a network game. On a slow line (a serial cable at 9600 baud or less) the things that are only to look at (bullet holes,
stains, debris, shell casings) are sent last and dropped when there is no room, so sounds, blood, hurt and messages are not held up behind them.
The host also keeps each move's speed within what the game allows, but there is no other protection against a modified guest.

On DOS a network game runs on the 8 MB the game needs anyway, as host or guest. **16 MB is recommended for the host**: measured with a host and seven guests, each in an 8 MB 486, on the tightest level (24), the host's heap peaked at 7.26 MB, about 40 KB under the test's limit for an 8 MB machine, and it grows by some 150 KB for each guest. A guest peaks near 5.2 MB. The detect screen says so when the PC has less than 16 MB.

#### Split screen

*Multiplayer* > *Split screen* puts 2 to 4 people on one screen, in co-op or deathmatch, with bots if wanted
(Windows, Linux, macOS, the BSDs, Switch, Wii, GameCube, Dreamcast, PS3 and PS4; two people on PS2). On a PS4
each of the others signs in as a user with their controller. On the join screen each gamepad presses
A to join and B to leave, and START begins; one player may use the keyboard and mouse instead. Two players
are stacked or side by side (*Views*), three and four get a quarter each (with three, the fourth shows how
the level is going). Everyone can open a map over their own view, and what anyone does counts for the
achievements.

#### Handhelds, consoles and phones

The Wii hosts and joins games too (both tried in the Dolphin emulator against a PC, not on a console), and the Switch has the code. The PS2 has no network: it plays with bots. The Dreamcast (with
a broadband or LAN adapter) and the PS3 have the code, never run. So does the PS4. The GameCube needs a Broadband Adapter and an address by DHCP (joining a PC's game was tried in Dolphin; hosting and finding games were not). Without the adapter a hosted game has only bots: set the number of bots, then start.

PSP, Vita and 3DS have UDP sockets in the build (the console's network is brought up when a game is
hosted or joined; the PSP uses its first saved Wi-Fi connection, and only dotted addresses are looked
up). **They have never run on a device**: the 3DS network code was played between two emulator instances, the Vita and the PSP are compile-checked only (PPSSPP cannot stand in for the PSP's network). With no keyboard, names,
addresses and chat are typed with the d-pad: up and down pick a character (shown in brackets), right adds it, left
takes the last one away, A is done, B gives up. In a network game the scoreboard is the d-pad's up
(held) on the Vita, and chat opens with its down; on the PSP and 3DS, whose d-pad walks, both are on
the map: hold cross (PSP) or A (3DS) for the scoreboard, press square or Y to chat. The New 3DS does as
the Vita. On a touch screen the
buttons are on the top row. On Android a finger drags the
map.

#### Playing from a browser

The web build can join games, not host them (a browser cannot open UDP sockets). Its multiplayer menu also has *Play with bots*: a cooperative game or a deathmatch in the browser alone. A desktop host
also listens for browsers on TCP port **24701**, speaking WebSocket; nothing else has to run. A bare
address on the Multiplayer page, or `?connect=` on the game's URL, joins:
`https://your.page/fjones.html?connect=203.0.113.5` (or `host:port`, `ws://...`, `wss://...`).
`tools/test_ws.py` checks the host's WebSocket side (handshake, packets, ping) without a browser.

**From an `https://` page** the browser only allows `wss://` (TLS), and the game does not do TLS itself.
Put a reverse proxy that does in front of the host's port 24701. With [Caddy](https://caddyserver.com)
(it gets its certificate by itself; the name must point at the host's machine, ports 80 and 443 open):

    caddy reverse-proxy --from game.example.com --to 127.0.0.1:24701

Then `https://your.page/fjones.html?connect=game.example.com` joins it (on an https page a bare host
means `wss://host`, port 443). nginx works too: a `location /` with `proxy_pass http://127.0.0.1:24701;`,
`proxy_http_version 1.1;` and the `Upgrade`/`Connection` headers passed on. UDP players join the same
game on port 24700 as ever. (Only the Caddy route is described here; I have not run either.)

## The map

Tab shows the level from above, north up, with the player as an arrow.
The game waits meanwhile, unless other people are playing. Only walls the player has seen are drawn, as in
Doom: a wall goes on the map the first time it is on screen, and saved
games keep the map. Solid walls are light grey, steps brown, changes in
ceiling height dark grey; what can be used is green (doors, lifts, the
exit), and doors locked by a keycard are red, yellow or blue.

**Map hints** (*Options > Game*, on to begin with) add, for what has been seen:

| On the map | Meaning |
|------------|---------|
| orange square | a switch; dull once used; in a card's colour if it needs one |
| orange line | a door, lift or wall opened from somewhere else |
| dark red line | the edge of a floor that hurts |
| diamond | a keycard lying there |
| dim purple | a teleporter pad; once taken, also a small diamond where it sends you |
| blinking blue-green | what a switch has just moved |

Press use on a shut way that opens from somewhere else, and its switch blinks on the map, if you have seen it.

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
- **Achievements**: the page under the cup, after the three difficulties of the High scores screen: 21 of them,
  for progress, exploring, fighting, skill and multiplayer, with what the one
  picked asks for. A message names each as it is unlocked. They are the game's
  own, the same on every system, and loading a saved game takes none away. A
  game where a cheat was used unlocks none: the mark is kept in its saved
  games, so only a new game, or a save from before the cheat, counts again. A
  co-op guest earns the co-op and deathmatch ones only.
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
  faster on slow machines), wall textures (off: walls in one colour each too,
  faster still; doors, lifts and walls with a switch keep theirs; detail level
  and both texture options only show with the software renderer), detail amount
  (bullet holes, blood, debris and other effects: off, low, normal or high;
  see [Detail amount](docs/CONTENT.md#detail-amount)), full screen (not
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
| 400x240, 960x544 | - | the 3DS's (top) and the Vita's screens |
| 1280x720, 1920x1080, 3840x2160 | - | if the screen can show them 1:1 |

On the consoles the list goes up to their own screen: PSP 480x272, 3DS 400x240, Vita 960x544, Wii,
GameCube and Dreamcast 640x480, PS2 640x448, Switch 1920x1080 (scaled down in handheld mode), PS3 what the console's
video settings say (up to 1920x1080), PS4 1920x1080, or 3840x2160 on a PS4 Pro with a 4K television.
The software renderer draws every pixel itself, so the large ones are slow.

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
| DOS | 320x200; 320x240 on a Pentium Pro or later | high / normal; high on a Pentium Pro or later | integer | 11025 Hz, 4 channels; 22050 Hz with 6 on a Pentium, with 16 on a Pentium Pro or later (see [Performance](docs/ARCHITECTURE.md#performance)) |
| PSP, 3DS | the screen's own (480x272, 400x240) | high / high | integer | 22050 Hz, 8 channels |
| Dreamcast | adaptive (the screen's) | high / high | exact | 22050 Hz, 8 channels |
| PS2 | 320x200 | high / high | exact | 22050 Hz, 8 channels |
| Windows, Linux, macOS, BSD, web, Android, Vita, Switch, Wii, GameCube, PS3, PS4 | adaptive (the window's or screen's size) | high / high | exact | 44100 Hz, 16 channels |

The status bar sits centred at the bottom, its sides filled in. On Windows,
Linux and macOS the fixed resolutions are shown at the largest whole
multiple that fits the window (320x200 and 640x400 stretched to 4:3), and
choosing one in a window resizes it. On DOS a new mode must be confirmed:
the game asks to keep it and goes back to the previous one after 10
seconds, or on Esc, so a mode the monitor can't show is never kept.
VESA modes use the linear framebuffer when the card offers one, otherwise
64 KB banks.

On DOS, **16 MB is also recommended for playing with mods** (see
[docs/MODDING.md](docs/MODDING.md)): the game itself needs 8 MB, with little to
spare, and what a mod adds takes memory.

On DOS **16 MB of memory is recommended for 640x400 and above**. On 8 MB they
work, but the biggest levels don't fit: measured on an 8 MB 486, 640x480 ran
out of memory at level 27 and 800x600 at level 26, and from there the disk is
used as memory, which is very slow. The question about keeping the mode says
so when the PC has less than 16 MB.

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
(`FJSCORES.DAT`), the achievements (`FJACH.DAT`) and `FJONES.CFG` go in
the user's data folder (`%APPDATA%\Frankie Jones 3D` on Windows,
`~/.local/share/Frankie Jones 3D` on Linux,
`~/Library/Application Support/Frankie Jones 3D` on macOS), and next to
`FJONES.EXE` on DOS; the PS2 keeps them in a `FJONES` folder on the memory card. Saves are the same on every system and can be copied between them.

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

## Sound and music

Each level has its own song (90's rock, about two hours in all), and the sound effects are mixed by the game itself, the same
way on every system. **Options > Sound setup** picks what plays the music and the sound (automatically by default), and can shut Frankie up. The devices, the files and how it is made are in [Music and sound](docs/AUDIO.md).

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
(ElevenLabs voices) are `data/sounds/v<name>.wav` in English and
`data/lang/<code>/sounds/v<name>.wav` in the others. To add a language,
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
   `data/lang/<code>/sounds/v<name>.wav`. Without `--install` the files go to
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

## More documentation

Everything that is not about playing is in `docs/`:

- [Music and sound](docs/AUDIO.md): the songs, the sound devices (OPL, AWE32, SoundFonts, MIDI), the effects and how they are mixed.
- [How it fits together](docs/ARCHITECTURE.md): the engine, the assembly drawing loops, and performance on each machine.
- [Hardware rendering and 3dfx cards](docs/HARDWARE.md): the GPU and Voodoo back ends.
- [Resources: DATA.PAK and the content](docs/CONTENT.md): the data pack, generated art, texts and languages, fonts, levels, the player and weapons, monsters.
- [Building, packaging and releases](docs/BUILDING.md): requirements, every platform's toolchain, CI releases, running the DOS build.
- [Developer options and testing](docs/TESTING.md): the command line options and the test tools.

## Third-party

- [SDL3](https://libsdl.org/) — zlib license.
- [ps2sdk and gsKit](https://github.com/ps2dev), in the PS2 build — Academic Free License 2.0.
- [PS4GL_GNM](https://github.com/markabrazuk336-maker/PS4GL_GNM), the PS4's OpenGL ES driver — MIT
  (`src/third_party/ps4gl/`).
- [font8x8](https://github.com/dhepper/font8x8) by Daniel Hepper — public domain.
- The engine code is original; some parts of it were inspired by id Software's
  Doom engine (GPL), and the renderer also borrows ideas from
  [FastDoom](https://github.com/viti95/FastDoom). The art is this game's own.
- Levels 1-31 and the deathmatch maps are built from community Doom maps whose
  authors allow reuse. These maps are not under the GPL: each stays under its
  authors' license or permission, listed in [`CREDITS.txt`](CREDITS.txt).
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

