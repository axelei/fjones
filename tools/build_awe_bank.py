#!/usr/bin/env python3
"""Builds the AWE32 sample bank: data/music/awe32.bnk.

    python tools/build_awe_bank.py

The DOS game uploads this bank into the AWE32/AWE64's sample RAM (most
cards have 512 KB; one without enough plays the card's ROM instruments
instead) and plays the songs with it on the EMU8000. It holds only
what the songs use: the programs found in data/music/*.mid and the drum
notes they hit, cut from soundfont/TimGM6mb.sf2 (GPL v2, so this bank is
too). Envelopes and tuning are converted here to the chip's register
values, so the game just writes them.

If the samples don't fit, the longest ones are halved in rate until they
do.

Format (little-endian):
    "FJAWE1\\0\\0"
    u16 presets, u16 zones, u32 sample words
    presets: u8 bank (0, or 128 for drums), u8 program, u16 first zone, u16 zone count
    zones:   u8 key lo, key hi, vel lo, vel hi, root key, pan (0-127), attenuation
             (0.375 dB steps), loops (0/1); i16 tune (cents), i16 rate offset
             (4096 per octave, 0 = 44100 Hz); u32 start, end, loop start, loop end
             (words from the bank's first sample); u16 volatkhld, voldcysus, volrelease,
             exclusive class
    samples: i16 words
"""

import math
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SF2 = ROOT / "soundfont" / "TimGM6mb.sf2"
MUSIC = ROOT / "data" / "music"
OUT = MUSIC / "awe32.bnk"

BUDGET_WORDS = 250_000   # of 262144 in 512 KB, leaving room for blank loops
BLANK = 12               # zero words after one-shot samples (looped silence)

# --- SoundFont 2 ------------------------------------------------------------------------

GEN_KEYRANGE, GEN_VELRANGE, GEN_INSTRUMENT, GEN_SAMPLEID = 43, 44, 41, 53
DEFAULTS = {8: 13500, 21: -12000, 22: -12000, 23: -12000, 24: -12000, 33: -12000,
            34: -12000, 35: -12000, 36: -12000, 37: 0, 38: -12000, 56: 100, 58: -1}
ADDITIVE_ONLY_IN_PRESET = True


def chunks(data, off, end):
    while off + 8 <= end:
        cid, size = data[off:off + 4], struct.unpack_from("<I", data, off + 4)[0]
        yield cid, off + 8, size
        off += 8 + size + (size & 1)


def read_sf2(path):
    data = path.read_bytes()
    assert data[:4] == b"RIFF" and data[8:12] == b"sfbk"
    sf = {}
    for cid, off, size in chunks(data, 12, len(data)):
        if cid == b"LIST":
            kind = data[off:off + 4]
            for sub, soff, ssize in chunks(data, off + 4, off + size):
                sf[sub.decode()] = data[soff:soff + ssize]
    return sf


def records(blob, fmt):
    n = struct.calcsize(fmt)
    return [struct.unpack_from(fmt, blob, i) for i in range(0, len(blob) - n + 1, n)]


def zone_gens(bags, gens, first, last):
    """Generator dicts for the zones bags[first:last]."""
    out = []
    for b in range(first, last):
        g0, g1 = bags[b][0], bags[b + 1][0]
        z = {}
        for oper, amount in gens[g0:g1]:
            z[oper] = amount
        out.append(z)
    return out


def signed(v):
    return v - 65536 if v >= 32768 else v


def ranges(z, gen):
    if gen in z:
        v = z[gen]
        return v & 0xFF, v >> 8
    return 0, 127


def load_soundfont():
    sf = read_sf2(SF2)
    smpl = sf["smpl"]
    phdr = records(sf["phdr"], "<20sHHHIII")
    pbag = records(sf["pbag"], "<HH")
    pgen = records(sf["pgen"], "<HH")
    inst = records(sf["inst"], "<20sH")
    ibag = records(sf["ibag"], "<HH")
    igen = records(sf["igen"], "<HH")
    shdr = records(sf["shdr"], "<20sIIIIIBbHH")

    def instrument_zones(i):
        zs = zone_gens(ibag, igen, inst[i][1], inst[i + 1][1])
        glob = {}
        if zs and GEN_SAMPLEID not in zs[0]:
            glob = zs.pop(0)
        return [{**glob, **z} for z in zs]

    presets = {}
    for p in range(len(phdr) - 1):
        name, program, bank = phdr[p][0], phdr[p][1], phdr[p][2]
        zs = zone_gens(pbag, pgen, phdr[p][3], phdr[p + 1][3])
        glob = {}
        if zs and GEN_INSTRUMENT not in zs[0]:
            glob = zs.pop(0)
        out = []
        for pz in zs:
            pz = {**glob, **pz}
            pk, pv = ranges(pz, GEN_KEYRANGE), ranges(pz, GEN_VELRANGE)
            for iz in instrument_zones(pz[GEN_INSTRUMENT]):
                ik, iv = ranges(iz, GEN_KEYRANGE), ranges(iz, GEN_VELRANGE)
                klo, khi = max(pk[0], ik[0]), min(pk[1], ik[1])
                vlo, vhi = max(pv[0], iv[0]), min(pv[1], iv[1])
                if klo > khi or vlo > vhi:
                    continue
                g = dict(DEFAULTS)
                for k, v in iz.items():
                    g[k] = v
                # Preset generators add to the instrument's (not ranges, ids).
                for k, v in pz.items():
                    if k in (GEN_KEYRANGE, GEN_VELRANGE, GEN_INSTRUMENT):
                        continue
                    g[k] = signed(g.get(k, 0)) + signed(v) if k not in (58, 54, 57) else g.get(k, v)
                out.append((klo, khi, vlo, vhi, g))
        presets[(bank, program)] = out
    return smpl, shdr, presets


