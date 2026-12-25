#ifndef FJ_CAPS_H
#define FJ_CAPS_H

/*
 * What the machine the game is built for can do. The game's code asks these, never which machine it
 * is: this is the one place that names them. A new port adds a file in caps/ saying how it differs
 * from a PC (caps/default.h lists everything there is to say) and a line here.
 */

#if defined(FJ_PLATFORM_DOS)
#include "caps/dos.h"
#elif defined(__PSP__)
#include "caps/psp.h"
#elif defined(__vita__)
#include "caps/vita.h"
#elif defined(__3DS__)
#include "caps/3ds.h"
#elif defined(__PS2__)
#include "caps/ps2.h"
#elif defined(FJ_PLATFORM_SWITCH)
#include "caps/switch.h"
#elif defined(FJ_PLATFORM_DC)
#include "caps/dreamcast.h"
#elif defined(FJ_PLATFORM_PS3)
#include "caps/ps3.h"
#elif defined(FJ_PLATFORM_PS4)
#include "caps/ps4.h"
#elif defined(FJ_PLATFORM_OGC) && defined(__gamecube__)
#include "caps/gamecube.h"
#elif defined(FJ_PLATFORM_OGC)
#include "caps/wii.h"
#elif defined(FJ_WINXP)
#include "caps/winxp.h"
#elif defined(__EMSCRIPTEN__)
#include "caps/web.h"
#endif

#include "caps/default.h"

#endif
