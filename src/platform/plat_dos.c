/*
 * MS-DOS backend (DJGPP, 32-bit protected mode via DPMI).
 *
 * Video is VGA mode 13h: the framebuffer is copied to 0xA0000 during vertical
 * retrace. The other resolutions are best effort: 320x240 is "Mode X"
 * (unchained VGA, four planes: any VGA has it); 640x400, 640x480 and 800x600
 * are VESA modes in 256 colours, if the card's VESA BIOS lists them, drawn
 * through the linear framebuffer (VBE 2.0) or else 64 KB banks. The palette
 * goes to the VGA DAC (6 bits per channel) in all of them. The keyboard
 * is read by our own INT 9 handler so we see key releases and the BIOS key
 * buffer never fills up.
 */

#include "platform.h"

#include "lang.h"
#include "music.h"
#include "net_ipx.h"

#include "clock_dos.h"
#include "dos_banner.h"
#ifdef FJ_HW /* not the 386 build */
#include "gfx.h"
#include "hw.h"
#include "hw_voodoo.h"
#include "render.h"
#endif

#include <conio.h>
#include <crt0.h>
#include <dos.h>
#include <dpmi.h>
#include <go32.h>
#include <pc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/farptr.h>
#include <sys/movedata.h>
#include <time.h>
#include <unistd.h>

/* Lock all program memory so the interrupt handler can never page fault. */
int _crt0_startup_flags = _CRT0_FLAG_LOCK_MEMORY;

#define VGA_MEMORY     0xA0000
#define VGA_DAC_WRITE  0x3C8
#define VGA_DAC_DATA   0x3C9
#define VGA_STATUS     0x3DA
#define VGA_VRETRACE   0x08
#define KBD_DATA       0x60
#define PIC1_COMMAND   0x20
#define PIC_EOI        0x20
#define KBD_IRQ_VECTOR 9

static volatile bool keys[KEY_COUNT];
/* A key pressed and let go between two looks at the keyboard (easy when a
   frame takes long) still counts: `tapped` keeps it down until the game has
   seen it. */
static volatile bool tapped[KEY_COUNT];
static bool seen[KEY_COUNT];
static _go32_dpmi_seginfo old_kbd_handler, new_kbd_handler;
static bool kbd_installed;
static bool video_set;

static gfx_color pending_palette[256];
static bool palette_dirty;
static bool vsync = true;

/* --- video modes --------------------------------------------------------------- */

static void set_video_mode(int mode);

typedef struct {
    bool found;
    uint16_t mode;
    bool lfb;          /* has a linear framebuffer */
    uint32_t phys;     /* its physical address */
    int pitch;         /* bytes per row */
    uint32_t gran;     /* bank step, bytes */
    uint32_t win_size; /* window size, bytes */
    uint32_t win_addr; /* window A's real-mode address (0xA0000) */
    bool two_pages;    /* the card's memory holds the screen twice, for page flipping */
} vesa_mode_t;

static vesa_mode_t vesa[NUM_RES];
static bool vesa_probed;
static int resolution = RES_320X200;
static const vesa_mode_t *cur_vesa; /* the VESA mode set, or NULL */
static int lfb_sel = -1;            /* selector over the mapped framebuffer */
static __dpmi_meminfo lfb_map;
static uint32_t cur_bank = 0xFFFFFFFFu;

/* Page flipping: a mode whose video memory holds the screen twice is drawn on
   the page that isn't shown, and the display start moved to it at the next
   vertical retrace, so no frame is ever torn and the game need not wait for
   the retrace before copying (mode 13h has no room for a second page). */
#define MODEX_PAGE 19200 /* bytes a plane of a 320x240 screen takes */
static int flip_pages = 1;      /* 2 when there is a second page */
static int flip_page;           /* the one shown (or about to be) */
static uint32_t flip_bytes;     /* the size of a VESA page */
static int flip_h;              /* its height */
static bool flip_pending;       /* flipped, and the retrace that shows it may not have come yet */
static uclock_t flip_at;

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | (uint32_t)rd16(p + 2) << 16; }

/* Asks the VESA BIOS which modes it has: 256-colour packed-pixel modes of
   the sizes the game offers, supported by the hardware, that fit in the
   card's memory. */
static void probe_vesa(void)
{
    if (vesa_probed)
        return;
    vesa_probed = true;
    uint8_t info[512], mi[256];
    memset(info, 0, sizeof info);
    memcpy(info, "VBE2", 4); /* ask for the VBE 2.0 fields */
    dosmemput(info, sizeof info, __tb);
    __dpmi_regs r;
    memset(&r, 0, sizeof r);
    r.x.ax = 0x4F00;
    r.x.es = __tb >> 4;
    r.x.di = __tb & 15;
    __dpmi_int(0x10, &r);
    if (r.x.ax != 0x004F)
        return;
    dosmemget(__tb, sizeof info, info);
    if (memcmp(info, "VESA", 4) != 0)
        return;
    uint32_t memory = (uint32_t)rd16(info + 18) * 65536;
    uint32_t list = (uint32_t)rd16(info + 16) * 16 + rd16(info + 14);

    uint16_t modes[256];
    int n = 0;
    while (n < 256) {
        uint16_t m;
        dosmemget(list + 2 * n, 2, &m);
        if (m == 0xFFFF)
            break;
        modes[n++] = m;
    }
    for (int i = 0; i < n; i++) {
        memset(&r, 0, sizeof r);
        r.x.ax = 0x4F01;
        r.x.cx = modes[i];
        r.x.es = (__tb + 512) >> 4;
        r.x.di = (__tb + 512) & 15;
        __dpmi_int(0x10, &r);
        if (r.x.ax != 0x004F)
            continue;
        dosmemget(__tb + 512, sizeof mi, mi);
        uint16_t attr = rd16(mi);
        int w = rd16(mi + 18), h = rd16(mi + 20), pitch = rd16(mi + 16);
        /* Supported, colour graphics; 8 bits a pixel, packed (or the
           older cards' "4", reported as 0 by some). */
        if ((attr & 0x19) != 0x19 || mi[25] != 8 || (mi[27] != 4 && mi[27] != 0))
            continue;
        if ((uint32_t)pitch * h > memory || pitch < w)
            continue;
        for (int res = RES_640X400; res <= RES_800X600; res++) {
            int rw, rh;
            plat_res_size(res, &rw, &rh);
            if (w != rw || h != rh || vesa[res].found)
                continue;
            vesa_mode_t *v = &vesa[res];
            v->mode = modes[i];
            v->pitch = pitch;
            v->lfb = (attr & 0x80) && rd32(mi + 40) != 0;
            v->phys = rd32(mi + 40);
            v->gran = (uint32_t)(rd16(mi + 4) ? rd16(mi + 4) : 64) * 1024;
            v->win_size = (uint32_t)(rd16(mi + 6) ? rd16(mi + 6) : 64) * 1024;
            v->win_addr = (uint32_t)(rd16(mi + 8) ? rd16(mi + 8) : 0xA000) * 16;
            v->two_pages = (uint64_t)pitch * h * 2 <= memory;
            /* Banked drawing needs a writable window A. */
            v->found = v->lfb || (mi[2] & 0x05) == 0x05;
        }
    }
}

