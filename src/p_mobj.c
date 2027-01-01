/* Things ("map objects"): spawning, sector links and level setup. */

#include "bots.h"
#include "frankie.h"
#include "fx.h"
#include "marks.h"
#include "play.h"
#include "zone.h"
#include "sound.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "render.h"
#include "net_events.h"

#define VIEWHEIGHT (41 * FRACUNIT)

static const char *const puff_anim[] = { "puff1", "puff2", "puff3", "puff4" };
static const char *const spark_anim[] = { "spark1", "spark2", "spark3", "spark4" };
static const char *const blood_anim[] = { "blood1", "blood2", "blood3", "blood4" };
static const char *const boom_anim[] = { "boom1", "boom2", "boom3", "boom4", "boom5" };
static const char *const ball_anim[] = { "ball1", "ball2", "ball3" };
static const char *const zap_anim[] = { "zap1", "zap2", "zap3", "zap4" };
static const char *const acid_anim[] = { "acid1", "acid2", "acid3", "acid4" };
static const char *const asplash_anim[] = { "asplash1", "asplash2", "asplash3", "asplash4" };
static const char *const plasma_anim[] = { "plas1", "plas2" };
static const char *const dball_anim[] = { "dball1", "dball2", "dball3", "dball4" };
static const char *const pboom_anim[] = { "pboom1", "pboom2", "pboom3", "pboom4" };
static const char *const gren_anim[] = { "gren1", "gren2", "gren3", "gren4" };
static const char *const orb_anim[] = { "tporb1", "tporb2", "tporb3", "tporb4" };

