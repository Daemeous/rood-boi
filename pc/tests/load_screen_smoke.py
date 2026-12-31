#!/usr/bin/env python3
"""NOW LOADING (settings load_screen auto | always, load_screen_delay): the loads that were waits are not waited out.

    python3 pc/tests/load_screen_smoke.py [--out DIR]

Boots the title, takes New Game (the title's fade, then the load into the game), and restarts from play (RPC quit to title),
reading the game's own load trace (ROOD_LOAD_TRACE: the marks main.c places and the vblank each is at):
  - auto (default): start-up and the restart reach the title's program with no vblank spent, New Game goes from the end of the
    title's fade to the game's first frame in at most 4 vblanks, and no NOW LOADING picture is drawn;
  - always: the original's picture and fixed waits (the picture drawn; the battle overlay's start taking 20 or more vblanks before
    the game's own frames: the files themselves are read when asked for, so their waits are gone);
  - auto with load_screen_delay 0: the picture is shown (the delay passed, as in a slow load) and every load takes the vblanks auto's
    does: how long a load lasts on this machine never changes the game;
  - a slow load (New Game with the room file's read held 1.2 s: ROOD_TEST_DISC_STALL) against the same load at full speed, vsync by
    vsync from the title's end: NOW LOADING is presented while the load runs, every other image is the fast load's of that vsync (nothing
    of the game's first frame shows before its time), and so is the game's memory."""
import argparse
import glob
import hashlib
import os
import pathlib
import re
import shutil
import sys
import time

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, Game  # noqa: E402

MARK = re.compile(r"\[load\] (.+?)\s+tick=(\d+) ms=(\d+)")


def words(path):
    """The image is black but for bright ink in its middle: NOW LOADING."""
    m = np.asarray(Image.open(path).convert("RGB")).max(axis=2)
    h, w = m.shape
    ys, xs = np.nonzero(m > 120)
    return (len(ys) > 50 and (m < 20).mean() > 0.9 and h * 0.4 < ys.min() and ys.max() < h * 0.6
            and xs.min() > w * 0.2 and xs.max() < w * 0.8)


STALL_MS, AFTER = 1200, 16  # (the read held back; the vsyncs looked at from the title's end)


def new_game(out, name, at, stall):
    """New Game's load from vsync `at` (the title's end) on, with the room file's read held back or not: for each vsync its images
    ("words", or the picture's digest) and the game's memory."""
    work = out / name
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    (work / "settings.cfg").write_text("load_screen auto\n")
    env = {"ROOD_LOAD_TRACE": "1", "ROOD_OUT": str(work), "ROOD_LIGHTS": str(work / "lights"), "ROOD_SETTINGS": str(work / "settings.cfg"),
           "ROOD_SCALE": "1", "ROOD_GI": "0", "ROOD_TEST_DISC_STALL": str(work / "stall")}
    game = Game.launch(log=work / "game.log", extra_env=env, fast=True, socket_path=f"/tmp/rood-loadscreen-{os.getpid()}.sock")
    memory = []
    try:
        game.pause()
        game.run(960 - game.status()["vsync"])
        game.press("start", vsyncs=4, settle=0)
        game.run(at - game.status()["vsync"])
        if stall:
            (work / "stall").write_text(f"{STALL_MS}:.MPD")
        for k in range(AFTER):
            game.call("present_dump", path=str(work / f"v{k:02d}"), count=60)
            game.run(1)
            h = game.call("snapshot", action="hash")
            memory.append((h["encoded"], h["state"], h["heap"], h["overlays"]))
        game.run(8)  # (the last images are written)
    finally:
        game.close()
    log = (work / "game.log").read_text(errors="replace")
    images = [["words" if words(p) else hashlib.sha256(pathlib.Path(p).read_bytes()).hexdigest() for p in sorted(glob.glob(str(work / f"v{k:02d}.*.ppm")))]
              for k in range(AFTER)]
    return images, memory, log.count("[test] disc read held")


