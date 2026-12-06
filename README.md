# fjones

A 320x200, 256-color game for MS-DOS, Windows, Linux and macOS. It currently
shows a title screen (Enter or Space to continue) and then a "Hello World"
screen; press ESC to quit.

## How it fits together

```
src/
  main.c          fixed-timestep loop (70 Hz, like VGA mode 13h)
  game.c          the game; only talks to gfx.h, pak.h and platform.h
  gfx.c           320x200 8-bit framebuffer + 256-color palette, 8x8 text
  font8x8.c       public-domain 8x8 font
  pak.c           reads resources from DATA.PAK
  image.c         loads converted images (*.img) from DATA.PAK
  platform.h      the host interface: input, timing, palette, present
  platform/
    plat_sdl3.c   Windows, Linux, macOS (SDL3)
    plat_dos.c    MS-DOS (DJGPP): VGA mode 13h, INT 9 keyboard, uclock timer
data/             game resources, packed into DATA.PAK at build time
tools/mkpak.py    the packer
```

The game draws into an indexed framebuffer exactly like mode 13h. On DOS
that is copied straight to video memory; with SDL3 it is converted through
the palette and shown at 4:3 with the largest integer scale that fits,
letterboxed. Alt+Enter or F11 toggles fullscreen.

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
data it can use directly:

| Source in `data/` | Entry in DATA.PAK | Format |
|-------------------|-------------------|--------|
| `*.png` (indexed) | `*.img`           | `u16 width`, `u16 height`, 256 × RGB palette (8 bits per channel), then `width × height` pixel bytes |

Source PNGs must be indexed (palette) images with at most 256 colors, bit
depth 1, 2, 4 or 8, not interlaced. The palette is part of the art on DOS, so
choose it in your editor (e.g. GIMP: *Image › Mode › Indexed*) rather than
leaving it to the converter. Truecolor PNGs are rejected.

Current resources:

| Entry           | Source           | Contents |
|-----------------|------------------|----------|
| `gfx/title.img` | `gfx/title.png`  | 320x200 title screen with its own palette. Colors 0, 7 and 15 are black, grey and white for text drawn on top |
| `palette.pal`   | `palette.pal`    | 256 × RGB, 8 bits per channel (768 bytes), used by the hello screen |

## Requirements

- CMake 3.25+ and Ninja
- Python 3.8+ (builds DATA.PAK)
- Windows, Linux, macOS: a C99 compiler. SDL3 (3.4.20) is downloaded and
  built automatically on first configure.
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

SDL3 needs the usual X11/Wayland/audio development packages; see
`.github/workflows/ci.yml` for the full Ubuntu list.

## Building

| Platform | Configure              | Build                                  | Output                              |
|----------|------------------------|----------------------------------------|-------------------------------------|
| Windows  | `cmake --preset windows` | `cmake --build --preset windows-release` | `build/windows/Release/fjones.exe` |
| Linux    | `cmake --preset linux`   | `cmake --build --preset linux-release`   | `build/linux/Release/fjones`       |
| macOS    | `cmake --preset macos`   | `cmake --build --preset macos-release`   | `build/macos/Release/fjones`       |
| DOS      | `cmake --preset dos`     | `cmake --build --preset dos-release`     | `build/dos/Release/FJONES.exe` + `CWSDPMI.EXE` |

`DATA.PAK` is placed next to each executable. Use the `-debug` build presets
for debug builds.

## Packaging

The package scripts do a Release build and create distributable archives in
`dist/`:

```bat
scripts\package.cmd [dos|windows|all]
```

```sh
scripts/package.sh [dos|windows|linux|macos|all]
```

Both call `cmake -P scripts/package.cmake`. With no target (or `all`) they
package the platform you are on, plus DOS if DJGPP is installed. Linux and
macOS packages have to be built on those systems.

| Target  | Archive                         | Contents |
|---------|---------------------------------|----------|
| DOS     | `fjones-<ver>-dos.zip`          | `FJONES\` with `FJONES.EXE`, `CWSDPMI.EXE`, `DATA.PAK`, `README.TXT`, `LICENSE.TXT` |
| Windows | `fjones-<ver>-windows.zip`      | `fjones.exe`, `DATA.PAK`, `README.txt`, `LICENSE.txt` |
| Linux   | `fjones-<ver>-linux.tar.gz`     | `fjones`, `DATA.PAK`, `README`, `LICENSE` |
| macOS   | `fjones-<ver>-macos.tar.gz`     | `fjones`, `DATA.PAK`, `README`, `LICENSE` |

`<ver>` is `$FJ_VERSION` if set, otherwise `git describe --tags`.

### Releases

CI (`.github/workflows/ci.yml`) runs only when a tag is pushed. It packages
all four platforms and publishes them as a GitHub Release named after the
tag:

```sh
git tag v0.1.0
git push origin v0.1.0
```

## Running the DOS build

The run scripts build the DOS target and launch it in
[DOSBox-X](https://dosbox-x.com/):

```powershell
scripts\run-dos.ps1            # -Config Debug, -Keep (stay at DOS prompt), -NoBuild, -DosboxConf FILE
```

```sh
scripts/run-dos.sh             # --debug, --keep, --no-build, --conf FILE
```

By default they use `scripts/dosbox-486.conf`, which approximates a 1993-94
VLB machine: a 486DX2-66 (fixed 26800 cycles, normal core) with FPU, 8 MB
RAM and no PCI bus, plus an S3 86C928 VLB card with 1 MB and video memory
slowed to roughly VLB speed (`vmemdelay`). It replaces your personal
`dosbox-x.conf` for the run, so settings kept there (language, window
size, ...) are not applied.

DOSBox-X is looked up through the `DOSBOX_X` environment variable, then the
`PATH`, then `C:\DOSBox-X\dosbox-x.exe`.

On real hardware or another emulator, copy `FJONES.EXE`, `CWSDPMI.EXE` and
`DATA.PAK` to the same directory and run `FJONES`. It needs VGA and a 486 or later (the
compiler targets i586 by default).

## Third-party

- [SDL3](https://libsdl.org/) — zlib license.
- [font8x8](https://github.com/dhepper/font8x8) by Daniel Hepper — public domain.
- [CWSDPMI](http://sandmann.dotster.com/cwsdpmi/) by Charles W. Sandmann —
  free to redistribute unmodified with programs.
