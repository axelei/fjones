#ifndef FJ_GAME_LOCAL_H
#define FJ_GAME_LOCAL_H

/* What game.c shares with game_tests.c (the tests and benchmarks), and with nobody else. */

#include "gfx.h"
#include "net_proto.h"
#include "play.h"
#include "tables.h"

#define FADE_TICKS     (GAME_TICK_HZ * 3 / 5) /* each way of a change of scene */

/* How often the host sends a picture to each guest: every tic where there is bandwidth and speed to spare (desktop,
   Android, the web), every second one on DOS and the handhelds. */
#if MAXPLAYERS > 8
#define NET_UPDATE_TICS 1
#else
#define NET_UPDATE_TICS 2
#endif

typedef enum { SCENE_TITLE, SCENE_PLAY, SCENE_INTERMISSION, SCENE_COMIC, SCENE_WIN } scene_id;

typedef enum { NET_OFF, NET_HOST, NET_GUEST } net_role_t;
extern net_role_t net_role;
int game_stick(int v); /* a stick past its dead zone */
extern scene_id scene, next_scene;
extern int fade;
extern bool leaving;
extern gfx_color game_palette[256];
extern int level;
extern int next_level;
extern player_stats_t carried;
extern bool new_game;
extern int dm_map;
extern bool chat_typing;
extern char chat_buf[NET_SAY_LEN + 1];
extern char view_shot[300];
extern bool test_show_scores;
void chat_add(int slot, const char *text);
int dm_theme_level(void);
void drop_pictures(scene_id id);
void enter_scene(scene_id id);
int level_weather(int n);
void map_path(int n, char *buf, size_t size);
void net_lost(const char *why);
void play_scene_music(void);
const char *start_level(void);
const char *guest_load_level(const char *map); /* what a guest does to load the level the host names */

#endif
