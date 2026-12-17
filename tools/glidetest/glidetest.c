/* A small program to tell whether a 3dfx card (real or emulated) is the
   trouble when the game stops at start-up: it does what the game does, one
   step at a time, and writes each step to GLIDETST.TXT before taking it (so
   the last line says where it stopped).

     GLIDETST [VOODOO1.DXE | VOODOO2.DXE | VOODOO3.DXE | VOODOO4.DXE] [-raw]

   It finds the card on the PCI bus, shows the card's registers and the
   address they are at, then loads the Glide driver and opens a 640x480 window,
   fills it red, and closes it. -raw stops after the register check, with no
   driver at all: if that part is fine and the driver stops, it is the driver
   (or its use of the card); if even that stops, it is the card. */
#include <dlfcn.h>
#include <dpmi.h>
#include <crt0.h>
#include <go32.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/farptr.h>
#include <sys/nearptr.h>
#include <time.h>
#include <sys/dxe.h>
#include <unistd.h>

/* What the driver takes from the program, as in the game. */
#define NEEDS(X) X(___dj_assert) X(___dj_stdout) X(___dj_stderr) X(___djgpp_base_address) \
    X(___djgpp_nearptr_disable) X(___djgpp_nearptr_enable) X(___dpmi_free_physical_address_mapping) \
    X(___dpmi_physical_address_mapping) X(__crt0_startup_flags) X(_atof) X(_atoi) X(_atol) X(_clock) X(_exit) \
    X(_fclose) X(_fflush) X(_fgetc) X(_fgets) X(_fopen) X(_fprintf) X(_fread) X(_free) X(_fwrite) X(_getc) \
    X(_getenv) X(_int86) X(_malloc) X(_memcpy) X(_memset) X(_pow) X(_printf) X(_putenv) X(_puts) X(_sprintf) \
    X(_sscanf) X(_strcat) X(_strcmp) X(_strcpy) X(_strncat) X(_strncmp) X(_strncpy) X(_strtok) X(_strtoul) \
    X(_usleep) X(_vfprintf) X(_vsprintf) \
    X(_longjmp) X(_setjmp) X(_signal) X(_strlen)
#define DECLARE(s) extern_asm(s);
NEEDS(DECLARE)
#define EXPORT(s) DXE_EXPORT_ASM(s)
DXE_EXPORT_TABLE_AUTO(glide_needs)
NEEDS(EXPORT)
DXE_EXPORT_END