# --- what the songs use -----------------------------------------------------------------

def song_usage():
    """{program used on a melodic channel}, {drum notes}."""
    programs, drums = set(), set()
    for path in sorted(MUSIC.glob("*.mid")):
        d = path.read_bytes()
        ntracks = struct.unpack(">H", d[10:12])[0]
        p = 14
        chan_prog = [0] * 16
        for _ in range(ntracks):
            ln = struct.unpack(">I", d[p + 4:p + 8])[0]
            q, end, run = p + 8, p + 8 + ln, 0
            p = end
            while q < end:
                while d[q] & 0x80:
                    q += 1
                q += 1
                st = d[q]
                if st & 0x80:
                    q += 1
                else:
                    st = run
                if st == 0xFF:
                    q += 1
                    n = 0
                    while True:
                        b = d[q]
                        q += 1
                        n = (n << 7) | (b & 0x7F)
                        if not b & 0x80:
                            break
                    q += n
                    continue
                run = st
                kind, ch = st & 0xF0, st & 15
                if kind in (0xC0, 0xD0):
                    if kind == 0xC0:
                        chan_prog[ch] = d[q]
                        if ch != 9:
                            programs.add(d[q])
                    q += 1
                    continue
                a, b = d[q], d[q + 1]
                q += 2
                if kind == 0x90 and b:
                    if ch == 9:
                        drums.add(a)
                    else:
                        programs.add(chan_prog[ch])
    return programs, drums


# --- EMU8000 parameters (as the Linux emux driver converts them) -------------------------

ATTACK_MS = [32767, 32767, 5989, 4235, 2994, 2518, 2117, 1780, 1497, 1373, 1259, 1154, 1058, 970, 890,
             816, 707, 691, 662, 634, 607, 581, 557, 533, 510, 489, 468, 448, 429, 411, 393, 377, 361,
             345, 331, 317, 303, 290, 278, 266, 255, 244, 234, 224, 214, 205, 196, 188, 180, 172, 165,
             158, 151, 145, 139, 133, 127, 122, 117, 112, 107, 102, 98, 94, 90, 86, 82, 79, 75, 72, 69,
             66, 63, 61, 58, 56, 53, 51, 49, 47, 45, 43, 41, 39, 37, 36, 34, 33, 31, 30, 29, 28, 26,
             25, 24, 23, 22, 21, 20, 19, 19, 18, 17, 16, 16, 15, 15, 14, 13, 13, 12, 12, 11, 11, 10,
             10, 10, 9, 9, 8, 8, 8, 8, 7, 7, 7, 6, 0]
DECAY_MS = [32767, 32767, 22614, 15990, 11307, 9508, 7995, 6723, 5653, 5184, 4754, 4359, 3997, 3665,
            3361, 3082, 2828, 2765, 2648, 2535, 2428, 2325, 2226, 2132, 2042, 1955, 1872, 1793, 1717,
            1644, 1574, 1507, 1443, 1382, 1324, 1267, 1214, 1162, 1113, 1066, 978, 936, 897, 859, 822,
            787, 754, 722, 691, 662, 634, 607, 581, 557, 533, 510, 489, 468, 448, 429, 411, 393, 377,
            361, 345, 331, 317, 303, 290, 278, 266, 255, 244, 234, 224, 214, 205, 196, 188, 180, 172,
            165, 158, 151, 145, 139, 133, 127, 122, 117, 112, 107, 102, 98, 94, 90, 86, 82, 79, 75, 72,
            69, 66, 63, 61, 58, 56, 53, 51, 49, 47, 45, 43, 41, 39, 37, 36, 34, 33, 31, 30, 29, 28,
            26, 25, 24, 23, 22]


def search(ms, table):
    left, right = 1, 127
    while left < right:
        mid = (left + right) // 2
        if ms < table[mid]:
            left = mid + 1
        else:
            right = mid
    return left


def msec(timecents):
    return 1000.0 * 2 ** (signed(timecents) / 1200.0)


