#ifndef FJ_LANG_H
#define FJ_LANG_H

/*
 * Translated text. Each language is a key = value file in DATA.PAK,
 * lang/<code>.ini (data/lang/<code>.ini), with English (en) as the
 * reference: a key missing from another language falls back to English.
 * Values are UTF-8 (Latin-1 characters, which the fonts have).
 *
 * Resources can be translated too: while a language is active, a lookup
 * of NAME finds lang/<code>/NAME first if it exists (data/lang/<code>/...),
 * so images with words in them can have per-language versions.
 */

/* Texts the code uses: id, key, printf placeholders the value must have
   (in order; checked at load time). */
#define TEXT_LIST(X) \
    X(TXT_PRESS_ENTER,        "prompt.press_enter",       "")    \
    X(TXT_LEVEL_START,        "level.start",              "ds")  \
    X(TXT_LEVEL_DONE,         "level.done",               "")    \
    X(TXT_DETAIL_HIGH,        "detail.high",              "")    \
    X(TXT_DETAIL_LOW,         "detail.low",               "")    \
    X(TXT_DETAIL_POTATO,      "detail.potato",            "")    \
    X(TXT_INTER_COMPLETE,     "intermission.complete",    "d")   \
    X(TXT_INTER_STATS,        "intermission.stats",       "dld") \
    X(TXT_INTER_NEXT,         "intermission.next",        "d")       X(TXT_INTER_KILLS,        "intermission.kills",       "d")       X(TXT_INTER_TREASURE,     "intermission.treasure",    "d")   \
    X(TXT_WIN_CLEARED,        "win.cleared",              "d")   \
    X(TXT_WIN_SCORE,          "win.score",                "ld")  \
    X(TXT_PICKUP_TURKEY,      "pickup.turkey",            "")        X(TXT_PICKUP_BEER,        "pickup.beer",              "")        X(TXT_PICKUP_BILLS,       "pickup.bills",             "")        X(TXT_PICKUP_COINS,       "pickup.coins",             "")        X(TXT_PICKUP_MONEYBAG,    "pickup.moneybag",          "")        X(TXT_PICKUP_GOLDBAR,     "pickup.goldbar",           "")    \
    X(TXT_PICKUP_BERSERK,     "pickup.berserk",           "")    \
    X(TXT_PICKUP_LIFEFORCE,   "pickup.lifeforce",         "")    \
    X(TXT_PICKUP_BOOTS,       "pickup.boots",             "")    \
    X(TXT_PICKUP_ARMOR,       "pickup.armor",             "")    \
    X(TXT_PICKUP_MEGAARMOR,   "pickup.megaarmor",         "")    \
    X(TXT_PICKUP_CLIP,        "pickup.clip",              "")    \
    X(TXT_PICKUP_SHELLS,      "pickup.shells",            "")    \
    X(TXT_PICKUP_BACKPACK,    "pickup.backpack",          "")    \
    X(TXT_MENU_MULTI, "menu.multi", "") \
    X(TXT_MENU_KICK, "menu.kick", "") \
    X(TXT_OPT_NET_PASSWORD, "options.net_password", "") \
    X(TXT_OPT_NET_NAME, "options.net_name", "") \
    X(TXT_OPT_NET_ADDRESS, "options.net_address", "") \
    X(TXT_OPT_NET_JOIN, "options.net_join", "") \
    X(TXT_OPT_NET_HOST, "options.net_host", "") \
    X(TXT_OPT_NET_SOLO, "options.net_solo", "") \
    X(TXT_OPT_SPLIT, "options.split", "") \
    X(TXT_OPT_SPLIT_VIEWS, "options.split_views", "") \
    X(TXT_SPLIT_STACKED, "split.stacked", "") \
    X(TXT_SPLIT_SIDE, "split.side", "") \
    X(TXT_SPLIT_TITLE, "split.title", "") \
    X(TXT_SPLIT_PLAYER, "split.player", "d") \
    X(TXT_SPLIT_KEYBOARD, "split.keyboard", "") \
    X(TXT_SPLIT_PAD, "split.pad", "d") \
    X(TXT_SPLIT_FREE, "split.free", "") \
    X(TXT_SPLIT_HELP, "split.help", "") \
    X(TXT_SPLIT_LOST, "split.lost", "d") \
    X(TXT_OPT_NET_MODE, "options.net_mode", "") \
    X(TXT_OPT_NET_COOP, "options.net_coop", "") \
    X(TXT_OPT_NET_DEATHMATCH, "options.net_deathmatch", "") \
    X(TXT_OPT_NET_PLAYERS, "options.net_players", "") \
    X(TXT_OPT_NET_RESPAWN, "options.net_respawn", "") \
    X(TXT_OPT_NET_RESPAWN_KEY, "options.net_respawn_key", "") \
    X(TXT_OPT_NET_RESPAWN_DELAY, "options.net_respawn_delay", "") \
    X(TXT_OPT_NET_RESPAWN_LEVEL, "options.net_respawn_level", "") \
    X(TXT_OPT_NET_DELAY, "options.net_delay", "") \
    X(TXT_OPT_NET_TIME, "options.net_time", "") \
    X(TXT_OPT_NET_FRAGS, "options.net_frags", "") \
    X(TXT_OPT_NET_MAP, "options.net_map", "") \
    X(TXT_OPT_NET_FF, "options.net_ff", "") \
    X(TXT_OPT_NET_START, "options.net_start", "") \
    X(TXT_OPT_NET_BOTS, "options.net_bots", "") \
    X(TXT_OPT_NET_BOT_SKILL, "options.net_bot_skill", "") \
    X(TXT_OPT_NET_BOT_CHATTER, "options.net_bot_chatter", "") \
    X(TXT_OPT_NET_BOT_EASY, "options.net_bot_easy", "") \
    X(TXT_OPT_NET_BOT_NORMAL, "options.net_bot_normal", "") \
    X(TXT_OPT_NET_BOT_HARD, "options.net_bot_hard", "") \
    X(TXT_ACT_SCORES, "action.scores", "") \
    X(TXT_SCORE_FRAGS, "score.frags", "") \
    X(TXT_SCORE_DEATHS, "score.deaths", "") \
    X(TXT_SCORE_KILLS, "score.kills", "") \
    X(TXT_SCORE_SCORE, "score.score", "") \
    X(TXT_OPT_NET_COLOR, "options.net_color", "") \
    X(TXT_NET_FAILED, "menu.net_failed", "") \
    X(TXT_OPT_NET_FIND, "options.net_find", "") \
    X(TXT_NET_SEARCHING, "menu.net_searching", "") \
    X(TXT_NET_WAIT_HOST, "menu.net_wait_host", "") \
    X(TXT_NET_DOWNLOAD, "net.download", "") \
    X(TXT_OPT_NET_UPNP, "opt.net_upnp", "") \
    X(TXT_UPNP_OPEN, "upnp.open", "s") \
    X(TXT_UPNP_FAILED, "upnp.failed", "") \
    X(TXT_UPNP_REFUSED, "upnp.refused", "s") \
    X(TXT_UPNP_SHARED, "upnp.shared", "") \
    X(TXT_UPNP_NO_PASSWORD, "upnp.no_password", "") \
    X(TXT_MENU_CONFIRM_LOAD, "menu.confirm_load", "") \
    X(TXT_MENU_CONFIRM_OVER, "menu.confirm_over", "") \
    X(TXT_DEATH_RESPAWN, "death.respawn", "") \
    X(TXT_DEATH_SOON, "death.soon", "") \
    X(TXT_DEATH_OTHERS, "death.others", "") \
    X(TXT_JOIN_NO_ANSWER, "join.no_answer", "") \
    X(TXT_JOIN_LOST, "join.lost", "") \
    X(TXT_JOIN_DISCONNECTED, "join.disconnected", "") \
    X(TXT_JOIN_VERSION, "join.version", "") \
    X(TXT_JOIN_KICKED, "join.kicked", "") \
    X(TXT_JOIN_PASSWORD, "join.password", "") \
    X(TXT_JOIN_FULL, "join.full", "") \
    X(TXT_JOIN_CABLE, "join.cable", "s") \
    X(TXT_OPT_NET_LINK, "options.net_link", "") \
    X(TXT_KILL_MELEE, "kill.melee", "ss")    \
    X(TXT_KILL_PISTOL, "kill.pistol", "ss")    \
    X(TXT_KILL_SHOTGUN, "kill.shotgun", "ss")    \
    X(TXT_KILL_SMG, "kill.smg", "ss")    \
    X(TXT_KILL_LAUNCHER, "kill.launcher", "ss")    \
    X(TXT_KILL_PLASMA, "kill.plasma", "ss")    \
    X(TXT_KILL_TELEFRAG, "kill.telefrag", "ss")    \
    X(TXT_KILL_SELF, "kill.self", "s")    \
    X(TXT_KILL_WORLD, "kill.world", "s")    \
    X(TXT_MATCH_WINNER,       "match.winner",             "s")    \
    X(TXT_PICKUP_SHOTGUN,     "pickup.shotgun",           "")    \
    X(TXT_PICKUP_REDCARD,     "pickup.redcard",           "")    \
    X(TXT_PICKUP_YELLOWCARD,  "pickup.yellowcard",        "")    \
    X(TXT_PICKUP_BLUECARD,    "pickup.bluecard",          "")    \
    X(TXT_PICKUP_GRENADES,    "pickup.grenades",          "")    \
    X(TXT_PICKUP_LAUNCHER,    "pickup.launcher",          "")        X(TXT_PICKUP_SMG,         "pickup.smg",               "")    \
    X(TXT_PICKUP_PLASMAGUN,   "pickup.plasmagun",         "")    \
    X(TXT_PICKUP_PLASMA,      "pickup.plasmapack",        "")    \
    X(TXT_CHEAT_GOD_ON,       "cheat.god_on",             "")    \
    X(TXT_CHEAT_GOD_OFF,      "cheat.god_off",            "")    \
    X(TXT_CHEAT_ARMS,         "cheat.arms",               "")    \
    X(TXT_CHEAT_NOCLIP_ON,    "cheat.noclip_on",          "")    \
    X(TXT_CHEAT_NOCLIP_OFF,   "cheat.noclip_off",         "")    \
    X(TXT_CHEAT_MAP_TITLE,    "cheat.map_title",          "")    \
    X(TXT_CHEAT_MAP_HINT,     "cheat.map_hint",           "")    \
    X(TXT_DOOR_NEED_RED,      "door.need_red",            "")    \
    X(TXT_DOOR_NEED_YELLOW,   "door.need_yellow",         "")    \
    X(TXT_DOOR_NEED_BLUE,     "door.need_blue",           "")    \
    X(TXT_DOOR_ELSEWHERE,     "door.elsewhere",           "")    \
    X(TXT_DEATH,              "death.restart",            "")  \
    X(TXT_MENU_RESUME,        "menu.resume",              "")  \
    X(TXT_MENU_NEW,           "menu.new_game",            "")  \
    X(TXT_MENU_EXIT,          "menu.exit_game",           "")  \
    X(TXT_MENU_CONFIRM_EXIT,  "menu.confirm_exit",        "")  \
    X(TXT_MENU_SKILL,         "menu.skill",               "")  \
    X(TXT_SKILL_EASY,         "skill.easy",               "")  \
    X(TXT_SKILL_NORMAL,       "skill.normal",             "")  \
    X(TXT_SKILL_HARD,         "skill.hard",               "")  \
    X(TXT_SKILL_EASY_INFO,    "skill.easy.info",          "")  \
    X(TXT_SKILL_NORMAL_INFO,  "skill.normal.info",        "")  \
    X(TXT_SKILL_HARD_INFO,    "skill.hard.info",          "")  \
    X(TXT_SKILL_HINT,         "skill.hint",               "")  \
    X(TXT_MENU_LOAD,          "menu.load_game",           "")  \
    X(TXT_MENU_SAVE,          "menu.save_game",           "")  \
    X(TXT_MENU_OPTIONS,       "menu.options",             "")  \
    X(TXT_MENU_HELP,          "menu.help",                "")  \
    X(TXT_MENU_STORY,         "menu.story",               "")  \
    X(TXT_MENU_SCORES,        "menu.scores",              "")  \
    X(TXT_SCORES_LEVEL,       "scores.level",             "")  \
    X(TXT_SCORES_SCORE,       "scores.score",             "")  \
    X(TXT_SCORES_KILLS,       "scores.kills",             "")  \
    X(TXT_SCORES_TREASURE,    "scores.treasure",          "")  \
    X(TXT_SCORES_SECRETS,     "scores.secrets",           "")  \
    X(TXT_SCORES_TIME,        "scores.time",              "")  \
    X(TXT_SCORES_HINT,        "scores.hint",              "")  \
    X(TXT_ACH_TAB, "ach.tab", "")                      \
    X(TXT_ACH_UNLOCKED, "ach.unlocked", "s")           \
    X(TXT_ACH_COUNT, "ach.count", "dd")                \
    X(TXT_ACH_LEVEL1_NAME, "ach.level1.name", "")      \
    X(TXT_ACH_LEVEL1_DESC, "ach.level1.desc", "")      \
    X(TXT_ACH_LEVEL8_NAME, "ach.level8.name", "")      \
    X(TXT_ACH_LEVEL8_DESC, "ach.level8.desc", "")      \
    X(TXT_ACH_LEVEL16_NAME, "ach.level16.name", "")    \
    X(TXT_ACH_LEVEL16_DESC, "ach.level16.desc", "")    \
    X(TXT_ACH_LEVEL24_NAME, "ach.level24.name", "")    \
    X(TXT_ACH_LEVEL24_DESC, "ach.level24.desc", "")    \
    X(TXT_ACH_LEVEL32_NAME, "ach.level32.name", "")    \
    X(TXT_ACH_LEVEL32_DESC, "ach.level32.desc", "")    \
    X(TXT_ACH_HARD_GAME_NAME, "ach.hard_game.name", "") \
    X(TXT_ACH_HARD_GAME_DESC, "ach.hard_game.desc", "") \
    X(TXT_ACH_SECRETS_NAME, "ach.secrets.name", "")    \
    X(TXT_ACH_SECRETS_DESC, "ach.secrets.desc", "")    \
    X(TXT_ACH_TREASURE_NAME, "ach.treasure.name", "")  \
    X(TXT_ACH_TREASURE_DESC, "ach.treasure.desc", "")  \
    X(TXT_ACH_PERFECT_NAME, "ach.perfect.name", "")    \
    X(TXT_ACH_PERFECT_DESC, "ach.perfect.desc", "")    \
    X(TXT_ACH_ALL_SECRETS_NAME, "ach.all_secrets.name", "") \
    X(TXT_ACH_ALL_SECRETS_DESC, "ach.all_secrets.desc", "") \
    X(TXT_ACH_KILLS100_NAME, "ach.kills100.name", "")  \
    X(TXT_ACH_KILLS100_DESC, "ach.kills100.desc", "")  \
    X(TXT_ACH_KILLS1000_NAME, "ach.kills1000.name", "") \
    X(TXT_ACH_KILLS1000_DESC, "ach.kills1000.desc", "") \
    X(TXT_ACH_KILLS10000_NAME, "ach.kills10000.name", "") \
    X(TXT_ACH_KILLS10000_DESC, "ach.kills10000.desc", "") \
    X(TXT_ACH_GRENADE_NAME, "ach.grenade.name", "")    \
    X(TXT_ACH_GRENADE_DESC, "ach.grenade.desc", "")    \
    X(TXT_ACH_KNIFE_NAME, "ach.knife.name", "")        \
    X(TXT_ACH_KNIFE_DESC, "ach.knife.desc", "")        \
    X(TXT_ACH_UNHURT_NAME, "ach.unhurt.name", "")      \
    X(TXT_ACH_UNHURT_DESC, "ach.unhurt.desc", "")      \
    X(TXT_ACH_QUICK_NAME, "ach.quick.name", "")        \
    X(TXT_ACH_QUICK_DESC, "ach.quick.desc", "")        \
    X(TXT_ACH_HARD_FIRST_NAME, "ach.hard_first.name", "") \
    X(TXT_ACH_HARD_FIRST_DESC, "ach.hard_first.desc", "") \
    X(TXT_ACH_COOP_NAME, "ach.coop.name", "")          \
    X(TXT_ACH_COOP_DESC, "ach.coop.desc", "")          \
    X(TXT_ACH_DEATHMATCH_NAME, "ach.deathmatch.name", "") \
    X(TXT_ACH_DEATHMATCH_DESC, "ach.deathmatch.desc", "") \
    X(TXT_ACH_DM_BOTS_NAME, "ach.dm_bots.name", "")    \
    X(TXT_ACH_DM_BOTS_DESC, "ach.dm_bots.desc", "")    \
    X(TXT_MENU_GAME,            "menu.game",                "")  \
    X(TXT_MENU_KEYS,            "menu.keys",                "")  \
    X(TXT_OPT_GAME_SETUP,       "options.game_setup",       "")  \
    X(TXT_OPT_KEYS,             "options.keys",             "")  \
    X(TXT_OPT_GAMEPAD,          "options.gamepad",          "")  \
    X(TXT_OPT_PAD_SENSITIVITY,  "options.pad_sensitivity",  "")  \
    X(TXT_OPT_RUMBLE,           "options.rumble",           "")  \
    X(TXT_OPT_PAD_SETUP,      "options.pad_setup",        "")  \
    X(TXT_OPT_PAD_LOOK,       "options.pad_look",         "")  \
    X(TXT_OPT_PAD_INVERT,     "options.pad_invert",       "")  \
    X(TXT_OPT_PAD_STICKS,     "options.pad_sticks",       "")  \
    X(TXT_OPT_STICKS_NORMAL,  "options.pad_sticks.normal","")  \
    X(TXT_OPT_STICKS_SWAPPED, "options.pad_sticks.swapped","")  \
    X(TXT_OPT_PAD_DEADZONE,   "options.pad_deadzone",     "")  \
    X(TXT_OPT_MOTION_AIM,     "options.motion_aim",       "")  \
    X(TXT_OPT_KBD_MOUSE,      "options.kbd_mouse",        "")  \
    X(TXT_OPT_TOUCH,          "options.touch",            "")  \
    X(TXT_OPT_PAD_LIGHT,      "options.pad_light",        "")  \
    X(TXT_MENU_GAMEPAD,       "menu.gamepad",             "")  \
    X(TXT_OPT_AUTO_AIM,         "options.auto_aim",         "")  \
    X(TXT_OPT_AUTO_SWITCH,      "options.auto_switch",      "")  \
    X(TXT_OPT_CROSSHAIR_COLOR,  "options.crosshair_color",  "")  \
    X(TXT_OPT_BLOOD,            "options.blood",            "")  \
    X(TXT_OPT_GAMMA,            "options.gamma",            "")  \
    X(TXT_OPT_FOV,              "options.fov",              "")  \
    X(TXT_OPT_VSYNC,            "options.vsync",            "")  \
    X(TXT_OPT_FLOORS,           "options.floors",           "")  \
    X(TXT_OPT_WALLS,            "options.walls",            "")  \
    X(TXT_OPT_TV_MODE,          "options.tv_mode",          "")  \
    X(TXT_OPT_RENDERER,         "options.renderer",         "")  \
    X(TXT_OPT_RENDERER_SW,      "options.renderer.software","")  \
    X(TXT_OPT_RENDERER_HW,      "options.renderer.hardware","")  \
    X(TXT_OPT_GPU_API,          "options.gpu_api",          "")  \
    X(TXT_OPT_GPU_API_AUTO,     "options.gpu_api.auto",     "")  \
    X(TXT_OPT_TEXTURES,         "options.textures",         "")  \
    X(TXT_OPT_TEXTURES_CRISP,   "options.textures.crisp",   "")  \
    X(TXT_OPT_TEXTURES_SMOOTH,  "options.textures.smooth",  "")  \
    X(TXT_OPT_MIPMAPS,          "options.mipmaps",          "")  \
    X(TXT_OPT_TEXTURES_BALANCED,"options.textures.balanced","")  \
    X(TXT_OPT_EFFECTS,          "options.effects",          "")  \
    X(TXT_OPT_ANTIALIAS,        "options.antialias",        "")  \
    X(TXT_OPT_MOTION,           "options.motion",           "")  \
    X(TXT_OPT_3D,               "options.3d",               "")  \
    X(TXT_OPT_FPS_CAP,          "options.fps_cap",          "")  \
    X(TXT_OPT_VOICE_VOLUME,     "options.voice_volume",     "")  \
    X(TXT_OPT_SUBTITLES,        "options.subtitles",        "")  \
    X(TXT_CROSSHAIR_CROSS,      "options.crosshair.cross",  "")  \
    X(TXT_CROSSHAIR_DOT,        "options.crosshair.dot",    "")  \
    X(TXT_CROSSHAIR_RING,       "options.crosshair.ring",   "")  \
    X(TXT_CROSSHAIR_X,          "options.crosshair.x",      "")  \
    X(TXT_COLOR_WHITE,          "options.color.white",      "")  \
    X(TXT_COLOR_GREEN,          "options.color.green",      "")  \
    X(TXT_COLOR_RED,            "options.color.red",        "")  \
    X(TXT_COLOR_YELLOW,         "options.color.yellow",     "")  \
    X(TXT_COLOR_CYAN,           "options.color.cyan",       "")  \
    X(TXT_KEYS_RESET,           "keys.reset",               "")  \
    X(TXT_KEYS_PRESS,           "keys.press",               "")  \
    X(TXT_KEYS_HINT,            "keys.hint",                "")  \
    X(TXT_ACT_FORWARD,          "action.forward",           "")  \
    X(TXT_ACT_BACK,             "action.back",              "")  \
    X(TXT_ACT_STRAFE_LEFT,      "action.strafe_left",       "")  \
    X(TXT_ACT_STRAFE_RIGHT,     "action.strafe_right",      "")  \
    X(TXT_ACT_TURN_LEFT,        "action.turn_left",         "")  \
    X(TXT_ACT_TURN_RIGHT,       "action.turn_right",        "")  \
    X(TXT_ACT_STRAFE,           "action.strafe",            "")  \
    X(TXT_ACT_RUN,              "action.run",               "")  \
    X(TXT_ACT_FIRE,             "action.fire",              "")  \
    X(TXT_ACT_USE,              "action.use",               "")  \
    X(TXT_ACT_NEXT_WEAPON,      "action.next_weapon",       "")  \
    X(TXT_ACT_PREV_WEAPON,      "action.prev_weapon",       "")  \
    X(TXT_ACT_WEAPON1,          "action.weapon1",           "")  \
    X(TXT_ACT_WEAPON2,          "action.weapon2",           "")  \
    X(TXT_ACT_WEAPON3,          "action.weapon3",           "")  \
    X(TXT_ACT_WEAPON4,          "action.weapon4",           "")  \
    X(TXT_ACT_WEAPON5,          "action.weapon5",           "")  \
    X(TXT_ACT_WEAPON6,          "action.weapon6",           "")  \
    X(TXT_ACT_LOOK_UP,          "action.look_up",           "")  \
    X(TXT_ACT_LOOK_DOWN,        "action.look_down",         "")  \
    X(TXT_ACT_LOOK_AHEAD,       "action.look_ahead",        "")  \
    X(TXT_ACT_MAP,              "action.map",               "")  \
    X(TXT_INTER_RECORD,       "intermission.record",      "")  \
    X(TXT_MENU_QUIT,          "menu.quit",                "")  \
    X(TXT_MENU_EMPTY,         "menu.empty_slot",          "")  \
    X(TXT_MENU_SLOT_LEVEL,    "menu.slot_level",          "d") \
    X(TXT_MENU_SAVE_HINT,     "menu.save_hint",           "")  \
    X(TXT_MENU_SAVE_HINT_PAD,   "menu.save_hint_pad", "") \
    X(TXT_MENU_TYPE_PAD,        "menu.type_pad",            "")  \
    X(TXT_MENU_OSK_HINT,        "menu.osk_hint",            "")  \
    X(TXT_MENU_CONFIRM_NEW,   "menu.confirm_new",         "")  \
    X(TXT_MENU_CONFIRM_QUIT,  "menu.confirm_quit",        "")  \
    X(TXT_MENU_CONFIRM_QSAVE, "menu.confirm_qsave",       "")  \
    X(TXT_MENU_CONFIRM_QLOAD, "menu.confirm_qload",       "")  \
    X(TXT_QUICK_NO_SAVE,      "game.quick_no_save",       "")  \
    X(TXT_SHOT_SAVED,         "game.shot_saved",          "")  \
    X(TXT_SHOT_FAILED,        "game.shot_failed",         "")  \
    X(TXT_QUICK_NO_SLOT,      "game.quick_no_slot",       "")  \
    X(TXT_MENU_YES_NO,        "menu.yes_no",              "")  \
    X(TXT_MENU_TEXT_HINT,     "menu.text_hint",           "")  \
    X(TXT_OPT_DETAIL,         "options.detail",         "")  \
    X(TXT_OPT_DETAIL_HIGH,    "options.detail.high",    "")  \
    X(TXT_OPT_DETAIL_LOW,     "options.detail.low",     "")  \
    X(TXT_OPT_DETAIL_POTATO,  "options.detail.potato",  "")  \
    X(TXT_OPT_MARKS,          "options.marks",          "")  \
    X(TXT_OPT_MARKS_LOW,      "options.marks.low",      "")  \
    X(TXT_OPT_MARKS_NORMAL,   "options.marks.normal",   "")  \
    X(TXT_OPT_MARKS_HIGH,     "options.marks.high",     "")  \
    X(TXT_OPT_RUN,            "options.always_run",     "")  \
    X(TXT_OPT_FPS,            "options.show_fps",       "")  \
    X(TXT_OPT_MAP_HINTS,      "options.map_hints",      "")  \
    X(TXT_OPT_FULLSCREEN,     "options.fullscreen",     "")  \
    X(TXT_OPT_ON,             "options.on",             "")  \
    X(TXT_OPT_OFF,            "options.off",            "")  \
    X(TXT_GAME_SAVED,         "game.saved",               "")  \
    X(TXT_GAME_SAVE_FAILED,   "game.save_failed",         "")  \
    X(TXT_GAME_LOADED,        "game.loaded",              "")  \
    X(TXT_GAME_LOAD_FAILED,   "game.load_failed",         "") \
    X(TXT_MOD_NOT_USED,       "game.mod_not_used",        "") \
    X(TXT_OPT_MODS,           "options.mods",             "") \
    X(TXT_MODS_HINT,          "mods.hint",                "") \
    X(TXT_MODS_RESTART,       "mods.restart",             "") \
    X(TXT_MODS_MEMORY,        "mods.memory",              "") \
    X(TXT_OPT_MUSIC,          "options.music",            "") \
    X(TXT_OPT_MUSIC_VOLUME,   "options.music_volume",     "") \
    X(TXT_OPT_MUSIC_AUTO,     "options.music.auto",       "") \
    X(TXT_OPT_MUSIC_MIDI,     "options.music.midi",       "") \
    X(TXT_OPT_SOUND_SETUP,    "options.sound_setup",      "") \
    X(TXT_MENU_SOUND,         "menu.sound",               "") \
    X(TXT_OPT_SOUND,          "options.sound",            "") \
    X(TXT_OPT_SOUND_NONE,     "options.sound.none",       "") \
    X(TXT_OPT_SOUND_VOLUME,   "options.sound_volume",     "") \
    X(TXT_OPT_SOUND_CHANNELS, "options.sound_channels",   "") \
    X(TXT_OPT_SOUND_RATE,     "options.sound_rate",       "") \
    X(TXT_OPT_SOUND_STEREO,   "options.sound_stereo",     "") \
    X(TXT_OPT_FRANKIE,        "options.frankie",          "") \
    X(TXT_OPT_VIDEO_SETUP,    "options.video_setup",      "") \
    X(TXT_MENU_VIDEO,         "menu.video",               "") \
    X(TXT_OPT_RESOLUTION,     "options.resolution",       "") \
    X(TXT_OPT_RES_ADAPTIVE,   "options.resolution.adaptive", "") \
    X(TXT_OPT_HUD_SCALE,      "options.hud_scale",        "") \
    X(TXT_OPT_SCALE_NONE,     "options.hud_scale.none",   "") \
    X(TXT_OPT_SCALE_INTEGER,  "options.hud_scale.integer", "") \
    X(TXT_OPT_SCALE_EXACT,    "options.hud_scale.exact",  "") \
    X(TXT_MENU_CONFIRM_RES,   "menu.confirm_res",         "")  \
    X(TXT_MENU_CONFIRM_RES_KEYS, "menu.confirm_res_keys", "d") \
    X(TXT_MENU_RES_MEMORY,    "menu.res_memory",          "")  \
    X(TXT_MAP_KILLS,            "map.kills", "dd") \
    X(TXT_MAP_ITEMS,            "map.items", "dd") \
    X(TXT_SECRET_FOUND,         "message.secret", "") \
    X(TXT_INTER_SECRETS,        "intermission.secrets", "d") \
    X(TXT_MAP_TIME,             "map.time", "dd") \
    X(TXT_MAP_SCORE,            "map.score", "ld") \
    X(TXT_MAP_KEYS,             "map.keys", "") \
    X(TXT_MAP_KEYS_PAD,         "map.keys_pad", "") \
    X(TXT_TITLE_VERSION,        "title.version", "s") \
    X(TXT_TITLE_386,            "title.386", "") \
    X(TXT_BYE_THANKS,           "bye.thanks", "") \
    X(TXT_ERR_MEMORY,           "error.memory", "uu") \
    X(TXT_BOOT_DETECT, "boot.detect", "") \
    X(TXT_BOOT_CPU, "boot.cpu", "") \
    X(TXT_BOOT_FPU, "boot.fpu", "") \
    X(TXT_BOOT_MEMORY, "boot.memory", "") \
    X(TXT_BOOT_MEMORY_FMT, "boot.memory_fmt", "uu") \
    X(TXT_BOOT_MOUSE, "boot.mouse", "") \
    X(TXT_BOOT_VIDEO, "boot.video", "") \
    X(TXT_BOOT_3D, "boot.3d", "") \
    X(TXT_BOOT_SOUND, "boot.sound", "") \
    X(TXT_BOOT_MUSIC, "boot.music", "") \
    X(TXT_BOOT_NETWORK, "boot.network", "") \
    X(TXT_BOOT_SERIAL, "boot.serial", "") \
    X(TXT_BOOT_NET_MEMORY, "boot.net_memory", "") \
    X(TXT_BOOT_SKIPPED, "boot.skipped", "") \
    X(TXT_BOOT_SAFE, "boot.safe", "") \
    X(TXT_BOOT_NO_IRQ, "boot.no_irq", "") \
    X(TXT_BOOT_FOUND, "boot.found", "") \
    X(TXT_BOOT_NONE, "boot.none", "") \
    X(TXT_BOOT_LOADING, "boot.loading", "") \
    X(TXT_BOOT_FONTS, "boot.fonts", "") \
    X(TXT_BOOT_GRAPHICS, "boot.graphics", "") \
    X(TXT_BOOT_WEAPONS, "boot.weapons", "") \
    X(TXT_BOOT_MONSTERS, "boot.monsters", "") \
    X(TXT_BOOT_MENUS, "boot.menus", "") \
    X(TXT_BOOT_LEVELS, "boot.levels", "") \
    X(TXT_MENU_CONTROLS,        "menu.controls", "") \
    X(TXT_OPT_CONTROLS_SETUP,   "options.controls", "") \
    X(TXT_OPT_MOUSE,            "options.mouse", "") \
    X(TXT_OPT_MOUSE_LOOK,       "options.mouse_look", "") \
    X(TXT_OPT_SENSITIVITY,      "options.mouse_sensitivity", "") \
    X(TXT_OPT_MOUSE_INVERT,     "options.mouse_invert", "") \
    X(TXT_OPT_CROSSHAIR,        "options.crosshair", "") \
    X(TXT_OPT_LANGUAGE,         "options.language", "") \
    X(TXT_LANGUAGE_NAME,        "language.name", "")

typedef enum {
    TXT_NONE = -1,
#define TEXT_ENUM(id, key, args) id,
    TEXT_LIST(TEXT_ENUM)
#undef TEXT_ENUM
    NUM_TEXTS
} text_id;

/* Picks the language: `requested` (e.g. from -lang; "es", "es_ES" and
   "es-ES" all work) if given, else the system's, else English. A language
   without a file falls back to English. Loads its texts and points
   resource lookups at its folder. Returns NULL or an error message.
   Called again, it switches language: texts already handed out (a message
   on screen) stay valid, as every language loaded is kept until
   lang_shutdown. */
const char *lang_init(const char *requested);
/* The languages in DATA.PAK (lang/<code>.ini), English first. */
int lang_count(void);
const char *lang_code_at(int index);
void lang_shutdown(void);

/* Which text a pointer given by T() is (TXT_NONE: it is not one). */
text_id lang_find_text(const char *s);

/* The active language's code, e.g. "en". */
const char *lang_code(void);

/* The text for an id (never NULL). */
const char *T(text_id id);
/* The text for any key (e.g. "level.01.name"), or NULL if no language
   has it. */
const char *lang_get(const char *key);

#endif