static mobjinfo_t mobjinfo[] = {
    /* name      sprite      r   h   flags                    pickup          amount score message   anim */
    { "player",  NULL,       16, 56, MF_SOLID | MF_NODRAW | MF_SHOOTABLE, PICKUP_NONE,    0,  0,   TXT_NONE, NULL, 0, 0, 0, NULL, 0, 0, NULL, 0, 0, 0, 0 , false, false, 0, 0 },
    /* Starting places for a network game: not spawned (see p_setup_level). */
    { .name = "player2", .flags = MF_NODRAW, .message = TXT_NONE },
    { .name = "player3", .flags = MF_NODRAW, .message = TXT_NONE },
    { .name = "player4", .flags = MF_NODRAW, .message = TXT_NONE },
    { .name = "dmstart", .flags = MF_NODRAW, .message = TXT_NONE },
    { "lamp",    "lamp",     12, 56, MF_SOLID | MF_FULLBRIGHT, PICKUP_NONE,    0,  0,   TXT_NONE, NULL, 0, 0, 0, NULL, 0, 0, NULL, 0, 0, 4, 0 , false, false, 0, 0 },
    { "column",  "column",   12, 64, MF_SOLID,                 PICKUP_NONE,    0,  0,   TXT_NONE, NULL, 0, 0, 0, NULL, 0, 0, NULL, 0, 0, 0, 0 , false, false, 0, 0 },
    { "barrel",  "barrel",   10, 32, MF_SOLID | MF_SHOOTABLE | MF_EXPLODES, PICKUP_NONE, 0, 0, TXT_NONE, NULL, 0, 0, 0, NULL, 20, 0, NULL, 0, 0, 0, 0 , false, false, 0, 0 },
    { "exit",    "exit",     16, 48, MF_SOLID | MF_EXIT,       PICKUP_NONE,    0,  0,   TXT_NONE, NULL, 0, 0, 0, NULL, 0, 0, NULL, 0, 0, 0, 0 , false, false, 0, 0 },
    { "turkey",  "turkey",   16, 16, MF_SPECIAL,               PICKUP_HEALTH,  25, 10,  TXT_PICKUP_TURKEY, NULL, 0, 0, 0, NULL, 0, 0, NULL, 0, 0, 0, 0 , false, false, 0, 0 },
    { "beer",    "beer",     8,  12, MF_SPECIAL,               PICKUP_HEALTH,  1,  1,   TXT_PICKUP_BEER, NULL, 0, 0, 0, NULL, 0, 0, NULL, 0, 0, 0, 0 , false, false, 0, 0 },
    { "clip",    "pclip",   12, 12, MF_SPECIAL,               PICKUP_BULLETS, 10, 10,  TXT_PICKUP_CLIP, NULL, 0, 0, 0, NULL, 0, 0, NULL, 0, 0, 0, 0 , false, false, 0, 0 },
    { "shells",  "pshells", 12, 12, MF_SPECIAL,               PICKUP_SHELLS,  4,  20,  TXT_PICKUP_SHELLS, NULL, 0, 0, 0, NULL, 0, 0, NULL, 0, 0, 0, 0 , false, false, 0, 0 },
    { "shotgun", "psgun",   16, 12, MF_SPECIAL,               PICKUP_SHOTGUN, 8,  100, TXT_PICKUP_SHOTGUN, NULL, 0, 0, 0, NULL, 0, 0, NULL, 0, 0, 0, 0 , false, false, 0, 0 },
    { "redcard", "predcard", 12, 12, MF_SPECIAL,              PICKUP_REDCARD, 0,  50,  TXT_PICKUP_REDCARD, NULL, 0, 0, 0, NULL, 0, 0, NULL, 0, 0, 0, 0 , false, false, 0, 0 },
    { "yellowcard", "pyelcard", 12, 12, MF_SPECIAL,           PICKUP_YELLOWCARD, 0, 50, TXT_PICKUP_YELLOWCARD, NULL, 0, 0, 0, NULL, 0, 0, NULL, 0, 0, 0, 0 , false, false, 0, 0 },
    { "bluecard", "pblucard", 12, 12, MF_SPECIAL,           PICKUP_BLUECARD, 0, 50, TXT_PICKUP_BLUECARD, NULL, 0, 0, 0, NULL, 0, 0, NULL, 0, 0, 0, 0 , false, false, 0, 0 },
    { .name = "grenades", .sprite = "pgrenads", .radius = 12, .height = 16, .flags = MF_SPECIAL,
      .pickup = PICKUP_GRENADES, .amount = 5, .score = 20, .message = TXT_PICKUP_GRENADES },
    { .name = "smg", .sprite = "psmg", .radius = 16, .height = 12, .flags = MF_SPECIAL,
      .pickup = PICKUP_SMG, .amount = 20, .score = 100, .message = TXT_PICKUP_SMG },
    { .name = "plasmagun", .sprite = "pplasgun", .radius = 16, .height = 12, .flags = MF_SPECIAL,
      .pickup = PICKUP_PLASMAGUN, .amount = 40, .score = 100, .message = TXT_PICKUP_PLASMAGUN },
    { .name = "plasmapack", .sprite = "pplasma", .radius = 10, .height = 12, .flags = MF_SPECIAL,
      .pickup = PICKUP_PLASMA, .amount = 20, .score = 20, .message = TXT_PICKUP_PLASMA },
    { .name = "glauncher", .sprite = "pglaunch", .radius = 16, .height = 12, .flags = MF_SPECIAL,
      .pickup = PICKUP_LAUNCHER, .amount = 5, .score = 100, .message = TXT_PICKUP_LAUNCHER },
    { .name = "berserker", .sprite = "pberserk", .radius = 12, .height = 24,
      .flags = MF_SPECIAL | MF_FULLBRIGHT, .pickup = PICKUP_BERSERK, .score = 50, .glow = 3, .pulse = true,
      .message = TXT_PICKUP_BERSERK },
    /* The same lights, with a throbbing glow. */
    { "lamppulse", "lamp", 12, 56, MF_SOLID | MF_FULLBRIGHT, PICKUP_NONE, 0, 0, TXT_NONE, NULL, 0, 0, 0, NULL, 0, 0, NULL, 0, 0, 4, 0, true, false, 0, 0 },
    { .name = "firebarrelpulse", .sprite = "firebarl", .radius = 9, .height = 44, .flags = MF_SOLID | MF_FULLBRIGHT, .message = TXT_NONE, .glow = 4, .pulse = true },
    { .name = "candlespulse", .sprite = "candles", .radius = 11, .height = 52, .flags = MF_SOLID | MF_FULLBRIGHT, .message = TXT_NONE, .glow = 3, .pulse = true },
    { .name = "armor", .sprite = "parmor", .radius = 14, .height = 20, .flags = MF_SPECIAL,
      .pickup = PICKUP_ARMOR, .amount = ARMOR_LIGHT, .score = 50, .message = TXT_PICKUP_ARMOR },
    { .name = "megaarmor", .sprite = "pmegaarm", .radius = 14, .height = 24, .flags = MF_SPECIAL,
      .pickup = PICKUP_ARMOR, .amount = ARMOR_HEAVY, .score = 100, .message = TXT_PICKUP_MEGAARMOR },
    { .name = "boots", .sprite = "pboots", .radius = 12, .height = 16, .flags = MF_SPECIAL,
      .pickup = PICKUP_BOOTS, .score = 50, .message = TXT_PICKUP_BOOTS },
    { .name = "lifeforce", .sprite = "plifefrc", .radius = 12, .height = 24,
      .flags = MF_SPECIAL | MF_FULLBRIGHT, .pickup = PICKUP_LIFEFORCE, .score = 250, .glow = 3, .pulse = true,
      .message = TXT_PICKUP_LIFEFORCE },
    /* Treasure: only score. */
    { .name = "bills", .sprite = "bills", .radius = 10, .height = 8, .flags = MF_SPECIAL,
      .pickup = PICKUP_TREASURE, .score = 50, .message = TXT_PICKUP_BILLS },
    { .name = "coins", .sprite = "coins", .radius = 10, .height = 10, .flags = MF_SPECIAL,
      .pickup = PICKUP_TREASURE, .score = 100, .message = TXT_PICKUP_COINS },
    { .name = "moneybag", .sprite = "moneybag", .radius = 12, .height = 20, .flags = MF_SPECIAL,
      .pickup = PICKUP_TREASURE, .score = 250, .message = TXT_PICKUP_MONEYBAG },
    { .name = "goldbar", .sprite = "goldbar", .radius = 10, .height = 8, .flags = MF_SPECIAL,
      .pickup = PICKUP_TREASURE, .score = 500, .message = TXT_PICKUP_GOLDBAR },
    /* Decorations */
    { .name = "skeleton", .sprite = "skeleton", .radius = 12, .height = 30, .flags = MF_SOLID, .message = TXT_NONE },
    { .name = "bones", .sprite = "bones", .radius = 10, .height = 16, .flags = 0, .message = TXT_NONE },
    { .name = "skullpole", .sprite = "skulpole", .radius = 7, .height = 56, .flags = MF_SOLID, .message = TXT_NONE },
    { .name = "tombstone", .sprite = "tombston", .radius = 12, .height = 36, .flags = MF_SOLID | MF_SHOOTABLE | MF_BREAKABLE, .message = TXT_NONE,
      .health = 50, .breaks = SFX_BREAK_WOOD },
    { .name = "gravecross", .sprite = "gravecrs", .radius = 12, .height = 44, .flags = MF_SOLID, .message = TXT_NONE },
    { .name = "trashcan", .sprite = "trashcan", .radius = 9, .height = 34, .flags = MF_SOLID | MF_SHOOTABLE | MF_BREAKABLE, .message = TXT_NONE,
      .health = 20, .breaks = SFX_BREAK_METAL },
    { .name = "garbage", .sprite = "garbage", .radius = 14, .height = 36, .flags = MF_SOLID, .message = TXT_NONE },
    { .name = "firebarrel", .sprite = "firebarl", .radius = 9, .height = 44, .flags = MF_SOLID | MF_FULLBRIGHT, .message = TXT_NONE, .glow = 4 },
    { .name = "candles", .sprite = "candles", .radius = 11, .height = 52, .flags = MF_SOLID | MF_FULLBRIGHT, .message = TXT_NONE, .glow = 3 },
    { .name = "cage", .sprite = "cage", .radius = 16, .height = 44, .flags = MF_SOLID, .message = TXT_NONE },
    { .name = "coffin", .sprite = "coffin", .radius = 14, .height = 60, .flags = MF_SOLID, .message = TXT_NONE },
    { .name = "micstand", .sprite = "micstand", .radius = 8, .height = 56, .flags = MF_SOLID, .message = TXT_NONE },
    { .name = "tv", .sprite = "tv", .radius = 10, .height = 30, .flags = MF_SOLID | MF_SHOOTABLE | MF_BREAKABLE, .message = TXT_NONE,
      .health = 10, .breaks = SFX_BREAK_GLASS },
    { .name = "cone", .sprite = "cone", .radius = 6, .height = 24, .flags = MF_SOLID | MF_SHOOTABLE | MF_BREAKABLE, .message = TXT_NONE,
      .health = 5, .breaks = SFX_BREAK_WOOD },
    { .name = "hydrant", .sprite = "hydrant", .radius = 7, .height = 30, .flags = MF_SOLID | MF_SHOOTABLE | MF_BREAKABLE, .message = TXT_NONE,
      .health = 40, .breaks = SFX_BREAK_METAL },
    { .name = "plant", .sprite = "plant", .radius = 13, .height = 44, .flags = MF_SOLID | MF_SHOOTABLE | MF_BREAKABLE, .message = TXT_NONE,
      .health = 10, .breaks = SFX_BREAK_WOOD },
    { .name = "crate", .sprite = "crate", .radius = 15, .height = 40, .flags = MF_SOLID | MF_SHOOTABLE | MF_BREAKABLE, .message = TXT_NONE,
      .health = 30, .breaks = SFX_BREAK_WOOD },
    { .name = "tires", .sprite = "tires", .radius = 9, .height = 36, .flags = MF_SOLID, .message = TXT_NONE },
    { .name = "guitar", .sprite = "guitar", .radius = 7, .height = 44, .flags = MF_SOLID | MF_SHOOTABLE | MF_BREAKABLE, .message = TXT_NONE,
      .health = 10, .breaks = SFX_BREAK_WOOD },
    { .name = "newsbox", .sprite = "newsbox", .radius = 9, .height = 46, .flags = MF_SOLID | MF_SHOOTABLE | MF_BREAKABLE, .message = TXT_NONE,
      .health = 25, .breaks = SFX_BREAK_METAL },
    { .name = "flamingo", .sprite = "flamingo", .radius = 10, .height = 48, .flags = MF_SOLID | MF_SHOOTABLE | MF_BREAKABLE | MF_FULLBRIGHT, .message = TXT_NONE,
      .health = 5, .breaks = SFX_BREAK_GLASS },
    { .name = "drums", .sprite = "drums", .radius = 18, .height = 40, .flags = MF_SOLID | MF_SHOOTABLE | MF_BREAKABLE, .message = TXT_NONE,
      .health = 25, .breaks = SFX_BREAK_WOOD },
    { .name = "cooler", .sprite = "cooler", .radius = 11, .height = 52, .flags = MF_SOLID | MF_SHOOTABLE | MF_BREAKABLE, .message = TXT_NONE,
      .health = 15, .breaks = SFX_BREAK_GLASS },
    { .name = "deadtree", .sprite = "deadtree", .radius = 16, .height = 108, .flags = MF_SOLID, .message = TXT_NONE },
    { .name = "deadtree2", .sprite = "dedtree2", .radius = 16, .height = 111, .flags = MF_SOLID, .message = TXT_NONE },
    { .name = "oak", .sprite = "oak", .radius = 16, .height = 121, .flags = MF_SOLID, .message = TXT_NONE },
    { .name = "palm", .sprite = "palm", .radius = 16, .height = 121, .flags = MF_SOLID, .message = TXT_NONE },
    /* What is left of the scenery that has been smashed: walked over, not
       placed in maps. */
    { .name = "w_tombstone", .sprite = "wtombstn", .radius = 12, .height = 13, .message = TXT_NONE },
    { .name = "w_trashcan", .sprite = "wtrashcn", .radius = 9, .height = 22, .message = TXT_NONE },
    { .name = "w_tv", .sprite = "wtv", .radius = 10, .height = 8, .message = TXT_NONE },
    { .name = "w_cone", .sprite = "wcone", .radius = 6, .height = 10, .message = TXT_NONE },
    { .name = "w_hydrant", .sprite = "whydrant", .radius = 7, .height = 24, .message = TXT_NONE },
    { .name = "w_plant", .sprite = "wplant", .radius = 13, .height = 15, .message = TXT_NONE },
    { .name = "w_crate", .sprite = "wcrate", .radius = 15, .height = 9, .message = TXT_NONE },
    { .name = "w_guitar", .sprite = "wguitar", .radius = 7, .height = 11, .message = TXT_NONE },
    { .name = "w_newsbox", .sprite = "wnewsbox", .radius = 9, .height = 13, .message = TXT_NONE },
    { .name = "w_flamingo", .sprite = "wflaming", .radius = 10, .height = 16, .message = TXT_NONE },
    { .name = "w_drums", .sprite = "wdrums", .radius = 18, .height = 18, .message = TXT_NONE },
    { .name = "w_cooler", .sprite = "wcooler", .radius = 11, .height = 29, .message = TXT_NONE },
    /* Monsters */
    { .name = "zombie", .sprite = "zomi10", .radius = 20, .height = 56,
      .flags = MF_SOLID | MF_SHOOTABLE, .score = 100, .message = TXT_NONE,
      .monster = &zombie_info },
    { .name = "cop", .sprite = "copi10", .radius = 20, .height = 56,
      .flags = MF_SOLID | MF_SHOOTABLE, .score = 150, .message = TXT_NONE,
      .monster = &cop_info },
    { .name = "dog", .sprite = "dogi10", .radius = 20, .height = 40,
      .flags = MF_SOLID | MF_SHOOTABLE, .score = 100, .message = TXT_NONE,
      .monster = &dog_info },
    /* The cyborg, and the same one drawn red (its blue swapped: no sprites
       of its own) with a shotgun. */
    { .name = "cyborg", .sprite = "cybi10", .radius = 20, .height = 56,
      .flags = MF_SOLID | MF_SHOOTABLE, .score = 200, .message = TXT_NONE,
      .monster = &cyborg_info },
    { .name = "cyborgred", .sprite = "cybi10", .radius = 20, .height = 56,
      .flags = MF_SOLID | MF_SHOOTABLE, .score = 250, .message = TXT_NONE,
      .monster = &cyborgred_info, .translation = TR_RED },
    { .name = "gazer", .sprite = "gazi10", .radius = 20, .height = 56,
      .flags = MF_SOLID | MF_SHOOTABLE, .score = 150, .message = TXT_NONE,
      .monster = &gazer_info },
    /* The beast: a bear on two legs, big and hard to kill. */
    { .name = "beast", .sprite = "bsti10", .radius = 24, .height = 64,
      .flags = MF_SOLID | MF_SHOOTABLE, .score = 400, .message = TXT_NONE,
      .monster = &beast_info },
    /* The same beast drawn grey (no sprites of its own): faster, no acid. */
    { .name = "beastgrey", .sprite = "bsti10", .radius = 24, .height = 64,
      .flags = MF_SOLID | MF_SHOOTABLE, .score = 400, .message = TXT_NONE,
      .monster = &beastgrey_info, .translation = TR_GREY },
    /* The goblin: a grenade-throwing rocker, green, or red (a colour swap,
       no sprites of its own, a worse shot). */
    { .name = "goblin", .sprite = "gobi10", .radius = 16, .height = 48,
      .flags = MF_SOLID | MF_SHOOTABLE, .score = 150, .message = TXT_NONE,
      .monster = &goblin_info },
    { .name = "goblinred", .sprite = "gobi10", .radius = 16, .height = 48,
      .flags = MF_SOLID | MF_SHOOTABLE, .score = 150, .message = TXT_NONE,
      .monster = &goblinred_info, .translation = TR_GOBRED },
    /* The charger: a long-limbed crawling zombie that runs at you in a straight line. */
    { .name = "charger", .sprite = "chgi10", .radius = 18, .height = 36,
      .flags = MF_SOLID | MF_SHOOTABLE, .score = 250, .message = TXT_NONE,
      .monster = &charger_info },
    /* The turrets: one gun on a tripod that turns to follow you. The base one
       (orange) fires pistol rounds, the red one bursts like a submachine
       gun, the green one lobs grenades. */
    { .name = "turret", .sprite = "turi10", .radius = 16, .height = 40,
      .flags = MF_SOLID | MF_SHOOTABLE, .score = 150, .message = TXT_NONE,
      .monster = &turret_info },
    { .name = "turretsmg", .sprite = "turi10", .radius = 16, .height = 40,
      .flags = MF_SOLID | MF_SHOOTABLE, .score = 200, .message = TXT_NONE,
      .monster = &turretsmg_info, .translation = TR_TURRETRED },
    { .name = "turretgren", .sprite = "turi10", .radius = 16, .height = 40,
      .flags = MF_SOLID | MF_SHOOTABLE, .score = 250, .message = TXT_NONE,
      .monster = &turretgren_info, .translation = TR_TURRETGREEN },
    /* The demon, the final boss: a red giant with wings and horns. */
    { .name = "demon", .sprite = "dmni10", .radius = 40, .height = 120,
      .flags = MF_SOLID | MF_SHOOTABLE, .score = 5000, .message = TXT_NONE,
      .monster = &demon_info },
    /* Missiles: not placed in maps, fired by monsters. */
    { .name = "grenade", .sprite = "gren1", .radius = 4, .height = 8,
      .flags = MF_GRENADE | MF_FULLBRIGHT, .message = TXT_NONE,
      .anim = gren_anim, .numanim = 4, .anim_tics = 2, .glow = 2, .splash = 128 },
    { .name = "energyball", .sprite = "ball1", .radius = 6, .height = 12,
      .flags = MF_MISSILE | MF_FULLBRIGHT, .message = TXT_NONE,
      .anim = ball_anim, .numanim = 3, .anim_tics = 3,
      .speed = 10, .burst = "zap", .burst_sound = SFX_BALL_HIT, .glow = 2, .alpha = 190 },
    { .name = "plasmabolt", .sprite = "plas1", .radius = 6, .height = 8,
      .flags = MF_MISSILE | MF_FULLBRIGHT, .message = TXT_NONE,
      .anim = plasma_anim, .numanim = 2, .anim_tics = 2,
      .speed = 32, .burst = "plasmaboom", .burst_sound = SFX_PLASMA_HIT, .splash = 32, .glow = 2, .alpha = 200 },
    /* The demon's plasma: big, red and slow enough to dodge; it bursts in
       the plasma blaster's blast, drawn red. */
    { .name = "demonball", .sprite = "dball1", .radius = 10, .height = 16,
      .flags = MF_MISSILE | MF_FULLBRIGHT, .message = TXT_NONE,
      .anim = dball_anim, .numanim = 4, .anim_tics = 2,
      .speed = 13, .burst = "demonboom", .burst_sound = SFX_PLASMA_HIT, .glow = 3, .alpha = 190 },
    /* The beast's acid: lobbed like a grenade, but slower, and
       it bursts on whatever it touches, wall and floor included. */
    { .name = "acid", .sprite = "acid1", .radius = 6, .height = 10,
      .flags = MF_MISSILE | MF_LOBBED | MF_FULLBRIGHT, .message = TXT_NONE,
      .anim = acid_anim, .numanim = 4, .anim_tics = 3,
      .speed = 11, .burst = "acidsplash", .burst_sound = SFX_ACID_HIT, .splash = 24, .alpha = 200 },
    /* Effects: not placed in maps, spawned by shots. */
    { .name = "puff", .sprite = "puff1", .message = TXT_NONE,
      .anim = puff_anim, .numanim = 4, .anim_tics = 4, .rise = FRACUNIT / 2, .alpha = 150 },
    /* The light floating over a teleporter: not placed in maps. */
    { .name = "teleorb", .sprite = "tporb1", .flags = MF_FULLBRIGHT, .message = TXT_NONE,
      .anim = orb_anim, .numanim = 4, .anim_tics = 5, .glow = 3, .pulse = true, .hover = true, .alpha = 150 },
    /* Where a teleporter sends you: not drawn. */
    { .name = "teleportdest", .sprite = "pclip", .flags = MF_NODRAW, .message = TXT_NONE },
    /* Unseen points that push or pull what is near (their tag: how hard). */
    { .name = "pusher", .sprite = "pclip", .flags = MF_NODRAW, .message = TXT_NONE },
    { .name = "puller", .sprite = "pclip", .flags = MF_NODRAW, .message = TXT_NONE },
    { .name = "spark", .sprite = "spark1", .flags = MF_FULLBRIGHT, .message = TXT_NONE,
      .anim = spark_anim, .numanim = 4, .anim_tics = 3, .alpha = 220 },
    { .name = "blood", .sprite = "blood1", .message = TXT_NONE,
      .anim = blood_anim, .numanim = 4, .anim_tics = 4, .rise = -FRACUNIT / 2 },
    { .name = "explosion", .sprite = "boom1", .flags = MF_FULLBRIGHT, .message = TXT_NONE,
      .anim = boom_anim, .numanim = 5, .anim_tics = 5, .glow = 5, .alpha = 210 },
    { .name = "plasmaboom", .sprite = "pboom1", .flags = MF_FULLBRIGHT, .message = TXT_NONE,
      .anim = pboom_anim, .numanim = 4, .anim_tics = 3, .glow = 3, .alpha = 200 },
    { .name = "demonboom", .sprite = "pboom1", .flags = MF_FULLBRIGHT, .message = TXT_NONE,
      .anim = pboom_anim, .numanim = 4, .anim_tics = 3, .glow = 3, .translation = TR_RED, .alpha = 200 },
    { .name = "zap", .sprite = "zap1", .flags = MF_FULLBRIGHT, .message = TXT_NONE,
      .anim = zap_anim, .numanim = 4, .anim_tics = 3, .glow = 2, .alpha = 200 },
    { .name = "acidsplash", .sprite = "asplash1", .flags = MF_FULLBRIGHT, .message = TXT_NONE,
      .anim = asplash_anim, .numanim = 4, .anim_tics = 4, .rise = -FRACUNIT / 4, .alpha = 190 },
    /* What a dead player leaves in a network game (the sprite is a stand-in, see tools/gen_player_art.py). */
    { .name = "backpack", .sprite = "pbackpak", .radius = 14, .height = 14, .flags = MF_SPECIAL,
      .pickup = PICKUP_BACKPACK, .message = TXT_NONE },
};