def hold_param(ms):
    return max(1, min(126, int((0x7F * 92 - ms) / 92)))


# --- build ------------------------------------------------------------------------------

def main():
    smpl, shdr, presets = load_soundfont()
    programs, drum_notes = song_usage()
    wanted = [(0, p) for p in sorted(programs)] + [(128, 0)]
    print("programs:", sorted(programs), " drum notes:", sorted(drum_notes))

    zones = []        # (preset index, fields...)
    preset_rows = []
    used = {}         # sample id -> None (filled with placement later)
    for bank, prog in wanted:
        zs = presets.get((bank, prog)) or presets.get((0, prog)) or []
        first = len(zones)
        for klo, khi, vlo, vhi, g in zs:
            if bank == 128:
                if not any(klo <= n <= khi for n in drum_notes):
                    continue
            sid = g[GEN_SAMPLEID]
            zones.append((klo, khi, vlo, vhi, g, sid))
            used[sid] = None
        preset_rows.append((bank, prog, first, len(zones) - first))

    # Samples: (data words, loop start/end relative, loops, rate)
    samples = {}
    for sid in used:
        name, start, end, ls, le, rate, orig, corr, link, stype = shdr[sid]
        words = list(struct.unpack_from(f"<{end - start}h", smpl, start * 2))
        samples[sid] = dict(words=words, ls=ls - start, le=le - start, rate=rate, halved=0)

    def total():
        return sum(len(s["words"]) + BLANK for s in samples.values())

    while total() > BUDGET_WORDS:
        # Halve the rate of the longest sample.
        sid = max(samples, key=lambda k: len(samples[k]["words"]) if samples[k]["halved"] < 2 else -1)
        s = samples[sid]
        w = s["words"]
        s["words"] = [(w[i] + w[min(i + 1, len(w) - 1)]) // 2 for i in range(0, len(w), 2)]
        s["ls"] //= 2
        s["le"] //= 2
        s["halved"] += 1

    # Place them.
    blob, place = [], {}
    for sid, s in samples.items():
        place[sid] = len(blob)
        blob += s["words"] + [0] * BLANK

    out = bytearray(b"FJAWE1\0\0")
    out += struct.pack("<HHI", len(preset_rows), len(zones), len(blob))
    for row in preset_rows:
        out += struct.pack("<BBHH", *row)
    for klo, khi, vlo, vhi, g, sid in zones:
        s, base = samples[sid], place[sid]
        name, start, end, ls, le, rate, orig, corr, link, stype = shdr[sid]
        n = len(s["words"])
        mode = g.get(54, 0) & 3
        loops = mode in (1, 3)
        # Address offsets from the generators (rarely used).
        so = signed(g.get(0, 0)) + 32768 * signed(g.get(4, 0))
        eo = signed(g.get(1, 0)) + 32768 * signed(g.get(12, 0))
        lso = signed(g.get(2, 0)) + 32768 * signed(g.get(45, 0))
        leo = signed(g.get(3, 0)) + 32768 * signed(g.get(50, 0))
        div = 2 ** s["halved"]
        zstart = base + max(0, so // div)
        zend = base + min(n, n + eo // div)
        if loops:
            zls, zle = base + s["ls"] + lso // div, base + s["le"] + leo // div
        else:
            zls, zle = base + n + 4, base + n + 8  # loop on the blank after it
        root = g[58] if signed(g[58]) >= 0 else orig
        tune = signed(g.get(51, 0)) * 100 + signed(g.get(52, 0)) + corr
        rate_offset = int(round(math.log2((rate / div) / 44100) * 4096))
        attack = search(msec(g[34]), ATTACK_MS)
        hold = hold_param(msec(g[35]))
        decay = search(msec(g[36]), DECAY_MS)
        sustain = max(0, min(0x7F, 0x7F - int(signed(g[37]) / 7.5)))
        release = search(msec(g[38]), DECAY_MS)
        atten = max(0, min(255, int(signed(g.get(48, 0)) * 0.4 / 3.75)))
        pan = max(0, min(127, 64 + signed(g.get(17, 0)) * 64 // 500))
        out += struct.pack("<BBBBBBBBhhIIIIHHHH", klo, khi, vlo, vhi, root & 0x7F, pan, atten,
                           1 if loops else 0, tune, rate_offset, zstart, zend, zls, zle,
                           (hold << 8) | attack, (sustain << 8) | decay, 0x8000 | release,
                           g.get(57, 0) & 0xFFFF)
    out += struct.pack(f"<{len(blob)}h", *blob)
    OUT.write_bytes(out)
    halved = sum(1 for s in samples.values() if s["halved"])
    print(f"{OUT.relative_to(ROOT)}: {len(preset_rows)} presets, {len(zones)} zones, "
          f"{len(samples)} samples ({halved} at a lower rate), {len(blob) * 2 // 1024} KB of samples")


if __name__ == "__main__":
    main()
