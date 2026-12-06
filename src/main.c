#include "game.h"
#include "gfx.h"
#include "platform.h"

#ifdef FJ_PLATFORM_SDL3
/* Lets SDL provide the real entry point where needed (WinMain on Windows). */
#include <SDL3/SDL_main.h>
#endif

/* Never simulate more than this many ticks per frame after a stall. */
#define MAX_CATCH_UP_TICKS 10

int main(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    if (!plat_init("fjones"))
        return 1;

    game_init();

    /* Fixed timestep: `acc` counts elapsed time in 1/(1000*GAME_TICK_HZ) s
       units so ticks stay exact without floating point. */
    uint32_t prev = plat_ticks_ms();
    uint32_t acc = 0;
    bool running = true;

    while (running && !plat_quit_requested()) {
        plat_poll();

        uint32_t now = plat_ticks_ms();
        acc += (now - prev) * GAME_TICK_HZ;
        prev = now;
        if (acc > MAX_CATCH_UP_TICKS * 1000)
            acc = MAX_CATCH_UP_TICKS * 1000;

        while (running && acc >= 1000) {
            running = game_update();
            acc -= 1000;
        }

        game_draw();
        plat_present(gfx_framebuffer);
    }

    plat_shutdown();
    return 0;
}
