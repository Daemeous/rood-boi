#!/usr/bin/env python3
"""A room entered into a cutscene stays black until the cutscene shows it (gpu_hw.c hw_target, the screen fade between two frames).

    python3 pc/tests/cutscene_entry_black_smoke.py [--card pc/build/test-saves] [--out DIR] [--hz 144,60] [--rooms 9/4,15/0]

Rooms whose first visit starts a cutscene as the door's black ends, each with the story step before its visit (state flag 0x82, which the
room's script tests; the card is past them all), entered by RPC room_goto with its scripts. While the room loads, the door's fade holds the
picture black (the transition's black, a fade the game publishes: a level over the picture, not drawn into it) and the game keeps drawing
Ashley over the freed room into both buffers. The cutscene's first frame is drawn in the buffer that is not on screen. The images between those
two game frames took the fade's level on the line from the black's (1) toward that frame's, over the picture of the displayed buffer: Ashley
standing in a black room for a few images, brighter at each (the owner saw it in the Wine Cellar and before another cutscene). The level runs
toward the next frame's, so the picture under it is the next frame's.

- 9/4 Wine Cellar, Smokebarrel Stair (step 1): a wipe (its own covering quads: no fade published) from a corner;
- 17/0 Sanctum, The Cleansing Chantry (step 12, "Merlose and her captor"): a wipe;
- 32/3 Town Center West, Tircolas Flow (step 31, "A prisoner questioned"): a wipe;
- 15/0 Sanctum, Prisoners' Niche (step 12, "Into the Sanctum"), 32/17 Town Center East, Rue Crimnade (step 38, "The door that will not
  open") and 34/0 Town Center West, Dinas Walk (step 34, "A meeting in the chapel"): the black turns to white (a published level of the other
  sign) as the cutscene's first picture is drawn, across a camera cut (15/0) or not. No line runs between the two levels: through 0 it showed
  that picture as drawn, or the room left behind, for an image, which the game never shows; and the HUD the white frame draws over its white
  showed over the black. The black holds until the white (screen_fade.h, gpu_hw.c fade_held).

Rooms whose cutscene fades in from the black (the Wine Cellar's 9/6, the Catacombs' 13/12, the Abandoned Mines' 50/0 and 51/6, the Town
Center's 32/6, the Snowfly Forest's 40/21) light the middle well before the picture's mean reaches the reveal's: not this check's rooms.

On a simulated display, every presented image from the held black to the reveal recorded:

- the black is reached and the reveal comes (the picture's mean passes 1);
- no image before the reveal lights Ashley's place (the picture's middle: no channel above 24 there; a wipe's edge comes in at a corner);
- at 144 and 60 Hz, with the nearest filter; 9/4 also with the box filter (the default). In that black the target holds Ashley over the emptied
  frame, which counts as drawn flat (depth 0: the grade pass does not fade it). A window pixel on his outline whose own texel is the emptied
  frame's took his texels into its average and was shown as flat, his colour unfaded: a filter takes only the texels on the side of the
  pixel's own (scaled.frag base_of).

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

STEP = 0x82  # vs_main_stateFlags[0x82], the story step: each room's script tests it before its cutscene (and moves it on at its end)
ROOMS = {  # zone/room: (zone, room, the story step before the first visit)
    "9/4": (9, 4, 1), "17/0": (17, 0, 12), "32/3": (32, 3, 31), "34/0": (34, 0, 34), "15/0": (15, 0, 12), "32/17": (32, 17, 38),
}
BLACK = 0.3  # a picture this dark (mean, 0..255) is the held black
REVEAL = 1.0  # the cutscene has shown its picture once the mean passes this
MIDDLE = (0.25, 0.15, 0.75, 0.85)  # Ashley's place (x0, y0, x1, y1 as fractions of the picture)
FILTERS = {"9/4": (0, 2)}  # the presenter's filters a room is entered with (video filter: 0 nearest, 2 box); else nearest alone
LIT = 24  # a channel above this in the middle is something shown


def check(ok, what, failures):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)


def play(out, card, hz, zone, room, step, taps):
    r = PS.Run(out, card, hz, True, settings=f"filter {taps}\n", tag=f"cutscene_entry_{zone}_{room}_{int(hz)}_{taps}", window="960x540")
    try:
        g = r.g
        named = [x for x in g.call("rooms")["rooms"] if (x["zone"], x["room"]) == (zone, room)]
        print(f"zone {zone} room {room}: " + (f"{named[0]['area']}, {named[0]['name']}" if named else "(not in the room list)"), flush=True)
        g.store_data("vs_main_stateFlags", bytes([step]), offset=STEP)
        g.call("room_goto", zone=zone, room=room, scripts=True, hold=True, entry=0)
        # The load: the door's black held (the transition's black at full, step 3) once the new room is the game's.
        for _ in range(400):
            g.run(2)
            state = g.state()
            if ((state["zone"], state["room"]) == (zone, room) and g.value("vs_battle_screenTransitionStep") == 3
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
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--hz", default="144,60")
    parser.add_argument("--rooms", default=",".join(ROOMS), help="the rooms to enter (zone/room)")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else pathlib.Path("pc/build/cutscene_entry")).resolve()
    out.mkdir(parents=True, exist_ok=True)
    failures = []
    for name, hz, taps in ((n, float(x), f) for n in args.rooms.split(",") for x in args.hz.split(",") for f in FILTERS.get(n, (0,))):
        zone, room, step = ROOMS[name]
        label = f"{name} at {hz:g} Hz" + (", box filter" if taps == 2 else "")
        frames = play(out, args.card, hz, zone, room, step, taps)
        check(frames is not None, f"{label}: the room loads behind the door's black (the transition held)", failures)
        if frames is None:
            continue
        mean = [float(f.astype("float32").mean()) for f in frames]
        start = next((i for i, v in enumerate(mean) if v <= BLACK), None)
        reveal = next((i for i, v in enumerate(mean) if start is not None and i > start and v > REVEAL), None)
        check(start is not None and reveal is not None, f"{label}: the black is held and the cutscene reveals its picture ({len(frames)} images, "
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
