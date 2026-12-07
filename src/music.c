/* MIDI songs: parsing and sequencing (see music.h). */

#include "music.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pak.h"
#include "platform.h"

typedef struct {
    uint32_t time; /* microseconds from the start of the song */
    uint8_t status, data1, data2, pad;
} mevent_t;

/* The song playing. Everything here is read by music_advance(), which can
   run on another thread or in an interrupt: change it only under
   plat_music_lock(). */
static mevent_t *events;
static uint32_t numevents, length_us;
static uint32_t pos, now_us;
static bool playing;
static uint8_t chvol[16];   /* channel volume as the song set it */
static uint8_t master = 12; /* MUSIC_VOLUME_MAX = full */

static char current[32];
static music_device chosen = MUS_AUTO, opened = MUS_NONE;

/* --- parsing ------------------------------------------------------------------------- */

typedef struct {
    uint32_t tick;
    uint16_t track; /* events at the same tick keep their track order */
    uint32_t order;
    uint8_t status, data1, data2;
    uint32_t tempo; /* for tempo events (status 0xFF) */
} raw_t;

static uint32_t read_var(const uint8_t **p, const uint8_t *end)
{
    uint32_t v = 0;
    for (int i = 0; i < 4 && *p < end; i++) {
        uint8_t b = *(*p)++;
        v = (v << 7) | (b & 0x7F);
        if (!(b & 0x80))
            break;
    }
    return v;
}

static int cmp_raw(const void *a, const void *b)
{
    const raw_t *x = a, *y = b;
    if (x->tick != y->tick)
        return x->tick < y->tick ? -1 : 1;
    /* Tempo first, then note-offs before anything else at the same time. */
    int px = x->status == 0xFF ? 0 : (x->status & 0xF0) == 0x80 ? 1 : 2;
    int py = y->status == 0xFF ? 0 : (y->status & 0xF0) == 0x80 ? 1 : 2;
    if (px != py)
        return px - py;
    if (x->track != y->track)
        return x->track - y->track;
    return x->order < y->order ? -1 : x->order > y->order;
}

/* Parses a Standard MIDI File (format 0 or 1) into events with times in
   microseconds. Returns false if it isn't one. */
