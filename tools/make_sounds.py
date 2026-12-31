#!/usr/bin/env python3
"""Synthesises stand-ins for the game's sound effects.

    python tools/make_sounds.py [--install] [NAME...]

The game's sounds in data/sounds/ are now ElevenLabs recordings; this writes
synthesised versions to build/synth_sounds/ to compare or to fill in a new
sound. --install writes into data/sounds/ instead, replacing what is there.

Every sound is made here from oscillators, noise and filters, so the set is
original and can be changed and regenerated. Voices (the zombie, the cop,
the player) come from a small source-filter speech model: a glottal pulse
train with jitter and roughness, through resonators set to vowel formants
that glide over time; consonants are noise through the same resonators.

Output: 22050 Hz, 8-bit, mono WAV (mkpak.py packs them as .snd). The game
mixes them at 11, 22 or 44 kHz. Pure Python, no packages needed.
"""

import math
import random
import struct
import sys
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from shortnames import short_path  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "build" / "synth_sounds"
INSTALL = ROOT / "data" / "sounds"
SR = 22050
TAU = 2 * math.pi

# --- building blocks ---------------------------------------------------------------------


def n_of(seconds):
    return int(seconds * SR)


def silence(seconds):
    return [0.0] * n_of(seconds)


def curve(points, n):
    """A piecewise-linear curve through (time 0..1, value) points, n samples."""
    out = []
    j = 0
    for i in range(n):
        t = i / max(1, n - 1)
        while j < len(points) - 2 and t > points[j + 1][0]:
            j += 1
        (t0, v0), (t1, v1) = points[j], points[j + 1]
        f = 0.0 if t1 == t0 else min(1.0, max(0.0, (t - t0) / (t1 - t0)))
        out.append(v0 + (v1 - v0) * f)
    return out


def expdecay(n, seconds, attack=0.002):
    """1 after a short attack, falling by 60 dB over `seconds`."""
    a = n_of(attack)
    k = math.log(1000) / max(1, n_of(seconds))
    return [(i / a if i < a else 1.0) * math.exp(-k * max(0, i - a)) for i in range(n)]


def noise(n, rng):
    return [rng.uniform(-1, 1) for _ in range(n)]


def osc(freqs, shape="sine", phase=0.0):
    out = []
    p = phase
    for f in freqs:
        if shape == "sine":
            out.append(math.sin(TAU * p))
        elif shape == "saw":
            out.append(2 * (p % 1) - 1)
        elif shape == "square":
            out.append(1.0 if p % 1 < 0.5 else -1.0)
        elif shape == "tri":
            x = p % 1
            out.append(4 * x - 1 if x < 0.5 else 3 - 4 * x)
        p += f / SR
    return out


def mul(a, b):
    return [x * y for x, y in zip(a, b)]


def gain(a, g):
    return [x * g for x in a]


def mix(*parts, length=None):
    n = length or max(len(p) for p in parts)
    out = [0.0] * n
    for p in parts:
        for i, x in enumerate(p[:n]):
            out[i] += x
    return out


def at(seconds, part, total=None):
    """`part` delayed by `seconds`."""
    out = silence(seconds) + part
    if total:
        out = out[:n_of(total)] + [0.0] * max(0, n_of(total) - len(out))
    return out


def as_list(v, n):
    return v if isinstance(v, list) else [v] * n


def biquad(x, kind, freq, q=0.707):
    """RBJ biquad (lowpass, highpass, bandpass); freq may change per sample."""
    n = len(x)
    freq, q = as_list(freq, n), as_list(q, n)
    y = [0.0] * n
    x1 = x2 = y1 = y2 = 0.0
    b0 = b1 = b2 = a1 = a2 = 0.0
    for i in range(n):
        if i % 16 == 0:
            f = min(max(freq[i], 20.0), SR * 0.45)
            w = TAU * f / SR
            cw, sw = math.cos(w), math.sin(w)
            alpha = sw / (2 * q[i])
            a0 = 1 + alpha
            if kind == "low":
                b0, b1, b2 = (1 - cw) / 2, 1 - cw, (1 - cw) / 2
            elif kind == "high":
                b0, b1, b2 = (1 + cw) / 2, -(1 + cw), (1 + cw) / 2
            else:  # band, 0 dB peak
                b0, b1, b2 = alpha, 0.0, -alpha
            a1, a2 = -2 * cw, 1 - alpha
            b0, b1, b2, a1, a2 = b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0
        xi = x[i]
        yi = b0 * xi + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2
        x2, x1, y2, y1 = x1, xi, y1, yi
        y[i] = yi
    return y