#define NUMINFO (int)(sizeof mobjinfo / sizeof mobjinfo[0])

mobj_t *mobjs;
player_t players[MAXPLAYERS];
bool playeringame[MAXPLAYERS];
int consoleplayer, displayplayer;
#if FJ_SPLITSCREEN
int p_locals = 1;
#endif
unsigned leveltime;
bool level_exited;

int p_mobjinfo_index(const mobjinfo_t *info)
{
    return info >= mobjinfo && info < mobjinfo + NUMINFO ? (int)(info - mobjinfo) : -1;
}

const mobjinfo_t *p_mobjinfo_at(int index)
{
    return index >= 0 && index < NUMINFO ? &mobjinfo[index] : NULL;
}

#define NUM_INFO (sizeof mobjinfo / sizeof mobjinfo[0])
/* (allocated only when there are rules to apply: an 8 MB PC has no room to spare) */
static mobjinfo_t *first_info;
static monsterinfo_t *first_monster; /* one for each entry with a monster, in order */

bool p_rules_save(void)
{
    size_t monsters = 0;
    for (size_t i = 0; i < NUM_INFO; i++)
        monsters += mobjinfo[i].monster != NULL;
    first_info = malloc(sizeof mobjinfo);
    first_monster = malloc(monsters * sizeof *first_monster);
    if (!first_info || !first_monster) {
        free(first_info);
        free(first_monster);
        first_info = NULL;
        first_monster = NULL;
        return false;
    }
    memcpy(first_info, mobjinfo, sizeof mobjinfo);
    for (size_t i = 0, m = 0; i < NUM_INFO; i++)
        if (mobjinfo[i].monster)
            first_monster[m++] = *mobjinfo[i].monster;
    return true;
}