static void unmap_lfb(void)
{
    if (lfb_sel >= 0) {
        __dpmi_free_ldt_descriptor(lfb_sel);
        lfb_sel = -1;
    }
    if (lfb_map.address) {
        __dpmi_free_physical_address_mapping(&lfb_map);
        lfb_map.address = 0;
    }
}

/* Maps the linear framebuffer of a mode. False if the DPMI host can't. */
static bool map_lfb(const vesa_mode_t *v, int h)
{
    lfb_map.address = v->phys;
    lfb_map.size = ((uint32_t)v->pitch * h * (v->two_pages ? 2 : 1) + 4095) & ~4095u;
    if (__dpmi_physical_address_mapping(&lfb_map) != 0) {
        lfb_map.address = 0;
        return false;
    }
    lfb_sel = __dpmi_allocate_ldt_descriptors(1);
    if (lfb_sel < 0 || __dpmi_set_segment_base_address(lfb_sel, lfb_map.address) != 0 ||
        __dpmi_set_segment_limit(lfb_sel, (lfb_map.size - 1) | 0xFFF) != 0) {
        unmap_lfb();
        return false;
    }
    return true;
}

/* 320x240 "Mode X": mode 13h unchained into four planes, with 480 scan
   lines shown twice (Michael Abrash's register values). */
static void set_mode_x(void)
{
    static const uint16_t crtc[] = {
        0x0D06, 0x3E07, 0x4109, 0xEA10, 0xAC11, 0xDF12, 0x0014, 0xE715, 0x0616, 0xE317
    };
    set_video_mode(0x13);
    outportw(0x3C4, 0x0604); /* chain-4 off */
    outportw(0x3C4, 0x0100); /* synchronous reset */
    outportb(0x3C2, 0xE3);   /* 25 MHz clock, 480 lines */
    outportw(0x3C4, 0x0300); /* restart the sequencer */
    outportb(0x3D4, 0x11);
    outportb(0x3D5, inportb(0x3D5) & 0x7F); /* unprotect CRTC 0-7 */
    for (size_t i = 0; i < sizeof crtc / sizeof crtc[0]; i++)
        outportw(0x3D4, crtc[i]);
    outportw(0x3C4, 0x0F02); /* all planes: clear the screen */
    static const uint8_t zero[4096];
    for (int i = 0; i < 16; i++)
        dosmemput(zero, sizeof zero, VGA_MEMORY + i * sizeof zero);
}

/* Shows page `pg` of the screen: moves where the display starts. */
static bool show_page(int pg)
{
    if (cur_vesa) {
        __dpmi_regs r;
        memset(&r, 0, sizeof r);
        r.x.ax = 0x4F07;
        r.x.bx = 0; /* set (the retrace is waited for here, not by the BIOS) */
        r.x.cx = 0;
        r.x.dx = (unsigned short)(pg * flip_h);
        __dpmi_int(0x10, &r);
        return r.x.ax == 0x004F;
    }
    const unsigned start = pg ? MODEX_PAGE : 0;
    outportw(0x3D4, (uint16_t)(0x0C | (start & 0xFF00)));
    outportw(0x3D4, (uint16_t)(0x0D | (start & 0xFF) << 8));
    return true;
}

static bool set_vesa(int res)
{
    probe_vesa();
    const vesa_mode_t *v = &vesa[res];
    if (!v->found)
        return false;
    int w, h;
    plat_res_size(res, &w, &h);
    bool lfb = v->lfb && map_lfb(v, h);
    if (!lfb && !((v->gran) && v->win_size)) /* no banks to fall back on */
        return false;
    __dpmi_regs r;
    memset(&r, 0, sizeof r);
    r.x.ax = 0x4F02;
    r.x.bx = (unsigned short)(v->mode | (lfb ? 0x4000 : 0));
    __dpmi_int(0x10, &r);
    if (r.x.ax != 0x004F) {
        unmap_lfb();
        return false;
    }
    cur_vesa = v;
    cur_bank = 0xFFFFFFFFu;
    if (v->two_pages) {
        flip_h = h;
        flip_bytes = (uint32_t)v->pitch * h;
        if (show_page(0))
            flip_pages = 2;
    }
    return true;
}

bool plat_res_available(int res)
{
#ifdef FJ_HW
    if (hw_on()) { /* the Voodoo's own screen, whatever the VGA can do */
        int w, h;
        plat_res_size(res, &w, &h);
        return (res == RES_640X480 || res == RES_800X600) && voodoo_has_size(w, h);
    }
#endif
    if (res == RES_320X200 || res == RES_320X240)
        return true; /* any VGA */
    if (res < RES_640X400 || res > RES_800X600)
        return false; /* adaptive: there's no window */
    probe_vesa();
    return vesa[res].found;
}

bool plat_set_res(int res)
{
    if (!plat_res_available(res))
        return false;
    video_set = true; /* from here the screen is the game's: text mode is set again at the end */
#ifdef FJ_HW
    if (hw_on()) { /* the VGA is left as it is */
        int w, h;
        plat_res_size(res, &w, &h);
        if (!voodoo_size_is(w, h)) { /* opened again, at the new size */
            hw_stop();
            voodoo_want_size(w, h);
            hw_start();
        }
        if (hw_on()) {
            if (!voodoo_size_is(w, h))
                return false;
            resolution = res;
            palette_dirty = true;
            return true;
        }
    }
#endif
    unmap_lfb();
    cur_vesa = NULL;
    flip_pages = 1;
    flip_page = 0;
    flip_pending = false;
    bool ok = true;
    if (res == RES_320X200) {
        set_video_mode(0x13);
    } else if (res == RES_320X240) {
        set_mode_x();
        flip_pages = 2;
        show_page(0);
    } else
        ok = set_vesa(res);
    if (!ok) {
        set_video_mode(0x13);
        res = RES_320X200;
        flip_pages = 1;
    }
    resolution = res;
    palette_dirty = true; /* a mode change resets the DAC */
    return ok;
}

bool plat_res_needs_confirm(void)
{
    return true; /* the card may have a mode the monitor can't show */
}

void plat_screen_size(int *w, int *h)
{
    plat_res_size(resolution, w, h);
}

