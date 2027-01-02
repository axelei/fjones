# Developer options and testing

(Part of the technical documentation of Frankie Jones 3D: [README](../README.md) has the player's side.)

## Developer options

| Option | Effect |
|--------|--------|
| `-testsplit` | split screen on scripted pads: the join screen, two to four players, moving, firing, seeing each other, Frankie's lines, each view's own red flash and map, pausing, a pad pulled out, save and load, dying; writes `FJSPLIT.TXT` |
| `-bench [frames]` | loads the first level, turns a full circle over that many frames (default 140), times the parts of a frame, then times 350 tics of the simulation and of a fight, and the sound mixer, and appends them (and, on DOS, the heap size) to `FJBENCH.TXT` (next to the saves) and quits |
| `-checkmaps` | loads every level to see that they are sound (startup only reads their names), writes the result to `FJBENCH.TXT` and quits |
| `-res N` | resolution for the run: 0 320x200, 1 320x240, 2 640x400, 3 640x480, 4 800x600, 5 adaptive |
| `-detail N` | detail for the run: 0 high, 1 low, 2 potato |
| `-lang CODE` | language (`en`, `es`, ...; a list such as `ca,pt` takes the first that exists) |
| `-testlang` | checks the languages' texts and fonts |
| `-playbot ROUTES [seed [maxtics]]` | developer builds only (`cmake -DFJ_PLAYBOT=ON`): a bot plays the levels through (`tools/playbot_routes.py` makes its routes, `tools/botsweep.py` runs many and `tools/botreport.py` reads the logs) |
| `-skill N` | difficulty for `-bench`: 0 easy, 1 normal (default), 2 hard |
| `-testlevels [places [tics]]` | plays every level for the tests: draws it from `places` points (default 40), runs `tics` tics asleep and awake (350), saves and loads it, and logs the memory to `FJTEST.TXT` (see [Testing](#testing)) |
| `-testmulti [players]` | every level with that many players in the game (default 4, from 1 to the most the platform has: 16, or 8 on DOS and the handhelds): checks that each has a place of its own, draws the view of each, plays `-testlevels`-style tics, and logs to `FJTEST.TXT` |
| `-testnet [guests [loss% [ms]]]` | the network code on a simulated network (default 3 guests, no loss): messages and the reliable channel under bad lines, then every level with guests joining the host, playing, and (on every 4th level) following it to another one; checks that what each guest is told matches what the host holds (things, the guest's own player, doors and lights, sounds and effects). Logs to `FJTEST.TXT`; use `FJ_SAVE_DIR` like the other tests |
| `-host [port]` | hosts (the menu does too) a co-op game on that UDP port (default 24700) and starts it; the host plays too. With `-respawn key\|delay [seconds]\|level`: a dead player starts again on a key, after a delay, or only with the next level |
| `-connect host[:port]` | joins a game hosted with `-host` |
| `-deathmatch [minutes [frags]]`, `-friendlyfire` | with `-host`: a deathmatch (no spawn protection, arriving on a player kills them, taken pickups come back, shots judged against what the shooter saw) that ends at the time or frag limit (0 or left out: none) and starts again; `-friendlyfire` lets co-op players hurt each other |
| `-bots N` | with `-host`: N computer players (src/bots.c) in the free places, companions in co-op (up to 4 players in all) or opponents in a deathmatch; `-testdm` with `FJ_TEST_BOTS=0..2` (their skill) leaves bots to fight in every arena and logs frags and how often they stand still; a person joining a full game takes a bot's place. With a play-test bot build (`FJ_PLAYBOT`), `FJ_BOT_COMPANIONS=N` sends them along with it and logs an `F` line a second: distance, health, kills, in sight |
| `-dmmap N`, `-players N` | with `-host -deathmatch`: start on deathmatch map N (1-8, then they rotate after each match), and the most players allowed |
| `FJ_NET_LOSS=percent`, `FJ_NET_DELAY=ms` | (environment, development) make the UDP sockets a bad line: that share of arriving packets is dropped, the rest held back that long (plus some jitter). `python tools/test_net.py --guests 3 --loss 10 --delay 60` runs a host and guests as separate programs on the loopback and compares what each side saw |
| `-testnet`, `-testhost`, `-testguest`, `-testlink`, `-testdm`, ... (DOS) | the network tests are **not in the ordinary DOS program**: it has 8 MB and the multiplayer code already cost it some 100 KB. `python tools/test_net_dos.py [--serial] --build` makes its own DOS build (`build/dos-nettest`, `-DFJ_DOS_NET_TESTS=ON`) and runs a host and a guest in two DOSBox-X instances (IPX, or the cable with `--serial`) |
| `-com N` | (DOS) play over a null-modem cable on COM1..4 instead of IPX (two players; the menu's *Connection* row does the same). 115200 baud, 8N1 (a port without the 16550's FIFO, such as an 8250, loses bytes at that speed and is run at 19200; `-baud N` sets the speed instead, and both PCs must use the same; a game that gets no answer says so), interrupt-driven, SLIP framing with a CRC-16 on each packet. `tools/test_net_dos.py --serial` runs a host and a guest in two DOSBox-X windows joined by its `nullmodem` (TCP 25000) |
| `-testlink listen\|send` | two programs on the machine's link (UDP, or IPX on DOS) for finding out why they do not hear each other: one answers what reaches its socket, the other broadcasts and counts the answers, to `FJLINK.TXT` |
| `FJ_IPX_DEBUG=1` | (DOS, environment) writes what the IPX driver did to `FJIPX.LOG`: the address, packets sent and received, errors |
| `-testbrowse` | asks the local network for games (broadcast; with `FJ_NET_LOCAL=1` it asks this machine) and lists what answered, to `FJBROWSE.TXT`; `tools/test_net.py --browse` runs it against a host |
| `-testdm [players [tics]]` | the eight deathmatch maps (`tools/levelgen/build_dm.py`): no monsters, every weapon, armour, health and ammunition to pick up, players start apart, and two runs of the same tics give the same state. Logs to `FJDM.TXT`; use `FJ_SAVE_DIR` |
| `-testcoop` | the co-op rules on every level: starts of players 2 to 4, backpacks, the three respawn modes, carrying each player's things to the next level, players standing on one another walking apart, and the deathmatch rules (no protection, arriving on a player kills them). Logs to `FJCOOP.TXT`; use `FJ_SAVE_DIR` |
| `-testhost port [guests [tics [level]]]`, `-testguest host:port [tics]` | two programs playing together over UDP on this machine (loopback only): the host logs what it sent, the guest what it took in and how far its prediction was off. Logs to `FJHOST.TXT` / `FJGUEST.TXT`; use `FJ_SAVE_DIR` |
| `-gpu`, `-gpusmooth` | draws the 3D view on the graphics card instead of in software (see [Hardware rendering](HARDWARE.md#hardware-rendering)); `-gpusmooth` is the same (the hardware renderer starts with smooth textures and the enhancements on except motion blur; change them in the video menu) |
| `-gpuapi NAME` | the graphics API of the hardware renderer: `vulkan`, `d3d12` (or `direct3d12`) or `metal`; also turns the hardware renderer on. One the machine lacks falls back to the best it has |
| `-drawtest` | checks that the assembly and C drawing loops give the same pixels, writes the result to `FJBENCH.TXT` and quits (builds with assembly only) |
| `-noasm` | draws with the C loops (builds with assembly only) |
| `-nodetect` | DOS: looks for no sound card, music chip or Voodoo (for a machine where probing hangs); also `FJ_NODETECT` in the environment |
| `-detect` | DOS: looks again after a start that never finished its probing (see [Performance](ARCHITECTURE.md#performance)) |

On Windows, Linux and macOS, `-bench`, `-checkmaps` and `-drawtest` play any
music with TinySoundFont, so a run with `SDL_VIDEO_DRIVER=dummy` and
`SDL_AUDIO_DRIVER=dummy` in the environment shows and plays nothing.

For example `FJONES -bench 140 -res 3 -detail 1`. In a DOSBox-X batch file,
end with `EXIT` so the window closes by itself.

## Testing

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

`python tools/test_hardware.py [windows] [linux] [dosbox] [psp] [vita] [3ds] [3ds3d]` plays the level test with each
renderer and compares the pictures view by view. `python tools/test_ps2.py [--hw]` does the level test on the
PS2 build in PCSX2 and compares its pictures with the Windows build's (`--bench` for the benchmark). `python tools/test_multi_dos.py` plays with eight players in one
program on the DOS 486 and checks the memory.

The renderer's limits are 384 visplanes (their column arrays are made when a view first needs
them, and given back between levels, so DOS doesn't pay for views it never sees) and 1280
drawsegs, 768 on DOS. The biggest views (level 27 across its water) need about 310 and 810
at 800x600. Past a limit the game draws what it can: some far walls, props or floors go missing,
but it doesn't crash.

### Network tests

All of these start the game as separate programs (a test host and guests) in new run folders, silent (dummy SDL
drivers) and on the loopback unless `FJ_NET_ANY=1`; nothing is deleted and the player's saves are never touched. A test
only stops programs it started itself.

| Tool | What it checks |
|------|----------------|
| `tools/test_net.py [--level N \| --arena N] [--guests N] [--loss P] [--delay MS] [--fuzz P] [--wsl-guests]` | a host and guests play; every frame a guest takes must equal what the host recorded sending (`--fuzz` damages packets: only crashes and hangs fail; `--wsl-guests` uses Linux guests in WSL over the virtual network) |
| `tools/test_net_all.py` | the same for every level and every deathmatch arena |
| `fjones -testnet` | the same in one process, on all 32 levels, with the sector, line and event records checked as well |
| `tools/test_kick.py` | the game password, kicking and banning |
| `tools/test_attack.py` | a hostile guest against a host: the host must stay up and keep taking players |
| `tools/test_timeout.py` | a guest gives up on a dead port and on a host that went silent (`FJ_NET_TIMEOUT` shortens the waits), and leaving a game as a guest leaves nothing behind (`FJ_TEST_LEAVE`) |
| `tools/test_ws.py` | the host's WebSocket side, without a browser |
| `tools/test_net_dos.py [--serial] [--baud N] [--noprio] [--build]` | IPX or the cable between two DOSBox-X instances (a separate build, `build/dos-nettest`: rebuild it first, or an old program is tested) |
| `tools/test_net_86box.py` | two 86Box machines joined by a serial cable (a named pipe): prepares the files and compares the two logs |
| `tools/test_net_hh.py` | a handheld (PSP, Vita or 3DS) in its emulator joins a test host |

Test settings (environment): `FJ_NET_LOSS`, `FJ_NET_DELAY`, `FJ_NET_FUZZ`, `FJ_NET_RATE` (UDP bytes per second), `FJ_NET_BAUD`
(the rate a serial test keeps to), `FJ_NET_NOPRIO` (no event priority), `FJ_NET_PASSWORD`, `FJ_NET_KICK_AT`, `FJ_NET_TIMEOUT`.
Hardening is also checked by running the fuzz tests against a build made with AddressSanitizer and UBSan.