void p_rules_restore(void)
{
    memcpy(mobjinfo, first_info, sizeof mobjinfo);
    for (size_t i = 0, m = 0; i < NUM_INFO; i++)
        if (mobjinfo[i].monster)
            *mobjinfo[i].monster = first_monster[m++];
}

int p_num_mobjinfo(void)
{
    return NUMINFO;
}

int p_num_players(void)
{
    int n = 0;
    for (int i = 0; i < MAXPLAYERS; i++)
        n += playeringame[i];
    return n;
}

bool p_any_player_alive(void)
{
    for (int i = 0; i < MAXPLAYERS; i++)
        if (playeringame[i] && players[i].mo && !players[i].dead && !players[i].bot)
            return true;
    return false;
}

player_t *p_nearest_player(const mobj_t *mo)
{
    player_t *best = NULL;
    fixed_t best_dist = 0;
    for (int i = 0; i < MAXPLAYERS; i++) {
        player_t *pl = &players[i];
        if (!playeringame[i] || !pl->mo || pl->dead)
            continue;
        fixed_t d = approx_distance(pl->mo->x - mo->x, pl->mo->y - mo->y);
        if (!best || d < best_dist) {
            best = pl;
            best_dist = d;
        }
    }
    return best;
}

mobjinfo_t *p_rules_thing(const char *name)
{
    return (mobjinfo_t *)p_find_mobjinfo(name); /* (the table is ours, and not const) */
}

const mobjinfo_t *p_find_mobjinfo(const char *name)
{
    /* The turkey was a medkit: levels and saves made then still say so. */
    if (strcmp(name, "medkit") == 0)
        name = "turkey";
    for (int i = 0; i < NUMINFO; i++)
        if (strcmp(mobjinfo[i].name, name) == 0)
            return &mobjinfo[i];
    return NULL;
}

void p_set_thing_position(mobj_t *mo)
{
    mo->subsector = point_in_subsector(mo->x, mo->y);
    sector_t *sec = mo->subsector->sector;
    mo->sprev = &sec->thinglist;
    mo->snext = sec->thinglist;
    if (sec->thinglist)
        sec->thinglist->sprev = &mo->snext;
    sec->thinglist = mo;
    struct mobj_s **head = &blockthings[block_index(mo->x, mo->y)];
    mo->bprev = head;
    mo->bnext = *head;
    if (*head)
        (*head)->bprev = &mo->bnext;
    *head = mo;
}

void thingiter_box(thingiter_t *it, fixed_t left, fixed_t bottom, fixed_t right, fixed_t top)
{
    int x0, y0, x1, y1;
    block_range(left, bottom, right, top, MAX_RADIUS * FRACUNIT, &x0, &y0, &x1, &y1);
    it->x0 = x0;
    it->x1 = x1;
    it->y1 = y1;
    it->cx = x0;
    it->cy = y0;
    it->t = NULL;
}

mobj_t *thingiter_next(thingiter_t *it)
{
    while (!it->t) {
        if (it->cy > it->y1)
            return NULL;
        it->t = blockthings[it->cy * blockwidth + it->cx];
        if (++it->cx > it->x1) {
            it->cx = it->x0;
            it->cy++;
        }
    }
    mobj_t *t = it->t;
    it->t = t->bnext;
    return t;
}

void p_unset_thing_position(mobj_t *mo)
{
    if (!mo->sprev)
        return;
    *mo->sprev = mo->snext;
    if (mo->snext)
        mo->snext->sprev = mo->sprev;
    mo->sprev = NULL;
    mo->snext = NULL;
    *mo->bprev = mo->bnext;
    if (mo->bnext)
        mo->bnext->bprev = mo->bprev;
    mo->bprev = NULL;
    mo->bnext = NULL;
}

mobj_t *p_spawn_mobj(fixed_t x, fixed_t y, const mobjinfo_t *info)
{
    int sprite = -1;
    if (info->sprite && (sprite = r_sprite_num(info->sprite)) < 0)
        return NULL;
    if (info->breaks) {
        /* Its wreck is read now too, not in the middle of a fight. */
        char name[24];
        snprintf(name, sizeof name, "w_%s", info->name);
        const mobjinfo_t *wreck = p_find_mobjinfo(name);
        if (wreck && r_sprite_num(wreck->sprite) < 0)
            return NULL;
    }
    mobj_t *mo = z_calloc(1, sizeof *mo);
    if (!mo)
        return NULL;
    mo->x = x;
    mo->y = y;
    mo->radius = info->radius * FRACUNIT;
    mo->height = info->height * FRACUNIT;
    mo->info = info;
    mo->flags = info->flags;
    mo->sprite = sprite;
    mo->translation = info->translation;
    p_set_thing_position(mo);
    mo->floorz = mo->subsector->sector->floorheight;
    mo->ceilingz = mo->subsector->sector->ceilingheight;
    mo->z = mo->floorz;

    mo->next = mobjs;
    if (mobjs)
        mobjs->prev = mo;
    mobjs = mo;
    return mo;
}

mobj_t *p_spawn_effect(fixed_t x, fixed_t y, fixed_t z, const mobjinfo_t *info)
{
    mobj_t *mo = p_spawn_mobj(x, y, info);
    if (!mo)
        return NULL;
    /* Sprites hang from their bottom edge: centre it on z, inside the sector. */
    fixed_t h = r_sprite(mo->sprite)->height * FRACUNIT;
    mo->z = z - h / 2;
    if (mo->z + h > mo->ceilingz)
        mo->z = mo->ceilingz - h;
    if (mo->z < mo->floorz)
        mo->z = mo->floorz;
    mo->momz = info->rise;
    net_ev_effect(x, y, z, info);
    mo->tics = info->anim_tics - (p_random() & 1); /* effects of one shot drift apart */
    if (mo->tics < 1)
        mo->tics = 1;
    return mo;
}

#define PAD_SIZE (128 * FRACUNIT) /* teleporter lines this close make one pad */

/* A light floating over each teleporter: in the middle of its pad (its
   lines), or just in front of a teleporter wall. */
