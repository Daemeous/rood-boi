#!/usr/bin/env python3
"""A room entered into a cutscene stays black until the cutscene's wipe shows it (gpu_hw.c hw_target, the screen fade between two frames).

    python3 pc/tests/cutscene_entry_black_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--hz 144,60]

The Wine Cellar's zone 9 room 4 with its first visit's cutscene (state flag 0x82 at 1, as before the visit; the card is past
it), entered by RPC room_goto with its scripts. While the room loads, the door's fade holds the picture black (the transition's black, a fade the
game publishes: a level over the picture, not drawn into it) and the game keeps drawing Ashley over the freed room into both buffers. The
cutscene then starts its wipe (the transition's wipe draws its own covering quads: no fade published) in the buffer that is not on screen. The
images between those two game frames took the fade's level on the line from the black's (1) toward the wipe's frame's (0), over the picture of
the displayed buffer: Ashley standing in a black room for a few images, brighter at each (the owner saw it). The level runs toward the next
frame's, so the picture under it is the next frame's.

On a simulated display, every presented image from the held black to the wipe's reveal recorded:

- the black is reached and the reveal comes (the picture's mean passes 1);
- no image before the reveal lights Ashley's place (the picture's middle: no channel above 24 there; the wipe's edge comes in at a corner);
- at 144 and 60 Hz.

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

ROOM = (9, 4)  # the Wine Cellar room the owner saw it in
FIRST_VISIT = 0x82, 1  # vs_main_stateFlags[0x82]: 1 before the room's cutscene (MAP013.MPD's script tests it, and sets 2 at its end)
BLACK = 0.3  # a picture this dark (mean, 0..255) is the held black
REVEAL = 1.0  # the wipe has shown the room once the mean passes this
MIDDLE = (0.25, 0.15, 0.75, 0.85)  # Ashley's place (x0, y0, x1, y1 as fractions of the picture)
LIT = 24  # a channel above this in the middle is something shown


def check(ok, what, failures):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)


def play(out, card, hz):
    # filter 0 (nearest, the owner's): under the box filter (2) a few of Ashley's edge pixels (about 10, up to 127) stay lit under the held
    # black of this load in both the fixed and the earlier builds, with or without lighting, dust, emissive or AA: not this cut's picture.
    r = PS.Run(out, card, hz, True, settings="filter 0\n", tag=f"cutscene_entry_{int(hz)}", window="960x540")
    try:
        g = r.g
        g.store_data("vs_main_stateFlags", bytes([FIRST_VISIT[1]]), offset=FIRST_VISIT[0])
        g.call("room_goto", zone=ROOM[0], room=ROOM[1], scripts=True, hold=True, entry=0)
        # The load: the door's black held (the transition's black at full, step 3) once the new room is the game's.
        for _ in range(400):
            g.run(2)
            state = g.state()
            if ((state["zone"], state["room"]) == ROOM and g.value("vs_battle_screenTransitionStep") == 3
                    and g.value("vs_battle_screenTransitionAlpha") == 255):
                break
        else:
            return None
        frames = PS.burst(g, "entry", int(hz * 2.0), lambda: g.run(120), r.dir)
    finally:
        r.close()
    return frames


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(PS.ROOT / "pc/build/test-card1.mcd"))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--hz", default="144,60")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else pathlib.Path("pc/build/cutscene_entry")).resolve()
    out.mkdir(parents=True, exist_ok=True)
    failures = []
    for hz in (float(x) for x in args.hz.split(",")):
        label = f"{hz:g} Hz"
        frames = play(out, args.card, hz)
        check(frames is not None, f"{label}: the room loads behind the door's black (zone {ROOM[0]} room {ROOM[1]}, the transition held)", failures)
        if frames is None:
            continue
        mean = [float(f.astype("float32").mean()) for f in frames]
        start = next((i for i, v in enumerate(mean) if v <= BLACK), None)
        reveal = next((i for i, v in enumerate(mean) if start is not None and i > start and v > REVEAL), None)
        check(start is not None and reveal is not None, f"{label}: the black is held and the wipe reveals the room ({len(frames)} images, "
              f"black from {start}, reveal at {reveal})", failures)
        if start is None or reveal is None:
            continue
        lit = []
        for i in range(start, reveal):
            h, w, _ = frames[i].shape
            middle = frames[i][int(h * MIDDLE[1]):int(h * MIDDLE[3]), int(w * MIDDLE[0]):int(w * MIDDLE[2])]
            if int(middle.max()) > LIT:
                lit.append((i, int(middle.max()), int((middle.max(axis=2) > LIT).sum())))
        check(not lit, f"{label}: nothing is shown in the black before the reveal ({len(lit)} images light Ashley's place: "
              f"(image, peak, pixels) {lit[:6]})", failures)
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
