#ifndef FJ_CARD_FILES_H
#define FJ_CARD_FILES_H
/* The files the game writes, with what a console's memory card calls them: a card file system (gc_card.c,
   dc_vmu.c) holds these and no others. */
#define CARD_FILE_LIST                                                                                   \
    { .name = "FJONES.CFG", .title = "Settings" }, { .name = "FJSCORES.DAT", .title = "Best times" },     \
    { .name = "FJAUTO.SAV", .title = "Autosave" }, { .name = "FJSAVE0.SAV", .title = "Saved game 1" },   \
    { .name = "FJSAVE1.SAV", .title = "Saved game 2" }, { .name = "FJSAVE2.SAV", .title = "Saved game 3" }, \
    { .name = "FJSAVE3.SAV", .title = "Saved game 4" }, { .name = "FJSAVE4.SAV", .title = "Saved game 5" }, \
    { .name = "FJSAVE5.SAV", .title = "Saved game 6" }, { .name = "FJACH.DAT", .title = "Achievements" }
#endif