static void spawn_teleporter_orbs(void)
{
    const mobjinfo_t *info = p_find_mobjinfo("teleorb");
    uint8_t *done = calloc((size_t)numlines + 1, 1);
    for (int i = 0; done && i < numlines; i++) {
        const line_t *first = &lines[i];
        if (first->special != SPECIAL_TELEPORT || done[i])
            continue;
        fixed_t fx = first->v1->x + first->dx / 2, fy = first->v1->y + first->dy / 2;
        int64_t sx = 0, sy = 0;
        int n = 0;
        for (int j = i; j < numlines; j++) {
            const line_t *ld = &lines[j];
            if (ld->special != SPECIAL_TELEPORT || ld->tag != first->tag || done[j])
                continue;
            fixed_t x = ld->v1->x + ld->dx / 2, y = ld->v1->y + ld->dy / 2;
            if (abs(x - fx) > PAD_SIZE || abs(y - fy) > PAD_SIZE)
                continue;
            done[j] = 1;
            sx += x;
            sy += y;
            n++;
        }
        fixed_t x = (fixed_t)(sx / n), y = (fixed_t)(sy / n);
        if (n == 1 && !first->backsector) {
            /* 24 units out from the wall, on its front side */
            int dx = first->dx >> FRACBITS, dy = first->dy >> FRACBITS;
            int ax = abs(dx), ay = abs(dy);
            int len = ax > ay ? ax + ay * 3 / 8 : ay + ax * 3 / 8;
            if (len) {
                x += dy * 24 / len * FRACUNIT;
                y -= dx * 24 / len * FRACUNIT;
            }
        }
        p_spawn_mobj(x, y, info);
    }
    free(done);
}

void p_run_effects(void)
{
    p_run_fx();
    for (mobj_t *mo = mobjs, *next; mo; mo = next) {
        next = mo->next;
        if (!mo->info->anim || (mo->flags & (MF_MISSILE | MF_GRENADE)))
            continue; /* missiles and grenades animate as they fly */
        if (mo->info->hover) {
            /* 24 units up, rising and sinking 6 */
            angle_t a = (angle_t)leveltime << 26;
            mo->z = mo->floorz + 24 * FRACUNIT + 6 * finesine[a >> ANGLETOFINESHIFT];
            int frame = (int)(leveltime / (unsigned)mo->info->anim_tics) % mo->info->numanim;
            if (frame != mo->frame) {
                mo->frame = frame;
                mo->sprite = r_sprite_num(mo->info->anim[frame]);
            }
            continue;
        }
        mo->z += mo->momz;
        if (mo->z < mo->floorz)
            mo->z = mo->floorz;
        if (--mo->tics > 0)
            continue;
        if (++mo->frame >= mo->info->numanim) {
            p_remove_mobj(mo);
            continue;
        }
        mo->sprite = r_sprite_num(mo->info->anim[mo->frame]);
        mo->tics = mo->info->anim_tics;
    }
}

const char *p_init_effects(void)
{
    static char error[96];
    for (int i = 0; i < NUMINFO; i++)
        for (int f = 0; f < mobjinfo[i].numanim; f++)
            if (r_sprite_num(mobjinfo[i].anim[f]) < 0) {
                snprintf(error, sizeof error, "%s", r_error());
                return error;
            }
    return NULL;
}

static uint32_t rndseed;

uint32_t p_get_random_seed(void)
{
    return rndseed;
}

void p_set_random_seed(uint32_t seed)
{
    rndseed = seed;
}

int p_random(void)
{
    rndseed = rndseed * 1664525u + 1013904223u;
    return (int)(rndseed >> 24);
}

/* A hash of the whole simulation (things, sector heights, the random seed, the player),
   for tests: two runs that did the same things give the same number. */
uint32_t p_state_hash(void)
{
    uint32_t h = 2166136261u;
#define MIX(v) (h = (h ^ (uint32_t)(v)) * 16777619u)
    for (const mobj_t *mo = mobjs; mo; mo = mo->next) {
        MIX(mo->x); MIX(mo->y); MIX(mo->z); MIX(mo->angle);
        MIX(mo->momx); MIX(mo->momy); MIX(mo->momz);
        MIX(mo->health); MIX(mo->mstate); MIX(mo->flags); MIX(mo->tics); MIX(mo->frame);
        for (const char *c = mo->info->name; *c; c++)
            MIX(*c);
    }
    for (int i = 0; i < numsectors; i++) {
        MIX(sectors[i].floorheight);
        MIX(sectors[i].ceilingheight);
        MIX(sectors[i].lightlevel);
    }
    MIX(rndseed);
    MIX(leveltime);
    for (int i = 0; i < MAXPLAYERS; i++) {
        if (!playeringame[i])
            continue;
        MIX(players[i].stats.health);
        MIX(players[i].stats.armor);
        MIX(players[i].stats.score);
        MIX(players[i].dead);
        MIX(players[i].viewz);
    }
#undef MIX
    return h;
}

void p_remove_mobj(mobj_t *mo)
{
    al_forget(mo);
    sound_forget_origin(mo);
    p_unset_thing_position(mo);
    if (mo->prev)
        mo->prev->next = mo->next;
    else
        mobjs = mo->next;
    if (mo->next)
        mo->next->prev = mo->prev;
    z_free(mo);
}

void p_free_level(void)
{
    sound_stop_level();
    p_free_movers();
    al_reset();
    while (mobjs) {
        mobj_t *next = mobjs->next;
        z_free(mobjs);
        mobjs = next;
    }
    for (int i = 0; i < MAXPLAYERS; i++) { /* all but what is the player's own, not the level's */
        player_t keep = players[i];
        memset(&players[i], 0, sizeof players[i]);
        memcpy(players[i].name, keep.name, sizeof keep.name);
        players[i].color = keep.color;
        players[i].bot = keep.bot;
        players[i].frags = keep.frags;
        players[i].deaths = keep.deaths;
        players[i].kills = keep.kills;
    }
    p_forget_marks();
    p_clear_fx(true);
    level_free();
}

int p_skill = SKILL_NORMAL;

static const int speed_percent[NUM_SKILLS] = { 90, 100, 115 };
static const int damage_percent[NUM_SKILLS] = { 60, 100, 135 };

int p_skill_speed(int speed)
{
    return (speed * speed_percent[p_skill] + 50) / 100;
}

int p_skill_damage(int damage)
{
    int d = (damage * damage_percent[p_skill] + 50) / 100;
    return d < 1 && damage > 0 ? 1 : d;
}

/* Health and ammo lying about: what hard leaves some of out. */
static bool consumable(const mobjinfo_t *info)
{
    switch (info->pickup) {
    case PICKUP_HEALTH: case PICKUP_BULLETS: case PICKUP_SHELLS: case PICKUP_GRENADES:
    case PICKUP_PLASMA:
        return true;
    default:
        return false;
    }
}

static int total_kills, total_items, total_treasure, total_secrets;

void p_level_counts(int *kills, int *total_k, int *items, int *total_i)
{
    int dead = 0, left = 0;
    for (const mobj_t *mo = mobjs; mo; mo = mo->next) {
        if (mo->info->monster && mo->mstate == MS_DEAD && !(mo->flags & MF_SUMMONED))
            dead++;
        if (mo->flags & MF_COUNTITEM)
            left++;
    }
    *kills = dead;
    *total_k = total_kills;
    *items = total_items - left < 0 ? 0 : total_items - left;
    *total_i = total_items;
}

void p_treasure_counts(int *found, int *total)
{
    int left = 0;
    for (const mobj_t *mo = mobjs; mo; mo = mo->next)
        if ((mo->flags & MF_COUNTITEM) && mo->info->pickup == PICKUP_TREASURE)
            left++;
    *found = total_treasure - left < 0 ? 0 : total_treasure - left;
    *total = total_treasure;
}

void p_secret_counts(int *found, int *total)
{
    int n = 0;
    for (int i = 0; i < numsectors; i++)
        n += (sectors[i].flags & SF_SECRET) && (sectors[i].flags & SF_FOUND);
    *found = n;
    *total = total_secrets;
}

void p_check_secret(player_t *pl)
{
    if (!pl->mo || !pl->mo->subsector)
        return;
    sector_t *sec = pl->mo->subsector->sector;
    if (!(sec->flags & SF_SECRET) || (sec->flags & SF_FOUND))
        return;
    sec->flags |= SF_FOUND;
    pl->message = T(TXT_SECRET_FOUND);
    pl->message_tics = 3 * 35;
    p_player_sound(pl, SFX_SECRET);
    frankie_player_say(pl, VOICE_SECRET);
}

