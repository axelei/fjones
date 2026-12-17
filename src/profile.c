#include "profile.h"

#include "gfx.h"
#include "marks.h"
#include "platform.h"
#include "render.h"
#include "sound.h"

void profile_apply(settings_t *s)
{
#if defined(FJ_PLATFORM_DOS)
    /* What the generic defaults in game.c are tuned for: a 486 DX2-66. */
    s->resolution = RES_320X200;
    /* What the processor can keep up with in a fight (measured in DOSBox-X,
       see "Performance" in README.md): a Pentium Pro or later has room for
       320x240 and every effect, a Pentium the normal ones at 320x200. A 486
       or 386 keeps the generic defaults (320x200, normal effects, high
       detail). A saved FJONES.CFG overrides all this. */
    {
        const int family = plat_cpu_family();
        int want = family >= 6 ? RES_320X240 : RES_320X200;
        while (want > RES_320X200 && !plat_res_available(want))
            want--;
        s->resolution = want;
        if (family >= 6)
            s->marks = MARKS_HIGH;
    }
    s->hud_scale = UI_SCALE_INTEGER;
    s->sound_rate = 11025;
    s->sound_channels = 4;
    s->hardware = true; /* where a Voodoo card is found (486 and Pentium builds) */
#elif defined(__PSP__) || defined(__3DS__)
    /* The window is the screen: its own size. */
    s->resolution = RES_ADAPTIVE;
    s->detail = DETAIL_HIGH;
    s->marks = MARKS_HIGH;
    s->hud_scale = UI_SCALE_INTEGER;
    s->sound_rate = 22050;
    s->sound_channels = 8;
    s->rumble = false; /* nothing in them shakes */
    s->hardware = true; /* their own graphics chips draw the 3D view */
#else
    /* Windows, Linux, the BSDs, macOS, the web, Android, the Vita. */
    s->resolution = RES_ADAPTIVE;
    s->detail = DETAIL_HIGH;
    s->marks = MARKS_HIGH;
    s->hud_scale = UI_SCALE_EXACT;
    s->sound_rate = 44100;
    s->sound_channels = 16;
    /* Where there is a hardware renderer (the desktops, the Vita); where there
       is none, or it fails, this goes off again as the game starts. */
    s->hardware = true;
#endif
}
