#!/usr/bin/env python3
"""A door's black shows no flash of the room left behind (T2 display rate; gpu_hw.c hw_target, the fade of a picture the target keeps).

    python3 pc/tests/door_black_smoke.py [--card pc/build/test-saves] [--out DIR] [--hz 144,90,60]

A door fades the room to black and, while the next room loads, the game's frames draw nothing but the fade quad over the picture the target keeps. The
fade is a level of that picture (a 3D room is faded by the grade pass at the game's level, 1.0 in the black), not a step of it: shown as a ramp from 0
to the frame's level over every game frame, the old room came back at full brightness at the start of each frame of the black and fell to black again
(single images lit among black ones, about 4 per game frame at 144 Hz). On a simulated display, with every presented image of the warp recorded:

- once the picture is black (mean under 0.3) the old room does not return: no image of the black stretch is brighter than the one before it by more than
  1.0 and then falls again (the new room's fade-in only ever rises);
- the HUD takes the fade with the picture (the HP and MP numbers do not stay lit over the black): on every image of the fade's dark tail
  (mean under 3) the brightest pixel of the HUD's corner (its numerals included) is no brighter than the brightest of the rest of the picture, which the
  same fade subtracts from, unless it is dim (under 96); at 144, 90 and 60 Hz, in 4:3 (the font text, the default), in 4:3 with the original text and in
  16:9 with the font text (where a window pixel's texels straddled the HUD's edge, the presenter's filter averaged the faded HUD texel with the room's
  surface texels the grade has yet to fade and showed the mix as UI, ungraded, lit through the fade-in: a filter takes only the texels on the side of the
  pixel's own depth texel, scaled.frag base_of);
- the picture is the new room's by the end (the burst's last image is lit), and the black was reached at all.

SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import sys

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
import present_steps as PS  # noqa: E402

BLACK = 0.3  # a picture this dark (mean, 0..255) is the door's black
FLASH = 1.0  # a rise this large that falls again is the old room
TAIL = 3.0  # the images this dark (mean) are the fade's tail: the HUD's white numbers would stand out over the faded rest
MARGIN = 8  # the HUD may be this much brighter (0..255) than the rest's brightest pixel
LIT = 96  # ... and only counts as left lit when it is also this bright (a dark room's own peak can sit under the faded numerals' white)
HUD = (0.02, 0.03, 0.46, 0.15)  # the HUD's corner of the picture (x0, y0, x1, y1 as fractions): the HP and MP numbers and the risk


def check(ok, what, failures):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)


def door(g):
    state = g.state()
    rooms = [x for x in g.call("rooms")["rooms"] if x["zone"] == state["zone"] and x["room"] != state["room"] and x.get("entries")]
    return lambda: (g.call("room_goto", zone=state["zone"], room=rooms[0]["room"]), g.run(200))


def flashes(mean):
    """The images of the black stretch (from the first black one) that rise by more than FLASH over the lowest before them and fall again after."""
    start = next((i for i, v in enumerate(mean) if v <= BLACK), None)
    if start is None:
        return None
    found = []
    for i in range(start + 1, len(mean) - 1):
        low = min(mean[start:i])
        if mean[i] - low > FLASH and min(mean[i + 1:i + 13]) < mean[i] - FLASH:
            found.append(i)
    return found


# (name, settings lines, window): the classic look as the baseline runs it, and a wide view with the font text (ui_text font: the HUD's numerals are
# held back and drawn at the window's resolution after the grade pass, which is where they once kept their brightness over a door's black)
CONFIGS = (("4:3", "", None), ("4:3 original text", "ui_text original", None),
           ("16:9 font text", "ui_text font;ui_text_field sdf;view_aspect 16:9", "1280x720"))


def play(out, card, hz, name, settings, window):
    os.environ["PRESENT_STEPS_SETTINGS"] = settings
    if window:
        os.environ["ROOD_WINDOW"] = window
    else:
        os.environ.pop("ROOD_WINDOW", None)
    r = PS.Run(out, card, hz, True, tag=f"door_black_{int(hz)}_{name.replace(':', '').replace(' ', '_')}")
    try:
        g = r.g
        g.run(120)
        frames = PS.burst(g, "door", int(PS.COUNT * 3.0), door(g), r.dir)
    finally:
        r.close()
    mean, hud, rest = [], [], []
    for f in frames:
        h, w, _ = f.shape
        x0, y0, x1, y1 = int(w * HUD[0]), int(h * HUD[1]), int(w * HUD[2]), int(h * HUD[3])
        corner = f[y0:y1, x0:x1]
        outside = f.copy()
        outside[y0:y1, x0:x1] = 0
        mean.append(float(f.astype("float32").mean()))
        hud.append(int(corner.max()))
        rest.append(int(outside.max()))
    return mean, hud, rest


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--hz", default="144,90,60")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else pathlib.Path("pc/build/door_black")).resolve()
    out.mkdir(parents=True, exist_ok=True)
    failures = []
    for (name, settings, window), hz in ((c, float(x)) for c in CONFIGS for x in args.hz.split(",")):
        label = f"{hz:g} Hz, {name}"
        mean, hud, rest = play(out, args.card, hz, name, settings, window)
        found = flashes(mean)
        check(len(mean) >= 60 and found is not None, f"{label}: the warp's images reach the black ({len(mean)} images)", failures)
        if found is None:
            continue
        check(not found, f"{label}: no image of the black is the old room again ({len(found)} flashes, at images {found[:8]}; means "
              f"{[round(mean[i], 1) for i in found[:8]]})", failures)
        lit = [i for i, v in enumerate(mean) if v <= TAIL and hud[i] > LIT and hud[i] > rest[i] + MARGIN]
        check(not lit, f"{label}: the HUD is faded with the picture ({len(lit)} images of the tail are brighter in the HUD's corner than elsewhere, "
              f"at {lit[:8]}; HUD peaks {[hud[i] for i in lit[:8]]}, the rest's {[rest[i] for i in lit[:8]]})", failures)
        check(mean[-1] > 3.0, f"{label}: the new room is lit by the end (mean {mean[-1]:.1f})", failures)
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