/* Where players start: the map's "player" (number 1) and "player2".."player4" for co-op,
   and the "dmstart"s of a deathmatch. */
typedef struct {
    fixed_t x, y;
    angle_t angle;
    bool set;
} start_t;
#define MAXDMSTARTS 32
static start_t coop_start[4];
static start_t dm_start[MAXDMSTARTS];
static int num_dm_starts;

/* The colours the players are drawn in (translations, render.h), by their `color`. */


/* Shows every player but the one whose eyes the screen has. */
static void update_nodraw(void)
{
    for (int i = 0; i < MAXPLAYERS; i++) {
        mobj_t *mo = playeringame[i] ? players[i].mo : NULL;
        if (!mo)
            continue;
        if (p_player_looks() && i != displayplayer)
            mo->flags &= ~MF_NODRAW;
        else
            mo->flags |= MF_NODRAW;
    }
}

void p_set_display_player(int n)
{
    if (n >= 0 && n < MAXPLAYERS && playeringame[n])
        displayplayer = n;
    update_nodraw();
}

/* Puts player i's thing in the level at (x, y). */
static mobj_t *spawn_player(int i, fixed_t x, fixed_t y, angle_t angle)
{
    mobj_t *mo = p_spawn_mobj(x, y, p_find_mobjinfo("player"));
    if (!mo)
        return NULL;
    mo->angle = angle;
    mo->player = &players[i];
    players[i].mo = mo;
    if (!players[i].name[0]) { /* a first level for this player: a name and colour to begin with */
        snprintf(players[i].name, sizeof players[i].name, "Player %u", (unsigned char)(i + 1));
        players[i].color = i % NUM_PLAYER_COLORS;
    }
    mo->translation = TR_PLAYER0 + players[i].color % NUM_PLAYER_COLORS;
    return mo;
}

/* A player among the first `count`, other than `mo`, whose box would overlap one centred on (x, y);
   NULL: none. */
static mobj_t *player_at(const mobj_t *mo, fixed_t x, fixed_t y, int count)
{
    for (int k = 0; k < count; k++) {
        mobj_t *other = playeringame[k] ? players[k].mo : NULL;
        if (other && other != mo && abs(other->x - x) < 32 * FRACUNIT && abs(other->y - y) < 32 * FRACUNIT)
            return other;
    }
    return NULL;
}

/* Stands `mo`, which is at `st`, on a free spot close by that `from` can see (NULL: any). */
static bool place_beside(mobj_t *mo, const start_t *st, mobj_t *from)
{
    p_stand(mo);
    bool placed = false;
    /* (no free spot in sight within two steps: a start too tight for them all: they stand on it together and walk
       apart, which p_map.c lets them do) */
    for (int pass = 0; pass < 1 && !placed; pass++)
        for (int ring = 1; ring <= 2 && !placed; ring++)
            for (int k = 0; k < 16 && !placed; k++) {
                angle_t a = (angle_t)k * (ANG45 / 2);
                unsigned fine = a >> ANGLETOFINESHIFT;
                fixed_t x = st->x + fixed_mul(36 * ring * FRACUNIT, finecosine[fine]);
                fixed_t y = st->y + fixed_mul(36 * ring * FRACUNIT, finesine[fine]);
                /* (not p_try_move: nothing is to be picked up or set off yet) */
                /* (players asked after first: p_check_position lets one already overlapped be walked out of,
                   which a spot still half inside them would pass as) */
                if (player_at(mo, x, y, MAXPLAYERS) || !p_check_position(mo, x, y) || tmceilingz - tmfloorz < mo->height ||
                    (pass == 0 && tmfloorz - mo->z > 24 * FRACUNIT))
                    continue;
                p_unset_thing_position(mo);
                mo->x = x;
                mo->y = y;
                p_set_thing_position(mo);
                mo->floorz = tmfloorz;
                mo->ceilingz = tmceilingz;
                mo->z = tmfloorz;
                placed = !from || p_check_sight(from, mo);
                if (!placed) { /* through a wall: back to the start, for the next try */
                    p_unset_thing_position(mo);
                    mo->x = st->x;
                    mo->y = st->y;
                    p_set_thing_position(mo);
                    p_stand(mo);
                }
            }
    return placed;
}

/* Puts a player's thing on a free spot near a start, in sight of the first player if possible. */
static void place_near(mobj_t *mo, const start_t *st)
{
    mobj_t *first = NULL;
    for (int k = 0; k < MAXPLAYERS && !first; k++)
        if (playeringame[k] && players[k].mo && players[k].mo != mo)
            first = players[k].mo;
    place_beside(mo, st, first);
}

p_rules_t p_rules = { .respawn_tics = 5 * 35 };
static int corpses;
bool p_team_cards[NUMCARDS];

bool p_team_has_cards(void)
{
    return p_rules.net && !p_rules.deathmatch;
}
/* The bodies left behind by players who started again, oldest first: no more than MAX_CORPSES lie about (the
   oldest goes when another falls). */
#define MAX_CORPSES (MAXPLAYERS)
static mobj_t *corpse_list[MAX_CORPSES];
static int num_corpse_list;

static void forget_corpse_list(void)
{
    num_corpse_list = 0;
}

static void remove_oldest_corpse(void)
{
    mobj_t *old = corpse_list[0];
    memmove(corpse_list, corpse_list + 1, (size_t)(--num_corpse_list) * sizeof corpse_list[0]);
    for (mobj_t *mo = mobjs; mo; mo = mo->next) /* nothing may be left aiming at it (a missile's owner, a target) */
        if (mo->target == old)
            mo->target = NULL;
    corpses--;
    p_remove_mobj(old);
}
static void clear_pickups(void);
static player_stats_t net_carry[MAXPLAYERS];
static bool net_carry_set[MAXPLAYERS];

bool p_guest_level;

/* Things placed by the map that never change: a network guest has them from its own map. */
static bool map_static(const mobjinfo_t *info)
{
    return !info->monster && !info->anim && !info->breaks &&
           !(info->flags & (MF_SPECIAL | MF_SHOOTABLE | MF_MISSILE | MF_GRENADE | MF_EXPLODES | MF_BREAKABLE));
}

static const start_t *pick_dm_start(int me, bool level_start);
static void start_deathmatch(int i);
static void move_to_start(mobj_t *mo, const start_t *st);

int p_level_serial;

/* The sounds a monster of this kind makes are needed in the level. */
static void want_voice(const mobjinfo_t *info)
{
    const monsterinfo_t *m = info ? info->monster : NULL;
    if (!m)
        return;
    const int all[] = { m->sight_sound, m->active_sound, m->attack_sound, m->spit_sound, m->pain_sound,
                        m->death_sound };
    for (int i = 0; i < (int)(sizeof all / sizeof all[0]); i++)
        sound_want_monster(all[i]);
    if (m->boss) /* and those it calls up (p_enemy.c, summon) */
        for (int i = 0; i < 3; i++)
            want_voice(p_find_mobjinfo((const char *[]){ "charger", "goblin", "beast" }[i]));
}

/* All the map's, whether or not this skill or this machine spawns them. */
static void load_voices(void)
{
    sound_forget_monsters();
    for (int i = 0; i < nummapthings; i++)
        want_voice(p_find_mobjinfo(mapthings[i].type));
    sound_load_monsters();
}

