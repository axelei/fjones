/*
 * Split screen (see split.h).
 */

#include "split.h"

#if FJ_SPLITSCREEN

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "game_local.h"
#include "lang.h"
#include "menu.h"
#include "render.h"
#include "net_server.h"

split_io_t split_io = { plat_pads, plat_pad_read };
int split_asked = -1;

static int pads[SPLIT_MAX];   /* player i's pad, 0 for none (player 0: the keyboard) */
static bool joined;           /* the join screen said who holds what */
static plat_pad_t now[SPLIT_MAX];
static uint32_t hit[SPLIT_MAX];
static bool pause_hit;
static bool map_up[SPLIT_MAX];

/* Every pad's buttons at the last poll, by its number: a press is one that was not down then. */
static struct {
    int id;
    uint32_t buttons;
} before[PLAT_PADS];

static int join_pad[SPLIT_MAX], join_count;
static bool join_key; /* player 0 of the list is the keyboard */

int split_people(void)
{
    if (split_asked < 0) {
        const char *v = getenv("FJ_SPLIT");
        const int n = v ? atoi(v) : 0;
        split_asked = !v ? 1 : n < 2 ? 2 : n > FJ_SPLIT_PLAYERS ? FJ_SPLIT_PLAYERS : n;
    }
    return split_asked;
}

/* Reads all the pads; `pressed` gets each one's new buttons. Returns how many there are. */
static int read_all(int ids[PLAT_PADS], plat_pad_t state[PLAT_PADS], uint32_t pressed[PLAT_PADS])
{
    const int n = split_io.list(ids);
    uint32_t held[PLAT_PADS];
    for (int i = 0; i < n; i++) {
        if (!split_io.read(ids[i], &state[i]))
            memset(&state[i], 0, sizeof state[i]);
        held[i] = state[i].buttons;
        pressed[i] = 0; /* (one just seen: what it holds was not pressed here) */
        for (int k = 0; k < PLAT_PADS; k++)
            if (before[k].id == ids[i])
                pressed[i] = held[i] & ~before[k].buttons;
    }
    memset(before, 0, sizeof before);
    for (int i = 0; i < n; i++) {
        before[i].id = ids[i];
        before[i].buttons = held[i];
    }
    return n;
}

/* --- the join screen ---------------------------------------------------------------- */

void split_join_begin(void)
{
    join_count = 0;
    join_key = false;
    memset(before, 0, sizeof before);
    plat_pads_reserve(NULL, 0);
    if (split_io.list == plat_pads)
        plat_pads_arrange();
}

static void leave(int i)
{
    memmove(join_pad + i, join_pad + i + 1, sizeof join_pad[0] * (size_t)(join_count - i - 1));
    join_count--;
}

split_join_t split_join_update(bool key)
{
    int ids[PLAT_PADS];
    plat_pad_t state[PLAT_PADS];
    uint32_t pressed[PLAT_PADS];
    const int n = read_all(ids, state, pressed);
    split_join_t result = SPLIT_JOIN_ON;
    /* One pulled out is no longer in. */
    for (int i = join_key; i < join_count; i++) {
        bool there = false;
        for (int k = 0; k < n; k++)
            there = there || ids[k] == join_pad[i];
        if (!there)
            leave(i--);
    }
    if (key && !join_key) { /* the keyboard is always player 0: a pad there moves down */
        if (join_count == FJ_SPLIT_PLAYERS)
            join_count--;
        memmove(join_pad + 1, join_pad, sizeof join_pad[0] * (size_t)join_count);
        join_pad[0] = 0;
        join_count++;
        join_key = true;
    }
    for (int k = 0; k < n; k++) {
        int at = -1;
        for (int i = join_key; i < join_count; i++)
            if (join_pad[i] == ids[k])
                at = i;
        if (at < 0 && (pressed[k] & (1u << PAD_A)) && join_count < FJ_SPLIT_PLAYERS)
            join_pad[join_count++] = ids[k];
        else if (at >= 0 && (pressed[k] & (1u << PAD_B)))
            leave(at);
        else if (at >= 0 && (pressed[k] & (1u << PAD_START)))
            result = SPLIT_JOIN_BEGIN;
        else if (at < 0 && !join_count && (pressed[k] & (1u << PAD_B)))
            result = SPLIT_JOIN_BACK;
    }
    return result;
}

int split_join_count(void)
{
    return join_count;
}

int split_join_pad(int i)
{
    int ids[PLAT_PADS];
    const int n = split_io.list(ids);
    for (int k = 0; k < n; k++)
        if (i < join_count && ids[k] == join_pad[i])
            return k + 1;
    return 0;
}

