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
  - the first images are held: the same image, presented before the load. In a new process it is black, as nothing was presented before;
    in the same process it is the last image the saved run presented before the rewind (the game ran on after the saved burst, so not that
    burst's last), and not the game's frame at the mark. The hold lasts while the frames in flight at the load are presented, and the two
    begun after it (an image is drawn between the newest frame and the one before: gpu_hw.c pc_hw_restore_held): VSYNCS images for each
    (interpolation off, a game frame every 2 vsyncs; these marks are taken where the game is about to draw), no more. The frames in flight
    are the renderer's count of the frames finished after the load that were begun before it (RPC render_stats restore_partial): one, the
    game frame being built at the mark (the game waits for the vsync after building a frame and before drawing it). It
    came back with the state but without the classic UI's records of it (draw_items.c pc_frame_restored): shown, Status' text was drawn
    as loose glyphs in another order, the next image (drawn from it) 2785 pixels off in the GOOD column;
  - paused: an RPC rewind lands paused, where the game begins no frame. The hold stays while it is paused (PAUSED_S of wall-clock time,
    the paused redraws presenting meanwhile), as nothing of the restored state is drawn yet: RPC redraw has no recording to draw
    (gpu_hw.c forget_recordings) and is refused. It ends with the game's frames once it runs: the burst's hold above;
  - rewound: from SETTLE[scene][0] images after the hold on, no channel of any pixel differs from the saved run's by more than
    SETTLE[scene][1] levels. Status: exact from the first image after the hold (the hold covers the first frames, which draw each
    string's first glyph before the printers' calls are laid out again, as map_label_state_smoke describes). The Map: its afterimage draws the previous
    frame at half into the new one, so the history that starts from the texture memory's differs from the saved run's by half as much each game frame, under
    one level after eight (16 images); checked: the largest difference halves each game frame from the first image after the hold on (62, 31,
    16 ... 1), where an image of the frame in flight (a hold ending a frame early) would not (its text off by whole glyphs). It does not reach 0: the rounded halving has two resting values a level apart (x = floor(x / 2) + c
    rests at 2c and 2c + 1), so which one a pixel keeps depends on its history. A run from a state that restored the picture at the 1x grid
    kept such pixels too (385 of them on this Map, the same check);
  - loaded: as rewound, the same bounds. A state keeps the game camera of its moment as a mark does (snapshot.c CHUNK_CAMERA): the Map
    draws no world and sets none, and the renderer keeps no frame without one (gpu_hw.c finish_recording). Loaded without it, the
    afterimage read no kept frame of its own and the Map settled at half its brightness (559582 pixels off by up to 128 levels, every
    image), and Status' figure differed at its edges (about 3400 pixels).

    python3 pc/tests/picture_state_smoke.py [--card pc/build/test-saves] [--out DIR] [--scene map,status,logo] [--pics DIR]

--pics writes each run's images as PNG (the owner-settings captures: PRESENT_STEPS_SETTINGS, ROOD_WINDOW and ROOD_SCALE as for present_steps).
SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import sys
import time

import numpy as np

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
import present_steps as PS  # noqa: E402
from map_present_smoke import open_map  # noqa: E402

VSYNCS = 2  # vsyncs a game frame is presented for (30 a second, interpolation off)
IN_FLIGHT = 1  # game frames in flight at a load (see the docstring)
BURST = 48  # images (vsyncs): the hold, the afterimage's settling and a stretch after it
# (images after the hold, largest channel difference from then on) for the rewound run: see the docstring
SETTLE = {"map": (16, 1), "status": (0, 0)}
LOGO_BURST = 24  # images of the logo's bursts (run_logo)
LOGO_VSYNCS = 1  # vsyncs a frame of the logo's fade is presented for
PAUSED_S = 1.0  # seconds the rewound game stays paused before its burst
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
    """BURST images, a vsync at a time, and the restore hold's steps (present_steps.hold_step)."""
    steps = []
    frames = PS.burst(r.g, label, BURST, lambda: steps.extend(PS.hold_step(r.g) for _ in range(BURST)), r.dir)
    return frames, steps


def save_pngs(pics, scene, tag, frames):
    from PIL import Image
    d = pathlib.Path(pics) / scene / tag
    d.mkdir(parents=True, exist_ok=True)
    for i, f in enumerate(frames):
        Image.fromarray(f).save(d / f"{i:03d}.png")


def compare(scene, how, saved, loaded, fresh, steps):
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
    ok, vsyncs, what = PS.hold_check(steps, IN_FLIGHT)
    check(ok, f"{scene} {how}: the restore hold: {what}")
    partial = steps[-1][2] if steps else None
    want = VSYNCS * (partial + 2) if partial is not None else None
    check(held == want, f"{scene} {how}: the image presented before the load{' (black: nothing was presented before)' if fresh else ''} "
          f"is held for {held} images ({want}: the {partial} frames in flight and the 2 begun after the load), then the game's frame")
    differ = [int(np.count_nonzero(np.any(s != l, axis=2))) for s, l in zip(saved, loaded)]
    channel = [int(np.max(np.abs(s.astype(int) - l.astype(int)))) for s, l in zip(saved, loaded)]
    after, levels = differ[held:], channel[held:]
    print(f"  {scene} {how}: held {held}; pixels that differ from the saved run after it: {after}; largest channel difference {levels}", flush=True)
    start, most = SETTLE[scene]
    if start:  # (the afterimage's history: from the first image after the hold, each game frame's difference is half the one before)
        halves = [(levels[i], levels[i + VSYNCS]) for i in range(0, start, VSYNCS)]
        check(all(b in (a // 2, (a + 1) // 2) or a <= most and b <= most for a, b in halves),
              f"{scene} {how}: from the first image after the hold, the largest difference halves every game frame (the afterimage's "
              f"history) down to {most}: {halves}")
    check(len(levels) > start and max(levels[start:]) <= most,
          f"{scene} {how}: from {start} images after the hold on, every pixel within {most} levels of the saved run's ({max(levels[start:], default=None)})")


def paused_hold(g, scene):
    """After a rewind, paused: the hold stays (render_stats restore_held) through the paused redraws, and RPC redraw has nothing to draw."""
    held = []
    for _ in range(5):
        time.sleep(PAUSED_S / 5)
        held.append(g.call("render_stats").get("restore_held"))
    try:
        g.call("redraw")
        refused = None
    except Exception as e:  # noqa: BLE001 (rood_rpc.RpcError: the reply's message)
        refused = str(e)
    check(held == [1] * 5, f"{scene} rewound, paused {PAUSED_S} s: the hold stays while the game begins no frame (restore_held {held})")
    check(refused is not None and "nothing recorded" in refused, f"{scene} rewound, paused: RPC redraw has no recording to draw ({refused})")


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
        saved, _ = burst(r, "saved")
        g.rewind()
        paused_hold(g, scene)
        rewound, rewound_hold = burst(r, "rewound")
    finally:
        r.close()
    r = PS.Run(out, card, PS.FIELD_HZ, False, tag=f"{scene}_loaded", snapshot=str(state))
    try:
        loaded, loaded_hold = burst(r, "loaded")
    finally:
        r.close()
    compare(scene, "rewound in the same process", saved, rewound, False, rewound_hold)
    compare(scene, "loaded in a new process", saved, loaded, True, loaded_hold)
    if pics:
        for tag, frames in (("saved", saved), ("rewound", rewound), ("loaded", loaded)):
            save_pngs(pics, scene, tag, frames)


def run_logo(out, card):
    """The publisher's logo fading in: a screen that draws as it builds (the title, the logos), so a restore finds no frame in flight (its
    frame was drawn into the recording the restore dropped). Rewound, the image of before is held for the 2 frames begun after the rewind,
    LOGO_VSYNCS images each (the fade draws a frame a vsync: every image of the saved run differs from the one before), and then every image
    is the saved run's. A fixed count of frames held longer (the 3 frames before this rule: 4 images)."""
    from checkpoints import launch_at
    g = launch_at("publisher_fade", card=card, fast=True)
    try:
        g.call("graphics", interpolate=False)
        g.run(20)
        g.mark()
        saved = PS.burst(g, "logo-saved", LOGO_BURST, lambda: g.run(LOGO_BURST), out)
        g.rewind()
        steps = []
        loaded = PS.burst(g, "logo-rewound", LOGO_BURST, lambda: steps.extend(PS.hold_step(g) for _ in range(LOGO_BURST)), out)
    finally:
        g.close()
    check(len(saved) == LOGO_BURST and len(loaded) == LOGO_BURST, f"logo: both bursts gave their {LOGO_BURST} images ({len(saved)}, {len(loaded)})")
    if len(saved) != LOGO_BURST or len(loaded) != LOGO_BURST:
        return
    steady = all(not np.array_equal(saved[i], saved[i - 1]) for i in range(1, 8))
    check(steady, f"logo: the saved run's first 8 images each differ from the one before (a frame a vsync, LOGO_VSYNCS {LOGO_VSYNCS})")
    held = 0
    while held < len(loaded) and np.array_equal(loaded[held], loaded[0]):
        held += 1
    ok, vsyncs, what = PS.hold_check(steps, 0)
    check(ok, f"logo rewound: the restore hold: {what}")
    want = LOGO_VSYNCS * 2
    check(held == want, f"logo rewound: the image presented before the rewind is held for {held} images ({want}: no frame in flight and the "
          f"2 begun after the rewind)")
    differ = [int(np.count_nonzero(np.any(a != b, axis=2))) for a, b in zip(saved[held:], loaded[held:])]
    check(not any(differ), f"logo rewound: every image after the hold is the saved run's (pixels that differ {differ})")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", default=str(ROOT / "pc/build/picture_state"))
    parser.add_argument("--scene", default=",".join([*SCENES, "logo"]))
    parser.add_argument("--pics", help="write every image as PNG under this directory")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no pinned test card", flush=True)
        return 77
    out = pathlib.Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    for scene in args.scene.split(","):
        if scene == "logo":
            run_logo(out, args.card)
        else:
            run_scene(scene, out, args.card, args.pics)
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
