#!/usr/bin/env python3
"""Runs the play-test bot over the levels many times, in parallel, and keeps what it logged.

The bot is the dev build of the game (cmake -DFJ_PLAYBOT=ON in its own folder, say build/playbot).
Each job is one bot (a profile and a seed) playing levels one after another, headless, in a folder
of its own; the logs go to OUT/<job>/FJBOT.TXT and tools/botreport.py reads them all.

    python tools/botsweep.py OUT --seeds 10                 # novice, average and expert, 10 seeds
    python tools/botsweep.py OUT --profiles 4 --seeds 1     # ghost: coverage only (can't die)
    python tools/botsweep.py OUT --levels 10-20 --tries 5   # some levels, more tries each

Profiles (FJ_BOT_PROFILE): 0 novice, 1 average, 2 expert, 3 speedrun (the exit as soon as it can
be reached), 4 ghost (can't die; for finding what a level lets the player reach).
"""

import argparse
import concurrent.futures
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, ".."))
NAMES = ["novice", "average", "expert", "speedrun", "ghost"]


def run_job(exe, out, profile, seed, levels, tries, skill, maxtics, static, independent):
    """One bot: returns (job name, seconds, log path)."""
    name = "p%d_s%d" % (profile, seed)
    folder = os.path.abspath(os.path.join(out, name))
    os.makedirs(folder, exist_ok=True)
    log = os.path.join(folder, "FJBOT.TXT")
    if os.path.exists(log):
        os.rename(log, os.path.join(folder, "FJBOT.%d.TXT" % int(time.time())))
    env = dict(os.environ)
    env.update({
        "FJ_TEST": "1",
        "FJ_SAVE_DIR": folder + os.sep,
        "SDL_VIDEO_DRIVER": "dummy",
        "SDL_AUDIO_DRIVER": "dummy",
        "FJ_BOT_LEVELS": levels,
        "FJ_BOT_TRIES": str(tries),
        "FJ_BOT_PROFILE": str(profile),
    })
    if static:
        env["FJ_BOT_STATIC"] = "1"
    if independent:
        env["FJ_BOT_FRESH"] = "1"
    start = time.time()
    cmd = [exe, "-playbot", "-", str(seed), str(maxtics), "-res", "0", "-detail", "0", "-skill", str(skill)]
    # (the bot reads "-playbot ROUTES seed maxtics": "-" for the routes means it finds its own way)
    subprocess.run(cmd, cwd=os.path.dirname(exe), env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return name, time.time() - start, log


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out", help="folder for the logs (a sweep is a folder of FJBOT.TXT files)")
    ap.add_argument("--exe", default=os.path.join(REPO, "build", "playbot", "Release", "fjones.exe"))
    ap.add_argument("--profiles", default="0,1,2", help="comma list, see above")
    ap.add_argument("--seeds", type=int, default=3, help="seeds 1..N for each profile")
    ap.add_argument("--first-seed", type=int, default=1)
    ap.add_argument("--levels", default="1-32")
    ap.add_argument("--tries", type=int, default=3, help="tries a level before it goes on")
    ap.add_argument("--skill", type=int, default=1, help="0 easy, 1 normal, 2 hard")
    ap.add_argument("--maxtics", type=int, default=35 * 60 * 15, help="a try ends at this (35 a second)")
    ap.add_argument("--workers", type=int, default=max(1, (os.cpu_count() or 4) - 2))
    ap.add_argument("--static", action="store_true", help="also log what the level lets the player reach (S lines)")
    ap.add_argument("--independent", action="store_true", help="each level from the start kit, not from the level before")
    args = ap.parse_args()

    if not os.path.exists(args.exe):
        sys.exit("no bot at %s: build it with cmake -DFJ_PLAYBOT=ON" % args.exe)
    os.makedirs(args.out, exist_ok=True)
    jobs = [(int(p), s) for p in args.profiles.split(",") for s in range(args.first_seed, args.first_seed + args.seeds)]
    print("%d jobs (%s), %d at a time, into %s" % (
        len(jobs), ", ".join("%s x%d" % (NAMES[int(p)], args.seeds) for p in args.profiles.split(",")), args.workers, args.out))
    done = 0
    t0 = time.time()
    with concurrent.futures.ThreadPoolExecutor(args.workers) as pool:
        futures = [pool.submit(run_job, args.exe, args.out, p, s, args.levels, args.tries, args.skill, args.maxtics,
                               args.static, args.independent) for p, s in jobs]
        for f in concurrent.futures.as_completed(futures):
            name, secs, log = f.result()
            done += 1
            print("  %-10s done in %4.0f s (%d/%d, %.0f s in all)" % (name, secs, done, len(jobs), time.time() - t0), flush=True)
    print("done: python tools/botreport.py %s" % args.out)


if __name__ == "__main__":
    main()