def lowpass(x, f, q=0.707):
    return biquad(x, "low", f, q)


def highpass(x, f, q=0.707):
    return biquad(x, "high", f, q)


def bandpass(x, f, q=1.0):
    return biquad(x, "band", f, q)


def drive(x, amount):
    k = math.tanh(amount)
    return [math.tanh(v * amount) / k for v in x]


def bell(n, partials, rng=None):
    """Inharmonic struck metal: (freq, amplitude, decay seconds) partials."""
    out = [0.0] * n
    for f, amp, dec in partials:
        env = expdecay(n, dec, 0.0005)
        ph = rng.random() if rng else 0.0
        for i in range(n):
            out[i] += amp * env[i] * math.sin(TAU * (f * i / SR + ph))
    return out


def thump(seconds, f0, f1, decay):
    n = n_of(seconds)
    freqs = curve([(0, f0), (0.35, f1), (1, f1)], n)
    return mul(osc(freqs), expdecay(n, decay, 0.001))


def click(rng, seconds=0.012, f=3000):
    n = n_of(seconds)
    return mul(bandpass(noise(n, rng), f, 1.2), expdecay(n, seconds, 0.0002))


# --- voices ------------------------------------------------------------------------------

VOWELS = {  # formants F1-F4 (Hz) of an adult male
    "a": (730, 1090, 2440, 3400), "o": (570, 840, 2410, 3300),
    "u": (300, 870, 2240, 3200), "e": (530, 1840, 2480, 3500),
    "i": (270, 2290, 3010, 3700), "r": (490, 1350, 1690, 3200),
    "uh": (640, 1190, 2390, 3300), "ae": (660, 1720, 2410, 3400),
}
BANDWIDTHS = (80, 100, 140, 200)


def glottal(pitches, rng, jitter=0.01, shimmer=0.05, sub=0.0, fry=0.0):
    """A glottal flow derivative (Rosenberg pulses), one period at a time.
    `sub`: every other pulse weaker (a growl's period doubling); `fry`:
    random period stretching (creak)."""
    n = len(pitches)
    out = [0.0] * n
    i = 0
    k = 0
    prev = 0.0
    while i < n:
        f = max(30.0, pitches[i]) * (1 + rng.gauss(0, jitter))
        if fry and rng.random() < fry:
            f *= rng.uniform(0.5, 0.8)
        period = max(8, int(SR / f))
        amp = 1 + rng.gauss(0, shimmer)
        if sub and k % 2:
            amp *= 1 - sub
        for j in range(period):
            if i + j >= n:
                break
            p = j / period
            if p < 0.4:
                g = 0.5 * (1 - math.cos(math.pi * p / 0.4))
            elif p < 0.56:
                g = math.cos(math.pi * (p - 0.4) / 0.32)
            else:
                g = 0.0
            g *= amp
            out[i + j] = g - prev
            prev = g
        i += period
        k += 1
    return out


