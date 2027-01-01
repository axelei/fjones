/* A PC (Windows, Linux, macOS, the BSDs) and Android; and, for whatever a platform's own file
   leaves out, every other. Each is 0 or 1 unless said otherwise. See caps.h. */

#ifndef FJ_MAXPLAYERS
#define FJ_MAXPLAYERS 16 /* in a network game */
#endif
#ifndef FJ_NET_FRAMES /* kept to tell changes against (a power of 2): the longer, the worse a line it copes with */
#define FJ_NET_FRAMES 16
#endif
#ifndef FJ_LOW_MEMORY /* 8 MB: smaller tables, sounds at a lower rate, no dynamic view tables */
#define FJ_LOW_MEMORY 0
#endif

#ifndef FJ_TOUCH_MAP /* a finger drags the map */
#ifdef __ANDROID__
#define FJ_TOUCH_MAP 1
#else
#define FJ_TOUCH_MAP 0
#endif
#endif

#ifndef FJ_SPLITSCREEN /* several players on one screen (docs/SPLIT_SCREEN.md): on PCs and the larger consoles */
#if (defined(_WIN32) || defined(__APPLE__) || defined(__unix__)) && !defined(__ANDROID__) && \
    !defined(__EMSCRIPTEN__) && !defined(__DJGPP__)
#define FJ_SPLITSCREEN 1
#else
#define FJ_SPLITSCREEN 0
#endif
#endif
#ifndef FJ_SPLIT_PLAYERS /* the most of them at one screen */
#define FJ_SPLIT_PLAYERS 4
#endif

/* The gamepad. */
#ifndef FJ_PAD_FIRST /* the machine's own pad: shown as what is in use from the start */
#define FJ_PAD_FIRST 0
#endif
#ifndef FJ_PAD_FULL /* two sticks and motors to set up, and on without being asked for */
#define FJ_PAD_FULL 1
#endif
#ifndef FJ_PAD_JOYSTICK /* a game port joystick: two to four buttons */
#define FJ_PAD_JOYSTICK 0
#endif
#ifndef FJ_PAD_ONE_STICK /* one stick, which moves and turns; the shoulders strafe, as on the SNES */
#define FJ_PAD_ONE_STICK 0
#endif
#ifndef FJ_PAD_A_ON_RIGHT /* the pad's A is the right button and B the bottom one, X the top and Y the left */
#define FJ_PAD_A_ON_RIGHT 0
#endif
#ifndef FJ_PAD_HANDHELD /* shoulder buttons and no triggers */
#define FJ_PAD_HANDHELD 0
#endif
#ifndef FJ_SHOULDERS_UNNUMBERED /* L and R, with no 1 after them */
#define FJ_SHOULDERS_UNNUMBERED 0
#endif
#ifndef FJ_STATUS_SCREEN /* a little screen apart, for the face and the health: the Dreamcast's VMU */
#define FJ_STATUS_SCREEN 0
#endif
#ifndef FJ_PAD_SELECT_START /* a PlayStation pad whose small buttons are SELECT and START */
#define FJ_PAD_SELECT_START 0
#endif
#ifndef FJ_PAD_NO_BACK /* one stick and no SELECT: the d-pad has what SELECT and the free buttons would */
#define FJ_PAD_NO_BACK 0
#endif
#ifndef FJ_PAD_BACK_IS_TOUCHPAD /* a DualShock whose SHARE the game never gets */
#define FJ_PAD_BACK_IS_TOUCHPAD 0
#endif
#ifndef FJ_NINTENDO_BACK /* what the two small buttons of a Nintendo pad are called */
#define FJ_NINTENDO_BACK  "SELECT"
#define FJ_NINTENDO_START "START"
#endif

/* Network. */
#ifndef FJ_NETWORK /* any at all */
#define FJ_NETWORK 1
#endif
#ifndef FJ_CAN_HOST /* host a game and search for one (not only join) */
#define FJ_CAN_HOST 1
#endif
#ifndef FJ_WEBSOCKET_HOST /* a host also lets browsers in */
#define FJ_WEBSOCKET_HOST 1
#endif
#ifndef FJ_SERIAL_LINK /* a choice of link: IPX or a cable on a COM port */
#define FJ_SERIAL_LINK 0
#endif

/* The rest. */
#ifndef FJ_BROWSER /* runs in a web page: it calls us for each frame, and keeps some keys for itself */
#define FJ_BROWSER 0
#endif
#ifndef FJ_LOADING_SCREEN /* (DOS has its text screen's report instead) */
#define FJ_LOADING_SCREEN 1
#endif
#ifndef FJ_GPU_SMOOTH_ONLY /* of the hardware renderer's texture options, only crisp or smoothed */
#define FJ_GPU_SMOOTH_ONLY 0
#endif
#ifndef FJ_KBD_OPTION /* a console that takes a keyboard and a mouse, if the player asks for them */
#define FJ_KBD_OPTION 0
#endif
#ifndef FJ_TOUCH_OPTION /* a touch screen beside the pad, to aim and tap on if the player asks for it */
#define FJ_TOUCH_OPTION 0
#endif
#ifndef FJ_PAD_LIGHT_OPTION /* a light on the pad, which can show the health */
#define FJ_PAD_LIGHT_OPTION 0
#endif
#ifndef FJ_CAN_QUIT /* a Quit entry in the menu: consoles are left by their own button, as their games are */
#define FJ_CAN_QUIT 1
#endif
/* FJ_WAVE_NAME, where defined: music can play on the console's sound chip (wave_synth.h), of this name. */
#ifndef FJ_FM_ONE_CHIP /* too slow for two FM chips, and no SoundFont on board */
#define FJ_FM_ONE_CHIP 0
#endif
#ifndef FJ_GPU_ANTIALIAS_ONLY /* of the hardware renderer's effects, only anti-aliasing */
#define FJ_GPU_ANTIALIAS_ONLY 0
#endif
