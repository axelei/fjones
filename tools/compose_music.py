#!/usr/bin/env python3
"""Composes the game's music: data/music/*.mid (General MIDI, format 1).

    python tools/compose_music.py

Every song is written here by hand as riffs, chord rhythms, bass lines,
drum patterns and melodies, in a small notation (see `riff`, `rhythm` and
`drums` below); only the guitar solos are improvised by a seeded random
walk, so the output is the same on every run. The songs loop: each ends
exactly at a bar line, where the game starts it again.

Songs: title, level01..level32 (a day passing: bright rock in the
morning, groovier in the afternoon, darker at sunset, menacing at night,
an epic finale), inter (between levels) and ending. Levels 1-15 and 32
are written by hand; 16-31 are built by `song_wing` from a style per wing
(TV studio, dot-com office, rave, drive-in, bunker), the level number
seeding the progression, the tempo and the melody.

Each file says what it is, in the text fields MIDI players show: the
song's title (a level's song has the level's name), the game, the composer,
the copyright and where the source is. The game itself ignores them.

The instruments are limited to a small set (INSTRUMENTS) so that the
AWE32 bank (tools/build_awe_bank.py) only needs those samples.

Notation
--------
riff tokens, separated by spaces ('|' is ignored, for bar lines):
    E2:4    note E2 lasting 4 sixteenths (default 2)
    E2p:4   power chord on E2 (root, fifth, octave)
    E2m:1   palm-muted chug (root and fifth, short and softer)
    E4b:4   lead note bent up from a whole step below
    E4v:8   lead note with vibrato
    E4>:2   accented
    -:4     rest
rhythm strings, one character per sixteenth, over chord roots:
    P  power chord, held through the following '-'
    m  palm-muted chug
    x  bass: root, held through '-';  o octave up;  5 fifth;  7 minor 7th
    .  rest
drum strings, one character per sixteenth: x hit, X accent, o ghost.
"""

import random
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "data" / "music"

GAME = "Frankie Jones 3D"
AUTHOR = "Krusher"
COPYRIGHT = "(c) 2026 Krusher. GNU GPL v3."
WEBSITE = "https://github.com/axelei/fjones"
# The songs that aren't a level's; those are named after their level.
TITLES = {"title": "Hard Boiled", "inter": "Between Levels", "ending": "Sunrise"}


def song_info(name):
    """(title, where it plays) for the song `name`."""
    if name in TITLES:
        where = {"title": "Title theme", "inter": "Intermission", "ending": "Ending"}[name]
        return TITLES[name], where
    number = int(name[len("level"):])
    key = "level.%02d.name" % number
    for line in (ROOT / "data" / "lang" / "en.ini").read_text(encoding="utf-8").splitlines():
        k, sep, v = line.partition("=")
        if sep and k.strip() == key:
            return v.strip(), "Level %d" % number
    raise SystemExit("no %s in data/lang/en.ini" % key)


def meta(kind, text):
    """A text meta event: 1 text, 2 copyright, 3 name of the song or track."""
    data = text.encode("ascii")
    return bytes([0xFF, kind]) + varlen(len(data)) + data

PPQ = 480
SIXTEENTH = PPQ // 4
BAR = 16  # sixteenths

# General MIDI programs (0-based) the songs may use.
INSTRUMENTS = {
    "organ": 18,        # rock organ
    "clean": 27,        # clean electric guitar
    "overdrive": 29,
    "distortion": 30,
    "bass": 33,         # fingered
    "pickbass": 34,
    "slapbass": 36,
    "strings": 48,
    "brass": 61,
    "lead": 81,         # sawtooth lead
}
# Drum notes.
KICK, SNARE, HAT, OPENHAT, CRASH, RIDE, CRASH2 = 36, 38, 42, 46, 49, 51, 57
TOM_LO, TOM_MID, TOM_HI, TOM_FLOOR = 45, 48, 50, 41
DRUM_KEYS = {"k": KICK, "s": SNARE, "h": HAT, "o": OPENHAT, "c": CRASH, "r": RIDE,
             "C": CRASH2, "t": TOM_HI, "u": TOM_MID, "l": TOM_LO, "f": TOM_FLOOR}

NAMES = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}


def pitch(name):
    """'E2' -> 40, 'F#3' -> 54, 'Bb1' -> 34 (C4 = 60)."""
    n = NAMES[name[0]]
    i = 1
    while i < len(name) and name[i] in "#b":
        n += 1 if name[i] == "#" else -1
        i += 1
    return n + 12 * (int(name[i:]) + 1)


# --- MIDI file ------------------------------------------------------------------------

def varlen(v):
    out = [v & 0x7F]
    v >>= 7
    while v:
        out.append(0x80 | (v & 0x7F))
        v >>= 7
    return bytes(reversed(out))


class Track:
    def __init__(self, song, name, channel, program=None, volume=100, pan=64):
        self.song, self.name, self.channel = song, name, channel
        self.events = []  # (tick, order, bytes)
        if program is not None:
            self.add(0, bytes([0xC0 | channel, INSTRUMENTS[program]]))
        self.add(0, bytes([0xB0 | channel, 7, volume]))
        self.add(0, bytes([0xB0 | channel, 10, pan]))

    def add(self, tick, data, order=1):
        self.events.append((max(0, int(tick)), order, data))

    def note(self, start, length, key, vel):
        """start and length in sixteenths (floats allowed)."""
        s = self.song
        on, off = s.tick(start), s.tick(start + length) - 8
        if off <= on:
            off = on + 8
        vel = max(1, min(127, int(vel)))
        if self.channel != 9:
            key += s.transpose  # the last pass of a song goes up a step
        self.add(on, bytes([0x90 | self.channel, key, vel]), 2)
        self.add(off, bytes([0x80 | self.channel, key, 0]), 0)

    def bend(self, start, value):
        """value -1..1 of the range (+-2 semitones)."""
        v = max(0, min(16383, int(8192 + value * 8191)))
        self.add(self.song.tick(start), bytes([0xE0 | self.channel, v & 0x7F, v >> 7]), 1)

    def cc(self, start, ctrl, value):
        self.add(self.song.tick(start), bytes([0xB0 | self.channel, ctrl, value]), 1)

    def chunk(self, end_tick):
        out, last = bytearray(), 0
        name = self.name.encode()
        out += varlen(0) + b"\xFF\x03" + varlen(len(name)) + name
        for tick, _, data in sorted(self.events, key=lambda e: (e[0], e[1])):
            out += varlen(tick - last) + data
            last = tick
        out += varlen(max(0, end_tick - last)) + b"\xFF\x2F\x00"
        return b"MTrk" + struct.pack(">I", len(out)) + bytes(out)