def tract(source, vowel_track, scale=1.0, bw_scale=1.0):
    """Cascade formant resonators following a vowel track: a list of
    (time 0..1, vowel) points, the formants gliding between them."""
    n = len(source)
    tracks = []
    for f in range(4):
        pts = [(t, VOWELS[v][f] * scale) for t, v in vowel_track]
        if len(pts) == 1:
            pts.append((1, pts[0][1]))
        tracks.append(curve(pts, n))
    y = source
    for f in range(4):
        out = [0.0] * n
        y1 = y2 = 0.0
        bw = BANDWIDTHS[f] * bw_scale
        for i in range(n):
            if i % 32 == 0:
                fr = min(tracks[f][i], SR * 0.45)
                c = -math.exp(-TAU * bw / SR)
                b = 2 * math.exp(-math.pi * bw / SR) * math.cos(TAU * fr / SR)
                a = 1 - b - c
            v = a * y[i] + b * y1 + c * y2
            y2, y1 = y1, v
            out[i] = v
        y = out
    # Radiation from the lips (+6 dB/octave): brings out the upper formants.
    out = [0.0] * n
    prev = 0.0
    for i in range(n):
        out[i] = y[i] - 0.97 * prev
        prev = y[i]
    return out


def voice(seconds, pitch, vowels, rng, *, env=None, breath=0.15, jitter=0.012, shimmer=0.06,
          sub=0.0, fry=0.0, rough=0.0, rough_hz=35, scale=1.0, bw_scale=1.0):
    """A voiced sound: pitch is a list of (t, Hz) points, vowels of (t, vowel),
    env of (t, amplitude). `rough`: amplitude modulation (a growl)."""
    n = n_of(seconds)
    pitches = curve(pitch, n)
    src = glottal(pitches, rng, jitter, shimmer, sub, fry)
    asp = highpass(noise(n, rng), 600)
    src = [s + breath * a * (0.4 + 0.6 * max(0.0, s * 8)) for s, a in zip(src, asp)]
    if rough:
        lfo = lowpass(noise(n, rng), rough_hz)
        peak = max(1e-9, max(abs(v) for v in lfo))
        src = [s * (1 - rough + rough * (0.5 + 0.5 * v / peak)) for s, v in zip(src, lfo)]
    out = tract(src, vowels, scale, bw_scale)
    out = highpass(out, 80)
    if env:
        out = mul(out, curve(env, n))
    return out


def whisper(seconds, vowels, rng, env, scale=1.0):
    """Unvoiced breath through the vocal tract (h, a hiss)."""
    n = n_of(seconds)
    out = tract(noise(n, rng), vowels, scale, 1.6)
    return mul(highpass(out, 300), curve(env, n))


# --- the sounds ------------------------------------------------------------------------


def gunshot(rng, body_hz, crack_hz, tail, size):
    n = n_of(tail)
    crack = mul(highpass(noise(n, rng), crack_hz), expdecay(n, 0.05 * size, 0.0003))
    blast = mul(lowpass(noise(n, rng), curve([(0, 7000), (0.15, 1500), (1, 400)], n)),
                expdecay(n, 0.18 * size, 0.0005))
    boom = thump(tail, body_hz * 2, body_hz, 0.12 * size)
    room = mul(lowpass(noise(n, rng), 900), expdecay(n, tail, 0.02))
    return drive(mix(gain(crack, 0.7), gain(blast, 1.0), gain(boom, 0.9), gain(room, 0.25)), 2.0)


def s_pistol(rng):
    return gunshot(rng, 110, 2500, 0.45, 1.0)


def s_shotgun(rng):
    a = gunshot(rng, 70, 1800, 0.85, 2.2)
    b = gunshot(rng, 55, 1200, 0.85, 2.6)
    return drive(mix(a, gain(b, 0.6)), 1.6)


def s_cop_shot(rng):
    return gunshot(rng, 95, 3200, 0.5, 1.2)


def mech(rng, f, size=1.0):
    """A metal part snapping into place."""
    n = n_of(0.12)
    hit = mul(bandpass(noise(n, rng), f, 1.5), expdecay(n, 0.03 * size, 0.0003))
    ring = bell(n, [(f * 0.83, 0.25, 0.05), (f * 1.37, 0.18, 0.04), (f * 2.11, 0.1, 0.03)], rng)
    body = thump(0.12, 300, 160, 0.03)
    return mix(hit, ring, gain(body, 0.5 * size))


def s_shotgun_pump(rng):
    return mix(at(0.0, mech(rng, 1800, 0.8)), at(0.17, mech(rng, 2300, 1.3)), length=n_of(0.34))


