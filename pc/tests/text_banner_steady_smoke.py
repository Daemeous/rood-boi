#!/usr/bin/env python3
"""A centred battle banner (the spell's name, Spell: "Lightning Bolt", at the bottom while it is cast) stays where the game centres it, on every
frame (pc/src/ui_text.c fit_string; the default text layout, ui_text_layout line).

    python3 pc/tests/text_banner_steady_smoke.py [--card pc/build/test-saves] [--out DIR] [--spell 98] [--frames 40]

With --stride N the clock text layout reads advances N counts at a time, as one would between a slow game frame's draws: the banner must not
move (the box a string is set in is the one drawn in its own frame, not one that is young enough by the clock).

Reported: the banner jumped between two places (a centred layout and a left-aligned one) from one frame to the next: whether a string is
centred is read off its place in its box, and the strings of the same text run that were counted as sharing the box included ones in other
rows of the screen. The game's cast of the spell (a menu's choice of its row and target, at 1760 x 990 in widescreen) is stepped, then:

- the layout report (RPC ui_text lines) of every vsync of the banner: its string is the same and set centred, boxed, with the same pen
  offset from the game's glyphs every time (never left-aligned in one frame and centred in the next), and the laid-out ink's centre is the
  game's within CENTRE_TOL PS1 pixels;
- the presented images (RPC present_dump burst, at the display's rate as the game's frames and with three images to a game frame): the
  banner's ink in the picture is in one place (its first and last columns within PLACE_TOL window pixels) in every image, and its centre
  is the centre of the same frame drawn glyph by glyph (ui_text_layout glyph, the game's own cells) within CENTRE_TOL PS1 pixels."""
import argparse
import json
import os
import pathlib
import shutil
import sys
import tempfile

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402
import skip_charging_smoke as smoke  # noqa: E402

LIGHTNING_BOLT = 98
WINDOW = (1760, 990)
CENTRE_TOL = 1.5  # PS1 pixels
PLACE_TOL = 1  # window pixels: the banner's ink columns from one image to the next
BAND = (0.78, 0.97)  # the rows of the window the banner is looked for in (fractions of its height), below the picture's last row
DARK = 24  # a row of the bar under the picture: no channel above this


def lines_report(g, work):
    path = work / "lines.json"
    g.call("ui_text", lines=str(path))
    report = json.loads(path.read_text())
    path.unlink()
    return report["lines"]


def banner(lines):
    """The Spell line: (glyph records) of the first line whose letters start with Spell."""
    for line in lines:
        glyphs = [x for x in line["glyphs"] if x["rows"]]
        if glyphs and "".join(chr(x["c"]) for x in line["glyphs"]).startswith("Spell"):
            return glyphs
    return None


def ink_centre(glyphs):
    lo = min(r[1] for x in glyphs for r in x["rows"])
    hi = max(r[2] for x in glyphs for r in x["rows"])
    return (lo + hi) / 2, lo, hi


def window_columns(path):
    image = np.asarray(Image.open(path).convert("RGB"))
    rows = image[int(image.shape[0] * BAND[0]):int(image.shape[0] * BAND[1])]
    # (from the first dark row on: the band's top rows can hold the scene's own bright pixels, a firefly drifting there in one image)
    dark = np.nonzero((rows.max(axis=2) <= DARK).all(axis=1))[0]
    rows = rows[dark[0]:] if len(dark) else rows
    columns = np.nonzero((rows.min(axis=2) > 225).any(axis=0))[0]
    return (int(columns.min()), int(columns.max())) if len(columns) else None


def settled(columns):
    """The images after the banner's letters have all come up (the game types them out over its first few frames, each drawn where
    it is): from the first image whose ink is as wide as the last one's."""
    shown = [c for c in columns if c]
    if not shown:
        return []
    width = shown[-1][1] - shown[-1][0]
    for i, c in enumerate(shown):
        if abs((c[1] - c[0]) - width) <= 2:
            return shown[i:]
    return []


