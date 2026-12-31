# Building, packaging and releases

(Part of the technical documentation of Frankie Jones 3D: [README](../README.md) has the player's side.)

## Requirements

- CMake 3.25+ and Ninja
- Python 3.8+ (builds DATA.PAK)
- Windows, Linux, macOS: a C99 compiler. SDL3 (3.4.20) is downloaded and
  built automatically on first configure.
- The web, Android, console and handheld builds each need their own toolchain (Emscripten, the
  Android SDK and NDK, pspdev, vitasdk, devkitPro, ps2dev, KallistiOS, ps3toolchain, OpenOrbis):
  see [the toolchains](#the-toolchains-of-the-other-platforms).
- DOS: the DJGPP cross-compiler (`i586-pc-msdosdjgpp-gcc`), found through
  `DJGPP_PREFIX`, the `PATH`, or `C:\djgpp`, `/usr/local/djgpp`, `/opt/djgpp`.
  Prebuilt toolchains: <https://github.com/andrewwutw/build-djgpp/releases>.
  `CWSDPMI.EXE` (the DPMI host) is downloaded (from DJGPP's site or a mirror of
  it, checked against its checksum) and copied next to the executable by the build.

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

The web, console and handheld toolchains are used from Linux (or in containers). On
Windows, install a WSL distribution (`wsl --install -d Ubuntu` in an
administrator PowerShell) and, inside it:

```sh
sudo apt-get update && sudo apt-get install -y cmake ninja-build python3 zip rsync curl git
```

`scripts/package.cmd` and `scripts/package-wsl.sh` then build those platforms
there. They copy the sources to `~/fj-src/fjones` (building on Windows' disk from
WSL is several times slower) and look for each toolchain in its usual
environment variable (`EMSDK`, `PSPDEV`, `VITASDK`, `DEVKITPRO`, `PS2DEV`, `KOS_BASE`, `PS3DEV`,
`OO_PS4_TOOLCHAIN`) and else in `~/fj-toolchains` (`emsdk`, `pspdev`, `vitasdk`, `devkitpro`, `ps2dev`,
`dc/kos`, `ps3/ps3dev`, `OpenOrbis/PS4Toolchain`), and for a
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
- **PS2:** ps2dev, a release of
  <https://github.com/ps2dev/ps2dev/releases> unpacked into `~/fj-toolchains` (the
  CI uses v2.0.0), and Python with Pillow. `scripts/package.sh ps2` does the rest.
  To build by hand, set `PS2DEV`, `PS2SDK` (`$PS2DEV/ps2sdk`) and `GSKIT`
  (`$PS2DEV/gsKit`) and put its `bin`, `ee/bin` and `ps2sdk/bin` on the `PATH`. It
  ships SDL2 only, so SDL3 is built first, from the source of the version
  `cmake/SDL3.cmake` names:
  ```sh
  cmake -S SDL3-3.4.20 -B sdl3-ps2 -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE=$PS2DEV/share/ps2dev.cmake -DCMAKE_INSTALL_PREFIX=$HOME/sdl3-ps2-prefix
  cmake --build sdl3-ps2 && cmake --install sdl3-ps2
  ```
  Saves go to a `FJONES` folder on the memory card in the first slot. To test
  it in PCSX2 (in `D:\emus`, or `FJ_EMUS`): `python tools/test_ps2.py` plays every
  level and compares the pictures with the Windows build's; `--bench` measures speed.
  `--hw` does either with the hardware renderer (src/platform/hw_ps2.c).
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
  container, which has the tools in it already: the CI's devkitPro jobs download them only
  if one is missing (its package server often refuses GitHub's machines). The game's SDL3 for the 3DS
  is built from source by `cmake/N3DS.cmake`. For the CIA, `tools/make_cia.py`
  downloads makerom and bannertool itself.
- **Wii (homebrew):** devkitPro as above, with `sudo dkp-pacman -S wii-dev`. A platform
  layer of its own on libogc (`src/platform/plat_ogc.c`, `audio_ogc.c`):
  `cmake -S . -B build/wii -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Wii.cmake`,
  then `cmake --build build/wii`; `scripts/package.sh wii` makes the zip (`apps/fjones/` for the SD
  card). Software renderer, or the graphics chip's (`hw_ogc.c`, an option, off until turned on). Network games use the console's own sockets: hosting and joining tried
  in Dolphin, not on a console. So far only run in the Dolphin emulator. The music
  library (`src/third_party/tsf.h`) is patched here to read the SoundFont on a big-endian processor.
- **GameCube (homebrew):** `sudo dkp-pacman -S gamecube-dev`, then as the Wii but with
  `$DEVKITPRO/cmake/GameCube.cmake`. The build makes `fjones.iso`, a disc image with its own boot
  loader (`src/platform/gc_apploader`, so nothing of Nintendo's is in it) and `DATA.PAK`;
  `scripts/package.sh gamecube` zips it. Music is FM synthesis, as on an OPL sound card: the
  SoundFont does not fit in 24 MB beside the game. The hardware renderer is the Wii's. Saves and settings go to a
  memory card (`gc_card.c`, packed: a save takes one or two blocks), or without one to `fjones/` on an SD
  card; no network. So far only run in the Dolphin emulator.
- **Dreamcast (homebrew):** [KallistiOS](https://github.com/KallistiOS/KallistiOS) with the SH-4 compiler
  its `utils/kos-chain` builds, and [mkdcdisc](https://gitlab.com/simulant/mkdcdisc) (`MKDCDISC=` its
  program, or on the PATH). With KallistiOS's `environ.sh` read, `cmake -S . -B build/dreamcast -G Ninja
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=$KOS_CMAKE_TOOLCHAIN` and
  `cmake --build build/dreamcast` make `fjones.cdi`, a self-booting disc image. Saves go to the memory
  unit (`dc_vmu.c`, packed). Music is FM synthesis on one chip; the controller's one stick walks and
  turns, L and R strafe, the d-pad has the map and the weapons; the memory unit's screen shows Frankie's
  face and the health (`tools/build_vmu_face.py` draws the faces). There is a hardware renderer too, on
  the PowerVR chip (`hw_dc.c`), **off by default** (*Hardware renderer* in the options turns it on). Only
  tried in an emulator so far. Network games, over a broadband or LAN adapter, are written but never run.
  `scripts/package.sh dreamcast` zips it.
- **PS3 (homebrew):** [ps3toolchain](https://github.com/ps3dev/ps3toolchain)'s compiler and
  [PSL1GHT](https://github.com/ps3dev/PSL1GHT), both installed under `$PS3DEV`
  (`scripts/docker/ps3.Dockerfile` has the steps and the versions). `cmake -S . -B build/ps3 -G Ninja
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/PS3.cmake` and `cmake --build build/ps3` make
  `fjones.pkg`, to install on a console that takes homebrew, and `fjones.fake.self`, which RPCS3 starts
  with the `DATA.PAK` and SoundFont beside it. Saves and settings are kept beside the program. There is a
  hardware renderer too, on the RSX (`hw_ps3.c`, its shaders in `ps3_shaders/`), **off by default**; only
  tried in RPCS3, where it needs *Write Color Buffers* on to take test pictures. Network games
  are written but never run. So far only run in the RPCS3 emulator. `scripts/package.sh ps3` zips the package.
- **PS4 (homebrew):** the [OpenOrbis toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/releases)
  (v0.5.4) unpacked somewhere, `export OO_PS4_TOOLCHAIN=` its folder, and `clang` and `lld`. Then
  `cmake -S . -B build/ps4 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/PS4.cmake`
  and `cmake --build build/ps4` make a `.pkg` to install on a console that takes homebrew. The
  toolchain's packer needs OpenSSL 1.1: on a system without it, point `FJ_OPENSSL11` at a folder with
  `libssl.so.1.1` and `libcrypto.so.1.1`. There is a hardware renderer too (`hw_ps4.c`, on the
  [PS4GL_GNM](../src/third_party/ps4gl/README.md) driver), **off by default**; its shaders are committed
  compiled (`ps4_shaders/`; `tools/ps4_shaders.py` makes them again). While it starts, `HWTRY.TXT` is kept
  with the saves: if it is still there at the next start the game falls back to software. On a PS4 Pro with
  a 4K television there is a 3840x2160 resolution. **Never run yet**, on a console or an emulator. Saves and the log (`FJLOG.TXT`) go to `/data/fjones/`. `scripts/package.sh ps4`
  copies the package to `dist/`; CI releases it, noted as untested.
- **Switch (homebrew):** devkitPro as above, with `sudo dkp-pacman -S switch-dev`
  (devkitA64 and libnx). SDL's Switch port is under NDA, so the game has a platform
  layer of its own on libnx (`src/platform/plat_switch.c`, `audio_switch.c`,
  `audio_mixed.c`, `snd_mixed.c`, `mus_mixed.c`); the sockets come through `net_hh.c`. The CI uses the
  `devkitpro/devkita64` container. There is a hardware renderer too, on deko3d
  (`src/platform/hw_switch.c`, shaders in `src/platform/switch_shaders/`, compiled by
  `uam` at build time and built into the program): it is **off by default** (*Hardware
  renderer* in the options turns it on). It can only be tried on a console: the Eden
  emulator (v0.2.1) aborts inside itself on any deko3d program, devkitPro's own examples included. While it starts, `HWTRY.TXT` is kept in
  `sdmc:/switch/fjones/`; if it is still there at the next start the game falls back to
  software (and saves that), and `FJLOG.TXT` says how far the renderer got. Only the `.nro` is released: an installable
  title (NSP) needs the builder's own Nintendo keys and works only on a console with
  custom firmware, so it is left out.
- **Android:** a JDK (8 or later), the Android SDK with a platform, build-tools and
  the NDK, found through `ANDROID_HOME`, `ANDROID_NDK_HOME` and `JAVA_HOME`, or in
  the usual places. With the SDK's command line tools, for example:

  ```sh
  sdkmanager "platforms;android-36" "build-tools;35.0.0" "ndk;<version>"
  ```

  (`sdkmanager --list` shows the NDK versions; the script takes the newest
  platform, build-tools and NDK it finds, and which NDK versions work has not
  been checked). The CI builds it on GitHub's Ubuntu runner, which already has all of
  this; the script has not been run here on a machine without it.
- **DOS** (from Linux): unpack the `djgpp-linux64-gcc1220.tar.bz2` of
  <https://github.com/andrewwutw/build-djgpp/releases> (v3.4) into `/opt`, and set
  `DJGPP_PREFIX=/opt/djgpp`.

Emscripten 7.0.5 and DJGPP 3.4 are the versions the CI uses; the others are whatever was current. The
toolchains of the web, console and handheld builds have only been installed in WSL
(Ubuntu) here.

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
| PS2 (ps2dev) | `cmake -S . -B build/ps2 -G Ninja -DCMAKE_TOOLCHAIN_FILE=$PS2DEV/share/ps2dev.cmake -DSDL3_DIR=$HOME/sdl3-ps2-prefix/lib/cmake/SDL3` | `cmake --build build/ps2` | `build/ps2/fjones.iso` |
| PSP (pspdev) | `cmake -S . -B build/psp -G Ninja -DCMAKE_TOOLCHAIN_FILE=$PSPDEV/psp/share/pspdev.cmake` | `cmake --build build/psp` | `build/psp/EBOOT.PBP` + `DATA.PAK` |
| Nintendo Switch (devkitPro, homebrew) | `cmake -S . -B build/switch -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake` | `cmake --build build/switch` | `build/switch/fjones.nro` + `DATA.PAK` + `TIMGM6MB.SF2` |
| Nintendo 3DS (devkitPro) | `cmake -S . -B build/3ds -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/3DS.cmake` | `cmake --build build/3ds` | `build/3ds/fjones.3dsx` + `DATA.PAK` |

**How far each one has been tested** (December 2026): Windows, DOS (DOSBox-X's 486 and Pentium profiles, and
86Box, where Print Screen and Pause were also pressed for real) and Linux x86-64 are played and tested level by level
(see Testing), and Linux ARM64 runs those checks under QEMU. The 32-level test also passes in emulators for the Wii,
PSP, PS Vita, 3DS, PS2 and PS3 (each with both renderers), the GameCube and Dreamcast, and the Switch (software
renderer, in Eden). The web build was played in headless Chrome. On real hardware: the Switch, hardware renderer
included, and Android, on a phone. The PS4 build has never run anywhere. macOS is built by the CI and FreeBSD too,
but nobody has run them.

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

**For Google Play**, `python scripts/build-android.py --aab` also makes the App Bundle it takes, with
[bundletool](https://github.com/google/bundletool/releases) (its jar at `$FJ_BUNDLETOOL` or in
`~/fj-toolchains/bundletool/`). It targets API 36, its 64-bit libraries load with 16 KB memory pages,
and the SDK needs `platforms;android-36` and build-tools 35 or later. Play refuses the debug key, so make
an upload key once, keep it and its password out of the repository (and keep a copy: later uploads need
it), and give it to the script:

```sh
keytool -genkeypair -keystore ~/fjones-upload.jks -alias upload -keyalg RSA -keysize 2048 -validity 10000
export FJ_KEYSTORE=~/fjones-upload.jks FJ_KEY_ALIAS=upload
read -rs FJ_KEYSTORE_PASS && export FJ_KEYSTORE_PASS
FJ_VERSION=0.7.1 python3 scripts/build-android.py --aab
```

The version code is made from the version in `CMakeLists.txt` (0.7.1 is 701) and has to be higher at
every upload; `FJ_VERSION_CODE` sets another. Without an upload key the bundle is named `-debugkey`.

**Publishing from GitHub:** the CI's `play` job builds the bundle on a tag and sends it to the internal
testing track, once you approve it; promoting it to production is done in the Play Console. It is skipped
until set up: see [Enabling the push to Google Play](PLAY_STORE.md).

The same release can go to an itch.io page (the `itch` job), also off until set
up: see [Publishing on itch.io](ITCH.md).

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
version has room for the minor number only, so 0.4.0 is 4. These three have only been run in emulators.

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

**Optional controls on the consoles**, all off until turned on in the CONTROLS menu (the last two on its
GAMEPAD SETUP page), and saved with the settings:

| Row | Where | What it does |
|---|---|---|
| Keyboard and mouse | Dreamcast, Wii, PS2, PS3 | A USB keyboard and mouse (the Dreamcast's own on its ports) |
| Touch controls | 3DS, Vita | Drag to turn and look; tap along the bottom for weapons 1 to 6, the top right for the map |
| Health light | PS4 | The DualShock 4's light goes from green to red with the health |
| Motion aiming | 3DS, Vita, Switch, PS4, PC pads with a gyroscope; Wii | Turn and look by moving the pad or handheld; on the Wii, by pointing the remote away from the middle of the screen |

None has been tried on real hardware, nor with a real keyboard, mouse or moving gyroscope. The rows showed
in Flycast (keyboard), Azahar (motion) and Dolphin (motion), PCSX2 loaded the keyboard and mouse drivers
without trouble, and in Azahar taps and drags fed in by a test build picked a weapon, turned the view and
opened the map. The signs of the Switch's gyroscope axes and the PS4's are the least certain.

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
the consoles and handhelds, and Android; on Windows, Linux and the Linux-only toolchains
are built in WSL (`scripts/package-wsl.sh`), and so is Android if only WSL has
its SDK. A platform that fails (no NDK, a missing library) is skipped, and the
summary at the end says which.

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

### Windows XP, and old graphics cards

A 32-bit build for Windows XP or later, on any processor of the i686's kind (no SSE asked for), whose
hardware renderer is **OpenGL 1.1** (`src/platform/hw_gl1.c`) instead of Vulkan or Direct3D 12. It needs a
32-bit MinGW-w64 on the old C runtime: unpack
[mingw-builds](https://github.com/niXman/mingw-builds-binaries/releases)'
`i686-13.2.0-release-win32-dwarf-msvcrt-rt_v11-rev1.7z` into `~/fj-toolchains/mingw32-xp/` (or set
`FJ_MINGW32` to its `mingw32` folder), and:

```sh
PATH="$HOME/fj-toolchains/mingw32-xp/mingw32/bin:$PATH" \
cmake -S . -B build/winxp -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/WindowsXP.cmake
cmake --build build/winxp
```

The game is `build/winxp/fjones.exe` with `DATA.PAK`, `TIMGM6MB.SF2` and `gamecontrollerdb.txt` beside it.
`cmake -P scripts/package.cmake winxp` builds it and makes `dist/fjones-<version>-windows-xp.zip`, which CI
does too, for the release.
The card needs its maker's OpenGL driver: with only Windows' own ("GDI Generic") the game stays in software.
Software rendering asks nothing of the card. **Not yet tried on Windows XP or an old card**: only on
Windows 11, where the OpenGL renderer drew all 32 levels as the software one does (160 views, median
difference 0.0%).

## Packaging

The package scripts do a Release build and create distributable archives in
`dist/`:

```bat
scripts\package.cmd [dos-486dx|dos-pentium|dos-386|windows|winxp|web|psp|vita|3ds|switch|wii|gamecube|dreamcast|ps2|ps3|ps4|android|all]
```

```sh
scripts/package.sh [dos-486dx|dos-pentium|dos-386|windows|linux|macos|freebsd|web|psp|vita|3ds|switch|wii|gamecube|dreamcast|ps2|ps3|ps4|android|all]
```

Both call `cmake -P scripts/package.cmake`. With no target (or `all`) they
package the platform you are on, plus the three DOS builds if DJGPP is installed, plus
the web, console, handheld and Android packages whose toolchains are found. Linux, macOS and
BSD packages have to be built on those systems; packages built on an ARM machine say `-arm64`.

| Target  | Archive                         | Contents |
|---------|---------------------------------|----------|
| DOS, 486DX | `fjones-<ver>-dos-486dx.zip` | `FJONES\` with `FJONES.EXE`, `CWSDPMI.EXE`, `DATA.PAK`, `README.TXT`, `LICENSE.TXT` |
| DOS, Pentium | `fjones-<ver>-dos-pentium.zip` | the same, compiled for the Pentium |
| DOS, 386 | `fjones-<ver>-dos-386.zip` | the same, for the 386 (best effort; the warning heads `README.TXT`) |
| Windows | `fjones-<ver>-windows.zip`      | `fjones.exe`, `DATA.PAK`, `TIMGM6MB.SF2`, `README.txt`, `LICENSE.txt` |
| Windows XP | `fjones-<ver>-windows-xp.zip` | the same, 32-bit, with the OpenGL 1.1 renderer |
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
| Switch  | `fjones-<ver>-switch.zip`       | `fjones/fjones.nro`, `DATA.PAK`, `TIMGM6MB.SF2` |
| Wii     | `fjones-<ver>-wii.zip`          | `apps/fjones/boot.dol`, `meta.xml`, `icon.png`, `DATA.PAK`, `TIMGM6MB.SF2` |
| GameCube | `fjones-<ver>-gamecube.zip`    | `fjones/fjones.iso` (`DATA.PAK` is inside it) |
| Dreamcast | `fjones-<ver>-dreamcast.zip`  | `fjones/fjones.cdi` (`DATA.PAK` is inside it) |
| PS2 | `fjones-<ver>-ps2.zip` | `fjones/fjones.iso` (`DATA.PAK` is inside it) |
| PS3 | `fjones-<ver>-ps3.zip` | `fjones/fjones.pkg` (everything is inside it) |
| PS4 | `fjones-<ver>-ps4.pkg` | released as untested |

`<ver>` is `$FJ_VERSION` if set, otherwise `git describe --tags`.

### Releases

CI (`.github/workflows/ci.yml`) runs when a tag is pushed (a push to `main` does
nothing), or by hand (**Actions > CI > Run workflow**), which builds everything and publishes nothing (the
3DS CIA job fails in such a run, as it needs a version number). It builds the data pack once, then packages Windows, Windows XP, Linux (x86-64 and ARM64),
macOS, FreeBSD (in a virtual machine), the three DOS builds, Android, and the PSP, Vita, 3DS, Switch, Wii and
GameCube builds (in the toolchains' own containers; the 3DS comes twice, as a `.3dsx` and as a CIA), the
PS2 (with a release of ps2dev), the PS4, the
Dreamcast and PS3 (each in an image of its own, `scripts/docker/*.Dockerfile`, which the first run builds and keeps in
the repository's container registry: their compilers take long), and publishes them as a GitHub Release named
after the tag. A platform whose build fails is left out and the release notes say which. The web
build goes in the release as a zip and is also published as a GitHub Pages site (the page of
the latest tag, at `https://<owner>.github.io/fjones/`). The PS4 package goes in the release too, noted as
untested. The page needs **Settings > Pages > Source:
GitHub Actions** in the repository, and the `github-pages` environment (Settings > Environments)
to allow deployments from tags, once:

```sh
git tag 0.8.0
git push origin 0.8.0
```

The tag also becomes the version the game shows (on the title screen, and on
DOS when quitting), so there is nothing to edit first: a leading `v` is
dropped, so `v0.8.0` shows as 0.8.0. Other builds show the version in
`CMakeLists.txt`, unless `FJ_VERSION` is set when configuring. To change that
version (and the Vita's and Android's, which follow it) run
`python tools/bump_version.py 0.4.0`, then commit and tag.

Two downloads come from outside GitHub and are cached between runs: CWSDPMI (the DOS jobs; DJGPP's site,
or a mirror of it) and an OpenSSL package from Debian (PS4). A tag's run only sees caches made by runs on
`main`, and GitHub drops one that has not been used for 7 days: then it is downloaded again. Locally,
`FJ_DOWNLOADS` (environment) names a folder to keep CWSDPMI in.

Every platform's job may fail without stopping the others, so a run shows as passed even when a
package is missing: look at the jobs, or at the release notes.

## Running the DOS build

For a 3dfx Voodoo card, see [3dfx Voodoo cards](HARDWARE.md#3dfx-voodoo-cards-dos).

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
it won't run. For the 640x400 and higher resolutions 16 MB is recommended: on
8 MB the biggest levels don't fit and the disk is used as memory.

There are two DOS builds of the same game to play: `dos-486dx`, compiled for the 486
(`-march=i486`), and `dos-pentium` (`-march=pentium`), which orders its
instructions for the Pentium's two pipelines and needs one. A third,
`dos-386`, is a best-effort curiosity (see [The 386 build](#the-386-build)). DOSBox-X counts
instructions without modelling pipelines, so it can't show what the Pentium
build gains on real hardware.