class Song:
    def __init__(self, name, bpm, swing=False, seed=1):
        self.name, self.bpm, self.swing = name, bpm, swing
        self.tracks = []
        self.bar = 0  # current position, in bars
        self.rng = random.Random(seed)
        self.transpose = 0
        self.form = []    # the sections played, to play again (see lengthen)
        self.key = None   # the song's home root, e.g. "E2"
        self.parts = None # the band (see band())

    def tick(self, sixteenths):
        t = sixteenths * SIXTEENTH
        if self.swing:
            # Shuffle: the off-beat eighth moves to the last triplet.
            beat, pos = divmod(t, PPQ)
            pos = pos * 320 / 240 if pos <= 240 else 320 + (pos - 240) * 160 / 240
            t = beat * PPQ + pos
        return round(t)

    def track(self, *args, **kw):
        t = Track(self, *args, **kw)
        self.tracks.append(t)
        return t

    def human(self, vel, spread=6):
        return vel + self.rng.randint(-spread, spread)

    def save(self):
        end = self.bar * BAR * SIXTEENTH
        title, where = song_info(self.name)
        # The first track's name is the title of the whole file.
        tempo = Track(self, title, 0)
        tempo.events = []
        tempo.add(0, meta(2, COPYRIGHT), 0)
        for line in ("Title: " + title, "Game: %s (%s)" % (GAME, where),
                     "Music: " + AUTHOR, WEBSITE):
            tempo.add(0, meta(1, line), 0)
        tempo.add(0, b"\xFF\x51\x03" + (60_000_000 // self.bpm).to_bytes(3, "big"))
        tempo.add(0, b"\xFF\x58\x04\x04\x02\x18\x08")
        chunks = [tempo.chunk(end)] + [t.chunk(end) for t in self.tracks]
        data = b"MThd" + struct.pack(">IHHH", 6, 1, len(chunks), PPQ) + b"".join(chunks)
        OUT.mkdir(parents=True, exist_ok=True)
        (OUT / f"{self.name}.mid").write_bytes(data)
        seconds = self.bar * 4 * 60 / self.bpm
        return seconds


# --- notation --------------------------------------------------------------------------

def riff(track, start, text, transpose=0, vel=100):
    """Plays riff tokens from `start` (sixteenths); returns the length."""
    s = track.song
    pos = 0
    for tok in text.split():
        if tok == "|":
            continue
        name, _, length = tok.partition(":")
        length = float(length) if length else 2
        mods = ""
        while name and name[-1] in "pmbv>":
            mods = name[-1] + mods
            name = name[:-1]
        if name != "-":
            key = pitch(name) + transpose
            v = s.human(vel + (14 if ">" in mods else 0))
            at = start + pos
            if "m" in mods:
                for k in (key, key + 7):
                    track.note(at, min(length, 1) * 0.6, k, v - 18)
            elif "p" in mods:
                for k in (key, key + 7, key + 12):
                    track.note(at, length, k, v)
            else:
                if "b" in mods:
                    track.bend(at - 0.05, -1)
                    track.note(at, length, key, v)
                    for i in range(1, 5):
                        track.bend(at + i * 0.25, -1 + i / 4)
                else:
                    track.note(at, length, key, v)
                if "v" in mods and length >= 4:
                    for i in range(int((length - 2) * 4)):
                        track.bend(at + 2 + i / 4, 0.12 if i % 2 == 0 else -0.04)
                    track.bend(at + length, 0)
        pos += length
    return pos


def rhythm(track, start_bar, roots, pattern, vel=100, octave_shift=0):
    """Plays a 16-step pattern per bar over chord roots (one per bar, or a
    list of (root, bars))."""
    s = track.song
    bars = []
    for r in roots:
        if isinstance(r, tuple):
            bars += [r[0]] * r[1]
        else:
            bars.append(r)
    for b, root in enumerate(bars):
        if root is None:
            continue
        key0 = (pitch(root) if isinstance(root, str) else root) + octave_shift
        steps = pattern
        i = 0
        while i < len(steps):
            ch = steps[i]
            if ch in "Pmxo57b":
                length = 1
                while i + length < len(steps) and steps[i + length] == "-":
                    length += 1
                at = (start_bar + b) * BAR + i
                v = s.human(vel)
                if ch == "P":
                    for k in (key0, key0 + 7, key0 + 12):
                        track.note(at, length, k, v)
                elif ch == "m":
                    for k in (key0, key0 + 7):
                        track.note(at, 0.6, k, v - 20)
                else:
                    off = {"x": 0, "o": 12, "5": 7, "7": 10, "b": -2}[ch]
                    track.note(at, length, key0 + off, v)
            i += 1
    return len(bars)


def drums(track, start_bar, bars, pattern, fill=None, crash_first=True, vel=100):
    """pattern: {'k': 'x...x...', ...} of 16 steps. `fill` replaces the
    last bar's second half every 4 bars ({'s': '..xx'} of 8 steps, etc.)."""
    s = track.song
    for b in range(bars):
        last_of_phrase = fill and (b % 4 == 3 or b == bars - 1)
        for key, steps in pattern.items():
            for i, ch in enumerate(steps):
                if ch == "." or (last_of_phrase and i >= 8 and key != "k"):
                    continue
                v = {"x": vel, "X": vel + 20, "o": vel - 45}[ch]
                track.note((start_bar + b) * BAR + i, 1, DRUM_KEYS[key], s.human(v, 8))
        if last_of_phrase:
            for key, steps in fill.items():
                for i, ch in enumerate(steps):
                    if ch != ".":
                        v = {"x": vel, "X": vel + 20, "o": vel - 40}[ch]
                        track.note((start_bar + b) * BAR + 8 + i, 1, DRUM_KEYS[key], s.human(v, 8))
        if crash_first and b == 0:
            track.note((start_bar + b) * BAR, 4, CRASH, vel + 15)


def solo(track, start_bar, bars, scale_root, scale, rng, density=0.7, low=0, high=14, vel=104):
    """An improvised lead: a random walk on a scale, in phrases, with bends
    and vibrato on long notes."""
    root = pitch(scale_root)
    keys = [root + 12 * o + iv for o in range(3) for iv in scale]
    idx = (low + high) // 2
    pos = start_bar * BAR
    end = (start_bar + bars) * BAR
    while pos < end:
        phrase_end = min(end, pos + rng.choice((8, 12, 16)))
        while pos < phrase_end:
            length = rng.choice((1, 1, 2, 2, 2, 3, 4)) if rng.random() < density else rng.choice((4, 6, 8))
            length = min(length, phrase_end - pos)
            idx = max(low, min(high, idx + rng.choice((-2, -1, -1, 1, 1, 2, 3, -3))))
            key = keys[idx]
            v = vel + rng.randint(-10, 8)
            if length >= 4 and rng.random() < 0.4:
                track.bend(pos - 0.05, -1)
                track.note(pos, length, key, v)
                for i in range(1, 5):
                    track.bend(pos + i * 0.25, -1 + i / 4)
                track.bend(pos + length, 0)
            else:
                track.note(pos, length, key, v)
                if length >= 6:
                    for i in range(int((length - 2) * 4)):
                        track.bend(pos + 2 + i / 4, 0.1 if i % 2 == 0 else -0.04)
                    track.bend(pos + length, 0)
            pos += length
        pos = phrase_end + rng.choice((0, 2, 4))
        if pos > end:
            pos = end


MINOR_PENT = (0, 3, 5, 7, 10)
MAJOR_PENT = (0, 2, 4, 7, 9)
BLUES = (0, 3, 5, 6, 7, 10)
MINOR = (0, 2, 3, 5, 7, 8, 10)
PHRYGIAN = (0, 1, 3, 5, 7, 8, 10)

# Drum styles: (pattern, fill)
ROCK = ({"k": "x.......x.x.....", "s": "....x.......x...", "h": "x.x.x.x.x.x.x.x."},
        {"s": "x.x.xxxx", "u": "........"})
ROCK16 = ({"k": "x.....x.x.x.....", "s": "....x.......x...", "h": "xxxxxxxxxxxxxxxx"},
          {"s": "xxxx", "u": "....xx", "l": "......xx"})
PUNK = ({"k": "x.x.....x.x.....", "s": "....x.......x...", "h": "x.x.x.x.x.x.x.x."},
        {"s": "xxxxxxxx"})
THRASH = ({"k": "x.x.x.x.x.x.x.x.", "s": "....x.......x...", "r": "x.x.x.x.x.x.x.x."},
          {"s": "xxxx", "t": "....x", "u": ".....x", "l": "......xx"})
GALLOP = ({"k": "x.xxx.xxx.xxx.xx", "s": "....x.......x...", "h": "x.x.x.x.x.x.x.x."},
          {"s": "x.x.", "t": "....xx", "l": "......xx"})
SHUFFLE = ({"k": "x.....x.x.......", "s": "....x.......x...", "h": "x.x.x.x.x.x.x.x."},
           {"s": "x.xxx.x."})
HALFTIME = ({"k": "x.........x.....", "s": "........x.......", "h": "x.x.x.x.x.x.x.x."},
            {"s": "....x.x.", "l": "......x."})
DOOM = ({"k": "x.......x.....x.", "s": "........x.......", "r": "x...x...x...x..."},
        {"u": "x.x.", "l": "....x.x.", "f": "......xx"})
FUNK = ({"k": "x..x..x...x..x..", "s": "....x..o.o..x...", "h": "xxxxxxxxxxxxxxxx"},
        {"s": "x.xox.xx"})
MARCH = ({"k": "x...x...x...x...", "s": "..o.x.o.xxo.x.oo", "h": "x...x...x...x..."},
         {"s": "xxxxxxxx"})
STOMP = ({"k": "x..x....x..x....", "s": "....X.......X...", "h": "x.x.x.x.x.x.x.x."},
         {"s": "....xxxx", "l": "x.x....."})


def band(song, lead="distortion", rhythm_prog="distortion", bass="pickbass", extra=None):
    t = {
        "drums": song.track("Drums", 9, None, 110),
        "bass": song.track("Bass", 1, bass, 112),
        "gtr": song.track("Rhythm guitar", 2, rhythm_prog, 96, pan=44),
        "lead": song.track("Lead", 3, lead, 100, pan=84),
    }
    if extra:
        t["extra"] = song.track(extra.title(), 4, extra, 84, pan=64)
    song.parts = t
    return t


def section(song, t, bars, roots, gtr, bass_pat, drum_style, melody=None, mel_transpose=0,
            extra_pat=None, extra_roots=None, extra_octave=12, solo_args=None, vel=100):
    """A section of `bars` bars: guitar rhythm (pattern string or riff
    text), bass, drums, optional melody (riff text), extra instrument."""
    song.form.append((section, (song, t, bars, roots, gtr, bass_pat, drum_style),
                      dict(melody=melody, mel_transpose=mel_transpose, extra_pat=extra_pat,
                           extra_roots=extra_roots, extra_octave=extra_octave,
                           solo_args=solo_args, vel=vel)))
    if song.key is None:
        song.key = (gtr[5:].split()[0].split(":")[0].rstrip("pmbv>") if gtr and gtr.startswith("riff:")
                    else _expand(roots, 1)[0])
    b0 = song.bar
    if gtr and gtr.startswith("riff:"):
        text = gtr[5:]
        n = 0
        while n < bars * BAR:
            n += riff(t["gtr"], b0 * BAR + n, text, vel=vel)
        bass_text = " ".join(_bassify(tok) for tok in text.split())
        n = 0
        while n < bars * BAR:
            n += riff(t["bass"], b0 * BAR + n, bass_text, transpose=-12, vel=vel + 6)
    else:
        if gtr:
            rhythm(t["gtr"], b0, _expand(roots, bars), gtr, vel)
        if bass_pat:
            rhythm(t["bass"], b0, _expand(roots, bars), bass_pat, vel + 8, octave_shift=-12)
    if drum_style:
        drums(t["drums"], b0, bars, drum_style[0], drum_style[1], vel=vel)
    if melody:
        n = 0
        while n < bars * BAR:
            n += riff(t["lead"], b0 * BAR + n, melody, transpose=mel_transpose, vel=vel + 2)
    if extra_pat and "extra" in t:
        rhythm(t["extra"], b0, _expand(extra_roots or roots, bars), extra_pat, vel - 16,
               octave_shift=extra_octave)
    if solo_args:
        solo(t["lead"], b0, bars, rng=song.rng, **solo_args)
    song.bar += bars


def _bassify(tok):
    """A riff token for the bass: the root, never chords or bends."""
    if tok == "|":
        return tok
    name, _, length = tok.partition(":")
    name = name.rstrip("pmbv>")
    return f"{name}:{length}" if length else name


def _expand(roots, bars):
    out = []
    for r in roots:
        out += [r[0]] * r[1] if isinstance(r, tuple) else [r]
    return (out * (bars // len(out) + 1))[:bars]


def intro_hit(song, t, root, bars=1, roll=True):
    """A drum roll into a band hit (the title's 'implosion')."""
    b0 = song.bar * BAR
    d = t["drums"]
    if roll:
        for i in range(16 * bars):
            frac = i / (16 * bars)
            key = SNARE if i < 16 * bars - 4 else (TOM_HI, TOM_MID, TOM_LO, TOM_FLOOR)[i % 4]
            d.note(b0 + i, 1, key, 50 + int(70 * frac))
    song.bar += bars


# --- the songs ------------------------------------------------------------------------

def song_title():
    """'Hard Boiled': fast, explosive E minor rock, the opening shot."""
    s = Song("title", 156, seed=11)
    t = band(s)
    intro_hit(s, t, "E2")
    # The hit: crash and a held chord, then the chugging riff.
    t["drums"].note(s.bar * BAR, 4, CRASH, 127)
    t["drums"].note(s.bar * BAR, 1, KICK, 127)
    riff(t["gtr"], s.bar * BAR, "E2p>:16", vel=118)
    riff(t["bass"], s.bar * BAR, "E1:16", vel=120)
    riff(t["lead"], s.bar * BAR, "B4b:8 E5v:8", vel=112)
    s.bar += 1
    main = ("riff:E2m:1 E2m:1 E2m:1 E2m:1 G2p>:2 E2m:1 E2m:1 F#2p>:2 E2m:1 E2m:1 F2p>:2 E2m:1 E2m:1 "
            "| E2m:1 E2m:1 E2m:1 E2m:1 A2p>:2 E2m:1 E2m:1 G2p>:3 F#2p:3 E2p:2")
    section(s, t, 4, None, main, None, ROCK16)
    section(s, t, 4, None, main, None, ROCK16,
            melody="E4:4 G4:2 A4:2 B4:6 A4:2 | G4:2 A4:2 G4:2 E4:2 D4:4 E4:4 "
                   "| E4:4 G4:2 A4:2 B4:4 D5:4 | E5v:12 -:4")
    chorus = [("C2", 1), ("D2", 1), ("E2", 2)]
    section(s, t, 8, chorus, "P-----P-----P-P-", "x-x-x-x-x-x-x-x-", ROCK,
            melody="G4:4 A4:4 B4:4 D5:4 | E5:6 D5:2 B4:8 | G4:4 A4:4 B4:2 A4:2 G4:4 | E4v:16")
    section(s, t, 4, [("A2", 1), ("C3", 1), ("B2", 2)], "P-mmP-mmP-mmP-mm", "x-x-xox-x-x-xox-", GALLOP,
            solo_args=dict(scale_root="E3", scale=MINOR_PENT))
    section(s, t, 4, [("C2", 1), ("D2", 1), ("B1", 2)], "P-mmP-mmP-mmP-mm", "x-x-xox-x-x-xox-", GALLOP,
            solo_args=dict(scale_root="E3", scale=MINOR_PENT, low=4, high=14))
    section(s, t, 4, None, main, None, ROCK16)
    return s


def song_day1():
    """Outpost Gate: bright, open A major rock, organ on top."""
    s = Song("level01", 138, seed=21)
    t = band(s, lead="overdrive", rhythm_prog="overdrive", extra="organ")
    prog = ["A2", "A2", "D2", "E2"]
    section(s, t, 4, prog, "P--P--P-P--P-P--", "x-x-x-x-x-x-x-o-", ROCK,
            extra_pat="P-------P-------")
    section(s, t, 8, prog, "P--P--P-P--P-P--", "x-x-x-x-x-x-x-o-", ROCK,
            melody="C#5:4 B4:2 A4:2 E4:4 A4:4 | B4:4 C#5:4 B4:8 | D5:4 C#5:2 B4:2 A4:4 F#4:4 | E4v:12 -:4",
            extra_pat="P-------P-------")
    section(s, t, 8, ["D2", "E2", "F#2", "E2"], "P-P-P-P-P-P-P-P-", "x-x-x-x-x-x-x-x-", PUNK,
            melody="F#5:6 E5:2 D5:4 C#5:4 | E5:8 B4:8 | A5:6 G#5:2 F#5:4 E5:4 | E5v:16",
            extra_pat="P---P---P---P---")
    section(s, t, 8, prog, "P--P--P-P--P-P--", "x-x-x-x-x-x-x-o-", ROCK,
            solo_args=dict(scale_root="A3", scale=MAJOR_PENT), extra_pat="P-------P-------")
    return s


def song_day2():
    """Supply Depot: a fast boogie in E, Chuck Berry with distortion."""
    s = Song("level02", 150, swing=True, seed=22)
    t = band(s, lead="overdrive", rhythm_prog="overdrive", bass="bass")
    boogie = "riff:E2:2 G#2:2 B2:2 C#3:2 D3:2 C#3:2 B2:2 G#2:2"
    s.key = "E2"
    blues = [("E2", 4), ("A2", 2), ("E2", 2), ("B2", 1), ("A2", 1), ("E2", 2)]

    def boogie_bars(roots, bars, melody=None, solo_args=None):
        s.form.append((boogie_bars, (roots, bars), dict(melody=melody, solo_args=solo_args)))
        b0 = s.bar
        for b, root in enumerate(_expand(roots, bars)):
            tr = pitch(root) - pitch("E2")
            riff(t["gtr"], (b0 + b) * BAR, boogie[5:], transpose=tr, vel=98)
            riff(t["bass"], (b0 + b) * BAR, boogie[5:], transpose=tr - 12, vel=104)
        drums(t["drums"], b0, bars, *SHUFFLE)
        if melody:
            n = 0
            while n < bars * BAR:
                n += riff(t["lead"], b0 * BAR + n, melody)
        if solo_args:
            solo(t["lead"], b0, bars, rng=s.rng, **solo_args)
        s.bar += bars

    boogie_bars(blues, 12, melody="B4b:4 G4:2 E4:2 G4:4 E4:4 | -:16 | B4b:4 G4:2 E4:2 A4:4 G4:4 | E4v:8 -:8")
    boogie_bars(blues, 12, solo_args=dict(scale_root="E3", scale=BLUES, low=3, high=12))
    boogie_bars(blues, 12, melody="E5:2 E5:2 D5:2 B4:2 D5:4 B4:4 | A4:4 G4:4 E4:8")
    return s


def song_day3():
    """Coolant Works: D minor funk rock, slap bass and clean guitar."""
    s = Song("level03", 112, seed=23)
    t = band(s, lead="overdrive", rhythm_prog="clean", bass="slapbass", extra="distortion")
    prog = [("D2", 2), ("G2", 1), ("A2", 1)]
    section(s, t, 4, prog, "P.m.P.mmP..mP.m.", "x..x.ox.x..x.ox.", FUNK)
    section(s, t, 8, prog, "P.m.P.mmP..mP.m.", "x..x.ox.x..x.ox.", FUNK,
            melody="D5:3 F5:3 G5:2 A5:4 G5:2 F5:2 | D5:8 -:8 | C5:3 D5:3 F5:2 G5:4 F5:2 D5:2 | A4v:8 -:8",
            extra_pat="P-------........")
    section(s, t, 8, [("Bb1", 2), ("C2", 2)], "P-P-P-P-P-P-P-P-", "x.xox.xox.xox.xo", ROCK16,
            extra_pat="P---P---P---P---", solo_args=dict(scale_root="D3", scale=MINOR_PENT))
    return s


def song_day4():
    """Old Barracks: fast G major punk rock."""
    s = Song("level04", 172, seed=24)
    t = band(s)
    prog = ["G2", "G2", "C3", "D3", "E2", "C2", "D2", "D2"]
    section(s, t, 8, prog, "P-P-P-P-P-P-P-P-", "x-x-x-x-x-x-x-x-", PUNK)
    section(s, t, 8, prog, "P-P-P-P-P-P-P-P-", "x-x-x-x-x-x-x-x-", PUNK,
            melody="B4:4 B4:4 D5:4 B4:4 | C5:8 A4:8 | G4:4 A4:4 B4:4 D5:4 | A4:16 "
                   "| B4:4 B4:4 D5:4 E5:4 | G5:8 E5:8 | D5:4 B4:4 A4:4 G4:4 | A4v:16")
    section(s, t, 8, ["C3", "D3", "G2", "E2"], "P---P---P-P-P---", "x-x-x-x-x-x-x-x-", ROCK,
            melody="E5:8 D5:8 | B4:8 G4:8 | C5:4 D5:4 E5:4 G5:4 | D5v:16")
    section(s, t, 8, prog, "P-P-P-P-P-P-P-P-", "x-x-x-x-x-x-x-x-", PUNK,
            solo_args=dict(scale_root="G3", scale=MAJOR_PENT))
    return s


def song_aft1():
    """Signal Tower: a bluesy hard-rock shuffle in A."""
    s = Song("level05", 112, swing=True, seed=25)
    t = band(s, lead="overdrive", rhythm_prog="distortion", bass="bass", extra="organ")
    main = "riff:A2p:3 -:1 A2m:1 A2m:1 C3p:2 A2p:2 D3p:3 C3p:3 | A2p:3 -:1 A2m:1 A2m:1 G2p:2 E2p:4 G2p:2"
    section(s, t, 4, None, main, None, SHUFFLE)
    section(s, t, 8, None, main, None, SHUFFLE,
            melody="E5b:4 C5:2 A4:2 C5:4 A4:4 | -:16 | G4:2 A4:2 C5:2 D5:2 E5:4 D5:2 C5:2 | A4v:16")
    section(s, t, 8, [("D2", 2), ("A2", 2), ("E2", 1), ("D2", 1), ("A2", 2)], "P--mP--mP--mP--m",
            "x--xo--xx--xo--x", SHUFFLE, extra_pat="P-------P-------",
            solo_args=dict(scale_root="A3", scale=BLUES, low=3, high=13))
    return s


def song_aft2():
    """Flooded Annex: a slow, moody half-time groove in E minor."""
    s = Song("level06", 96, seed=26)
    t = band(s, lead="clean", rhythm_prog="overdrive", bass="bass", extra="strings")
    prog = ["E2", "C2", "A1", "B1"]
    section(s, t, 4, prog, "P-------P---P---", "x-----x-x-----x-", HALFTIME,
            extra_pat="P---------------")
    section(s, t, 8, prog, "P-------P---P---", "x-----x-x-----x-", HALFTIME,
            melody="B4:4 E5:4 D5:2 B4:6 | G4:4 E4:4 G4:8 | A4:4 C5:4 B4:2 A4:6 | F#4v:16",
            extra_pat="P---------------")
    section(s, t, 8, ["C2", "D2", "E2", "E2"], "P-mmP-mmP-mmP-mm", "x-x-x-x-x-x-x-x-", ROCK,
            extra_pat="P-------P-------", solo_args=dict(scale_root="E3", scale=MINOR_PENT, density=0.5))
    return s


def song_aft3():
    """Machine Halls: mechanical 16th chugs in D, synth lead."""
    s = Song("level07", 132, seed=27)
    t = band(s, lead="lead", extra="strings")
    main = "riff:D2m:1 D2m:1 D2m:1 D2m:1 D2m:1 D2m:1 F2p:2 D2m:1 D2m:1 D2m:1 D2m:1 G2p:2 F2p:2"
    section(s, t, 8, None, main, None, ROCK16)
    section(s, t, 8, None, main, None, ROCK16,
            melody="A4:2 A4:2 D5:4 C5:2 A4:2 F4:4 | G4:4 A4:12 | A4:2 A4:2 D5:4 F5:4 E5:4 | D5v:16")
    section(s, t, 8, [("Bb1", 2), ("C2", 2)], "mmmmP---mmmmP---", "xxxxx---xxxxx---", GALLOP,
            extra_pat="P---------------", solo_args=dict(scale_root="D3", scale=MINOR, high=15))
    return s


def song_aft4():
    """The Quarry: a heavy, swaggering stomp in drop D."""
    s = Song("level08", 100, seed=28)
    t = band(s, lead="overdrive")
    main = "riff:D2p>:3 D2m:1 D2m:1 D2m:1 F2p:2 D2m:2 G2p:3 F2p:3 | D2p>:3 D2m:1 D2m:1 D2m:1 C3p:2 A2p:4 -:2"
    section(s, t, 4, None, main, None, STOMP)
    section(s, t, 8, None, main, None, STOMP,
            melody="A4b:6 F4:2 D4:8 | -:16 | C5:4 A4:2 G4:2 F4:4 D4:4 | D4v:16")
    section(s, t, 8, [("G2", 1), ("F2", 1), ("D2", 2)], "P-----P-----P-P-", "x-----x-----x-x-", STOMP,
            solo_args=dict(scale_root="D3", scale=BLUES))
    return s


def song_sun1():
    """Relay Station: F# minor rock with brass stabs, the light going."""
    s = Song("level09", 126, seed=29)
    t = band(s, extra="brass")
    prog = ["F#2", "D2", "A2", "E2"]
    section(s, t, 4, prog, "P-mmP-mmP-mmP-mm", "x-x-x-x-x-x-x-x-", ROCK, extra_pat="P-.P............")
    section(s, t, 8, prog, "P-mmP-mmP-mmP-mm", "x-x-x-x-x-x-x-x-", ROCK,
            melody="C#5:4 F#5:4 E5:2 C#5:6 | D5:4 C#5:4 A4:8 | C#5:4 E5:4 A5:4 G#5:4 | G#5v:16",
            extra_pat="P-.P............")
    section(s, t, 8, ["B1", "C#2", "D2", "E2"], "P---P---P---P-P-", "x-x-x-x-x-x-x-x-", ROCK16,
            extra_pat="P---P---P---P---", solo_args=dict(scale_root="F#3", scale=MINOR_PENT))
    return s


def song_sun2():
    """Cargo Lifts: driving B minor, everything moving."""
    s = Song("level10", 144, seed=30)
    t = band(s)
    main = "riff:B1m:1 B1m:1 B1p:2 B1m:1 B1m:1 D2p:2 B1m:1 B1m:1 E2p:2 D2p:2 C#2p:2"
    section(s, t, 8, None, main, None, ROCK16)
    section(s, t, 8, [("G2", 2), ("A2", 2), ("B2", 4)], "P-P-P-P-P-P-P-P-", "x-x-x-x-x-x-x-x-", PUNK,
            melody="B4:4 D5:4 F#5:8 | E5:4 D5:4 A4:8 | B4:4 D5:4 F#5:4 A5:4 | F#5v:16 | -:16 | -:16 | -:16 | -:16")
    section(s, t, 8, None, main, None, GALLOP, solo_args=dict(scale_root="B2", scale=MINOR_PENT, low=3, high=13))
    return s


def song_sun3():
    """Archive Vaults: a slow, dark doom riff with organ."""
    s = Song("level11", 84, seed=31)
    t = band(s, lead="distortion", extra="organ")
    main = "riff:E2p:6 G2p:2 F#2p:4 F2p:4 | E2p:4 -:2 E2m:1 E2m:1 Bb2p:6 A2p:2"
    section(s, t, 4, None, main, None, DOOM)
    section(s, t, 8, None, main, None, DOOM,
            melody="B4v:8 C5:4 B4:4 | Bb4v:8 A4:4 G4:4 | E4v:16 | -:16",
            extra_pat="P---------------", extra_roots=["E2", "E2", "C2", "B1"])
    section(s, t, 4, ["C2", "B1", "Bb1", "B1"], "P-------P-------", "x-------x-------", DOOM,
            solo_args=dict(scale_root="E3", scale=BLUES, density=0.4))
    return s


def song_sun4():
    """Reactor Ring: fast E minor thrash."""
    s = Song("level12", 184, seed=32)
    t = band(s)
    main = "riff:E2m:1 E2m:1 E2m:1 E2m:1 F2p:2 E2m:1 E2m:1 G2p:2 E2m:1 E2m:1 F#2p:2 F2p:2"
    section(s, t, 8, None, main, None, THRASH)
    section(s, t, 8, [("C2", 2), ("D2", 2), ("E2", 4)], "P-mmmmmmP-mmmmmm", "x-xxxxxxx-xxxxxx", THRASH,
            melody="E5:4 D5:4 B4:8 | C5:4 D5:4 E5:8 | G5:4 F#5:4 E5:4 D5:4 | E5v:16")
    section(s, t, 8, None, main, None, THRASH, solo_args=dict(scale_root="E3", scale=MINOR, density=0.9))
    return s


def song_night1():
    """Sunken Yard: night falls. Sparse, menacing C minor with toms."""
    s = Song("level13", 104, seed=33)
    t = band(s, lead="clean", extra="strings")
    section(s, t, 4, ["C2", "C2", "Ab1", "G1"], "P---------------", "x-------x--x----",
            ({"k": "x.........x.....", "l": "........x.....x.", "h": "..x...x...x...x."}, None),
            extra_pat="P---------------")
    section(s, t, 8, ["C2", "C2", "Ab1", "G1"], "P-----m.P-----m.", "x-------x--x----",
            ({"k": "x.........x.....", "s": "........x.......", "h": "..x...x...x...x."},
             {"l": "x.x.", "f": "....x.x."}),
            melody="G4:6 Ab4:2 G4:8 | Eb4:6 F4:2 D4:8 | C4:6 Eb4:2 G4:4 C5:4 | B4v:16",
            extra_pat="P---------------")
    section(s, t, 8, ["F2", "G2", "Ab2", "G2"], "P-mmP-mmP-mmP-mm", "x-x-x-x-x-x-x-x-", ROCK,
            extra_pat="P-------P-------", solo_args=dict(scale_root="C3", scale=MINOR, density=0.5))
    return s


def song_night2():
    """Command Deck: a D minor march with brass."""
    s = Song("level14", 128, seed=34)
    t = band(s, extra="brass")
    prog = ["D2", "D2", "Bb1", "C2"]
    section(s, t, 4, prog, "P-mmP-mmP-mmP-mm", "x-x-x-x-x-x-x-x-", MARCH, extra_pat="P--P--P-P-------")
    section(s, t, 8, prog, "P-mmP-mmP-mmP-mm", "x-x-x-x-x-x-x-x-", MARCH,
            melody="D5:6 E5:2 F5:4 D5:4 | A5:8 G5:4 F5:4 | Bb4:4 D5:4 C5:4 Bb4:4 | A4v:16",
            extra_pat="P--P--P-P-------")
    section(s, t, 8, ["G2", "A2", "Bb2", "A2"], "P---P---P-P-P---", "x-x-x-x-x-x-x-x-", ROCK16,
            extra_pat="P-------P---P---", solo_args=dict(scale_root="D3", scale=MINOR))
    return s


def song_night3():
    """Black Gate: aggressive, Phrygian E."""
    s = Song("level15", 160, seed=35)
    t = band(s, extra="strings")
    main = "riff:E2m:1 E2m:1 F2p>:2 E2m:1 E2m:1 E2m:1 E2m:1 C3p:2 B2p:2 F2p>:4"
    section(s, t, 8, None, main, None, GALLOP)
    section(s, t, 8, None, main, None, THRASH,
            melody="E5:4 F5:4 E5:4 C5:4 | B4:8 F4:8 | G4:4 A4:4 B4:4 C5:4 | B4v:16",
            extra_pat="P---------------", extra_roots=["E2", "F2", "E2", "D2"])
    section(s, t, 8, [("F2", 2), ("E2", 2)], "mmmmP---mmmmP---", "xxxxx---xxxxx---", GALLOP,
            solo_args=dict(scale_root="E3", scale=PHRYGIAN, density=0.9))
    return s


def song_night4():
    """The Core: the finale. Epic E minor turning to G major."""
    s = Song("level32", 168, seed=36)
    t = band(s, extra="strings")
    intro_hit(s, t, "E2")
    main = "riff:E2m:1 E2m:1 E2m:1 E2m:1 G2p:2 A2p:2 E2m:1 E2m:1 E2m:1 E2m:1 Bb2p:2 A2p:2"
    section(s, t, 8, None, main, None, THRASH)
    section(s, t, 8, ["G2", "D2", "E2", "C2"], "P-------P---P---", "x-x-x-x-x-x-x-x-", ROCK,
            melody="B4:4 D5:4 G5:8 | F#5:4 E5:4 D5:8 | E5:4 G5:4 B5:4 A5:4 | G5v:16",
            extra_pat="P---------------")
    section(s, t, 8, ["C2", "D2", "B1", "E2"], "P-mmP-mmP-mmP-mm", "x-xox-xox-xox-xo", GALLOP,
            extra_pat="P-------P-------", solo_args=dict(scale_root="E3", scale=MINOR, density=0.85))
    section(s, t, 8, ["G2", "D2", "E2", "C2"], "P-P-P-P-P-P-P-P-", "x-x-x-x-x-x-x-x-", PUNK,
            melody="G5:8 F#5:8 | E5:8 D5:8 | E5:4 G5:4 B5:4 D6:4 | B5v:16",
            extra_pat="P---------------")
    return s


def song_inter():
    """Between levels: a laid-back victory groove in A."""
    s = Song("inter", 108, swing=True, seed=40)
    t = band(s, lead="overdrive", rhythm_prog="clean", bass="bass", extra="organ")
    section(s, t, 8, ["A2", "D2", "A2", "E2"], "P--mP--mP--mP--m", "x--xo--xx--xo--x", SHUFFLE,
            melody="E5:4 C#5:2 A4:2 B4:4 A4:4 | F#4:4 A4:4 -:8 | E5:4 C#5:2 A4:2 B4:4 C#5:4 | A4v:12 -:4",
            extra_pat="P-------P-------")
    return s


def song_ending():
    """The end: a triumphant anthem in E major, the sun coming up."""
    s = Song("ending", 120, seed=41)
    t = band(s, lead="overdrive", rhythm_prog="overdrive", extra="strings")
    prog = ["E2", "B1", "C#2", "A1"]
    section(s, t, 4, prog, "P---------------", "x---------------", None,
            melody="G#4v:16 | F#4v:16 | E4:8 F#4:8 | E4v:16", extra_pat="P---------------")
    section(s, t, 8, prog, "P--P--P-P--P-P--", "x-x-x-x-x-x-x-x-", ROCK,
            melody="B4:4 E5:4 G#5:6 F#5:2 | F#5:8 D#5:8 | E5:4 C#5:4 G#5:4 E5:4 | A5:8 G#5:4 F#5:4",
            extra_pat="P---------------")
    section(s, t, 8, ["A1", "B1", "G#1", "C#2", "A1", "B1", "E2", "E2"], "P-P-P-P-P-P-P-P-",
            "x-x-x-x-x-x-x-x-", ROCK16,
            melody="C#6:6 B5:2 A5:8 | B5:6 A5:2 G#5:8 | G#5:4 F#5:4 E5:4 D#5:4 | C#5:8 E5:8 "
                   "| A5:6 G#5:2 F#5:8 | B5:6 A5:2 G#5:8 | E6v:16 | -:16",
            extra_pat="P-------P-------")
    section(s, t, 8, prog, "P--P--P-P--P-P--", "x-x-x-x-x-x-x-x-", ROCK,
            solo_args=dict(scale_root="E3", scale=MAJOR_PENT, density=0.75), extra_pat="P---------------")
    return s


def breakdown(song):
    """Between passes: four bars of drums and bass with the guitar ringing,
    then a bar of rolling toms into the next pass."""
    t, key = song.parts, song.key
    b0 = song.bar
    drums(t["drums"], b0, 4, *HALFTIME, vel=92)
    rhythm(t["gtr"], b0, [key, key, key, key], "P---------------", 88)
    rhythm(t["bass"], b0, [key] * 4, "x-----x-x-----x-", 104, octave_shift=-12)
    if "extra" in t:
        rhythm(t["extra"], b0, [key] * 4, "P---------------", 78, octave_shift=12)
    song.bar += 4
    intro_hit(song, t, key)


def lengthen(song, minutes):
    """Plays the song's form again until it lasts `minutes`: each time with
    new solos (the random walk carries on), a breakdown between passes and
    the last pass a whole step up."""
    form = list(song.form)
    bar_secs = 4 * 60 / song.bpm
    form_bars = song.bar
    target = minutes * 60
    passes = 1
    while (form_bars * passes + 5 * (passes - 1)) * bar_secs < target:
        passes += 1
    for p in range(1, passes):
        breakdown(song)
        if p == passes - 1 and passes > 2:
            song.transpose = 2
        for fn, args, kw in form:
            fn(*args, **kw)
    song.transpose = 0
    song.form = form


# --- the generated songs: one style per wing, one song per level ----------------------------

NOTE_NAMES = ["C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"]


def note_name(midi):
    return f"{NOTE_NAMES[midi % 12]}{midi // 12 - 1}"


def random_melody(rng, root, scale, bars, low=0, high=14, rests=0.12):
    """A riff text of `bars` bars: a random walk on the scale, in eighths and
    quarters, ending on a long root so that the phrase rounds off."""
    base = pitch(root)
    degs = []
    for octave in (0, 1, 2):
        degs += [base + 12 * octave + d for d in scale]
    pos = len(scale) + rng.randint(0, len(scale) - 1)
    toks, left = [], bars * BAR - 8
    while left > 0:
        ln = min(left, rng.choice((2, 2, 4, 4, 2, 6, 8)))
        if rng.random() < rests:
            toks.append(f"-:{ln}")
        else:
            pos = max(low, min(min(high, len(degs) - 1), pos + rng.choice((-2, -1, -1, 0, 1, 1, 2, 3))))
            toks.append(f"{note_name(degs[pos])}{rng.choice(('', '', 'v', '>'))}:{ln}")
        left -= ln
    toks.append(f"{note_name(degs[len(scale)])}v:8")
    return " ".join(toks)


# name, tempo range, instruments, rhythm patterns, drum styles, scales, progressions (degrees as semitones)
WING_STYLES = {
    # TV studio: a big-band rock theme tune with stabbing brass
    4: dict(bpm=(118, 134), lead="overdrive", rg="clean", bass="slapbass", extra="brass", scale=MAJOR_PENT,
            gtr="P-P-P-P-P-P-P-P-", bass_pat="x-xox-x-x-xox-x-", drums=ROCK, extra_pat="P---P---P-P-----",
            roots=["C2", "D2", "E2", "F2", "G2", "A2"], prog=[(0, 5, 7, 5), (0, 3, 5, 7), (0, 7, 5, 3)]),
    # dot-com office: funk with an organ, slap bass
    5: dict(bpm=(104, 122), lead="clean", rg="clean", bass="slapbass", extra="organ", scale=MINOR_PENT,
            gtr="m-m-P-m-m-m-P-m-", bass_pat="x-x-xo-xx-x-xo-5", drums=FUNK, extra_pat="P-------P-------",
            roots=["D2", "E2", "G2", "A2"], prog=[(0, 0, 5, 7), (0, 3, 5, 3), (0, 10, 8, 7)]),
    # rave warehouse: fast, four on the floor, saw lead
    6: dict(bpm=(148, 172), lead="lead", rg="distortion", bass="pickbass", extra="strings", scale=PHRYGIAN,
            gtr="mmmmmmmmmmmmmmmm", bass_pat="xoxoxoxoxoxoxoxo", drums=PUNK, extra_pat="P---------------",
            roots=["E2", "F#2", "A2", "B2"], prog=[(0, 0, 8, 7), (0, 1, 0, 10), (0, 3, 1, 0)]),
    # drive-in: surf and spook, twangy and echoing
    7: dict(bpm=(126, 150), lead="overdrive", rg="clean", bass="pickbass", extra="organ", scale=BLUES,
            gtr="P--P--P-P--P-P--", bass_pat="x-x-x-x-x-x-x-o-", drums=SHUFFLE, extra_pat="P---------------",
            roots=["A2", "D2", "E2", "G2"], prog=[(0, 0, 5, 7), (0, 5, 0, 7), (0, 3, 5, 7)]),
    # the bunker: heavy, mechanical, strings over a gallop
    8: dict(bpm=(152, 176), lead="distortion", rg="distortion", bass="pickbass", extra="strings", scale=MINOR,
            gtr="P-mmP-mmP-mmP-mm", bass_pat="x-xox-xox-xox-xo", drums=GALLOP, extra_pat="P-------P-------",
            roots=["E2", "D2", "C2", "F#2"], prog=[(0, 0, 8, 7), (0, 8, 7, 5), (0, 1, 0, 10)]),
}


def song_wing(n):
    wing = (n - 1) // 4 + 1
    st = WING_STYLES[wing]
    rng = random.Random(n * 977)
    k = (n - 1) % 4
    lo, hi = st["bpm"]
    bpm = lo + (hi - lo) * k // 3
    root = st["roots"][(n + k) % len(st["roots"])]
    prog = [note_name(pitch(root) + d) for d in rng.choice(st["prog"])]
    s = Song("level%02d" % n, bpm, swing=wing == 7 and k % 2 == 0, seed=n * 31)
    t = band(s, lead=st["lead"], rhythm_prog=st["rg"], bass=st["bass"], extra=st["extra"])
    s.key = root
    mel = lambda bars: random_melody(rng, note_name(pitch(root) + 12 * 2), st["scale"], bars)
    section(s, t, 4, prog, st["gtr"], st["bass_pat"], st["drums"], extra_pat=st["extra_pat"])
    section(s, t, 8, prog, st["gtr"], st["bass_pat"], st["drums"], melody=mel(2), extra_pat=st["extra_pat"])
    section(s, t, 8, prog[::-1], st["gtr"], st["bass_pat"], st["drums"], melody=mel(4), extra_pat=st["extra_pat"])
    section(s, t, 8, prog, st["gtr"], st["bass_pat"], st["drums"],
            solo_args=dict(scale_root=note_name(pitch(root) + 12), scale=st["scale"]), extra_pat=st["extra_pat"])
    return s


def song_wing_maker(n):
    def make():
        return song_wing(n)
    make.__name__ = "song_level%02d" % n
    return make


# Minimum length of each song, minutes: 3, but the intermission stays short.
LENGTHS = {"inter": 0}


SONGS = [song_title, song_day1, song_day2, song_day3, song_day4, song_aft1, song_aft2, song_aft3,
         song_aft4, song_sun1, song_sun2, song_sun3, song_sun4, song_night1, song_night2,
         song_night3] + [song_wing_maker(n) for n in range(16, 32)] + [song_night4, song_inter, song_ending]


def main():
    total = 0
    for make in SONGS:
        s = make()
        lengthen(s, LENGTHS.get(s.name, 3))
        secs = s.save()
        total += secs
        print(f"{s.name + '.mid':14} {s.bpm:3} bpm  {s.bar:3} bars  {int(secs) // 60}:{int(secs) % 60:02}")
    print(f"{len(SONGS)} songs, {int(total) // 60} minutes")


if __name__ == "__main__":
    main()
