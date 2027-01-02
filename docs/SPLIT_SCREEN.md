# Split screen

Several people on one machine, each with a gamepad and a part of the screen.

## State

All seven phases are written: 2 to 4 players in co-op or deathmatch, from *Multiplayer* > *Split screen*
and a join screen, on Windows, Linux, macOS, the BSDs, Switch, Wii, GameCube, Dreamcast, PS3 and PS4 (two players
on PS2), with software or hardware rendering. Its author has play-tested it. Which of these machines work on real
hardware has not been written down here, and its speed on the consoles has not been measured.

Checked with `-testsplit` (scripted pads), which does not touch the platforms' own pad code:

| Where | Software | Hardware |
|---|---|---|
| Windows | yes | yes |
| Linux (WSL; Mesa's software Vulkan) | yes | yes |
| Wii (Dolphin) | yes | yes |
| GameCube (Dolphin) | yes | yes |
| PS3 (RPCS3) | yes | yes |
| PS4 | never run | never run |
| PS2 (PCSX2), two players | yes | yes |
| Dreamcast (Flycast) | yes | yes |
| Switch (Eden) | yes | cannot be run, see below |
| macOS, BSD | not run | not run |

On the consoles the hardware views were checked without the page over them (bars, weapons, maps,
statistics): the test reads only what the chip drew.

Eden (0.2.1) aborts while a deko3d queue is being created if the program merely refers to
`dkCmdBufBindRenderTargets`, which every renderer needs. A ten-line program with no game code shows it, so
the Switch's hardware views can only be tried on a console.

Each player:

- opens a map over their own view with their map button: it follows them and they walk on with it (the
  map of a game for one pans and zooms, and the game waits);
- counts for the machine's achievements: kills, grenades, deathmatch wins and, in a co-op game with no
  bots, the knife, unhurt and hard ones too, if all the people there managed it;
- sees their own messages in their own view.

With 3 players the fourth quarter shows the level's time, kills, secrets and treasure, and each player's
kills (or frags) and deaths.

Differences from one player on the screen:

- Players 2 to 4 cannot move through the menus; they can pause and take a lost pad back.
- Frankie speaks for whoever did something worth it, with one voice and one subtitle for the screen.
- Hardware rendering: no motion blur. On the Switch none of the enhancements or anti-aliasing.

On the PS2, two players, one pad in each port (no multitap). SDL's driver neither says which port a pad is on
nor that one was pulled out, so `plat_sdl3.c` asks the console's pad library; that a pulled pad is noticed has
not been tried, as PCSX2 cannot pull one during a test.

On the Dreamcast, up to four, each a controller in a port; a pad's number is its port's. The graphics chip
draws a whole frame at once, so the views go into one scene, each in its place. With four players in Flycast
at least 10 MB of memory stayed free and a frame sent the chip 103 KB of vertices at most, of 1 MB.

On the PS4, up to four, each a controller with a signed-in user (`plat_ps4.c` looks for who is signed in once
a second and when the join screen opens). It compiles and packages; like the rest of the PS4 build it has never
run, so the pads, their sharing out and the views are all untried.

For development, `FJ_SPLIT=2` (to 4) with `fjones -host` starts one without the join screen.

## Scope

In: Switch, Windows, Linux, macOS, the BSDs, Wii, GameCube, PS3, and, added after the plan, PS2 (two players), Dreamcast and PS4.
Out for now: Android, web, PSP, Vita, 3DS, Windows XP, DOS. All of these leave the code
out (`FJ_SPLITSCREEN` in `src/platform/caps/`).

Proposed limits:

- Co-op and deathmatch, with bots filling the free places as they do today.
- 2 players first; 3 and 4 (co-op has 4 places) once 2 runs well on every target.
- No network play together with split screen in the first version.
- Player 1 may use keyboard and mouse; everyone else uses a gamepad.
- Achievements belong to the machine, whoever earns them; player 1 owns the settings.
- 2 players: one view above the other, with side by side as an option. 3 and 4: quarters.

## What was there to build on

- Bots are extra players in a local game with no sockets (`net_tr = &nobody`): `sv_tick` takes player 1's
  command and `p_ticker` asks `bots_think` for the others. A second person is one more source of commands.
- Such a game already pauses and saves like a single-player one.
- Messages are per player (`player_t.message`), and guests' colours, respawning and the scoreboard exist.
- The renderer takes any view size (`r_set_view`) and `gfx_target_begin` can point the drawing elsewhere.

## What had to change

| Area | Before | Needed |
|---|---|---|
| View | always at the top left of the screen | an origin as well as a size (`r_init_draw`, `ylookup`/`columnofs`) |
| Hardware rendering | one viewport per frame (`hw_scene.c`, each `hw_*.c`) | several views in one frame, each with its rectangle |
| Pads | `plat_pad` gives one pad (SDL: the last one used) | `plat_pad(n)`, and who holds which pad |
| Commands | `build_ticcmd` reads the global actions | build from a given pad; `sv_tick` takes several local commands |
| HUD | 320 wide, drawn for the one player | weapon scaled to the view, a compact bar for halves and quarters |
| Damage flash | changes the palette, so the whole screen goes red | tint only that player's view |
| View state | shake, hurt sides, light glows and gun flash follow the viewed player | apply per view (shake is global now) |
| Sound | heard from the viewed player (`spatialize`) | loudest and panned by the nearest local player |
| Frankie's lines, rumble, subtitles | player 1 (`CONPLAYER`) | rumble per pad; any player's deeds get a line |
| Map | full screen, pauses only when alone | first version: any player opens it over their own view |
| Menu | one user | join screen ("press a button"), layout option, leaving, a pad unplugged |

## Damage flash

Today `game_draw` shifts the whole palette towards red for damage and the berserker (and sets
`gfx_tint_red` for the hardware renderer). With one view that stays as it is. With several:

- Software: remap the hurt player's rectangle through a red table (`gfx_remap_rect`). A few strengths
  (about 8) are built from the level's palette with `nearest_color`: 2 KB, and one lookup per pixel only
  while that player is hurt or berserk.
- Hardware: each view carries its own tint into `hw_scene.c`, or the backend blends a red rectangle over it.
- The bar below a view is left alone, so health stays readable.

The nearest colours of a 256-colour palette give a slightly coarser red than the palette shift; compare
them side by side in phase 2, and dither between two strengths if it shows.

## Phases

Each one ends in something that runs and can be tried.

1. **Views (desktop).** View origin, two software views drawing two players (the second a bot).
   Check: single view pixel-identical to before; DOS benchmark, free memory and executable size unchanged.
2. **Two people (desktop).** Two pads, two commands, per-view HUD, flash, shake and sound.
   Check: a level played to the exit; save and load; both die and respawn; deathmatch frag limit.
3. **Menu (desktop).** Join screen, layout option, unplugging a pad, translations of the new strings.
4. **Switch.** Up to 4 pads including single Joy-Cons held sideways, views in `hw_switch.c`.
   Check on real hardware: frame rate with 2 players in the heaviest levels.
5. **Wii and GameCube.** Pads on ports 1-4 and Wii remotes, views in the software path, then `hw_ogc.c`.
   Check in Dolphin; speed is only trustworthy on real hardware.
6. **PS3.** Pads by port, views in `hw_ps3.c` and the software path. Check in RPCS3, same caveat.
7. **3 and 4 players.** Quarters, the compact HUD, and a limit per platform from the measurements.

## Risks

- **Speed on Wii, GameCube and PS3.** Two views cost about the same pixels as one but twice the level walk
  and sprite work. Nothing has been measured. A platform that cannot hold a playable rate doesn't get the option.
- **Readability at 320x200.** A quarter is 160x100; 3 and 4 players may need a higher resolution to be worth it.
- **Shared code.** Views and HUD are what DOS draws with every frame, hence the check in phase 1.
- **Testing.** One person can't drive four pads: tests need scripted commands for the extra players, and a
  session with people before a release.
