# Hardware rendering and 3dfx cards

(Part of the technical documentation of Frankie Jones 3D: [README](../README.md) has the player's side.)

## Hardware rendering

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
along quick turns of the view). Floors that hurt (lava) also shimmer, as part of EFFECTS. `-gpu` and `-gpusmooth`
start the game with it on. If the machine has no usable GPU the ordinary
renderer stays.
The PSP, PS Vita, 3DS and PS2 builds have a plainer renderer of their own
(`src/platform/hw_scene.c` with `hw_psp.c`, `hw_vita.c`, `hw_3ds.c` and `hw_ps2.c`), also
on by default: the same walls, floors, sky, sprites, decals, marks and
weather, lit with the software renderer's distance fade, but no moving lights,
mipmaps, shimmer, effects, anti-aliasing or motion blur. It has only been run
in emulators (PPSSPP, Vita3K, Azahar and PCSX2); if it misbehaves on a real machine,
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

The other consoles with a hardware renderer (Switch, Wii and GameCube, Dreamcast, PS3, PS4) have it
**off** until the option turns it on. The PS4's (`hw_ps4.c`) is OpenGL ES 2 on the PS4GL_GNM driver,
which keeps the screen once started (the software renderer's picture then goes through it too). It has
never run on a console.

The Windows XP build (`fjones-<ver>-windows-xp.zip`) has, instead of SDL_GPU, the plainer
renderer on **OpenGL 1.1** (`hw_gl1.c`), for the cards of the late 1990s on. It needs the card
maker's OpenGL driver; see [Building](BUILDING.md#windows-xp-and-old-graphics-cards).

## 3dfx Voodoo cards (DOS)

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