static FILE *log_file;

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#include <stdarg.h>
static void say(const char *fmt, ...)
{
    char line[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    printf("%s\n", line);
    if (log_file) {
        fprintf(log_file, "%s\n", line);
        fflush(log_file);
        fsync(fileno(log_file)); /* so it is on the disk if the machine stops */
    }
}

static unsigned pci_read(int bus_dev_fn, int reg)
{
    __dpmi_regs r;
    memset(&r, 0, sizeof r);
    r.x.ax = 0xB10A; /* read configuration dword */
    r.x.bx = bus_dev_fn;
    r.x.di = reg;
    __dpmi_int(0x1A, &r);
    return r.d.ecx;
}

static int find_card(unsigned short *device)
{
    static const unsigned short ids[] = { 1, 2, 3, 5, 9 };
    for (size_t i = 0; i < sizeof ids / sizeof ids[0]; i++) {
        __dpmi_regs r;
        memset(&r, 0, sizeof r);
        r.x.ax = 0xB102;
        r.x.cx = ids[i];
        r.x.dx = 0x121A;
        if (__dpmi_int(0x1A, &r) == 0 && !(r.x.flags & 1) && r.h.ah == 0) {
            *device = ids[i];
            return r.x.bx;
        }
    }
    return -1;
}

typedef void (*fn_void)(void);
typedef void (*fn_int)(int);
typedef uint32_t (*fn_open)(uint32_t, int, int, int, int, int, int);
typedef int (*fn_close)(uint32_t);
typedef void (*fn_clear)(uint32_t, uint32_t, uint16_t);
typedef void (*fn_swap)(int);

int main(int argc, char **argv)
{
    const char *file = NULL;
    int raw = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-raw"))
            raw = 1;
        else
            file = argv[i];
    }
    log_file = fopen("GLIDETST.TXT", "w");
    say("glidetest: start");

    unsigned short dev = 0;
    int where = find_card(&dev);
    if (where < 0) {
        say("no 3dfx card on the PCI bus");
        return 1;
    }
    unsigned id = pci_read(where, 0), cmd = pci_read(where, 4), bar0 = pci_read(where, 0x10);
    say("card: PCI %02X:%02X.%d device %04X vendor %04X, command %04X, BAR0 %08X", where >> 8,
        (where >> 3) & 31, where & 7, id >> 16, id & 0xFFFF, cmd & 0xFFFF, bar0);

    /* The registers: the card's first memory area, mapped for the program. */
    uint32_t base = bar0 & ~0xFu;
    __dpmi_meminfo m;
    m.address = base;
    m.size = 0x400000;
    say("mapping %08lX (4 MB)", (unsigned long)base);
    if (__dpmi_physical_address_mapping(&m) != 0) {
        say("the mapping failed");
    } else {
        __djgpp_nearptr_enable();
        volatile uint32_t *regs = (volatile uint32_t *)(m.address + __djgpp_conventional_base);
        say("reading the status register");
        uint32_t status = regs[0];
        say("status = %08lX (FIFO room %lu, busy bit %lX)", (unsigned long)status, (unsigned long)(status & 63), (unsigned long)((status >> 7) & 1));
        say("reading it 1000 times");
        uint32_t last = 0;
        clock_t t0 = clock();
        for (int i = 0; i < 1000; i++)
            last = regs[0];
        say("1000 reads took %ld ms, last %08lX", (long)((clock() - t0) * 1000 / CLOCKS_PER_SEC), (unsigned long)last);
        __djgpp_nearptr_disable();
    }
    if (raw) {
        say("-raw: stopping here, no driver");
        return 0;
    }

    char path[100];
    if (!file)
        file = dev == 1 ? "VOODOO1.DXE" : dev == 2 ? "VOODOO2.DXE" : dev == 9 ? "VOODOO4.DXE" : "VOODOO3.DXE";
    snprintf(path, sizeof path, "GLIDE/%s", file);
    _crt0_startup_flags |= _CRT0_FLAG_NONMOVE_SBRK;
    say("loading %s", path);
    void *drv = dlopen(path, RTLD_GLOBAL);
    if (!drv) {
        say("dlopen failed: %s", dlerror());
        return 1;
    }
    fn_void init = (fn_void)dlsym(drv, "_grGlideInit"), shutdown = (fn_void)dlsym(drv, "_grGlideShutdown");
    fn_int select = (fn_int)dlsym(drv, "_grSstSelect");
    fn_open open_win = (fn_open)dlsym(drv, "_grSstWinOpen");
    fn_close close_win = (fn_close)dlsym(drv, "_grSstWinClose");
    fn_clear clear = (fn_clear)dlsym(drv, "_grBufferClear");
    fn_swap swap = (fn_swap)dlsym(drv, "_grBufferSwap");
    if (!init || !shutdown || !select || !open_win || !close_win || !clear || !swap) {
        say("the driver misses a function");
        return 1;
    }
    say("grGlideInit ...");
    init();
    say("grGlideInit returned");
    say("grSstSelect(0) ...");
    select(0);
    say("grSstWinOpen 640x480 ...");
    uint32_t ctx = open_win(0, 7, 0, 1, 0, 2, 1);
    say("grSstWinOpen returned %08lX", (unsigned long)ctx);
    if (ctx) {
        for (int i = 0; i < 120; i++) {
            clear(0x0000FF, 0, 0xFFFF); /* red, in the ABGR the game uses */
            swap(1);
        }
        say("120 red frames drawn");
        say("grSstWinClose ...");
        close_win(ctx);
    }
    say("grGlideShutdown ...");
    shutdown();
    say("glidetest: done, all steps passed");
    return 0;
}