static void kbd_handler(void)
{
    static bool extended;
    static int pause_left;
    uint8_t sc = inportb(KBD_DATA);
    /* Pause sends E1 1D 45 E1 9D C5 and no release of its own: taken as it
       came, it would be a tap of Ctrl, which fires. The five after E1 go. */
    if (pause_left > 0 || sc == 0xE1) {
        pause_left = sc == 0xE1 && pause_left == 0 ? 5 : pause_left - 1;
        outportb(PIC1_COMMAND, PIC_EOI);
        return;
    }
    /* 0xE0 prefixes extended keys; ignoring it folds them onto the keypad,
       except Print Screen, which sends E0 2A E0 37 (the shift is not one). */
    if (sc == 0xE0) {
        extended = true;
    } else {
        const int code = sc & 0x7F;
        const bool down = (sc & 0x80) == 0;
        if (extended && code == 0x2A) {
            /* the shift Print Screen brings along */
        } else {
            const int key = extended && code == 0x37 ? KEY_PRTSC : code;
            keys[key] = down;
            if (down)
                tapped[key] = true;
        }
        extended = false;
    }
    outportb(PIC1_COMMAND, PIC_EOI);
}

static void set_video_mode(int mode)
{
    __dpmi_regs r;
    memset(&r, 0, sizeof r);
    r.x.ax = (unsigned short)mode;
    __dpmi_int(0x10, &r);
}

/* The mouse, through its driver (INT 33h). */
static bool mouse_found, mouse_captured;
static bool mouse_has_wheel; /* the driver reports one (CuteMouse's way) */

static void mouse_call(__dpmi_regs *r, int function)
{
    memset(r, 0, sizeof *r);
    r->x.ax = (unsigned short)function;
    __dpmi_int(0x33, r);
}

static void mouse_init(void)
{
    __dpmi_raddr vector;
    __dpmi_get_real_mode_interrupt_vector(0x33, &vector);
    if (!vector.segment && !vector.offset16)
        return;
    __dpmi_regs r;
    mouse_call(&r, 0x0000); /* reset: AX = FFFFh if there is a driver */
    mouse_found = r.x.ax == 0xFFFF;
    if (mouse_found) {
        mouse_call(&r, 0x0011); /* AX = 574Dh and CX bit 0: a wheel */
        mouse_has_wheel = r.x.ax == 0x574D && (r.x.cx & 1);
    }
}

void plat_mouse_capture(bool on)
{
    if (on == mouse_captured)
        return;
    mouse_captured = on;
    if (on && mouse_found) {
        __dpmi_regs r;
        mouse_call(&r, 0x000B); /* forget what it moved meanwhile */
    }
}

void plat_mouse(plat_mouse_t *m)
{
    memset(m, 0, sizeof *m);
    if (!mouse_found || !mouse_captured)
        return;
    __dpmi_regs r;
    mouse_call(&r, 0x000B); /* motion counters, since the last call */
    m->dx = (int16_t)r.x.cx;
    m->dy = (int16_t)r.x.dx;
    mouse_call(&r, 0x0003); /* buttons: left, right, middle, as MOUSE_* */
    m->buttons = r.x.bx & 7;
    if (mouse_has_wheel)
        m->wheel = -(int8_t)r.h.bh; /* it counts towards the user as positive */
}

/* The joystick, through the BIOS (INT 15h, AH=84h). Its axes are raw
   timings that differ from one stick to another: where it rests the first
   time is the middle, and the farthest it has gone, the ends. */
static bool joystick_read(int what, __dpmi_regs *r)
{
    memset(r, 0, sizeof *r);
    r->h.ah = 0x84;
    r->x.dx = (unsigned short)what;
    __dpmi_int(0x15, r);
    return !(r->x.flags & 1);
}

static int joystick_axis(int raw, int centre, int *reach)
{
    int off = raw - centre;
    if (abs(off) > *reach)
        *reach = abs(off);
    int v = off * PAD_AXIS_MAX / *reach;
    return v < -PAD_AXIS_MAX ? -PAD_AXIS_MAX : v > PAD_AXIS_MAX ? PAD_AXIS_MAX : v;
}

void plat_touch_layout(int layout)
{
    (void)layout;
}

bool plat_second_screen(int *w, int *h)
{
    (void)w;
    (void)h;
    return false;
}

void plat_present_second(const uint8_t *framebuffer, int w, int h, const gfx_color palette[256])
{
    (void)framebuffer;
    (void)w;
    (void)h;
    (void)palette;
}

int plat_pad_style(void)
{
    return PAD_STYLE_NONE;
}

void plat_rumble(unsigned heavy, unsigned light, unsigned ms)
{
    (void)heavy; /* a game port joystick has no motors */
    (void)light;
    (void)ms;
}

bool plat_pad(plat_pad_t *p)
{
    static int state; /* 0 not looked for, 1 found, -1 none */
    static int cx, cy, reach_x, reach_y;
    memset(p, 0, sizeof *p);
    if (state < 0)
        return false;
    __dpmi_regs r;
    if (!joystick_read(1, &r) || (!r.x.ax && !r.x.bx)) {
        if (!state)
            state = -1; /* no joystick: don't spend time asking again */
        return false;
    }
    int x = r.x.ax, y = r.x.bx;
    if (!state) {
        state = 1;
        cx = x;
        cy = y;
        reach_x = x / 2 + 1;
        reach_y = y / 2 + 1;
    }
    p->lx = joystick_axis(x, cx, &reach_x);
    p->ly = joystick_axis(y, cy, &reach_y);
    if (joystick_read(0, &r))
        for (int b = 0; b < 4; b++)
            if (!(r.h.al & (0x10 << b))) /* a pressed button reads 0 */
                p->buttons |= 1u << (PAD_A + b);
    /* A joystick has no Start button: buttons 1 and 2 held together for a
       moment stand in for it. Nothing else counts until both are let go,
       so that neither then picks something in the menu. */
    static uint32_t both_since;
    static bool combo;
    const unsigned both = 1u << PAD_A | 1u << PAD_B;
    if ((p->buttons & both) != both)
        both_since = 0;
    else if (!both_since)
        both_since = plat_ticks_ms() | 1;
    else if (plat_ticks_ms() - both_since > 700)
        combo = true;
    if (combo) {
        if (!(p->buttons & both))
            combo = false;
        p->buttons = both_since ? 1u << PAD_START : 0;
    }
    return true;
}

void plat_request_gpu(int mode)
{
    (void)mode;
}

void plat_request_gpu_api(const char *name)
{
    (void)name;
}

const char *plat_gpu_api_request(void)
{
    return "";
}

int plat_gpu_apis(const char **names, int max)
{
    (void)names;
    (void)max;
    return 0;
}

const char *plat_gpu_api(void)
{
    return "";
}

bool plat_set_gpu_api(const char *name, int texmode, bool mipmaps, bool effects, bool antialias)
{
    (void)name;
    (void)texmode;
    (void)mipmaps;
    (void)effects;
    (void)antialias;
    return plat_gpu_active();
}

