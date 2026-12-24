# PS4GL_GNM

The PS4's OpenGL ES 2 driver, used by the hardware renderer (`src/platform/hw_ps4.c`).

- From <https://github.com/markabrazuk336-maker/PS4GL_GNM> (`src/ps4gl.cpp`, `include/ps4gl.h`, `src/gen/`),
  copied on 2026-12-24. MIT licence: see `LICENSE`.
- **Altered:** the screen can also be 3840x2160 (`ps4glSetOutputSize`, at the end of `ps4gl.cpp`; the
  screen's size is no longer a constant), and can be given up (`ps4glReleaseOutput`).
- Its dlmalloc (`src/ps4gl_heap.c`) and its shader compiler are not copied: the game uses the toolchain's
  `malloc`, and the shaders are compiled ahead (`tools/ps4_shaders.py`).