static bool parse_midi(const uint8_t *data, uint32_t size, mevent_t **out, uint32_t *count,
                       uint32_t *length)
{
    const uint8_t *p = data, *end = data + size;
    if (size < 14 || memcmp(p, "MThd", 4) != 0)
        return false;
    unsigned ntracks = (unsigned)(p[10] << 8 | p[11]);
    unsigned division = (unsigned)(p[12] << 8 | p[13]);
    if (division == 0 || (division & 0x8000))
        return false; /* SMPTE time isn't used by any song here */
    p += 8 + (p[4] << 24 | p[5] << 16 | p[6] << 8 | p[7]);

    raw_t *raw = NULL;
    uint32_t nraw = 0, cap = 0, last_tick = 0;
    for (unsigned t = 0; t < ntracks && end - p >= 8; t++) {
        uint32_t len = (uint32_t)(p[4] << 24 | p[5] << 16 | p[6] << 8 | p[7]);
        bool is_track = memcmp(p, "MTrk", 4) == 0;
        p += 8;
        if (len > (uint32_t)(end - p))
            len = (uint32_t)(end - p);
        const uint8_t *q = p, *tend = p + len;
        p += len;
        if (!is_track)
            continue;
        uint32_t tick = 0;
        uint8_t running = 0;
        while (q < tend) {
            tick += read_var(&q, tend);
            if (q >= tend)
                break;
            uint8_t st = *q;
            if (st & 0x80)
                q++;
            else
                st = running;
            raw_t ev = { tick, (uint16_t)t, nraw, st, 0, 0, 0 };
            if (st == 0xFF) {
                if (q >= tend)
                    break;
                uint8_t type = *q++;
                uint32_t n = read_var(&q, tend);
                if (n > (uint32_t)(tend - q))
                    break;
                if (type == 0x51 && n == 3)
                    ev.tempo = (uint32_t)(q[0] << 16 | q[1] << 8 | q[2]);
                else
                    st = 0; /* other meta events are dropped */
                q += n;
                if (type == 0x2F)
                    break;
            } else if (st == 0xF0 || st == 0xF7) {
                uint32_t n = read_var(&q, tend);
                q += n <= (uint32_t)(tend - q) ? n : (uint32_t)(tend - q);
                st = 0;
            } else if (st >= 0x80) {
                running = st;
                unsigned kind = st & 0xF0;
                int n = (kind == 0xC0 || kind == 0xD0) ? 1 : 2;
                if (tend - q < n)
                    break;
                ev.data1 = q[0] & 0x7F;
                ev.data2 = n == 2 ? q[1] & 0x7F : 0;
                q += n;
                if (kind == 0xA0 || kind == 0xD0)
                    st = 0; /* aftertouch: not used */
                else if (kind == 0x90 && ev.data2 == 0) {
                    ev.status = (uint8_t)(0x80 | (st & 15)); /* note-on 0 = note-off */
                    st = ev.status;
                }
            } else {
                break; /* running status without a status: broken */
            }
            if (!st)
                continue;
            ev.status = st;
            if (nraw == cap) {
                cap = cap ? cap * 2 : 1024;
                raw_t *grown = realloc(raw, cap * sizeof *raw);
                if (!grown) {
                    free(raw);
                    return false;
                }
                raw = grown;
            }
            raw[nraw++] = ev;
        }
        if (tick > last_tick)
            last_tick = tick;
    }
    if (nraw)
        qsort(raw, nraw, sizeof *raw, cmp_raw);

    mevent_t *ev = malloc((nraw ? nraw : 1) * sizeof *ev);
    if (!ev) {
        free(raw);
        return false;
    }
    /* Ticks to microseconds, following the tempo changes. */
    uint32_t tempo = 500000, n = 0, prev_tick = 0;
    double us = 0;
    for (uint32_t i = 0; i < nraw; i++) {
        us += (double)(raw[i].tick - prev_tick) * tempo / division;
        prev_tick = raw[i].tick;
        if (raw[i].status == 0xFF) {
            tempo = raw[i].tempo ? raw[i].tempo : tempo;
            continue;
        }
        ev[n++] = (mevent_t){ (uint32_t)us, raw[i].status, raw[i].data1, raw[i].data2, 0 };
    }
    us += (double)(last_tick - prev_tick) * tempo / division;
    free(raw);
    *out = ev;
    *count = n;
    *length = (uint32_t)us;
    return true;
}

/* --- sequencing ---------------------------------------------------------------------- */

static uint8_t scaled_volume(int ch)
{
    /* Roughly even steps in loudness. */
    static const uint8_t curve[MUSIC_VOLUME_MAX + 1] = {
        0, 20, 31, 41, 50, 58, 66, 73, 80, 87, 94, 100, 106, 112, 118, 127
    };
    return (uint8_t)(chvol[ch] * curve[master] / 127);
}

/* Silences everything and puts the channels back to their defaults. */
static void reset_channels(void)
{
    for (int ch = 0; ch < 16; ch++) {
        plat_music_send((uint8_t)(0xB0 | ch), 123, 0); /* all notes off */
        plat_music_send((uint8_t)(0xB0 | ch), 120, 0); /* all sound off */
        plat_music_send((uint8_t)(0xB0 | ch), 121, 0); /* reset controllers */
        plat_music_send((uint8_t)(0xE0 | ch), 0, 64);  /* pitch bend centred */
        plat_music_send((uint8_t)(0xB0 | ch), 10, 64);
        chvol[ch] = 100;
        plat_music_send((uint8_t)(0xB0 | ch), 7, scaled_volume(ch));
    }
}

static void send(const mevent_t *e)
{
    uint8_t kind = e->status & 0xF0, ch = e->status & 15;
    if (kind == 0xB0 && e->data1 == 7) {
        chvol[ch] = e->data2;
        plat_music_send(e->status, 7, scaled_volume(ch));
        return;
    }
    if (kind == 0x90 && master == 0)
        return;
    plat_music_send(e->status, e->data1, e->data2);
}

