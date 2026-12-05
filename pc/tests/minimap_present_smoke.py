#!/usr/bin/env python3
"""The field's area map (the minimap in the bottom corner, Map Right set to Frame) at the display's rate (T2: pc/docs/plans/2026-12-01-t2-display-rate.md):
its rooms turn with the camera the 3D view uses between two game frames (the minimap claim of rood.classic: the game's own minimap draw again from a
yaw between the game frames', interp_ui_map), and at the game's own frames the picture is the game's. Its frame (the box around it) is drawn in every image.

    python3 pc/tests/minimap_present_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--hz 144] [--pics DIR]

The save room's camera is turned by the right stick on a simulated display (ROOD_PRESENT_SIM_HZ: the same images every run), with interp_ui_map 1 (the default)
and 0 (the minimap held between the game's frames, as it was), the same inputs, the burst of images around the turn compared image by image:

- the frame: the same turn with Map Right at Map (no frame) differs from the run with it only along a rectangle's edges, in every image (the box is there);
- the game's memory (RPC snapshot hash: statics, heap) is the same in both runs;
- before the turn and from its last game frame on, every image of the two runs is the same, and so is each image at a game frame inside the turn;
- the images between differ (the minimap's rooms are somewhere else), and in the minimap's corner the picture changes on about twice the images or more
  while it turns with the presenter, and only at the game's frames (30 a second) without it.

The box is also checked in the owner's setup (OWNER: widescreen 16:9, integer scale, MSAA 8 + SSAA 4 + SMAA at 2560x1440, font text) in the save room and in
Snowfly Forest: Map Right at Frame against Map differ along all four sides of a rectangle in every image.

In a window that is not 4:3 (1760x1216, widescreen; 2560x1440, widescreen 16:9) the minimap's box stays where it is in every image, in render thread 0 and 2: the player's
marker, which sits at the middle of the map whatever the camera does, is at one place (to a pixel) in the images before, during and after a camera turn.

--pics DIR keeps the corner's images of each run: game imagery, keep it out of git. SKIP (77) without the pinned test card."""
import argparse
import numpy as np
import pathlib
import shutil
import sys

import os
os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import present_steps as PS  # noqa: E402
import text_present_smoke as T  # noqa: E402
import damage_numbers_smoke as D  # noqa: E402

check = T.check
COUNT = 150
CORNER = (0.62, 0.60, 1.0, 1.0)  # the minimap's corner of the picture (x0, y0, x1, y1 as shares): the frame and its rooms


def turn(g):
    """The right stick turns the follow camera for a while (about 70 game frames), then the game rests."""
    g.call("input", right_stick=[0.5, 0], vsyncs=40)
    g.run(40)


def corner(frame):
    h, w = frame.shape[:2]
    return frame[int(h * CORNER[1]):int(h * CORNER[3]), int(w * CORNER[0]):int(w * CORNER[2])]


def play(out, card, hz, on, tag, simple_map=3, visible=1):
    r = PS.Run(out, card, hz, True, settings=f"interp_ui_map {on}\n", tag=tag)
    try:
        g = r.g
        g.run(120)
        g.store("vs_main_settings.simpleMap", simple_map)
        g.store("vs_field_isMinimapVisible", visible)
        g.run(30)
        frames = PS.burst(g, "minimap", COUNT, lambda: turn(g), r.dir)
        h = g.call("snapshot", action="hash")
        return frames, (h["state"], h["heap"])
    finally:
        r.close()


def layer_rate(frames, bare, hz):
    """How many images a second the minimap itself changes: its pixels (where the picture is not the one without it) in the corner, the image pairs with at
    least 3 of them changed over the stretch that has any (the 3D view behind it moves on every image either way)."""
    masks = [(corner(f) != corner(b)).any(axis=2) for f, b in zip(frames, bare)]
    moved = np.array([int((a != b).sum()) >= 3 for a, b in zip(masks, masks[1:])])
    at = np.nonzero(moved)[0]
    if len(at) < 2:
        return 0.0
    return round(float(len(at)) / (at[-1] - at[0] + 1) * hz, 1)


def frame_rectangle(with_frame, without):
    """Where the two runs differ in an image: the box's edges only. Returns (pixels differing, those within a band of the bounding rectangle's edge, the share
    of each of its four sides that has a differing pixel in its band: the least)."""
    d = (with_frame != without).any(axis=2)
    if not d.any():
        return 0, 0, 0.0
    band = 6
    ys, xs = np.nonzero(d)
    x0, x1, y0, y1 = xs.min(), xs.max(), ys.min(), ys.max()
    top, bottom = d[y0:y0 + band, x0:x1 + 1].any(axis=0), d[max(y1 - band + 1, 0):y1 + 1, x0:x1 + 1].any(axis=0)
    left, right = d[y0:y1 + 1, x0:x0 + band].any(axis=1), d[y0:y1 + 1, max(x1 - band + 1, 0):x1 + 1].any(axis=1)
    edge = np.zeros_like(d)
    edge[y0:y0 + band, x0:x1 + 1] = edge[max(y1 - band + 1, 0):y1 + 1, x0:x1 + 1] = True
    edge[y0:y1 + 1, x0:x0 + band] = edge[y0:y1 + 1, max(x1 - band + 1, 0):x1 + 1] = True
    return int(d.sum()), int((d & edge).sum()), float(min(top.mean(), bottom.mean(), left.mean(), right.mean()))


