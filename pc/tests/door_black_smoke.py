#!/usr/bin/env python3
"""A door's black shows no flash of the room left behind (T2 display rate; gpu_hw.c hw_target, the fade of a picture the target keeps).

    python3 pc/tests/door_black_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--hz 144,90]

A door fades the room to black and, while the next room loads, the game's frames draw nothing but the fade quad over the picture the target keeps. The
fade is a level of that picture (a 3D room is faded by the grade pass at the game's level, 1.0 in the black), not a step of it: shown as a ramp from 0
to the frame's level over every game frame, the old room came back at full brightness at the start of each frame of the black and fell to black again
(single images lit among black ones, about 4 per game frame at 144 Hz). On a simulated display, with every presented image of the warp recorded:

- once the picture is black (mean under 0.3) the old room does not return: no image of the black stretch is brighter than the one before it by more than
  1.0 and then falls again (the new room's fade-in only ever rises);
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
import present_steps as PS  # noqa: E402

BLACK = 0.3  # a picture this dark (mean, 0..255) is the door's black
FLASH = 1.0  # a rise this large that falls again is the old room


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


def play(out, card, hz):
    r = PS.Run(out, card, hz, True, tag=f"door_black_{int(hz)}")
    try:
        g = r.g
        g.run(120)
        frames = PS.burst(g, "door", int(PS.COUNT * 3.0), door(g), r.dir)
    finally:
        r.close()
    return [float(f.astype("float32").mean()) for f in frames]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(PS.ROOT / "pc/build/test-card1.mcd"))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--hz", default="144,90")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else pathlib.Path("pc/build/door_black")).resolve()
    out.mkdir(parents=True, exist_ok=True)
    failures = []
    for hz in (float(x) for x in args.hz.split(",")):
        mean = play(out, args.card, hz)
        found = flashes(mean)
        check(len(mean) >= 60 and found is not None, f"{hz:g} Hz: the warp's images reach the black ({len(mean)} images)", failures)
        if found is None:
            continue
        check(not found, f"{hz:g} Hz: no image of the black is the old room again ({len(found)} flashes, at images {found[:8]}; means "
              f"{[round(mean[i], 1) for i in found[:8]]})", failures)
        check(mean[-1] > 3.0, f"{hz:g} Hz: the new room is lit by the end (mean {mean[-1]:.1f})", failures)
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
