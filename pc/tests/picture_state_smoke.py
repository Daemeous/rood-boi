#!/usr/bin/env python3
"""A save state and a rewind mark keep no picture of the renderer's target, and the whole picture after a load is the saved run's.

What a primitive drew lives only in the target, at the internal resolution. A state no longer carries it (snapshot.c, state_rewind.c): a load
leaves the target the texture memory the state holds, and the window keeps the image it presented last until the display shows what the game drew after
the load (gpu_hw.c pc_hw_resync, pc_hw_restore_held). The census of what reads a picture of an earlier frame
(pc/docs/plans/2026-12-22-no-saved-picture.md) found one reader on the game's screens: the Map's afterimage, which draws the previous frame
dimmed under the new one. Every other read of the frame (the menus' and Status' screen copies) is of rows drawn earlier in the same frame.

Per scene, from the save room with interpolation off (one presented image a vsync): set the scene up, mark (RPC snapshot mark) and save a state
there, then present BURST images while running BURST vsyncs (the saved run). Rewind to the mark and present the same vsyncs again (the
rewound run, in the same process), then resume the state in a second process and do the same (the loaded run). The checks:
  - the first images are held: the same image, presented before the load, for at least one image and at most HELD_MAX (three game
    frames, pc_hw_restore_held). In a new process it is black, as nothing was presented before; in the same process it is the last
    image the saved run presented before the rewind (the game ran on after the saved burst, so not that burst's last), and not the
    game's frame at the mark;
  - rewound: from SETTLE[scene][0] images after the hold on, no channel of any pixel differs from the saved run's by more than
    SETTLE[scene][1] levels. Status: exact from the first image after the hold (the hold covers the first frames, which draw each
    string's first glyph before the printers' calls are laid out again, as map_label_state_smoke describes). The Map: its afterimage draws the previous
    frame at half into the new one, so the history that starts from the texture memory's differs from the saved run's by half as much each game frame, under
    one level after eight (16 images). It does not reach 0: the rounded halving has two resting values a level apart (x = floor(x / 2) + c
    rests at 2c and 2c + 1), so which one a pixel keeps depends on its history. A run from a state that restored the picture at the 1x grid
    kept such pixels too (385 of them on this Map, the same check);
  - loaded: the hold only. A run in a new process differs from the saved one apart from pictures (Status: the edges of Ashley's figure,
    about 3400 pixels, all the burst; the Map: one pixel), the same with a restored picture; the numbers are printed.

    python3 pc/tests/picture_state_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--scene map,status] [--pics DIR]

--pics writes each run's images as PNG (the owner-settings captures: PRESENT_STEPS_SETTINGS, ROOD_WINDOW and ROOD_SCALE as for present_steps).
SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import sys

import numpy as np

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import present_steps as PS  # noqa: E402
from map_present_smoke import open_map  # noqa: E402

BURST = 48  # images (vsyncs): the hold, the afterimage's settling and a stretch after it
HELD_MAX = 6  # the hold lasts three game frames (RESTORE_HOLD_FRAMES in gpu_hw.c), a game frame every 2 vsyncs at 30 a second
# (images after the hold, largest channel difference from then on) for the rewound run: see the docstring
SETTLE = {"map": (16, 1), "status": (0, 0)}
failures = []


def check(ok, what):
    print(f"{'PASS' if ok else 'FAIL'}: {what}", flush=True)
    if not ok:
        failures.append(what)


def open_status(g):
    """The field menu's Status, at rest on Ashley (classic_parity's way)."""
    import classic_parity as cp
    g.run(120)
    cp.status_open(g)
    g.run(30)


SCENES = {"map": open_map, "status": open_status}


def burst(r, label):
    return PS.burst(r.g, label, BURST, lambda: r.g.run(BURST), r.dir)


def save_pngs(pics, scene, tag, frames):
    from PIL import Image
    d = pathlib.Path(pics) / scene / tag
    d.mkdir(parents=True, exist_ok=True)
    for i, f in enumerate(frames):
        Image.fromarray(f).save(d / f"{i:03d}.png")


def compare(scene, how, saved, loaded, fresh):
    """`loaded` against `saved`, image by image. The images held after the load are the first ones while they equal the first: the image
    presented before the load (black in a new process, whose window has presented nothing)."""
    check(len(saved) == BURST and len(loaded) == BURST, f"{scene} {how}: both bursts gave their {BURST} images ({len(saved)}, {len(loaded)})")
    if not saved or not loaded:
        return
    held = 0
    while held < len(loaded) and np.array_equal(loaded[held], loaded[0]):
        held += 1
    shown = not loaded[0].any() if fresh else not np.array_equal(loaded[0], saved[0])
    check(shown, f"{scene} {how}: the first image is the one presented before the load ({'black' if fresh else 'not the game frame at the mark'})")
    check(1 <= held <= HELD_MAX,
          f"{scene} {how}: the image presented before the load{' (black: nothing was presented before)' if fresh else ''} is held for {held} images (1 to {HELD_MAX}), then the game's frame")
    differ = [int(np.count_nonzero(np.any(s != l, axis=2))) for s, l in zip(saved, loaded)]
    channel = [int(np.max(np.abs(s.astype(int) - l.astype(int)))) for s, l in zip(saved, loaded)]
    after, levels = differ[held:], channel[held:]
    print(f"  {scene} {how}: held {held}; pixels that differ from the saved run after it: {after}; largest channel difference {levels}", flush=True)
    if fresh:
        return
    start, most = SETTLE[scene]
    check(len(levels) > start and max(levels[start:]) <= most,
          f"{scene} {how}: from {start} images after the hold on, every pixel within {most} levels of the saved run's ({max(levels[start:], default=None)})")


def run_scene(scene, out, card, pics):
    state = out / f"{scene}.snap"
    state.unlink(missing_ok=True)
    r = PS.Run(out, card, PS.FIELD_HZ, False, tag=f"{scene}_saved")
    try:
        g = r.g
        SCENES[scene](g)
        g.run(40)
        g.mark()
        g.call("snapshot", action="save", path=str(state))
        saved = burst(r, "saved")
        g.rewind()
        rewound = burst(r, "rewound")
    finally:
        r.close()
    r = PS.Run(out, card, PS.FIELD_HZ, False, tag=f"{scene}_loaded", snapshot=str(state))
    try:
        loaded = burst(r, "loaded")
    finally:
        r.close()
    compare(scene, "rewound in the same process", saved, rewound, False)
    compare(scene, "loaded in a new process", saved, loaded, True)
    if pics:
        for tag, frames in (("saved", saved), ("rewound", rewound), ("loaded", loaded)):
            save_pngs(pics, scene, tag, frames)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
    parser.add_argument("--out", default=str(ROOT / "pc/build/picture_state"))
    parser.add_argument("--scene", default=",".join(SCENES))
    parser.add_argument("--pics", help="write every image as PNG under this directory")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no pinned test card", flush=True)
        return 77
    out = pathlib.Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    for scene in args.scene.split(","):
        run_scene(scene, out, args.card, args.pics)
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