void plat_gpu_motion_blur(bool on)
{
    (void)on;
}

int plat_gpu_mode(void)
{
    return 0;
}

#ifdef FJ_HW
/* The 3D view on a Voodoo card (hw_scene.c, hw_voodoo.c). */
bool plat_gpu_available(void)
{
    return voodoo_available();
}

bool plat_set_gpu(bool on, int texmode, bool mipmaps, bool effects, bool antialias)
{
    (void)effects;
    (void)antialias;
    voodoo_set_options(texmode, mipmaps);
    if (on && voodoo_available())
        return hw_start();
    if (hw_on()) {
        hw_stop();
        gfx_key_end();
        /* Some cards are the VGA too: its mode again. */
        if (!plat_set_res(resolution))
            plat_set_res(RES_320X200);
    }
    return false;
}

bool plat_gpu_active(void)
{
    return hw_on();
}

bool plat_stereo_available(void)
{
    return false;
}

void plat_set_stereo(bool on)
{
    (void)on;
}

bool plat_gpu_shot(const char *path)
{
    int w, h;
    plat_res_size(resolution, &w, &h);
    return hw_on() && voodoo_shot(path, r_view_h < h ? r_view_h : h, h); /* a PPM */
}

bool plat_shot_next(const char *path)
{
    return hw_on() && voodoo_shot_next(path);
}
#else
bool plat_shot_next(const char *path)
{
    (void)path;
    return false;
}

bool plat_gpu_shot(const char *path)
{
    (void)path;
    return false;
}

bool plat_gpu_available(void)
{
    return false;
}

bool plat_set_gpu(bool on, int texmode, bool mipmaps, bool effects, bool antialias)
{
    (void)on;
    (void)texmode;
    (void)mipmaps;
    (void)effects;
    (void)antialias;
    return false;
}

bool plat_gpu_active(void)
{
    return false;
}

bool plat_stereo_available(void)
{
    return false;
}

void plat_set_stereo(bool on)
{
    (void)on;
}
#endif

bool plat_gpu_has_options(void)
{
    return false;
}

bool plat_gpu_has_filtering(void)
{
#ifdef FJ_HW
    return hw_on() && voodoo_has_filtering();
#else
    return false;
#endif
}

bool plat_init(const char *title)
{
    (void)title;

    _go32_dpmi_get_protected_mode_interrupt_vector(KBD_IRQ_VECTOR, &old_kbd_handler);
    new_kbd_handler.pm_offset = (unsigned long)kbd_handler;
    new_kbd_handler.pm_selector = _go32_my_cs();
    if (_go32_dpmi_allocate_iret_wrapper(&new_kbd_handler) != 0)
        return false;
    _go32_dpmi_set_protected_mode_interrupt_vector(KBD_IRQ_VECTOR, &new_kbd_handler);
    kbd_installed = true;

    /* The screen stays in text mode: the startup report is shown on it
       (plat_boot_hardware), and plat_set_res sets the game's mode. */
    mouse_init();
    atexit(plat_hardware_stop); /* a card isn't left playing */

    uclock(); /* the first call reprograms the PIT; do it before timing starts */
    return true;
}

bool plat_user_name(char *buf, size_t size)
{
    (void)buf;
    (void)size;
    return false; /* DOS has no users */
}

bool plat_has_keyboard(void)
{
    return true;
}

bool plat_osk_available(void) { return false; }
bool plat_osk_open(const char *initial, size_t size) { (void)initial, (void)size; return false; }
plat_osk_t plat_osk_poll(char *buf, size_t size) { (void)buf, (void)size; return PLAT_OSK_CANCELLED; }
void plat_osk_close(void) {}

/* How deep the stack goes (-testlevels and the network tests report it). */
extern unsigned __djgpp_stack_limit, __djgpp_stack_top;
void plat_stack_paint(void)
{
    char here;
    unsigned char *lo = (unsigned char *)__djgpp_stack_limit, *hi = (unsigned char *)((uintptr_t)&here - 1024);
    if (lo < hi)
        memset(lo, 0xA5, (size_t)(hi - lo));
}

unsigned long plat_stack_used(unsigned long *total)
{
    unsigned char *lo = (unsigned char *)__djgpp_stack_limit, *top = (unsigned char *)__djgpp_stack_top, *p = lo;
    while (p < top && *p == 0xA5)
        p++;
    *total = (unsigned long)(top - lo);
    return (unsigned long)(top - p);
}

void plat_memory(unsigned long *used_kb, unsigned long *free_kb)
{
    *used_kb = (unsigned long)sbrk(0) / 1024; /* the heap's top: it only grows */
    *free_kb = (unsigned long)(_go32_dpmi_remaining_physical_memory() / 1024);
}

void plat_shutdown(void)
{
    dos_clock_shutdown();
#ifdef FJ_HW
    hwb_shutdown(); /* the Voodoo lets go of the monitor, for the text screen */
#endif
    unmap_lfb();
    if (video_set) {
        set_video_mode(0x03);
        video_set = false;
    }
    if (kbd_installed) {
        _go32_dpmi_set_protected_mode_interrupt_vector(KBD_IRQ_VECTOR, &old_kbd_handler);
        _go32_dpmi_free_iret_wrapper(&new_kbd_handler);
        kbd_installed = false;
    }
}

/* DOS country codes (CONFIG.SYS COUNTRY=) of Spanish-speaking countries;
   3 is MS-DOS's "Latin America". */
static const int spanish_countries[] = {
    3, 34, 51, 52, 53, 54, 56, 57, 58, 502, 503, 504, 505, 506, 507, 591, 593, 595, 598
};

const char *plat_language(void)
{
    /* LANG if set (e.g. SET LANG=es), else the country DOS was set up for. */
    const char *env = getenv("LANG");
    if (env && *env)
        return env;
    __dpmi_regs r;
    memset(&r, 0, sizeof r);
    r.x.ax = 0x3800;              /* get country information */
    r.x.ds = __tb >> 4;           /* 34-byte buffer: the transfer buffer */
    r.x.dx = __tb & 15;
    __dpmi_int(0x21, &r);
    if (r.x.flags & 1)
        return NULL;
    for (size_t i = 0; i < sizeof spanish_countries / sizeof spanish_countries[0]; i++)
        if (r.x.bx == spanish_countries[i])
            return "es";
    /* The other languages with a translation; a country with several
     * (Belgium, Switzerland) is left to LANG and the menu. */
    static const struct { unsigned short country; const char *lang; } others[] = {
        { 55, "pt" }, { 351, "pt" }, { 33, "fr" }, { 352, "fr" }, { 2, "fr" },
        { 49, "de" }, { 43, "de" }, { 39, "it" }, { 31, "nl" }, { 48, "pl" }
    };
    for (size_t i = 0; i < sizeof others / sizeof others[0]; i++)
        if (r.x.bx == others[i].country)
            return others[i].lang;
    return "en";
}