const char *p_setup_level(const char *map, const player_stats_t *carry)
{
    static char error[96];

    p_free_level();
    p_level_serial++;
    r_purge_level();
    p_clear_backpacks();
    al_reset();
    clear_pickups();
    corpses = 0;
    forget_corpse_list();
    rndseed = 0; /* the monsters' first waits are rolled as they are spawned: the same every time */
    const char *err = level_load(map);
    if (err)
        return err;
    load_voices();

    for (int i = 0; i < numlines; i++) {
        lines[i].flags &= ~ML_MAPPED;
        if (lines[i].flags & ML_PREMAPPED)
            lines[i].flags |= ML_MAPPED;
    }
    total_kills = total_items = total_treasure = total_secrets = 0;
    for (int i = 0; i < numsectors; i++) {
        sectors[i].flags &= ~SF_FOUND;
        total_secrets += (sectors[i].flags & SF_SECRET) != 0;
    }
    if (p_num_players() == 0)
        playeringame[0] = true; /* a single game: just the one */
    memset(coop_start, 0, sizeof coop_start);
    num_dm_starts = 0;
    int monster_n = 0, consumable_n = 0; /* of each kind seen so far in the map */
    for (int i = 0; i < nummapthings; i++) {
        const mapthing_t *mt = &mapthings[i];
        const mobjinfo_t *info = p_find_mobjinfo(mt->type);
        if (!info) {
            snprintf(error, sizeof error, "unknown thing type '%s'", mt->type);
            p_free_level();
            return error;
        }
        /* Starting places are only noted: the players are put there below. */
        if (strncmp(info->name, "player", 6) == 0 && info->name[6] >= '2' && info->name[6] <= '4' && !info->name[7]) {
            coop_start[info->name[6] - '1'] = (start_t){ mt->x, mt->y, mt->angle, true };
            continue;
        }
        if (strcmp(info->name, "dmstart") == 0) {
            if (num_dm_starts < MAXDMSTARTS)
                dm_start[num_dm_starts++] = (start_t){ mt->x, mt->y, mt->angle, true };
            continue;
        }
        if (p_guest_level && !map_static(info) && strcmp(info->name, "player") != 0)
            continue; /* the host tells of it */
        /* The difficulty: easy has every third monster fewer, hard has
           every third consumable fewer (the bosses and the rest stay). */
        if (info->monster && !info->monster->boss) {
            if (p_skill == SKILL_EASY && monster_n++ % 3 == 1)
                continue;
        } else if (consumable(info)) {
            if (p_skill == SKILL_HARD && consumable_n++ % 3 == 2)
                continue;
        }
        if (strcmp(info->name, "player") == 0) { /* the first one's start; it is spawned here, in the map's order */
            coop_start[0] = (start_t){ mt->x, mt->y, mt->angle, true };
            if (p_guest_level)
                continue;
            if (!spawn_player(0, mt->x, mt->y, mt->angle)) {
                snprintf(error, sizeof error, "out of memory");
                p_free_level();
                return error;
            }
            continue;
        }
        mobj_t *mo = p_spawn_mobj(mt->x, mt->y, info);
        if (!mo) {
            snprintf(error, sizeof error, "%s", info->sprite ? r_error() : "out of memory");
            p_free_level();
            return error;
        }
        mo->angle = mt->angle;
        if (info->monster) {
            p_spawn_monster(mo);
            if (mt->deaf)
                mo->flags |= MF_AMBUSH;
            total_kills++;
        } else {
            mo->health = info->health;
            /* nothing about it will ever change: a network guest need not be told of it */
            mo->mapstatic = map_static(info);
        }
        if (mo->flags & MF_SPECIAL) {
            mo->flags |= MF_COUNTITEM;
            total_items++;
            if (info->pickup == PICKUP_TREASURE)
                total_treasure++;
        }
    }
    if ((!p_guest_level && !players[0].mo) || !coop_start[0].set) {
        p_free_level();
        return "map has no player start";
    }
    /* The others, each at its own start or else beside the first. */
    for (int i = 1; i < MAXPLAYERS; i++) {
        if (!playeringame[i] || p_guest_level)
            continue;
        const start_t *st = i < 4 && coop_start[i].set ? &coop_start[i] : &coop_start[0];
        mobj_t *mo = spawn_player(i, st->x, st->y, st->angle);
        if (!mo) {
            p_free_level();
            return "out of memory";
        }
        if (st == &coop_start[0])  /* no start of its own: a free spot near the first's, in sight of it */
            place_near(mo, st);
    }

    /* Deathmatch with starts of its own: each player where the others are not. */
    if (p_rules.deathmatch && num_dm_starts > 0 && !p_guest_level)
        for (int i = 0; i < MAXPLAYERS; i++)
            if (playeringame[i] && players[i].mo)
                start_deathmatch(i);

    /* Settle floor and ceiling heights against nearby lines. */
    for (mobj_t *mo = mobjs; mo; mo = mo->next) {
        p_check_position(mo, mo->x, mo->y);
        mo->floorz = tmfloorz;
        mo->ceilingz = tmceilingz;
        mo->z = mo->floorz;
    }

    /* Hard: every third monster has company, a second of its kind beside it
       (if there is room and it can see it). */
    if (p_skill == SKILL_HARD) {
        int n = 0;
        for (const mobj_t *mo = mobjs; mo; mo = mo->next)
            n += mo->info->monster != NULL;
        mobj_t **originals = n ? malloc((size_t)n * sizeof *originals) : NULL;
        n = 0;
        int seen = 0;
        for (mobj_t *mo = mobjs; originals && mo; mo = mo->next)
            if (mo->info->monster && !mo->info->monster->boss && !mo->info->monster->turret &&
                seen++ % 3 == 0)
                originals[n++] = mo;
        static const int offsets[4][2] = { { 48, 0 }, { -48, 0 }, { 0, 48 }, { 0, -48 } };
        for (int i = 0; i < n; i++) {
            mobj_t *mo = originals[i];
            mobj_t *twin = p_spawn_mobj(mo->x, mo->y, mo->info);
            if (!twin)
                break;
            twin->floorz = mo->floorz;
            twin->ceilingz = mo->ceilingz;
            twin->z = mo->z;
            bool placed = false;
            for (int k = 0; k < 4 && !placed; k++)
                placed = p_try_move(twin, mo->x + offsets[k][0] * FRACUNIT,
                                    mo->y + offsets[k][1] * FRACUNIT) &&
                         p_check_sight(mo, twin);
            if (!placed) {
                p_remove_mobj(twin);
                continue;
            }
            twin->angle = mo->angle;
            twin->z = twin->floorz;
            p_spawn_monster(twin);
            total_kills++;
        }
        free(originals);
    }

    spawn_teleporter_orbs();

    leveltime = 0;
    rndseed = 0;
    level_exited = false;
    level_exit_to = 0;
    frankie_reset();
    if (p_num_players() > 1 || p_guest_level)
        p_enable_player_looks();
    else
        p_disable_player_looks();
    if (!playeringame[displayplayer])
        displayplayer = 0;
    update_nodraw();
    for (int i = 0; i < MAXPLAYERS; i++) {
        if (!playeringame[i])
            continue;
        player_t *pl = &players[i];
        if (p_guest_level)
            players[i].mo = NULL; /* its thing comes in a frame */
        pl->stats = i == 0 && carry ? *carry : p_rules.net && net_carry_set[i] ? net_carry[i] : p_new_game_stats();
        net_carry_set[i] = false;
        memset(pl->cards, 0, sizeof pl->cards); /* keycards don't carry over */
        memset(p_team_cards, 0, sizeof p_team_cards);
        pl->invulntics = p_rules.deathmatch ? 0 : INVULN_TICS;
        p_bring_up_weapon(pl);
        pl->viewheight = VIEWHEIGHT;
        pl->viewz = pl->mo ? pl->mo->z + VIEWHEIGHT : 0;
    }
    bots_level_start();
    return NULL;
}


void p_remember_players(void)
{
    for (int i = 0; i < MAXPLAYERS; i++) {
        net_carry_set[i] = false;
        if (!playeringame[i] || !players[i].mo)
            continue;
        player_stats_t s = players[i].stats;
        if (players[i].pendingweapon != WP_NONE)
            s.readyweapon = players[i].pendingweapon;
        if (players[i].dead) { /* starts the next level as a new one, with the score */
            long score = s.score;
            s = p_new_game_stats();
            s.score = score;
        }
        net_carry[i] = s;
        net_carry_set[i] = true;
    }
}

/* Dead corpses lie where they fell: they still move through their last frames. */
void p_run_corpses(void)
{
    if (corpses <= 0)
        return;
    for (mobj_t *mo = mobjs; mo; mo = mo->next)
        if (!mo->player && p_player_shaped(mo))
            p_animate_remote(mo);
}

bool p_telefragging;

void p_telefrag(mobj_t *mover, fixed_t x, fixed_t y)
{
    if (!p_rules.deathmatch)
        return;
    for (int i = 0; i < MAXPLAYERS; i++) {
        mobj_t *t = players[i].mo;
        if (!playeringame[i] || !t || t == mover || players[i].dead || !(t->flags & MF_SHOOTABLE))
            continue;
        fixed_t reach = t->radius + mover->radius;
        if (abs(t->x - x) < reach && abs(t->y - y) < reach && mover->z < t->z + t->height && t->z < mover->z + mover->height) {
            bool ff = p_rules.friendly_fire;
            p_rules.friendly_fire = true; /* (arriving on a player kills them, friends or not) */
            players[i].invulntics = 0;
            p_telefragging = true;
            p_damage_mobj(t, mover, 10000);
            p_telefragging = false;
            p_rules.friendly_fire = ff;
        }
    }
}

/* --- deathmatch: where to start, what comes back, when it ends ------------------------------------------------ */