def swoosh(rng, seconds, f0, f1, f2):
    n = n_of(seconds)
    freq = curve([(0, f0), (0.45, f1), (1, f2)], n)
    env = curve([(0, 0), (0.4, 1), (0.6, 0.8), (1, 0)], n)
    return mul(bandpass(noise(n, rng), freq, 2.0), env)


def s_knife_swing(rng):
    return swoosh(rng, 0.24, 500, 2600, 900)


def s_knife_hit(rng):
    n = n_of(0.22)
    squelch = mul(bandpass(noise(n, rng), curve([(0, 900), (1, 350)], n), 3.0),
                  mul(expdecay(n, 0.16, 0.002), [0.6 + 0.4 * math.sin(TAU * 38 * i / SR) for i in range(n)]))
    return mix(gain(thump(0.22, 160, 70, 0.08), 1.0), gain(squelch, 1.4), gain(click(rng, 0.01, 1500), 0.5))


def s_knife_wall(rng):
    n = n_of(0.35)
    ring = bell(n, [(2310, 0.5, 0.25), (3720, 0.35, 0.18), (5130, 0.25, 0.12), (6890, 0.15, 0.08)], rng)
    return mix(ring, gain(click(rng, 0.008, 5000), 1.0))


def s_player_pain(rng):
    return mix(voice(0.32, [(0, 150), (0.2, 165), (1, 105)], [(0, "uh"), (0.5, "a"), (1, "u")], rng,
                     env=[(0, 0), (0.05, 1), (0.6, 0.8), (1, 0)], breath=0.25, rough=0.3, fry=0.05),
               at(0, whisper(0.06, [(0, "uh")], rng, [(0, 0), (0.3, 0.6), (1, 0)])))


def s_player_death(rng):
    return voice(1.3, [(0, 210), (0.15, 230), (0.6, 150), (1, 80)],
                 [(0, "a"), (0.5, "a"), (0.8, "o"), (1, "u")], rng,
                 env=[(0, 0), (0.04, 1), (0.6, 0.9), (0.85, 0.5), (1, 0)],
                 breath=0.3, jitter=0.02, rough=0.35, fry=0.04)


def s_oof(rng):
    return voice(0.2, [(0, 120), (1, 95)], [(0, "uh"), (1, "u")], rng,
                 env=[(0, 0), (0.1, 1), (1, 0)], breath=0.35, rough=0.2)


def blip(freqs, seconds, shape="square", decay=None):
    n = n_of(seconds)
    f = curve(freqs, n)
    return mul(osc(f, shape), expdecay(n, decay or seconds, 0.001))


def s_item_pickup(rng):
    tone = mix(at(0, blip([(0, 880), (1, 880)], 0.06, "square")),
               at(0.05, blip([(0, 1320), (1, 1320)], 0.09, "square")))
    return gain(lowpass(tone, 5000), 0.6)


def s_weapon_pickup(rng):
    tones = mix(at(0.05, blip([(0, 523), (1, 523)], 0.08, "tri")),
                at(0.12, blip([(0, 659), (1, 659)], 0.08, "tri")),
                at(0.19, blip([(0, 784), (1, 784)], 0.22, "tri")))
    return mix(mech(rng, 1900, 1.2), gain(tones, 0.5), length=n_of(0.45))


def s_key_pickup(rng):
    out = []
    for k, f in enumerate((1047, 1319, 1568, 2093)):
        n = n_of(0.5)
        out.append(at(0.07 * k, bell(n, [(f, 0.5, 0.35), (f * 2, 0.15, 0.2), (f * 3.01, 0.08, 0.1)]),
                      total=0.75))
    return mix(*out)


def s_locked(rng):
    def buzz(seconds):
        n = n_of(seconds)
        b = mix(osc([110.0] * n, "square"), osc([117.0] * n, "square"))
        return mul(lowpass(b, 2500), curve([(0, 0), (0.05, 1), (0.9, 1), (1, 0)], n))
    return gain(mix(at(0, buzz(0.14)), at(0.19, buzz(0.2))), 0.5)


