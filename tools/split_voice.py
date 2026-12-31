#!/usr/bin/env python3
"""Cuts one ElevenLabs recording into Frankie's voice lines.

    python tools/split_voice.py CODE RECORDING [--words WORDS.json] [--install] [--gap SECONDS]

RECORDING is the audio of one generation made as described in
art/voice/settings.json (every line of art/voice/CODE.txt, in order,
separated by [long pause]). The recording is cut at the silences longer than
the gap (by default the longest silences, as many as the lines need), the pieces are matched to the lines in order, and each is processed
(high-pass, trimmed, normalised, soft-clipped, faded) into a mono 22050 Hz
16-bit WAV. Without --install the files go to build/voice/CODE/; with it,
into data/lang/CODE/sounds/ as v<id>.wav, 8 characters at most (tools/shortnames.py; English: data/sounds/).
With --words (the word timestamps ElevenLabs' transcription of the recording
returns, as JSON with a "words" list) the lines are cut by counting words, which
is reliable even when the pauses are short; use it by default. If the number of pieces differs from the number of lines, nothing is written;
change --gap and try again. Needs ffmpeg and numpy.
"""
import argparse, json, re, subprocess, sys, wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from shortnames import short_path  # noqa: E402
import numpy as np

ROOT = Path(__file__).resolve().parent.parent
SET = json.loads((ROOT / "art/voice/settings.json").read_text(encoding="utf-8"))
SR = SET["process"]["sample_rate"]


def line_ids(code):
    ids = []
    for l in (ROOT / f"art/voice/{code}.txt").read_text(encoding="utf-8").splitlines():
        m = re.match(r"^([a-z0-9]+):\s", l)
        if m:
            ids.append(m.group(1))
    return ids


def decode(path):
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", str(path), "-f", "s16le",
                          "-ac", "1", "-ar", str(SR), "-"], capture_output=True, check=True).stdout
    return np.frombuffer(raw, dtype="<i2").astype(np.float64) / 32768.0


def pieces(x, gap, count=None):
    """Cuts x at silences. With count, takes the count-1 longest silences
    instead of using gap (the pauses between lines are the longest ones)."""
    win = int(SR * 0.01)
    n = len(x) // win
    rms = np.sqrt((x[:n * win].reshape(n, win) ** 2).mean(axis=1)) + 1e-9
    loud = 20 * np.log10(rms) > SET["cut"]["silence_db"]
    on = np.nonzero(loud)[0]
    first, last = on[0], on[-1]
    runs, start = [], None  # silences between first and last loud window
    for i in range(first, last + 1):
        if not loud[i] and start is None:
            start = i
        elif loud[i] and start is not None:
            runs.append((i - start, start, i))
            start = None
    if count:
        runs = sorted(runs, reverse=True)[:count - 1]
    else:
        runs = [r for r in runs if r[0] * 0.01 >= gap]
    cuts = sorted((a + b) // 2 for _, a, b in runs)
    edges = [first] + cuts + [last + 1]
    return [x[a * win:b * win] for a, b in zip(edges, edges[1:])]


def pieces_by_words(x, words_path, code):
    words = [w for w in json.loads(Path(words_path).read_text(encoding="utf-8"))["words"]
             if w.get("type", "word") == "word"]
    counts = []
    for l in (ROOT / f"art/voice/{code}.txt").read_text(encoding="utf-8").splitlines():
        m = re.match(r"^[a-z0-9]+:\s(.*)", l)
        if m:
            counts.append(len([t for t in m.group(1).split() if re.search(r"\w", t)]))
    if sum(counts) != len(words):
        sys.exit(f"{len(words)} words transcribed, {sum(counts)} in the lines")
    edges, k = [0], 0
    for c in counts[:-1]:
        k += c
        edges.append(int((words[k - 1]["end"] + words[k]["start"]) / 2 * SR))
    edges.append(len(x))
    return [x[a:b] for a, b in zip(edges, edges[1:])]


def process(x):
    p = SET["process"]
    # one-pole high-pass
    a = np.exp(-2 * np.pi * p["highpass_hz"] / SR)
    y = np.empty_like(x)
    prev_x = prev_y = 0.0
    for i, v in enumerate(x):
        prev_y = a * (prev_y + v - prev_x)
        prev_x = v
        y[i] = prev_y
    keep = np.nonzero(np.abs(y) > 0.01 * np.abs(y).max())[0]
    y = y[keep[0]:keep[-1] + 1]
    y = y / np.abs(y).max()
    y = np.tanh(1.8 * y)
    y = y / np.abs(y).max() * p["peak"]
    fi, fo = int(SR * p["fade_in_ms"] / 1000), int(SR * p["fade_out_ms"] / 1000)
    y[:fi] *= np.linspace(0, 1, fi)
    y[-fo:] *= np.linspace(1, 0, fo)
    return (y * 32767).astype("<i2")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("code")
    ap.add_argument("recording")
    ap.add_argument("--words")
    ap.add_argument("--install", action="store_true")
    ap.add_argument("--gap", type=float, default=0.0)
    a = ap.parse_args()
    ids = line_ids(a.code)
    x = decode(a.recording)
    parts = (pieces_by_words(x, a.words, a.code) if a.words
             else pieces(x, a.gap, None if a.gap else len(ids)))
    print(f"{len(parts)} pieces for {len(ids)} lines ")
    if len(parts) != len(ids):
        sys.exit("count differs; nothing written (try another --gap)")
    out = (ROOT / ("data/sounds" if a.code == "en" else f"data/lang/{a.code}/sounds")
           if a.install else ROOT / "build/voice" / a.code)
    out.mkdir(parents=True, exist_ok=True)
    for i, part in zip(ids, parts):
        pcm = process(part)
        with wave.open(str(short_path(out / f"vo_{i}.wav")), "wb") as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR)
            w.writeframes(pcm.tobytes())
        print(f"  vo_{i}.wav {len(pcm) / SR:.2f}s")
    print("written to", out)


if __name__ == "__main__":
    main()