void music_advance(uint32_t us)
{
    if (!playing || !numevents)
        return;
    now_us += us;
    for (;;) {
        while (pos < numevents && events[pos].time <= now_us)
            send(&events[pos++]);
        if (now_us < length_us)
            break;
        /* The end: start again, carrying the time past the end over. */
        for (int ch = 0; ch < 16; ch++)
            plat_music_send((uint8_t)(0xB0 | ch), 123, 0);
        now_us -= length_us;
        pos = 0;
        if (length_us == 0)
            break;
    }
}

/* --- control ------------------------------------------------------------------------- */

static bool open_device(music_device d)
{
    static const music_device order[] = { MUS_AWE32, MUS_MIDI, MUS_SOUNDFONT, MUS_OPL3, MUS_OPL2 };
    opened = MUS_NONE;
    if (d == MUS_NONE)
        return false;
    if (d != MUS_AUTO) {
        if (plat_music_open(d))
            opened = d;
    } else {
        for (size_t i = 0; i < sizeof order / sizeof order[0] && opened == MUS_NONE; i++)
            if (plat_music_available(order[i]) && plat_music_open(order[i]))
                opened = order[i];
    }
    if (opened == MUS_NONE)
        return false;
    plat_music_lock();
    reset_channels();
    plat_music_unlock();
    return true;
}

void music_init(music_device device, int volume)
{
    master = (uint8_t)(volume < 0 ? 0 : volume > MUSIC_VOLUME_MAX ? MUSIC_VOLUME_MAX : volume);
    chosen = device;
    open_device(device);
    /* A song asked for before the device was open starts now. */
    if (current[0]) {
        char song[sizeof current];
        snprintf(song, sizeof song, "%s", current);
        current[0] = '\0';
        music_play(song);
    }
}

static void free_song(void)
{
    plat_music_lock();
    mevent_t *old = events;
    events = NULL;
    numevents = 0;
    playing = false;
    plat_music_unlock();
    free(old);
}

void music_shutdown(void)
{
    if (opened != MUS_NONE) {
        plat_music_lock();
        reset_channels();
        plat_music_unlock();
        plat_music_close();
    }
    opened = MUS_NONE;
    free_song();
    current[0] = '\0';
}

void music_set_device(music_device device)
{
    char song[sizeof current];
    snprintf(song, sizeof song, "%s", current);
    music_shutdown();
    chosen = device;
    open_device(device);
    if (song[0])
        music_play(song);
}

music_device music_device_chosen(void)
{
    return chosen;
}

music_device music_device_playing(void)
{
    return opened;
}

bool music_device_offered(music_device device)
{
    return device == MUS_AUTO || device == MUS_NONE || plat_music_available(device);
}

void music_play(const char *name)
{
    if (strcmp(name, current) == 0)
        return;
    snprintf(current, sizeof current, "%s", name);
    if (opened == MUS_NONE) {
        free_song();
        return;
    }
    char path[48];
    snprintf(path, sizeof path, "music/%s.mid", name);
    uint32_t size;
    uint8_t *data = pak_load(path, &size);
    mevent_t *ev = NULL;
    uint32_t n = 0, len = 0;
    bool ok = data && parse_midi(data, size, &ev, &n, &len);
    free(data);
    free_song();
    if (!ok)
        return; /* a missing or broken song: silence, not an error */
    plat_music_lock_memory(ev, n * sizeof *ev);
    plat_music_lock();
    reset_channels();
    events = ev;
    numevents = n;
    length_us = len;
    pos = 0;
    now_us = 0;
    playing = true;
    plat_music_unlock();
}

void music_stop(void)
{
    current[0] = '\0';
    free_song();
    if (opened != MUS_NONE) {
        plat_music_lock();
        reset_channels();
        plat_music_unlock();
    }
}

void music_set_volume(int volume)
{
    plat_music_lock();
    master = (uint8_t)(volume < 0 ? 0 : volume > MUSIC_VOLUME_MAX ? MUSIC_VOLUME_MAX : volume);
    if (opened != MUS_NONE)
        for (int ch = 0; ch < 16; ch++) {
            if (master == 0)
                plat_music_send((uint8_t)(0xB0 | ch), 123, 0);
            plat_music_send((uint8_t)(0xB0 | ch), 7, scaled_volume(ch));
        }
    plat_music_unlock();
}
