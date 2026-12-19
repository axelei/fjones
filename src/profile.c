#include "profile.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gfx.h"
#include "marks.h"
#include "platform.h"
#include "render.h"
#include "sound.h"

/* The name a player starts with in a network game: where there is a computer with a user, the user's, as the
   name editor would take it (capitals, digits, space, - and _; it has to fit the scoreboard); otherwise one of
   these. */
static const char *const player_names[] = {
    "JACK", "MAX", "RICK", "DUKE", "BRUNO", "VICTOR", "HANK", "GUS", "ROCKY", "TANK", "BUTCH", "MARCUS",
    "DIEGO", "CARLOS", "IVAN", "VLAD", "SVEN", "BORIS", "RAUL", "OTTO", "ZACK", "CHAD", "DEXTER", "TRAVIS",
    "KURT", "LOGAN", "MAC", "NATE", "ROY", "STAN", "TOMMY", "WALT", "AXEL", "BRAD", "CAL", "DREW", "ERIK",
    "FRANK", "GRANT", "HUGO", "JOEL", "KEN", "LUKE", "MIKE", "NED", "OSCAR", "PETE", "RAY", "SAM", "TED",
};

static void default_player_name(settings_t *s)
{
    char user[64], clean[16];
    size_t n = 0;
    if (plat_user_name(user, sizeof user)) {
        for (const char *p = user; *p && n < 12; p++) {
            int c = toupper((unsigned char)*p);
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')
                clean[n++] = (char)c;
            else if ((c == ' ' || c == '.') && n > 0 && clean[n - 1] != ' ')
                clean[n++] = ' ';
        }
        while (n > 0 && clean[n - 1] == ' ')
            n--;
    }
    clean[n] = '\0';
    if (n == 0) {
        static unsigned rng;
        if (!rng)
            rng = (unsigned)time(NULL) * 2654435761u ^ 0x9E3779B9u;
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        snprintf(clean, sizeof clean, "%s", player_names[rng % (sizeof player_names / sizeof *player_names)]);
    }
    snprintf(s->net_name, sizeof s->net_name, "%s", clean);
}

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
    s->sound_rate = 11025;
    s->sound_channels = 4;
    {
        const int family = plat_cpu_family();
        int want = family >= 6 ? RES_320X240 : RES_320X200;
        while (want > RES_320X200 && !plat_res_available(want))
            want--;
        s->resolution = want;
        if (family >= 6)
            s->marks = MARKS_HIGH;
        /* The mixer's cost: 22050 Hz is what the sounds are recorded at (44100
           only repeats samples), stereo costs a third more than mono, and
           each sound playing at once costs the same again. A 486 keeps 11025 Hz
           and four; a Pentium has 22050 Hz and six; a Pentium Pro or later 16. */
        if (family >= 5) {
            s->sound_rate = 22050;
            s->sound_channels = family >= 6 ? 16 : 6;
        }
    }
    s->hud_scale = UI_SCALE_INTEGER;
    s->hardware = true; /* where a Voodoo card is found (486 and Pentium builds) */
    default_player_name(s);
    s->textures = 0;    /* its textures crisp, as in software, and without mipmaps (they take the card's memory) */
    s->mipmaps = false;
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
    default_player_name(s);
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
    default_player_name(s);
#endif
}