def grind(rng, seconds, pitch, env):
    """A heavy mechanism moving: motor hum and scraping."""
    n = n_of(seconds)
    f = curve(pitch, n)
    hum = lowpass(mix(osc(f, "saw"), gain(osc([x * 2.01 for x in f], "saw"), 0.5)), 400)
    wob = lowpass(noise(n, rng), 6)
    pk = max(1e-9, max(abs(v) for v in wob))
    scrape = mul(bandpass(noise(n, rng), 900, 0.8), [0.5 + 0.5 * v / pk for v in wob])
    return mul(mix(gain(hum, 0.6), gain(scrape, 0.8)), curve(env, n))


def slam(rng, size=1.0):
    n = n_of(0.5)
    return mix(gain(thump(0.5, 120, 45, 0.25 * size), 1.2),
               mul(lowpass(noise(n, rng), 700), expdecay(n, 0.2 * size, 0.001)),
               gain(mech(rng, 900, 1.0), 0.5), length=n)


def s_door_open(rng):
    g = grind(rng, 1.1, [(0, 55), (1, 80)], [(0, 0), (0.1, 1), (0.8, 0.9), (1, 0)])
    return mix(gain(slam(rng, 0.5), 0.6), g)


def s_door_close(rng):
    g = grind(rng, 1.0, [(0, 80), (1, 55)], [(0, 0), (0.1, 0.9), (0.85, 1), (1, 0)])
    return mix(g, at(0.88, slam(rng, 1.2)))


def s_lift_start(rng):
    g = grind(rng, 0.8, [(0, 40), (0.3, 60), (1, 60)], [(0, 0), (0.15, 1), (0.7, 0.8), (1, 0)])
    return mix(gain(mech(rng, 700, 1.5), 0.8), g)


def s_lift_stop(rng):
    return mix(slam(rng, 0.8), gain(mech(rng, 650, 1.5), 0.6))


def s_barrel_explode(rng):
    n = n_of(1.7)
    body = mul(lowpass(noise(n, rng), curve([(0, 4000), (0.1, 1500), (1, 150)], n)),
               expdecay(n, 1.4, 0.003))
    sub = thump(1.7, 70, 32, 0.9)
    crackle = [0.0] * n
    for _ in range(140):
        i = int(rng.random() ** 2 * n * 0.8)
        amp = rng.uniform(0.2, 0.7) * (1 - i / n)
        for j in range(40):
            if i + j < n:
                crackle[i + j] += amp * rng.uniform(-1, 1) * (1 - j / 40)
    crack = mul(highpass(noise(n, rng), 2000), expdecay(n, 0.08, 0.0003))
    return drive(mix(gain(body, 1.6), gain(sub, 1.2), gain(highpass(crackle, 1500), 0.4),
                     gain(crack, 0.6)), 2.5)


def s_exit_switch(rng):
    tones = mix(at(0.10, blip([(0, 392), (1, 392)], 0.1, "square", 0.3)),
                at(0.20, blip([(0, 523), (1, 523)], 0.1, "square", 0.3)),
                at(0.30, blip([(0, 784), (1, 784)], 0.35, "square", 0.5)))
    return mix(mech(rng, 1400, 1.4), gain(lowpass(tones, 3000), 0.45), length=n_of(0.75))


def s_secret(rng):
    """A secret found: a bright rising chime, as in a treasure room."""
    out = []
    for k, f in enumerate((659, 784, 988, 1319)):
        n = n_of(0.6)
        out.append(at(0.09 * k, bell(n, [(f, 0.5, 0.4), (f * 2, 0.15, 0.25), (f * 3.01, 0.06, 0.12)]),
                      total=0.95))
    return mix(*out)