void split_join_done(void)
{
    memset(pads, 0, sizeof pads);
    for (int i = 0; i < join_count; i++)
        pads[i] = join_pad[i];
    split_asked = join_count;
    joined = true;
}

/* --- in the game -------------------------------------------------------------------- */

/* With no join screen (FJ_SPLIT, or a saved game of a new run): with pads enough for all they take
   them in order; else the others get what there is and player 0 has the keyboard. */
static void assign(int n)
{
    int ids[PLAT_PADS];
    const int count = split_io.list(ids);
    memset(pads, 0, sizeof pads);
    for (int i = 1; i < n; i++) {
        const int k = count >= n ? i : i - 1;
        pads[i] = k < count ? ids[k] : 0;
    }
}

void split_add(int n)
{
    n = n > FJ_SPLIT_PLAYERS ? FJ_SPLIT_PLAYERS : n;
    if (!joined)
        assign(n);
    for (int i = 1; i < n; i++) {
        player_t *pl = &players[i];
        memset(pl, 0, sizeof *pl);
        snprintf(pl->name, sizeof pl->name, T(TXT_SPLIT_PLAYER), i + 1);
        pl->color = (settings.net_color + i) % NUM_PLAYER_COLORS;
        playeringame[i] = true;
    }
    playeringame[consoleplayer] = true;
    p_locals = n;
    pause_hit = false;
    split_maps_close();
    memset(hit, 0, sizeof hit);
    memset(now, 0, sizeof now);
    memset(before, 0, sizeof before);
    plat_pads_reserve(pads + 1, n - 1);
}

int split_pad_style(int i)
{
    return i > 0 && i < SPLIT_MAX && now[i].style ? now[i].style : plat_pad_style();
}

void split_remove(void)
{
    if (p_locals < 2)
        return;
    for (int i = 1; i < p_locals; i++) {
        if (players[i].mo)
            p_leave_player(i);
        playeringame[i] = false;
    }
    p_locals = 1;
    plat_pads_reserve(NULL, 0);
}

void split_poll(void)
{
    pause_hit = false;
    if (p_locals < 2)
        return;
    int ids[PLAT_PADS];
    plat_pad_t state[PLAT_PADS];
    uint32_t pressed[PLAT_PADS];
    const int n = read_all(ids, state, pressed);
    bool changed = false;
    for (int i = 1; i < p_locals; i++) {
        int at = -1;
        for (int k = 0; k < n; k++)
            if (ids[k] == pads[i])
                at = k;
        if (at < 0 && pads[i]) { /* pulled out */
            pads[i] = 0;
            changed = true;
        }
        if (at < 0) /* a free pad with a button pressed becomes theirs */
            for (int k = 0; k < n && at < 0; k++) {
                bool taken = ids[k] == pads[0];
                for (int j = 1; j < p_locals; j++)
                    taken = taken || ids[k] == pads[j];
                if (!taken && pressed[k]) {
                    pads[i] = ids[k];
                    at = k;
                    pressed[k] = 0; /* (that press joins: it does nothing else) */
                    changed = true;
                }
            }
        if (at >= 0) {
            now[i] = state[at];
            hit[i] = pressed[at];
            pause_hit = pause_hit || (pressed[at] & (1u << PAD_START));
        } else {
            memset(&now[i], 0, sizeof now[i]);
            hit[i] = 0;
        }
    }
    if (changed)
        plat_pads_reserve(pads + 1, p_locals - 1);
}

bool split_map(int i)
{
    return p_locals > 1 && i >= 0 && i < p_locals && map_up[i] && !players[i].dead;
}

bool split_map_any(void)
{
    for (int i = 0; i < p_locals; i++)
        if (split_map(i))
            return true;
    return false;
}

void split_map_toggle(int i)
{
    map_up[i] = !map_up[i] && !players[i].dead;
}

void split_maps_close(void)
{
    memset(map_up, 0, sizeof map_up);
}

bool split_pause_hit(void)
{
    return pause_hit;
}

int split_lost(void)
{
    for (int i = 1; i < p_locals; i++)
        if (!pads[i])
            return i;
    return 0;
}