const char *plat_base_dir(void)
{
    static char dir[260];
    if (!dir[0]) {
        /* argv[0] holds the full path of the running program. */
        const char *argv0 = __crt0_argv[0];
        size_t len = 0;
        for (size_t i = 0; argv0[i]; i++) {
            if (argv0[i] == '/' || argv0[i] == '\\' || argv0[i] == ':')
                len = i + 1;
        }
        if (len >= sizeof dir)
            len = 0;
        memcpy(dir, argv0, len);
        dir[len] = '\0';
    }
    return dir;
}

int plat_fullscreen(void)
{
    return -1;
}

void plat_set_fullscreen(bool on)
{
    (void)on;
}

const char *plat_save_dir(void)
{
    return plat_base_dir();
}

void plat_error(const char *message)
{
    printf("Frankie Jones 3D: %s\n", message);
}

/* UTF-8 text in the text screen's code page (437, whose letters 850
   shares): the Spanish ones, and "?" for anything else past ASCII. */
static void to_codepage(const char *s, char *out, size_t size)
{
    static const struct { unsigned char utf, dos; } map[] = {
        /* the second byte of C2 xx and C3 xx */
        { 0xA1, 0xAD }, { 0xBF, 0xA8 },                                   /* inverted ! ? */
        { 0xA1, 0xA0 }, { 0xA9, 0x82 }, { 0xAD, 0xA1 }, { 0xB3, 0xA2 },   /* a e i o acute */
        { 0xBA, 0xA3 }, { 0xB1, 0xA4 }, { 0x91, 0xA5 }, { 0xBC, 0x81 },   /* u, n, N, u uml */
        { 0x81, 'A' },  { 0x89, 0x90 }, { 0x8D, 'I' },  { 0x93, 'O' },    /* A E I O acute */
        { 0x9A, 'U' },  { 0x9C, 0x9A },                                   /* U, U uml */
    };
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && n + 1 < size; p++) {
        if (*p < 0x80) {
            out[n++] = (char)*p;
            continue;
        }
        unsigned char lead = *p, c = '?';
        if ((lead == 0xC2 || lead == 0xC3) && p[1]) {
            p++;
            size_t first = lead == 0xC2 ? 0 : 2, last = lead == 0xC2 ? 2 : sizeof map / sizeof map[0];
            for (size_t i = first; i < last; i++)
                if (map[i].utf == *p)
                    c = map[i].dos;
        } else {
            while ((p[1] & 0xC0) == 0x80)
                p++;
        }
        out[n++] = (char)c;
    }
    out[n] = '\0';
}

/* The text screen's colours (attribute bytes: foreground, background << 4)
   and what to write with them. Through conio: it scrolls, and keeps the cursor. */
enum { C_GRAY = 7, C_DARK = 8, C_GREEN = 10, C_CYAN = 11, C_RED = 12, C_YELLOW = 14, C_WHITE = 15,
       C_BROWN = 6, C_TEAL = 3, C_DRED = 4 };

static void out(int attr, const char *s)
{
    textattr(attr);
    cputs(s);
}

static void out_repeat(int attr, int ch, int count)
{
    textattr(attr);
    for (int i = 0; i < count; i++)
        putch(ch);
}

static void out_nl(void)
{
    textattr(C_GRAY);
    cputs("\r\n");
}

static void out_centered(int attr, const char *line, int width)
{
    out_repeat(C_GRAY, ' ', (width - (int)strlen(line)) / 2);
    out(attr, line);
}

/* --- the startup report ---------------------------------------------------------- */

static uint32_t boot_start_ms;

/* --- probing the hardware ------------------------------------------------------------ */

static int detect_mode;            /* plat_detect_mode */
static int probe_ok = -1;          /* -1 not decided, else 0 or 1 */
static bool probe_lock_left;       /* a probe never finished */
static char note_text[160];

static void detect_path(char *buf, size_t size, const char *name)
{
    snprintf(buf, size, "%s%s", plat_save_dir(), name);
}

void plat_detect_mode(int mode)
{
    detect_mode = mode;
}

bool plat_probe_hardware(void)
{
    if (probe_ok < 0) {
        char path[300];
        detect_path(path, sizeof path, "FJDETECT.LCK");
        FILE *f = fopen(path, "rb");
        probe_lock_left = f != NULL;
        if (f)
            fclose(f);
        if (detect_mode == 2)
            remove(path);
        probe_ok = detect_mode == 1 || getenv("FJ_NODETECT") ? 0
                 : (probe_lock_left && detect_mode != 2) ? 0 : 1;
    }
    return probe_ok == 1;
}

