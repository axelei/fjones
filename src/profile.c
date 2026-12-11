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
    s->hud_scale = UI_SCALE_INTEGER;
    s->sound_rate = 11025;
    s->sound_channels = 4;
#elif defined(__PSP__) || defined(__3DS__)
    /* The window is the screen: its own size. */
    s->resolution = RES_ADAPTIVE;
    s->detail = DETAIL_HIGH;
    s->marks = MARKS_HIGH;
    s->hud_scale = UI_SCALE_INTEGER;
    s->sound_rate = 22050;
    s->sound_channels = 8;
    s->rumble = false; /* nothing in them shakes */
#elif defined(__vita__)
    /* 960x544 is a lot of pixels for the processor: half of it, doubled. */
    s->resolution = RES_480X272;
    s->detail = DETAIL_HIGH;
    s->marks = MARKS_HIGH;
    s->hud_scale = UI_SCALE_INTEGER;
    s->sound_rate = 44100;
    s->sound_channels = 16;
#else
    /* Windows, Linux, the BSDs, macOS, the web, Android. */
    s->resolution = RES_ADAPTIVE;
    s->detail = DETAIL_HIGH;
    s->marks = MARKS_HIGH;
    s->hud_scale = UI_SCALE_EXACT;
    s->sound_rate = 44100;
    s->sound_channels = 16;
#endif
}