OWNER = "widescreen 1;aspect 2;aa msaa8+ssaa4+smaa;aa_downsample lanczos;ui_text font;ui_text_field sdf;internal_resolution auto"
OWNER_ROOMS = [(None, "the save room"), ((40, 1), "Snowfly Forest")]


def has_box(with_frame, without):
    """Whether the two pictures differ along a rectangle: two rows far apart each differ along most of the box's width and two columns along most of its
    height (a clear difference of 24 or more in a channel: the fog and the snow behind move a little between the two stretches)."""
    d = (np.abs(with_frame.astype(np.int16) - without.astype(np.int16)).max(axis=2) >= 24)
    h, w = d.shape
    rows, cols = np.nonzero(d.sum(axis=1) >= 0.30 * w)[0], np.nonzero(d.sum(axis=0) >= 0.30 * h)[0]
    return len(rows) > 0 and len(cols) > 0 and rows.max() - rows.min() >= 0.30 * h and cols.max() - cols.min() >= 0.30 * w


def owner_box(out, card, hz):
    """The box in the owner's setup (16:9 widescreen, integer scale, MSAA 8 + SSAA 4 + SMAA at 2560x1440, the font text): in each room the images with Map Right at
    Frame and at Map differ along all four sides of a rectangle, in every image (the frame's lines survive the widescreen remap and the anti-aliasing)."""
    from analog_common import warp
    saved = {k: os.environ.get(k) for k in ("ROOD_WINDOW", "PRESENT_STEPS_SETTINGS")}
    os.environ["ROOD_WINDOW"], os.environ["PRESENT_STEPS_SETTINGS"] = "2560x1440", OWNER
    try:
        r = PS.Run(out, card, hz, True, settings="interp_ui_map 1\n", tag="minimap_owner")
        try:
            g = r.g
            g.run(120)
            for room, name in OWNER_ROOMS:
                if room is not None:
                    check(warp(g, *room), f"owner's setup: warped to {name}")
                pics = {}
                for simple in (3, 1):
                    g.store("vs_main_settings.simpleMap", simple)
                    g.store("vs_field_isMinimapVisible", 1)
                    g.run(40)
                    pics[simple] = PS.burst(g, f"owner{simple}", 3, lambda: g.run(4), r.dir)
                n = min(len(pics[3]), len(pics[1]))
                bad = [i for i in range(n) if not has_box(corner(pics[3][i]), corner(pics[1][i]))]
                check(n >= 2 and not bad, f"owner's setup, {name}: the frame (the box) is drawn on all four sides in every image ({len(bad)} of {n} are not: {bad[:3]})")
        finally:
            r.close()
    finally:
        for k, v in saved.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v


# (window, the settings, a name): a window that is not 4:3 with widescreen on is where the game's own picture of the map is held to the screen's right edge
SHIFT_SETUPS = [("1760x1216", "widescreen 1", "1760x1216 widescreen"), ("2560x1440", "widescreen 1;aspect 2", "2560x1440 16:9 widescreen")]


def marker_places(frames):
    """Where the player's marker (the pink cross in the middle of the map's box) is in the corner of each image that has it: (x, y) of its pixels' mean."""
    places = []
    for f in frames:
        c = corner(f).astype(int)
        mask = (c[..., 0] > 200) & (c[..., 2] > 120) & (c[..., 1] < 110)
        if mask.sum() >= 20:
            ys, xs = np.nonzero(mask)
            places.append((float(xs.mean()), float(ys.mean())))
    return places