def burst(g, base, count, rate):
    for old in base.parent.glob(base.name + ".*.ppm"):
        old.unlink()
    g.call("graphics", present_rate=rate)
    g.call("present_dump", path=str(base), count=count)
    g.run(count + 6)
    paths = [pathlib.Path(f"{base}.{i:04d}.ppm") for i in range(count)]
    for _ in range(60):
        if all(p.exists() for p in paths):
            break
        g.run(1)
    return [p for p in paths if p.exists()]  # (an image is complete once it exists: written beside its name, then renamed)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="keep the work (frames) here")
    parser.add_argument("--spell", type=int, default=LIGHTNING_BOLT)
    parser.add_argument("--frames", type=int, default=24)
    parser.add_argument("--settings", help="a settings file to run with (its display and dev_window lines left out), instead of the default few")
    parser.add_argument("--stride", type=int, default=1, help="ROOD_TEST_VSYNC_STRIDE: the clock the text layout's ages read counts this many at a time (a slow frame's)")
    parser.add_argument("--size", default=f"{WINDOW[0]}x{WINDOW[1]}")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out).resolve() if args.out else pathlib.Path(tempfile.mkdtemp(prefix="banner-", dir=OUT))
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    card = out / "saves"
    save_copy(args.card, card)
    for d in ("prefabs", "lighting", "lights"):
        (out / d).mkdir()
    if args.settings:
        lines = [x for x in pathlib.Path(args.settings).read_text().splitlines() if not x.startswith(("display", "dev_window"))]
        (out / "settings.cfg").write_text("\n".join(lines) + "\n")
    else:
        (out / "settings.cfg").write_text("ui_text font\nui_text_field sdf\nui_text_layout line\nview_aspect 16:9\naa off\n")
    window = tuple(int(v) for v in args.size.split("x"))
    env = {"ROOD_WINDOW": args.size, "ROOD_GI": "0", "ROOD_OUT": str(out),
           "ROOD_SETTINGS": str(out / "settings.cfg"), "ROOD_LIGHTS": str(out / "lights"), "ROOD_PREFABS": str(out / "prefabs"),
           "ROOD_LIGHTING": str(out / "lighting"), "ROOD_TEST_VSYNC_STRIDE": str(args.stride)}
    os.environ.pop("ROOD_SETTINGS", None)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    snap = out / "room.snap"
    g = launch_at("save_room", card=card, fast=True, log=out / "boot.log", extra_env=env)
    try:
        g.call("room_goto", zone=smoke.ROOM[0], room=smoke.ROOM[1], enemies=True, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(smoke.APPROACH)
        g.call("snapshot", action="save", path=str(snap))
    finally:
        g.close()
    r = smoke.Run("skip", snap, card, env, out, None, fast=True)
    g = r.g
    try:
        r.prepare()
        g.store(f"vs_main_actions[{args.spell}].unlocked", 1)
        r.shell("magick")
        for _ in range(6):
            if r.ui()["magick"].get("sub") == "warlock":
                break
            g.press("r2", vsyncs=3, settle=4)
        spells = next(s["spells"] for s in r.ui()["magick"]["schools"] if s.get("id") == "warlock")
        row = next(i for i, x in enumerate(spells) if x["id"] == args.spell)
        for _ in range(24):
            if r.ui()["magick"]["cursor"] == row:
                break
            g.press("down", vsyncs=3, settle=4)
        g.press("circle", vsyncs=3, settle=1)
        r.wait(lambda: r.mode_now() == (2, smoke.CLOSED), 300, "the target")
        g.run(20)
        g.call("skip_charging", reset=True)
        for _ in range(6):
            g.call("input", buttons=["circle"], vsyncs=3)
            g.run(4)
            if r.camera_mode() not in (1, 3):
                break
            g.run(36)
        for _ in range(600):  # the banner comes up
            g.run(1)
            if banner(lines_report(g, out)):
                break
        else:
            check(False, "the spell's banner never came up")
            return 1
        g.run(2)
        g.mark()

        # 1. The layout of every vsync of the banner.
        seen = []
        for _ in range(args.frames):
            g.run(1)
            glyphs = banner(lines_report(g, out))
            if glyphs:
                centre, lo, hi = ink_centre(glyphs)
                game = (min(x["ink"][0] for x in glyphs) + max(x["ink"][2] for x in glyphs)) / 2
                seen.append(("".join(chr(x["c"]) for x in glyphs), glyphs[0]["align"], bool(glyphs[0]["box"][2] > glyphs[0]["box"][0]),
                             round(glyphs[0]["pen"] - glyphs[0]["x"], 2), centre - game))
        check(len(seen) >= args.frames * 0.9, f"the banner is laid out in {len(seen)} of {args.frames} vsyncs")
        check(len({s[0] for s in seen}) == 1, f"one string every vsync ({sorted({s[0] for s in seen})})")
        check(all(s[1] == "centre" and s[2] for s in seen), f"centred in its box every vsync (alignments {sorted({s[1] for s in seen})})")
        check(len({s[3] for s in seen}) == 1, f"the same pen offset from the game's glyphs every vsync ({sorted({s[3] for s in seen})})")
        check(all(abs(s[4]) <= CENTRE_TOL for s in seen), f"its ink's centre is the game's (off by {max(abs(s[4]) for s in seen):.2f} PS1 pixels at most)")

        # 2. The presented images, laid out as lines and drawn glyph by glyph in the game's cells.
        found = {}
        for layout in ("line", "glyph"):
            for rate in (0, 3):
                g.rewind()
                g.call("graphics", ui_text_layout=layout)
                g.run(2)
                frames = burst(g, out / f"{layout}-{rate}", args.frames, rate)
                columns = settled([window_columns(p) for p in frames])
                found[(layout, rate)] = columns
                check(len(columns) >= 8, f"{layout} layout, present rate {rate}: the banner is settled in {len(columns)} of {len(frames)} images")
        g.call("graphics", ui_text_layout="line")
        for rate in (0, 3):
            cols = found[("line", rate)]
            if cols:
                check(max(c[0] for c in cols) - min(c[0] for c in cols) <= PLACE_TOL and max(c[1] for c in cols) - min(c[1] for c in cols) <= PLACE_TOL,
                      f"present rate {rate}: the banner's ink stays in one place in every image (first columns {min(c[0] for c in cols)}..{max(c[0] for c in cols)}, "
                      f"last {min(c[1] for c in cols)}..{max(c[1] for c in cols)})")
            ref = found[("glyph", rate)]
            if cols and ref:
                scale = window[0] / 427.0  # (window pixels per PS1 pixel across the 16:9 view)
                here = np.mean([(c[0] + c[1]) / 2 for c in cols])
                there = np.mean([(c[0] + c[1]) / 2 for c in ref])
                check(abs(here - there) / scale <= CENTRE_TOL, f"present rate {rate}: the banner is centred where the game's own glyphs are centred "
                      f"({here:.1f} against {there:.1f} window pixels)")
    finally:
        g.close()
    print("PASS" if not failures else f"FAILED: {len(failures)}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