def run_case(out, name, settings):
    """The load marks [(label, tick)]."""
    work = out / name
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    (work / "settings.cfg").write_text("".join(f"{k} {v}\n" for k, v in settings.items()))
    log = work / "game.log"
    env = {"ROOD_LOAD_TRACE": "1", "ROOD_OUT": str(work), "ROOD_LIGHTS": str(work / "lights"),
           "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_SCALE": "1", "ROOD_GI": "0"}
    game = Game.launch(log=log, extra_env=env, fast=True, socket_path=f"/tmp/rood-loadscreen-{os.getpid()}.sock")

    def marks():
        return [(m.group(1), int(m.group(2))) for m in map(MARK.match, log.read_text(errors="replace").splitlines()) if m]

    def wait_mark(label, count, guard=60):
        end = time.time() + guard
        while sum(1 for l, _ in marks() if l == label) < count:
            if time.time() > end:
                raise SystemExit(f"{name}: no '{label}' x{count}; marks {marks()[-6:]}")
            game.run(8)

    try:
        game.pause()
        v = game.status()["vsync"]
        game.run(max(960 - v, 8) if v < 960 else 8)  # (the title takes input from ~870)
        game.press("start", vsyncs=4, settle=0)       # New Game (no card: the default item)
        game.call("step", vsyncs=100000)
        wait_mark("load ended", 2)                    # start-up's, then the game's
        game.run(120)
        game.call("quit", to="title")
        game.run(1)
        wait_mark("load ended", 3)
        game.run(8)
    finally:
        game.close()
    return marks()


def spans(m):
    """The three loads: (start-up, New Game, restart) as lists of (label, tick)."""
    starts = [i for i, (l, _) in enumerate(m) if l == "execTitle"]
    ends = [i for i, (l, _) in enumerate(m) if l == "load ended"]
    left = [i for i, (l, _) in enumerate(m) if l == "title left"][0]
    return {
        "start-up": (m[starts[0]][1], m[ends[0]][1]),
        "new game": (m[left][1], m[ends[1]][1]),
        "restart": (m[starts[1]][1] if len(starts) > 1 else None, m[ends[2]][1]),
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out")
    args = ap.parse_args()
    out = pathlib.Path(args.out) if args.out else OUT / "load_screen"
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    results = {}
    for name, settings in (("auto", {"load_screen": "auto"}), ("always", {"load_screen": "always"}),
                           ("delay0", {"load_screen": "auto", "load_screen_delay": 0})):
        m = run_case(out, name, settings)
        s = spans(m)
        results[name] = s
        labels = [l for l, _ in m]
        resets = [t for l, t in m if l == "resetGame"], [t for l, t in m if l == "resetGame after VSync10"]
        print(f"  {name}: " + ", ".join(f"{k} {a}..{b} = {b - a} vblanks" for k, (a, b) in s.items() if a is not None)
              + f"; reset VSync(10) {resets[1][0] - resets[0][0]}")
        if name == "auto":
            check(all(b - a <= 4 for k, (a, b) in s.items() if a is not None), "auto: every load takes at most 4 vblanks")
            check(resets[1][0] == resets[0][0], "auto: the restart does not wait 10 vblanks")
            check("loading screen drawn" not in labels and "loading screen shown (delay)" not in labels,
                  "auto: no NOW LOADING picture")
        elif name == "always":
            check("loading screen drawn" in labels, "always: the picture is drawn")
            a, b = s["new game"]
            check(b - a >= 20, f"always: New Game waits the original's fixed vblanks ({b - a} >= 20)")
            check(resets[1][0] - resets[0][0] == 10, "always: the restart waits its 10 vblanks")
        else:
            check("loading screen shown (delay)" in labels, "delay 0: the picture shows when the delay has passed")
            check(s == results["auto"], f"delay 0: every load is at auto's vblanks ({s}, {results['auto']})")
    at = results["auto"]["new game"][0]
    fast, memory, _ = new_game(out, "fast", at, False)
    slow, slow_memory, held = new_game(out, "slow", at, True)
    check(held > 0 and all(fast) and all(slow), f"slow load: {held} reads of the room file held {STALL_MS} ms, images at every vsync")
    shown = [k for k, v in enumerate(slow) if "words" in v]
    check(shown and not any("words" in v for v in fast), f"slow load: NOW LOADING is presented while New Game loads (vsyncs {shown} from the title's end), not on a fast one")
    other = [k for k, v in enumerate(slow) if set(v) - {"words"} - set(fast[k])]
    check(not other, f"slow load: every other image is the fast load's of its vsync (others at {other})")
    apart = [k for k, (a, b) in enumerate(zip(memory, slow_memory)) if a != b or not a[0]]
    check(not apart, f"slow load: the game's memory is the fast load's at every vsync (apart at {apart})")
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS: auto loads straight through, always is the original, a passed delay shows the picture and changes no vblank")
    return 0


if __name__ == "__main__":
    sys.exit(main())