def s_wall_break(rng):
    """A wall crumbling: a crack, a rumble and falling rubble."""
    n = n_of(1.2)
    rumble = mul(lowpass(noise(n, rng), curve([(0, 1200), (1, 200)], n)), expdecay(n, 0.7, 0.003))
    rubble = [0.0] * n
    for _ in range(60):
        i = int(rng.random() ** 1.5 * n * 0.9)
        amp = rng.uniform(0.2, 0.8) * (1 - i / n)
        for j in range(60):
            if i + j < n:
                rubble[i + j] += amp * rng.uniform(-1, 1) * (1 - j / 60)
    crack = mul(highpass(noise(n, rng), 1500), expdecay(n, 0.05, 0.0003))
    return drive(mix(gain(rumble, 1.4), gain(thump(1.2, 90, 40, 0.5), 1.0),
                     gain(lowpass(rubble, 3500), 0.5), gain(crack, 0.5)), 2.0)


# Monsters: big throats (formants scaled down), low pitch, rough.

def s_zombie_sight(rng):
    return voice(1.0, [(0, 85), (0.3, 105), (0.7, 90), (1, 60)],
                 [(0, "u"), (0.3, "r"), (0.6, "a"), (1, "uh")], rng,
                 env=[(0, 0), (0.1, 0.8), (0.4, 1), (0.85, 0.7), (1, 0)],
                 breath=0.45, jitter=0.04, shimmer=0.15, sub=0.45, rough=0.6, scale=0.78, fry=0.1)


def s_zombie_active(rng):
    return voice(1.1, [(0, 70), (0.5, 78), (1, 58)], [(0, "u"), (0.5, "uh"), (1, "u")], rng,
                 env=[(0, 0), (0.25, 0.8), (0.7, 0.7), (1, 0)],
                 breath=0.5, jitter=0.05, shimmer=0.2, sub=0.5, rough=0.5, rough_hz=20, scale=0.75,
                 fry=0.15)


def s_zombie_attack(rng):
    snarl = voice(0.35, [(0, 120), (1, 85)], [(0, "ae"), (1, "a")], rng,
                  env=[(0, 0), (0.1, 1), (1, 0)], breath=0.5, sub=0.4, rough=0.6, scale=0.8, jitter=0.05)
    return mix(gain(swoosh(rng, 0.25, 400, 1800, 600), 0.9), gain(snarl, 0.9))


def s_zombie_pain(rng):
    return voice(0.38, [(0, 130), (0.3, 145), (1, 80)], [(0, "a"), (1, "uh")], rng,
                 env=[(0, 0), (0.06, 1), (1, 0)], breath=0.4, jitter=0.04, sub=0.35, rough=0.5,
                 scale=0.8)


def s_zombie_death(rng):
    groan = voice(1.4, [(0, 110), (0.3, 95), (0.8, 60), (1, 45)],
                  [(0, "a"), (0.4, "o"), (0.7, "u"), (1, "u")], rng,
                  env=[(0, 0), (0.05, 1), (0.6, 0.7), (1, 0)],
                  breath=0.5, jitter=0.06, shimmer=0.25, sub=0.5, rough=0.75, rough_hz=14, scale=0.76,
                  fry=0.25)
    n = n_of(1.4)
    gurgle = mul(bandpass(noise(n, rng), 500, 4.0),
                 mul([max(0.0, math.sin(TAU * 9 * i / SR)) ** 3 for i in range(n)],
                     curve([(0, 0), (0.5, 0), (0.7, 0.8), (1, 0)], n)))
    return mix(groan, gain(gurgle, 1.2))


def s_cop_sight(rng):
    # "Hey!"
    h = whisper(0.08, [(0, "e")], rng, [(0, 0), (0.5, 0.5), (1, 0.7)])
    v = voice(0.34, [(0, 165), (0.3, 195), (1, 150)], [(0, "e"), (0.6, "e"), (1, "i")], rng,
              env=[(0, 0), (0.08, 1), (0.6, 0.9), (1, 0)], breath=0.2, rough=0.15)
    return mix(h, at(0.07, v))