def steady_box(out, card, hz, thread, window, settings, name):
    """The minimap's box does not jump between images: the player's marker sits at the map's centre whatever the camera does, so over the rest before a turn, the turn
    (the game's images and the display's in between) and the rest after, its place in the picture is the same in every image (to a pixel). The images between two game
    frames put the rooms where the game's own picture does: the same anchor to the screen's edge in widescreen (one shifted them by the 4:3 screen's gap to the edge)."""
    saved = {k: os.environ.get(k) for k in ("ROOD_WINDOW", "PRESENT_STEPS_SETTINGS")}
    os.environ["ROOD_WINDOW"], os.environ["PRESENT_STEPS_SETTINGS"] = window, settings
    try:
        r = PS.Run(out, card, hz, True, settings=f"interp_ui_map 1\nrender_thread {thread}\n", tag=f"minimap_steady_{thread}")
        try:
            g = r.g
            g.run(120)
            g.store("vs_main_settings.simpleMap", 3)
            g.store("vs_field_isMinimapVisible", 1)
            g.run(30)
            frames = PS.burst(g, "steady", COUNT, lambda: turn(g), r.dir)
        finally:
            r.close()
        places = marker_places(frames)
        xs, ys = [p[0] for p in places], [p[1] for p in places]
        spread = (round(max(xs) - min(xs), 1), round(max(ys) - min(ys), 1)) if places else None
        check(len(places) >= 60, f"{name}, render thread {thread}: the player's marker is found in {len(places)} of {len(frames)} images")
        check(places and spread[0] <= 1.0 and spread[1] <= 1.0, f"{name}, render thread {thread}: the minimap's box does not move between images (the marker's place varies by {spread} pixels)")
    finally:
        for k, v in saved.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(D.default_card()))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--pics", help="keep the corner's images here")
    parser.add_argument("--hz", type=float, default=144.0)
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else pathlib.Path("pc/build/minimap_present")).resolve() / "minimap_present"
    out.mkdir(parents=True, exist_ok=True)
    hz = args.hz
    held, held_state = play(out, args.card, hz, 0, "minimap_0")
    moving, moving_state = play(out, args.card, hz, 1, "minimap_1")
    plain, _ = play(out, args.card, hz, 1, "minimap_nobox", simple_map=1)
    bare, _ = play(out, args.card, hz, 1, "minimap_nomap", visible=0)  # (the same turn without the minimap: what is behind it)
    n = min(len(held), len(moving), len(plain), len(bare))
    check(n >= 100, f"the runs gave their images ({len(held)}, {len(moving)}, {len(plain)}, {len(bare)})")

    # the box: every image of the framed run differs from the unframed one along a rectangle's edges, and nowhere else
    bad = []
    for i in range(n):
        total, on_edge, sides = frame_rectangle(corner(moving[i]), corner(plain[i]))
        if not (total > 0 and on_edge == total and sides >= 0.9):
            bad.append((i, total, on_edge, round(sides, 2)))
    check(not bad, f"the frame (the box) is drawn along a rectangle's edges in every image ({len(bad)} of {n} are not: {bad[:3]})")

    check(held_state == moving_state, "the game's memory (statics, heap) is the same with and without the presenter")
    lo, hi, box, which = T.span([corner(f) for f in moving[:n]], [corner(f) for f in held[:n]])
    check(len(which) >= 10, f"the minimap's corner differs between the runs between the game's frames ({len(which)} images)")
    if len(which) >= 10:
        before = sum(1 for i in range(0, lo) if not np.array_equal(moving[i], held[i]))
        after = sum(1 for i in range(hi + 1, n) if not np.array_equal(moving[i], held[i]))
        check(before == 0 and after == 0, f"before the turn and from its last game frame on every image is the game's ({before} and {after} differ)")
        same = sum(1 for i in range(lo, hi + 1) if np.array_equal(moving[i], held[i]))
        check(same >= 1, f"an image at a game frame inside the turn is the game's ({same} of the {hi - lo + 1} are the same in both runs)")
        # (outside the corner nothing differs: the 3D view's in-between is the same in both runs)
        outside = sum(1 for i in range(n) if not np.array_equal(moving[i][:int(moving[i].shape[0] * CORNER[1])], held[i][:int(held[i].shape[0] * CORNER[1])]))
        check(outside == 0, f"above the corner every image is the same with and without the presenter ({outside} differ)")
    on_rate, off_rate = layer_rate(moving[:n], bare[:n], hz), layer_rate(held[:n], bare[:n], hz)
    owner_box(out, args.card, hz)
    for window, settings, name in SHIFT_SETUPS:
        for thread in (0, 2):
            steady_box(out, args.card, hz, thread, window, settings, name)
    print(f"  the corner changes {on_rate} a second with the presenter, {off_rate} without", flush=True)
    check(on_rate is not None and off_rate is not None and on_rate >= 40.0 and on_rate >= 2.0 * off_rate,
          f"with the presenter the minimap changes on about twice the images or more while the camera turns ({on_rate} a second, {off_rate} without)")
    check(off_rate is not None and off_rate <= 45.0, f"without it only at the game's frames ({off_rate} a second)")
    if args.pics:
        for tag, frames in (("moving", moving), ("held", held), ("plain", plain)):
            d = pathlib.Path(args.pics) / tag
            shutil.rmtree(d, ignore_errors=True)
            d.mkdir(parents=True)
            from PIL import Image
            for i, f in enumerate(frames[:n]):
                if lo is None or lo - 2 <= i <= lo + 14:
                    Image.fromarray(corner(f)).save(d / f"{i:03d}.png")
    print("FAIL" if T.failures else "PASS", flush=True)
    return 1 if T.failures else 0


if __name__ == "__main__":
    sys.exit(main())
