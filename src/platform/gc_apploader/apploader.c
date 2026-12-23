/*
 * The boot loader of the GameCube disc (tools/make_gcm.py puts it there): the console's firmware loads it
 * to 0x81200000 and asks it, piece by piece, what to read off the disc; it asks for the program's header
 * and then its sections. Written from the public descriptions of the interface (Yet Another GameCube
 * Documentation); no code of Nintendo's or of anyone else's.
 */

typedef unsigned int u32;

typedef void (*report_fn)(const char *, ...);

struct dol {
    u32 offset[18], address[18], size[18]; /* 7 of code, then 11 of data */
    u32 bss, bss_size, entry;
    u32 pad[7];
};

static struct dol header __attribute__((aligned(32)));
static u32 disc_header[8] __attribute__((aligned(32)));
static u32 dol_offset;
static int step;

static void init(report_fn report)
{
    (void)report;
    step = 0;
}

/* 1: read `size` bytes at `offset` of the disc to `dst`, then ask again; 0: nothing more. */
static int next(void **dst, u32 *size, u32 *offset)
{
    if (step == 0) { /* where the program is (the disc header's 0x420) */
        *dst = disc_header;
        *size = sizeof disc_header;
        *offset = 0x420;
        step = 1;
        return 1;
    }
    if (step == 1) {
        dol_offset = disc_header[0];
        *dst = &header;
        *size = sizeof header;
        *offset = dol_offset;
        step = 2;
        return 1;
    }
    for (int i = step - 2; i < 18; i++) {
        if (!header.size[i])
            continue;
        *dst = (void *)header.address[i];
        *size = (header.size[i] + 31) & ~31u;
        *offset = dol_offset + header.offset[i];
        step = i + 3;
        return 1;
    }
    return 0;
}

static void *finish(void)
{
    return (void *)header.entry;
}

__attribute__((section(".entry"))) void apploader_entry(void (**out_init)(report_fn),
                                                         int (**out_next)(void **, u32 *, u32 *),
                                                         void *(**out_finish)(void))
{
    *out_init = init;
    *out_next = next;
    *out_finish = finish;
}