def s_cop_active(rng):
    # Police radio chatter: garbled syllables through a small speaker.
    parts = [click(rng, 0.015, 2000)]
    t = 0.05
    while t < 0.75:
        d = rng.uniform(0.06, 0.13)
        vs = rng.sample(list(VOWELS), 2)
        p = rng.uniform(110, 150)
        parts.append(at(t, voice(d, [(0, p), (1, p * rng.uniform(0.85, 1.15))], [(0, vs[0]), (1, vs[1])],
                                 rng, env=[(0, 0), (0.2, 1), (0.8, 1), (1, 0)], breath=0.3)))
        t += d + rng.uniform(0.0, 0.04)
    n = n_of(0.9)
    hiss = gain(highpass(noise(n, rng), 2000), 0.08)
    radio = mix(*parts, hiss, length=n)
    radio = drive(bandpass(radio, 1400, 0.6), 3.0)
    return mix(radio, at(0.82, click(rng, 0.015, 2000)), length=n)


def s_cop_pain(rng):
    return voice(0.3, [(0, 125), (0.25, 140), (1, 95)], [(0, "a"), (0.7, "uh"), (1, "u")], rng,
                 env=[(0, 0), (0.05, 1), (0.7, 0.7), (1, 0)], breath=0.25, rough=0.35, fry=0.05)


def s_cop_death(rng):
    return voice(1.1, [(0, 180), (0.12, 200), (0.6, 120), (1, 70)],
                 [(0, "a"), (0.6, "a"), (0.85, "o"), (1, "u")], rng,
                 env=[(0, 0), (0.04, 1), (0.6, 0.8), (1, 0)],
                 breath=0.3, jitter=0.025, rough=0.4, fry=0.08)


def s_menu_move(rng):
    return gain(mix(blip([(0, 1250), (1, 1250)], 0.035, "sine"), gain(click(rng, 0.006, 4000), 0.4)), 0.6)


def s_menu_change(rng):
    return gain(blip([(0, 900), (1, 950)], 0.05, "tri"), 0.6)


def s_menu_select(rng):
    return gain(lowpass(mix(at(0, blip([(0, 660), (1, 660)], 0.05, "square")),
                            at(0.045, blip([(0, 990), (1, 990)], 0.09, "square"))), 4000), 0.5)


def s_menu_back(rng):
    return gain(lowpass(blip([(0, 700), (1, 440)], 0.09, "square"), 3500), 0.5)


def s_menu_open(rng):
    return mix(gain(swoosh(rng, 0.16, 300, 1500, 500), 0.7), at(0.1, gain(mech(rng, 1100, 0.6), 0.6)))


SOUNDS = {name[2:]: fn for name, fn in globals().items() if name.startswith("s_")}

# --- output ----------------------------------------------------------------------------


def finish(x, peak=0.9):
    """Fades the ends, removes DC, normalises."""
    if not x:
        return x
    mean = sum(x) / len(x)
    x = [v - mean for v in x]
    f = min(len(x) // 4, n_of(0.004))
    for i in range(f):
        x[i] *= i / f
        x[-1 - i] *= i / f
    # Trim trailing near-silence.
    m = max(abs(v) for v in x) or 1.0
    end = len(x)
    while end > 1 and abs(x[end - 1]) < m * 0.004:
        end -= 1
    x = x[:end]
    return [v * peak / m for v in x]


def write_wav(path, x):
    data = bytes(max(0, min(255, int(round(v * 127 + 128)))) for v in x)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(1)
        w.setframerate(SR)
        w.writeframes(data)


def main():
    global OUT
    args = sys.argv[1:]
    if "--install" in args:
        args.remove("--install")
        OUT = INSTALL
    names = args or sorted(SOUNDS)
    OUT.mkdir(parents=True, exist_ok=True)
    total = 0
    for name in names:
        if name not in SOUNDS:
            sys.exit(f"unknown sound: {name} (have: {', '.join(sorted(SOUNDS))})")
        rng = random.Random(f"fjones-{name}")
        x = finish(SOUNDS[name](rng))
        write_wav(short_path(OUT / f"{name}.wav"), x)
        total += len(x)
        print(f"{name:16} {len(x) / SR:5.2f} s")
    print(f"{len(names)} sounds, {total / SR:.1f} s, {total // 1024} KB, in {OUT}")


if __name__ == "__main__":
    main()