void plat_detect_log(const char *format, ...)
{
    char path[300];
    detect_path(path, sizeof path, "FJDETECT.LOG");
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    va_list ap;
    va_start(ap, format);
    vfprintf(f, format, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

void plat_detect_note(const char *text)
{
    to_codepage(text, note_text, sizeof note_text);
}

/* The lock file stands while the hardware is looked for, and until the game
   has opened what it found: a hang leaves it behind. */
static void lock_set(bool on)
{
    char path[300];
    detect_path(path, sizeof path, "FJDETECT.LCK");
    if (on) {
        FILE *f = fopen(path, "wb");
        if (f) {
            fputs("probing\n", f);
            fclose(f);
        }
    } else {
        remove(path);
    }
}

void plat_hardware_stop(void)
{
    static bool stopping;
    if (stopping)
        return;
    stopping = true;
    plat_sound_close();
    plat_music_close();
    stopping = false;
}

void plat_boot_line(const char *label, const char *value)
{
    char l[80], v[80];
    to_codepage(label, l, sizeof l);
    if (!value) { /* a heading: a rule with the words in it */
        int used = (int)strlen(l) + 5;
        out_nl();
        out_repeat(C_TEAL, 0xC4, 2);
        out(C_CYAN, " ");
        out(C_CYAN, l);
        out(C_CYAN, " ");
        out_repeat(C_TEAL, 0xC4, used < 64 ? 64 - used : 1);
        out_nl();
        return;
    }
    to_codepage(value, v, sizeof v);
    /* what was found is green, what was not is dim */
    int attr = strcmp(value, T(TXT_BOOT_NONE)) == 0 ? C_DARK
             : strcmp(value, T(TXT_BOOT_FOUND)) == 0 || strcmp(value, "OK") == 0 ? C_GREEN : C_WHITE;
    out(C_GRAY, "  ");
    out(C_GRAY, l);
    out_repeat(C_GRAY, ' ', 24 - (int)strlen(l) > 0 ? 24 - (int)strlen(l) : 1);
    out(C_DARK, "\xB3 ");
    /* a long value goes on to the next line, under itself */
    const int room = 79 - 28;
    char *rest = v;
    while ((int)strlen(rest) > room) {
        char *cut = rest + room;
        while (cut > rest && *cut != ' ')
            cut--;
        if (cut == rest)
            break;
        *cut = '\0';
        out(attr, rest);
        out_nl();
        out_repeat(C_GRAY, ' ', 26);
        out(C_DARK, "\xB3 ");
        rest = cut + 1;
    }
    out(attr, rest);
    out_nl();
}

/* The network, for the detect screen: an IPX driver loaded (the card shows only through its driver), the serial ports
   the BIOS found (the ones the null-modem link can use), and a note when there is less than 16 MB: network games run
   on the 8 MB every game needs (a PC with 8 MB has some 6.5 MB of it for the program), but a host with many players on
   the biggest levels is at the edge of it, so 16 MB is recommended for hosting. */
static void report_network(unsigned long total_kb)
{
    plat_boot_line(T(TXT_BOOT_NETWORK), net_ipx_available() ? T(TXT_BOOT_FOUND) : T(TXT_BOOT_NONE));
    static const unsigned short standard[4] = { 0x3F8, 0x2F8, 0x3E8, 0x2E8 };
    char ports[32] = "";
    for (int i = 0; i < 4; i++)
        if (_farpeekw(_dos_ds, 0x400 + 2 * i) == standard[i])
            snprintf(ports + strlen(ports), sizeof ports - strlen(ports), "%sCOM%d", ports[0] ? " " : "", i + 1);
    plat_boot_line(T(TXT_BOOT_SERIAL), ports[0] ? ports : T(TXT_BOOT_NONE));
    plat_detect_log("network: IPX driver %s, serial ports %s, %lu KB of memory", net_ipx_available() ? "found" : "not found",
                    ports[0] ? ports : "none", total_kb);
    if (total_kb < 12288) {
        char note[96];
        to_codepage(T(TXT_BOOT_NET_MEMORY), note, sizeof note);
        out(C_YELLOW, note);
        out_nl();
    }
}

static bool flag_changes(unsigned mask)
{
    unsigned before, after;
    __asm__ volatile("pushfl\n\tpopl %0\n\tmovl %0, %1\n\txorl %2, %1\n\tpushl %1\n\tpopfl\n\t"
                     "pushfl\n\tpopl %1\n\tpushl %0\n\tpopfl"
                     : "=&r"(before), "=&r"(after)
                     : "ir"(mask)
                     : "cc");
    return ((before ^ after) & mask) != 0;
}

static void cpuid(unsigned leaf, unsigned *a, unsigned *b, unsigned *c, unsigned *d)
{
    __asm__ volatile(".byte 0x0f, 0xa2" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "0"(leaf));
}

/* 3 for a 386, 4 a 486, 5 a Pentium, 6 and more the Pentium Pro and later. */
int plat_cpu_family(void)
{
    static int family;
    if (family)
        return family;
    if (!flag_changes(0x40000))
        return family = 3;
    if (!flag_changes(0x200000))
        return family = 4;
    unsigned a, b, c, d;
    cpuid(0, &a, &b, &c, &d);
    cpuid(1, &a, &b, &c, &d);
    family = (int)(a >> 8 & 15);
    return family < 4 ? 4 : family;
}

static void report_cpu(void)
{
    char text[96];
    bool fpu;
    if (!flag_changes(0x40000)) { /* no alignment check bit: a 386 */
        snprintf(text, sizeof text, "386");
        unsigned short sw = 0x5A5A;
        __asm__ volatile("fninit\n\tfnstsw %0" : "=m"(sw)::"memory");
        fpu = (sw & 0xFF) == 0;
    } else if (!flag_changes(0x200000)) { /* no CPUID: a 486 */
        snprintf(text, sizeof text, "486");
        unsigned short sw = 0x5A5A;
        __asm__ volatile("fninit\n\tfnstsw %0" : "=m"(sw)::"memory");
        fpu = (sw & 0xFF) == 0;
    } else {
        unsigned a, b, c, d;
        char vendor[13];
        cpuid(0, &a, &b, &c, &d);
        memcpy(vendor, &b, 4);
        memcpy(vendor + 4, &d, 4);
        memcpy(vendor + 8, &c, 4);
        vendor[12] = '\0';
        cpuid(1, &a, &b, &c, &d);
        unsigned family = a >> 8 & 15;
        fpu = (d & 1) != 0;
        if (family == 4)
            snprintf(text, sizeof text, "486 (%s)", vendor);
        else if (family == 5)
            snprintf(text, sizeof text, "Pentium (%s)", vendor);
        else
            snprintf(text, sizeof text, "x86 family %u (%s)", family, vendor);
    }
    plat_boot_line(T(TXT_BOOT_CPU), text);
    plat_boot_line(T(TXT_BOOT_FPU), fpu ? T(TXT_BOOT_FOUND) : T(TXT_BOOT_NONE));
}

static void report_video(void)
{
    char text[160];
    int n = snprintf(text, sizeof text, "VGA 320x200 320x240");
    bool any = false, all_linear = true;
    for (int res = RES_640X400; res <= RES_800X600; res++) {
        if (!plat_res_available(res))
            continue;
        int w, h;
        plat_res_size(res, &w, &h);
        n += snprintf(text + n, sizeof text - (size_t)n, any ? " %dx%d" : ", VESA %dx%d", w, h);
        any = true;
        all_linear = all_linear && vesa[res].lfb;
    }
    if (any)
        snprintf(text + n, sizeof text - (size_t)n, all_linear ? " (LFB)" : " (banked)");
    plat_boot_line(T(TXT_BOOT_VIDEO), text);
}

static void report_sound(void)
{
    plat_sound_caps_t list[8];
    int n = plat_sound_detect(list, 8);
    char text[160] = "";
    for (int i = 0; i < n; i++) {
        size_t len = strlen(text);
        snprintf(text + len, sizeof text - len, "%s%s", i ? ", " : "", list[i].name[0] ? list[i].name : "?");
    }
    plat_boot_line(T(TXT_BOOT_SOUND), n ? text : plat_probe_hardware() ? T(TXT_BOOT_NONE) : T(TXT_BOOT_SKIPPED));
    for (int i = 0; i < n; i++)
        plat_detect_log("sound card %d: %s", list[i].id, list[i].name);
}

static void report_music(void)
{
    static const struct { int device; const char *name; } devices[] = {
        { MUS_AWE32, "AWE32" }, { MUS_GUS, "GUS" }, { MUS_OPL3, "OPL3" },
        { MUS_OPL2, "OPL2" }, { MUS_MPU401, "MPU-401" }, { MUS_OPL3LPT, "OPL3LPT" },
        { MUS_OPL2LPT, "OPL2LPT" },
    };
    char text[160] = "";
    bool opl = false; /* an OPL3 is an OPL2 too: just the better one is named */
    for (size_t i = 0; i < sizeof devices / sizeof devices[0]; i++) {
        int d = devices[i].device;
        if (d == MUS_OPL2 && opl)
            continue;
        if (!plat_music_available(d))
            continue;
        opl = opl || d == MUS_OPL3;
        size_t len = strlen(text);
        snprintf(text + len, sizeof text - len, "%s%s", len ? ", " : "", devices[i].name);
    }
    plat_boot_line(T(TXT_BOOT_MUSIC), text[0] ? text : plat_probe_hardware() ? T(TXT_BOOT_NONE) : T(TXT_BOOT_SKIPPED));
    plat_detect_log("music: %s", text[0] ? text : "none");
}

void plat_boot_hardware(void)
{
    ScreenClear();
    ScreenSetCursor(0, 0);
    {
        static const char name[] = " F R A N K I E   J O N E S   3 D ";
        out_repeat(C_BROWN, 0xCD, 3);
        out(C_YELLOW, name);
        out_repeat(C_BROWN, 0xCD, 79 - 3 - (int)strlen(name));
    }
    out_nl();
    boot_start_ms = plat_ticks_ms();
    {
        char path[300];
        detect_path(path, sizeof path, "FJDETECT.LOG");
        FILE *f = fopen(path, "w"); /* a new log */
        if (f)
            fclose(f);
    }
    const bool probing = plat_probe_hardware();
    plat_detect_log("probing hardware: %s (mode %d, lock file %s)", probing ? "yes" : "no", detect_mode,
                    probe_lock_left ? "left over" : "none");
    if (probing)
        lock_set(true);
    plat_boot_line(T(TXT_BOOT_DETECT), NULL);
    if (!probing && probe_lock_left && detect_mode != 1)
        out(C_YELLOW, T(TXT_BOOT_SAFE)), out_nl();
    /* Looked for once, here: what asks later is told what was found. */
    report_cpu();
    unsigned long used, free_kb;
    plat_memory(&used, &free_kb);
    char text[96];
    snprintf(text, sizeof text, T(TXT_BOOT_MEMORY_FMT), (unsigned)free_kb, (unsigned)used);
    plat_boot_line(T(TXT_BOOT_MEMORY), text);
    plat_boot_line(T(TXT_BOOT_MOUSE), mouse_found ? T(TXT_BOOT_FOUND) : T(TXT_BOOT_NONE));
    report_video();
    bool voodoo = false;
#ifdef FJ_HW
    voodoo = voodoo_available();
#endif
    plat_boot_line(T(TXT_BOOT_3D), voodoo ? "3dfx Voodoo" : T(TXT_BOOT_NONE));
    report_sound();
    report_music();
    report_network(used + free_kb);
}


void plat_boot_end(void)
{
    if (plat_probe_hardware()) {
        lock_set(false);
        plat_detect_log("done: the lock file is gone");
    }
    /* Long enough to read, unless a key says it was. */
    for (int k = 0; k < KEY_COUNT; k++)
        tapped[k] = false;
    while (plat_ticks_ms() - boot_start_ms < 2500) {
        bool key = false;
        for (int k = 0; k < KEY_COUNT; k++)
            key = key || tapped[k];
        if (key)
            break;
        delay(20);
    }
    for (int k = 0; k < KEY_COUNT; k++)
        tapped[k] = false;
}

/* One line of the big title: the solid 8s of the font in `bright`, the rim
   characters round them in `rim`, so each letter looks lit from the front. */
static void out_shaded(int bright, int rim, const char *line, int pad)
{
    out_repeat(C_GRAY, ' ', pad);
    char run[80];
    while (*line) {
        int solid = *line == '8', n = 0;
        while (line[n] && (line[n] == '8') == solid && n < 79) {
            run[n] = line[n];
            n++;
        }
        run[n] = 0;
        out(solid ? bright : rim, run);
        line += n;
    }
}

void plat_goodbye(const char *thanks, const char *credits)
{
    char t[80], c[80];
    to_codepage(thanks, t, sizeof t);
    to_codepage(credits, c, sizeof c);
    out_nl();
    /* The title in Colossal letters (src/platform/dos_banner.c), fire from the
       top down: yellow, orange, red, dark red, across both lines. */
    static const struct { int bright, rim; } fire[] = {
        { C_WHITE, C_YELLOW }, { C_YELLOW, C_BROWN }, { C_YELLOW, C_BROWN }, { C_YELLOW, C_BROWN },
        { C_BROWN, C_DRED },  { C_BROWN, C_DRED },  { C_RED, C_DRED },     { C_RED, C_DRED },
        { C_RED, C_DRED },    { C_RED, C_DRED },    { C_RED, C_DRED },     { C_DRED, C_DARK },
        { C_DRED, C_DARK },   { C_DRED, C_DARK },   { C_DRED, C_DARK },    { C_DRED, C_DARK },
        { C_DRED, C_DARK },   { C_DRED, C_DARK },   { C_DRED, C_DARK },
    };
    int row = 0;
    for (int which = 0; which < 2; which++) {
        int rows, width = 0;
        const char *const *lines = dos_banner(which, &rows);
        for (int r = 0; r < rows; r++)
            if ((int)strlen(lines[r]) > width)
                width = (int)strlen(lines[r]);
        for (int r = 0; r < rows; r++, row++) {
            int k = row < (int)(sizeof fire / sizeof fire[0]) ? row : (int)(sizeof fire / sizeof fire[0]) - 1;
            out_shaded(fire[k].bright, fire[k].rim, lines[r], (80 - width) / 2);
            out_nl();
        }
    }
    out_nl();
    out_centered(C_WHITE, t, 80);
    out_nl();
    out_centered(C_GRAY, c, 80);
    out_nl();
    if (note_text[0]) {
        out_centered(C_YELLOW, note_text, 80);
        out_nl();
    }
    textattr(C_GRAY);
}

void plat_poll(void)
{
    /* Input arrives asynchronously through kbd_handler: here the taps the
       game has been told of are forgotten. */
    for (int k = 0; k < KEY_COUNT; k++)
        if (seen[k]) {
            seen[k] = false;
            tapped[k] = false;
        }
}

bool plat_quit_requested(void)
{
    return false;
}

bool plat_key_down(int key)
{
    if (key <= 0 || key >= KEY_COUNT)
        return false;
    if (tapped[key])
        seen[key] = true;
    return keys[key] || tapped[key];
}

void plat_set_palette(const gfx_color palette[256])
{
    /* Uploaded during the next retrace, in plat_present. */
    memcpy(pending_palette, palette, sizeof pending_palette);
    palette_dirty = true;
}

static void wait_vretrace(void)
{
    while (inportb(VGA_STATUS) & VGA_VRETRACE)
        ;
    while (!(inportb(VGA_STATUS) & VGA_VRETRACE))
        ;
}

/* Copies n bytes to video memory offset `at` through the 64 KB window,
   switching banks as needed. */
static void bank_put(const uint8_t *src, uint32_t at, uint32_t n)
{
    const vesa_mode_t *v = cur_vesa;
    while (n > 0) {
        uint32_t bank = at / v->gran, start = bank * v->gran;
        if (bank != cur_bank) {
            __dpmi_regs r;
            memset(&r, 0, sizeof r);
            r.x.ax = 0x4F05; /* window A to bank */
            r.x.dx = (unsigned short)bank;
            __dpmi_int(0x10, &r);
            cur_bank = bank;
        }
        uint32_t chunk = start + v->win_size - at;
        if (chunk > n)
            chunk = n;
        dosmemput(src, chunk, v->win_addr + (at - start));
        src += chunk;
        at += chunk;
        n -= chunk;
    }
}

/* Mode X: each plane holds every fourth pixel. */
static void present_mode_x(const uint8_t *fb, int w, int h, unsigned at)
{
    static uint8_t plane[320 * 240 / 4];
    int n = w * h / 4;
    for (int p = 0; p < 4; p++) {
        const uint8_t *src = fb + p;
        for (int i = 0; i < n; i++, src += 4)
            plane[i] = *src;
        outportw(0x3C4, (uint16_t)(0x0100 << p | 0x02)); /* map mask: plane p */
        dosmemput(plane, (size_t)n, VGA_MEMORY + at);
    }
}

void plat_set_vsync(bool on)
{
    vsync = on;
}

uint32_t plat_free_kb(void)
{
    return (uint32_t)(_go32_dpmi_remaining_physical_memory() / 1024);
}

void plat_sleep_ms(uint32_t ms)
{
    (void)ms; /* nobody else wants the time: the caller keeps asking */
}

/* Copies the frame to offset `off` of segment `sel` (video memory). */
static void vram_copy(const uint8_t *src, int sel, unsigned off, size_t n)
{
#ifdef __i586__
    /* A Pentium: 8 bytes a write through the FPU, instead of 4. Loading and
       storing a 64-bit integer keeps every bit of it. */
    size_t turns = n / 8;
    if (turns && !(n % 8)) {
        __asm__ __volatile__("movw %w3, %%fs\n"
                             "1:\tfildll (%0)\n\t"
                             "fistpll %%fs:(%1)\n\t"
                             "addl $8, %0\n\t"
                             "addl $8, %1\n\t"
                             "decl %2\n\t"
                             "jnz 1b"
                             : "+r"(src), "+r"(off), "+r"(turns)
                             : "r"(sel)
                             : "memory", "cc");
        return;
    }
#endif
    movedata(_my_ds(), (unsigned)src, sel, off, n);
}

static void upload_palette(void)
{
    outportb(VGA_DAC_WRITE, 0);
    for (int i = 0; i < 256; i++) {
        outportb(VGA_DAC_DATA, pending_palette[i].r >> 2);
        outportb(VGA_DAC_DATA, pending_palette[i].g >> 2);
        outportb(VGA_DAC_DATA, pending_palette[i].b >> 2);
    }
    palette_dirty = false;
}

/* The frame into page `page` of the screen. */
static void copy_frame(const uint8_t *framebuffer, int w, int h, int page)
{
    if (resolution == RES_320X200) {
        vram_copy(framebuffer, _dos_ds, VGA_MEMORY, SCREEN_W * SCREEN_H);
    } else if (resolution == RES_320X240) {
        present_mode_x(framebuffer, w, h, page ? MODEX_PAGE : 0);
    } else if (cur_vesa && lfb_sel >= 0) {
        const unsigned at = page ? flip_bytes : 0;
        if (cur_vesa->pitch == w)
            vram_copy(framebuffer, lfb_sel, at, (size_t)w * h);
        else
            for (int y = 0; y < h; y++)
                vram_copy(framebuffer + y * w, lfb_sel, at + (unsigned)(y * cur_vesa->pitch), (size_t)w);
    } else if (cur_vesa) {
        const uint32_t at = page ? flip_bytes : 0;
        if (cur_vesa->pitch == w)
            bank_put(framebuffer, at, (uint32_t)w * h);
        else
            for (int y = 0; y < h; y++)
                bank_put(framebuffer + y * w, at + (uint32_t)y * cur_vesa->pitch, (uint32_t)w);
    }
}

void plat_present(const uint8_t *framebuffer, int w, int h)
{
#ifdef FJ_HW
    if (hw_on()) {
        /* A menu's box dims the 3D view where nothing was drawn over it when
           the box was: what is drawn later (its text) is not to be dimmed too. */
        if (gfx_dimmed && gfx_dim_plane) {
            const int view = w * (r_view_h < h ? r_view_h : h);
            for (int i = 0; i < view; i++)
                if (gfx_dim_plane[i] && framebuffer[i] != GPU_KEY_COLOR)
                    gfx_dim_plane[i] = 0;
        }
        voodoo_present(framebuffer, w, h, pending_palette, r_view_h < h ? r_view_h : h,
                       gfx_dimmed ? gfx_dim_plane : NULL, GPU_KEY_COLOR, vsync);
        return;
    }
#endif
    int rw, rh;
    plat_res_size(resolution, &rw, &rh);

    /* With a second page (and the retrace to keep to): drawn on the page that is not
       shown, which is then shown. The flip happens by itself at the next retrace, so the
       game goes on; before the page is drawn on again, that retrace must have come. */
    const bool paged = flip_pages == 2 && (vsync || flip_page != 0);
    if (paged && w == rw && h == rh) {
        if (flip_pending && uclock() - flip_at < UCLOCKS_PER_SEC / 50)
            wait_vretrace();
        flip_pending = false;
        const int target = vsync ? flip_page ^ 1 : 0; /* vsync off: back to the first page */
        copy_frame(framebuffer, w, h, target);
        if (show_page(target)) {
            flip_page = target;
            if (palette_dirty) { /* changes with the picture, not before it */
                wait_vretrace();
                upload_palette();
            } else {
                flip_pending = true;
                flip_at = uclock();
            }
        } else { /* the card can't: one page from now on, and the first shown again */
            flip_pages = 1;
            flip_page = 0;
            show_page(0);
        }
        return;
    }

    /* A new palette still waits for the retrace, or it would flicker. */
    if (vsync || palette_dirty)
        wait_vretrace();
    if (palette_dirty)
        upload_palette();
    if (w != rw || h != rh)
        return; /* drawn for another mode: wait for the next frame */
    copy_frame(framebuffer, w, h, 0);
}

uint32_t plat_ticks_ms(void)
{
    return (uint32_t)(uclock() * 1000 / UCLOCKS_PER_SEC);
}