/* A deathmatch level begins: player `i` to a start of their own. With more players than starts, to a free
   spot beside a taken one (the one picked, or else any other that has room), not inside its owner. */
static void start_deathmatch(int i)
{
    mobj_t *mo = players[i].mo;
    const start_t *picked = pick_dm_start(i, true);
    for (int k = -1; k < num_dm_starts; k++) {
        const start_t *st = k < 0 ? picked : &dm_start[k];
        move_to_start(mo, st);
        mobj_t *owner = player_at(mo, st->x, st->y, i);
        if (!owner || place_beside(mo, st, owner))
            return;
    }
    move_to_start(mo, picked); /* no room anywhere: they walk apart, which p_map.c lets them do */
}

/* The start farthest from the others (a little chance in it, so that two who die together do not always
   return to the same two places). `others`: those placed already (a level beginning) or all the living. */
static const start_t *pick_dm_start(int me, bool level_start)
{
    const start_t *pool[MAXDMSTARTS + 4];
    int n = 0;
    for (int k = 0; k < num_dm_starts; k++)
        pool[n++] = &dm_start[k];
    if (!n)
        for (int k = 0; k < 4; k++)
            if (coop_start[k].set)
                pool[n++] = &coop_start[k];
    const start_t *best = NULL;
    int best_score = -1;
    for (int k = 0; k < n; k++) {
        int near = 1 << 20; /* units to the nearest other player */
        for (int j = 0; j < MAXPLAYERS; j++) {
            if (j == me || !playeringame[j] || !players[j].mo || players[j].dead || (level_start && j > me))
                continue;
            fixed_t d = approx_distance(players[j].mo->x - pool[k]->x, players[j].mo->y - pool[k]->y);
            if ((d >> 16) < near)
                near = d >> 16;
        }
        int score = near + (p_random() & 127);
        if (score > best_score) {
            best_score = score;
            best = pool[k];
        }
    }
    return best;
}

static void move_to_start(mobj_t *mo, const start_t *st)
{
    p_unset_thing_position(mo);
    mo->x = st->x;
    mo->y = st->y;
    mo->angle = st->angle;
    p_set_thing_position(mo);
    p_stand(mo);
}

/* Taken pickups: back where they were, after a time. */
#define MAX_PICKUP_QUEUE 128
static struct {
    fixed_t x, y;
    const mobjinfo_t *info;
    unsigned at;
} pickup_queue[MAX_PICKUP_QUEUE];
static int pickup_queued;

static void clear_pickups(void)
{
    pickup_queued = 0;
}

void p_queue_pickup(const mobj_t *pickup)
{
    if (!p_rules.deathmatch || p_guest_level)
        return;
    const mobjinfo_t *info = pickup->info;
    if (info->pickup == PICKUP_BACKPACK || info->pickup == PICKUP_NONE || pickup_queued >= MAX_PICKUP_QUEUE)
        return;
    bool big = info->pickup == PICKUP_LIFEFORCE || info->pickup == PICKUP_BERSERK || info->pickup == PICKUP_ARMOR;
    pickup_queue[pickup_queued].x = pickup->x;
    pickup_queue[pickup_queued].y = pickup->y;
    pickup_queue[pickup_queued].info = info;
    pickup_queue[pickup_queued].at = leveltime + (big ? 120 : 30) * 35;
    pickup_queued++;
}

void p_run_pickups(void)
{
    for (int k = 0; k < pickup_queued; k++) {
        if ((int)(leveltime - pickup_queue[k].at) < 0)
            continue;
        mobj_t *mo = p_spawn_mobj(pickup_queue[k].x, pickup_queue[k].y, pickup_queue[k].info);
        if (mo) {
            p_stand(mo);
            p_spawn_effect(mo->x, mo->y, mo->z, p_find_mobjinfo("teleorb"));
            sound_start_at(NULL, mo->x, mo->y, SFX_TELEPORT);
        }
        pickup_queue[k] = pickup_queue[--pickup_queued];
        k--;
    }
}

int p_match_status(int *leader)
{
    int best = -1;
    for (int i = 0; i < MAXPLAYERS; i++) {
        if (!playeringame[i])
            continue;
        if (best < 0 || players[i].frags > players[best].frags ||
            (players[i].frags == players[best].frags && players[i].deaths < players[best].deaths))
            best = i;
    }
    if (leader)
        *leader = best;
    if (!p_rules.deathmatch)
        return 0;
    if (p_rules.frag_limit > 0 && best >= 0 && players[best].frags >= p_rules.frag_limit)
        return 1;
    if (p_rules.time_limit > 0 && (int)leveltime >= p_rules.time_limit)
        return 2;
    return 0;
}

static bool put_player(int i, bool keep_score);

bool p_respawn_player(int i)
{
    if (i < 0 || i >= MAXPLAYERS || !playeringame[i] || !mobjs || !coop_start[0].set)
        return false;
    player_t *pl = &players[i];
    mobj_t *corpse = pl->mo;
    if (corpse) {
        corpse->player = NULL; /* stays where it fell */
        corpse->flags &= ~(MF_SOLID | MF_SHOOTABLE);
        pl->mo = NULL;
        corpses++;
        if (num_corpse_list == MAX_CORPSES)
            remove_oldest_corpse();
        corpse_list[num_corpse_list++] = corpse;
    }
    if (put_player(i, true))
        return true;
    if (corpse) { /* no room: it stays dead */
        corpse->player = pl;
        pl->mo = corpse;
        corpses--;
        if (num_corpse_list > 0 && corpse_list[num_corpse_list - 1] == corpse)
            num_corpse_list--;
    }
    return false;
}

bool p_join_player(int i)
{
    if (i < 0 || i >= MAXPLAYERS || !mobjs || !coop_start[0].set)
        return false;
    if (playeringame[i] && players[i].mo)
        return true;
    return put_player(i, false);
}

static bool put_player(int i, bool keep_score)
{
    const start_t *st = p_rules.deathmatch ? pick_dm_start(i, false)
                      : i < 4 && coop_start[i].set ? &coop_start[i] : &coop_start[0];
    playeringame[i] = true;
    mobj_t *mo = spawn_player(i, st->x, st->y, st->angle);
    if (!mo) {
        playeringame[i] = false;
        return false;
    }
    if (st == &coop_start[0] && !p_rules.deathmatch)
        place_near(mo, st);
    else
        p_stand(mo);
    mo->floorz = tmfloorz;
    mo->z = mo->floorz;
    p_telefrag(mo, mo->x, mo->y); /* (deathmatch: it kills whoever stands there) */
    player_t *pl = &players[i];
    long score = pl->stats.score;
    pl->stats = p_new_game_stats();
    if (keep_score)
        pl->stats.score = score;
    if (p_team_has_cards()) /* (the team's cards are not lost with a life, and a new player has them all) */
        memcpy(pl->cards, p_team_cards, sizeof pl->cards);
    else
        memset(pl->cards, 0, sizeof pl->cards);
    pl->dead = false;
    pl->deadtics = 0;
    pl->damagecount = pl->bonustics = pl->bootstics = pl->berserktics = pl->attacktics = 0;
    pl->pendingweapon = WP_NONE;
    pl->pitch = 0;
    pl->invulntics = p_rules.deathmatch ? 0 : INVULN_TICS; /* (deathmatch: no protection) */
    p_bring_up_weapon(pl);
    pl->viewheight = VIEWHEIGHT;
    pl->viewz = mo->z + VIEWHEIGHT;
    p_enable_player_looks();
    update_nodraw();
    return true;
}

bool p_join_beside(int i, const mobj_t *leader)
{
    if (!p_join_player(i))
        return false;
    mobj_t *mo = players[i].mo;
    start_t st = { .x = leader->x, .y = leader->y, .angle = leader->angle, .set = true };
    p_unset_thing_position(mo);
    mo->x = st.x;
    mo->y = st.y;
    mo->angle = st.angle;
    p_set_thing_position(mo);
    mo->z = leader->z;
    place_beside(mo, &st, (mobj_t *)leader);
    mo->floorz = tmfloorz;
    mo->z = mo->floorz;
    players[i].viewz = mo->z + VIEWHEIGHT;
    return true;
}

void p_leave_player(int i)
{
    if (i < 0 || i >= MAXPLAYERS || !playeringame[i])
        return;
    mobj_t *mo = players[i].mo;
    if (mo) { /* stays in the level as nothing: others may still point at it */
        mo->flags = MF_NODRAW;
        mo->health = 0;
        mo->player = NULL;
        players[i].mo = NULL;
    }
    playeringame[i] = false;
    players[i].bot = false;
    if (displayplayer == i)
        displayplayer = consoleplayer;
}
