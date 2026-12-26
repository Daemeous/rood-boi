#!/usr/bin/env python3
"""Text boxes, the targeting sphere and the map at the display's rate (T2 slice 3: pc/docs/plans/2026-12-01-t2-display-rate.md): a talk bubble's
zoom is drawn from the box's record at the image's moment between two game frames. Near an authored pose,
the presenter uses the exact game-frame geometry.

    python3 pc/tests/text_present_smoke.py [--card pc/build/test-saves] [--out DIR] [--hz 144] [--scenes bubble,...] [--pics DIR]

Each scene is played on a simulated display (ROOD_PRESENT_SIM_HZ: the same images every run), a burst of images around the move:

- the piece changes on most image pairs while it moves (the display's rate: the tracked outline's changes a second);
- played again from a mark at the game's rate (interpolation off), the game's memory is the same vsync by vsync (pc/docs/Oracle.md digests):
  the presenter reads the box's state and writes none.

--pics DIR keeps the images of each scene: game imagery, keep it out of git. SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import shutil
import sys

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
import present_steps as PS  # noqa: E402
import damage_numbers_smoke as D  # noqa: E402
from classic_parity import state_masks  # noqa: E402

failures = []
COUNT = 120


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def act_run(vsyncs):
    return lambda g: g.run(vsyncs)


def bubble_rate(frames, hz):
    """The talk bubble's top-left corner (its paper's outline) changes a second while it zooms (present_steps.track_bbox)."""
    return PS.track_bbox(frames, (0.1, 0.05, 0.9, 0.7), hz, PS.paper).get("moves_per_second")


# name: (checkpoint, needs the card, setup, act, rate of the piece in game pixels' box limit (w, h), the burst's images, what moves)
SCENES = {
    "bubble": dict(checkpoint="first_bubble_saved", card=True, setup=lambda g: None, act=act_run(60), rate=bubble_rate, box=(200, 90),
                   count=COUNT, what="the opening's first talk bubble zooms in"),
}


def play(out, card, hz, scene):
    s = SCENES[scene]
    r = PS.Run(out, card if s["card"] else None, hz, True, checkpoint=s["checkpoint"], tag=f"text_{scene}")
    try:
        g = r.g
        s["setup"](g)
        g.mark()
        frames = PS.burst(g, "text", s["count"], lambda: s["act"](g), r.dir)
        same_memory, state = PS.memory_at_game_rate(g, lambda: s["act"](g), masks=state_masks(g), ticks=400)
        return frames, same_memory, state
    finally:
        r.close()


def save_pics(pics, scene, frames):
    from PIL import Image
    d = pathlib.Path(pics) / scene
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    for i, f in enumerate(frames):
        Image.fromarray(f).save(d / f"{i:03d}.png")


def run_scene(scene, out, card, hz, pics):
    s = SCENES[scene]
    moving, same_memory, state = play(out, card, hz, scene)
    n = len(moving)
    check(n >= 40, f"{scene}: the run gave its images ({n})")
    check(same_memory, f"{scene}: the game's memory is the same vsync by vsync at the game's rate (interpolation off; {state.get('ticks')} vsyncs)")
    moves = s["rate"](moving, hz)
    print(f"  the piece changes {moves} a second", flush=True)
    check(moves is not None and moves >= 100.0, f"{scene}: the piece changes on most images while it moves ({moves} a second)")
    if pics:
        save_pics(pics, scene, moving)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--pics", help="keep the images here")
    parser.add_argument("--hz", type=float, default=144.0)
    parser.add_argument("--scenes", default=",".join(SCENES))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else pathlib.Path("pc/build/text_present")).resolve() / "text_present"
    out.mkdir(parents=True, exist_ok=True)
    for scene in args.scenes.split(","):
        run_scene(scene, out, args.card, args.hz, args.pics)
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