/* A player's command from their pad, as build_ticcmd makes one from the game's controls. */
static void command(ticcmd_t *cmd, int i)
{
    static const int forwardmove[2] = { 25, 50 }, sidemove[2] = { 24, 40 };
    const plat_pad_t *pad = &now[i];
    const uint32_t held = pad->buttons, pressed = hit[i];
    memset(cmd, 0, sizeof *cmd);
    cmd->weapon = WP_NONE;
    const int speed = input_buttons_do(held, ACT_RUN) != settings.always_run;
    int forward = 0, side = 0;
    if (input_buttons_do(held, ACT_FORWARD))
        forward += forwardmove[speed];
    if (input_buttons_do(held, ACT_BACK))
        forward -= forwardmove[speed];
    if (input_buttons_do(held, ACT_STRAFE_RIGHT))
        side += sidemove[speed];
    if (input_buttons_do(held, ACT_STRAFE_LEFT))
        side -= sidemove[speed];
    if (input_buttons_do(held, ACT_TURN_RIGHT))
        cmd->turn -= 640 << speed;
    if (input_buttons_do(held, ACT_TURN_LEFT))
        cmd->turn += 640 << speed;
    const bool swap = pad->two_sticks && settings.pad_swap;
    const int move_x = swap ? pad->rx : pad->lx, move_y = swap ? pad->ry : pad->ly;
    int look_x = swap ? pad->lx : pad->rx;
    const int look_y = swap ? pad->ly : pad->ry;
    if (!pad->two_sticks) /* one stick: it moves and turns */
        look_x = pad->lx;
    forward -= game_stick(move_y) * forwardmove[1] / PAD_AXIS_MAX;
    if (pad->two_sticks)
        side += game_stick(move_x) * sidemove[1] / PAD_AXIS_MAX;
    cmd->turn -= game_stick(look_x) * (settings.pad_sensitivity * 256) / PAD_AXIS_MAX;
    if (pad->two_sticks) {
        const int look = game_stick(look_y) * (LOOK_KEY_STEP * settings.pad_look / 5) / PAD_AXIS_MAX;
        cmd->look += settings.pad_invert ? look : -look;
    }
    cmd->forward = forward > forwardmove[1] ? forwardmove[1] : forward < -forwardmove[1] ? -forwardmove[1] : forward;
    cmd->side = side > sidemove[1] ? sidemove[1] : side < -sidemove[1] ? -sidemove[1] : side;
    cmd->use = input_buttons_do(pressed, ACT_USE);
    cmd->attack = input_buttons_do(held, ACT_FIRE);
    cmd->center_view = input_buttons_do(pressed, ACT_LOOK_AHEAD);
    if (input_buttons_do(held, ACT_LOOK_UP))
        cmd->look += LOOK_KEY_STEP;
    if (input_buttons_do(held, ACT_LOOK_DOWN))
        cmd->look -= LOOK_KEY_STEP;
    if (input_buttons_do(pressed, ACT_NEXT_WEAPON))
        cmd->weapon = p_cycle_weapon(&players[i], 1);
    if (input_buttons_do(pressed, ACT_PREV_WEAPON))
        cmd->weapon = p_cycle_weapon(&players[i], -1);
}

void split_tick(bool idle)
{
    for (int i = 0; i < p_locals; i++)
        if (players[i].dead)
            map_up[i] = false;
    for (int i = 1; i < p_locals; i++) {
        if (!idle && input_buttons_do(hit[i], ACT_MAP))
            split_map_toggle(i);
        ticcmd_t cmd;
        command(&cmd, i);
        if (idle) {
            memset(&cmd, 0, sizeof cmd);
            cmd.weapon = WP_NONE;
        }
        sv_local_cmd(i, &cmd);
    }
}

void split_view(int i, int n, bool side, int sw, int sh, int *x, int *y, int *w, int *h)
{
    if (n > 2) { /* quarters */
        *w = sw / 2;
        *h = sh / 2;
        *x = (i & 1) * *w;
        *y = (i / 2) * *h;
    } else if (side) {
        *w = sw / 2;
        *h = sh;
        *x = i * *w;
        *y = 0;
    } else {
        *w = sw;
        *h = sh / 2;
        *x = 0;
        *y = i * *h;
    }
}

void split_rumble(const player_t *pl, int heavy, int light, int ms)
{
    const int i = (int)(pl - players);
    if (i == consoleplayer)
        input_rumble(heavy, light, ms);
    else if (i > 0 && i < p_locals && pads[i] && settings.gamepad && settings.rumble)
        plat_pad_rumble(pads[i], (unsigned)heavy * 65535 / 100, (unsigned)light * 65535 / 100, (unsigned)ms);
}

bool split_is_local(const player_t *pl)
{
    return p_locals > 1 ? pl >= players && pl < players + p_locals : pl == CONPLAYER;
}

#else

bool split_is_local(const player_t *pl)
{
    return pl == CONPLAYER;
}

void split_rumble(const player_t *pl, int heavy, int light, int ms)
{
    if (pl == CONPLAYER)
        input_rumble(heavy, light, ms);
}

#endif
