/*
 * MS-DOS backend (DJGPP, 32-bit protected mode via DPMI).
 *
 * Video is VGA mode 13h: the framebuffer is copied to 0xA0000 during vertical
 * retrace. The palette goes to the VGA DAC (6 bits per channel). The keyboard
 * is read by our own INT 9 handler so we see key releases and the BIOS key
 * buffer never fills up.
 */

#include "platform.h"

#include <crt0.h>
#include <dpmi.h>
#include <go32.h>
#include <pc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/movedata.h>
#include <time.h>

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
static _go32_dpmi_seginfo old_kbd_handler, new_kbd_handler;
static bool kbd_installed;
static bool video_set;

static gfx_color pending_palette[256];
static bool palette_dirty;

static void kbd_handler(void)
{
    uint8_t sc = inportb(KBD_DATA);
    /* 0xE0 prefixes extended keys; ignoring it folds them onto the keypad. */
    if (sc != 0xE0)
        keys[sc & 0x7F] = (sc & 0x80) == 0;
    outportb(PIC1_COMMAND, PIC_EOI);
}

static void set_video_mode(int mode)
{
    __dpmi_regs r;
    memset(&r, 0, sizeof r);
    r.x.ax = (unsigned short)mode;
    __dpmi_int(0x10, &r);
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

    set_video_mode(0x13);
    video_set = true;

    uclock(); /* the first call reprograms the PIT; do it before timing starts */
    return true;
}

void plat_shutdown(void)
{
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

void plat_poll(void)
{
    /* Input arrives asynchronously through kbd_handler. */
}

bool plat_quit_requested(void)
{
    return false;
}

bool plat_key_down(int key)
{
    return key > 0 && key < KEY_COUNT && keys[key];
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

void plat_present(const uint8_t *framebuffer)
{
    wait_vretrace();

    if (palette_dirty) {
        outportb(VGA_DAC_WRITE, 0);
        for (int i = 0; i < 256; i++) {
            outportb(VGA_DAC_DATA, pending_palette[i].r >> 2);
            outportb(VGA_DAC_DATA, pending_palette[i].g >> 2);
            outportb(VGA_DAC_DATA, pending_palette[i].b >> 2);
        }
        palette_dirty = false;
    }

    dosmemput(framebuffer, SCREEN_W * SCREEN_H, VGA_MEMORY);
}

uint32_t plat_ticks_ms(void)
{
    return (uint32_t)(uclock() * 1000 / UCLOCKS_PER_SEC);
}
