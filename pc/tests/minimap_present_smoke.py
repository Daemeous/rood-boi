#!/usr/bin/env python3
"""The field's area map (the minimap in the bottom corner, Map Right set to Frame) at the display's rate (T2: pc/docs/plans/2026-12-01-t2-display-rate.md):
its rooms turn with the camera the 3D view uses between two game frames (a record of the shapes the game drew, pc/src/ui_shapes.c: each image draws every
shape on the line from where the game frame before drew it), and at the game's own frames the picture is the game's. Its frame (the box around it) is drawn in every image.

    python3 pc/tests/minimap_present_smoke.py [--card pc/build/test-saves] [--out DIR] [--hz 144] [--pics DIR]

The save room's camera is turned by the right stick on a simulated display (ROOD_PRESENT_SIM_HZ: the same images every run) from one mark, the same
inputs: at the display's rate, with every image pinned to its game frame's tick (the game frame's own picture) and with interpolation off (the
game's memory) (present_steps.scene_rates); and again on a display at twice the field rate (present_steps.check_ticks):

- the frame: the same turn with Map Right at Map (no frame) differs from the run with it only along a rectangle's edges, in every image (the box is there);
- the game's memory (statics, heap, overlays) is the same, vsync by vsync, with and without drawing at the display's rate;
- on the display at twice the field rate every game-frame picture (before the turn, through it and after) is one of the images, and the settled
  image is the game frame's own;
- in the minimap's corner the picture changes on about twice the images or more while it turns, the game-frame pictures only at the game's frames (30 a second).

The box is also checked in the owner's setup (OWNER: widescreen 16:9, integer scale, MSAA 8 + SSAA 4 + SMAA at 2560x1440, font text) in the save room and in
Snowfly Forest: Map Right at Frame against Map differ along all four sides of a rectangle in every image.

In a window that is not 4:3 (1760x1216, widescreen; 2560x1440, widescreen 16:9) the minimap's box stays where it is in every image, in render thread 0 and 2: its
frame's lines are at one place (to a pixel) in the images before, during and after a camera turn, and the rooms are drawn inside it where the game's own picture has them:
the blinking marker by the map's centre (where the rooms turn about) stays within 3 of the game's pixels of one place (it is drawn at whole game pixels, so a turn moves it
by one or two; the rooms of an image between two game frames left at the 4:3 position put it 16 or more away). The marker's blink is started as the burst starts, so it is
lit through the turn's first images whatever the frame the test reaches the room at.

The map sliding out and back in (the menu hides it, two steps a game frame, and shows it again, one a frame) drawn by rood.classic is the game's own draw
in every image at the display's rate, in 4:3 and 16:9, from one mark; the map moves on every image while it slides in sight (the rooms between the two
game frames' places, the first step in coming through the box's edge); and on a display at twice the field rate every game-frame picture of the slide
is one of the images.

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
from test_saves import default_save  # noqa: E402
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


def setup(simple_map=3, visible=1):
    def ready(g):
        g.run(120)
        g.store("vs_main_settings.simpleMap", simple_map)
        g.store("vs_field_isMinimapVisible", visible)
        g.run(30)
    return ready


def play(out, card, hz, tag, simple_map=3, visible=1):
    """The turn at the display's rate, its game-frame pictures and the game's memory (present_steps.scene_rates)."""
    return PS.scene_rates(out, card, hz, tag, setup(simple_map, visible), turn, COUNT)


def display_only(out, card, hz, tag, simple_map=3, visible=1):
    """The turn at the display's rate alone: its images."""
    r = PS.Run(out, card, hz, True, tag=tag)
    try:
        g = r.g
        setup(simple_map, visible)(g)
        g.mark()  # (as present_steps.both_rates' lanes start: from a rewind to the mark, present_steps.lead() on, so the images line up with theirs)
        g.rewind()
        PS.lead(g)
        return PS.burst(g, "minimap", COUNT, lambda: turn(g), r.dir)
    finally:
        r.close()


TICK_COUNT = 200  # images on the display at twice the field rate (100 vsyncs: the turn's stick and the rest after it)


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
        r = PS.Run(out, card, hz, True, tag="minimap_owner")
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
    """Where the blinking marker (the pink cross by the middle of the map's box) is in the corner of each image that has it: (x, y) of its pixels' mean, or None."""
    places = []
    for f in frames:
        c = corner(f).astype(int)
        mask = (c[..., 0] > 200) & (c[..., 2] > 120) & (c[..., 1] < 110)
        if mask.sum() >= 20:
            ys, xs = np.nonzero(mask)
            places.append((float(xs.mean()), float(ys.mean())))
        else:
            places.append(None)
    return places


TURN_START = 45  # the burst's first images, which the camera's turn starts in, have the marker lit
BOX_WIDTH = 313 - 215  # the frame's width in the game's pixels (scene_submit.zig vs_field_drawRoomScene: its corners)


def box_edges(frame, k=8):
    """The minimap's frame in the corner of an image: (top, bottom, left, right), the outermost rows and columns (k or more from the corner's sides) along most of
    which its green lines run, or None. The lines are added over the room: a line pixel is green above blue by 30 or more and not below red, or (over a bright
    floor) greener by 20 or more than the pixels k to either side of it across the line."""
    c = corner(frame).astype(int)
    r, g, b = c[..., 0], c[..., 1], c[..., 2]
    tint = (g - b > 30) & (g >= r - 5)
    h, w = g.shape
    across = [tint | ((g - np.roll(g, k, axis) > 20) & (g - np.roll(g, -k, axis) > 20)) for axis in (0, 1)]
    rows, cols = np.nonzero(across[0].sum(axis=1) >= 0.4 * w)[0], np.nonzero(across[1].sum(axis=0) >= 0.4 * h)[0]
    rows, cols = rows[(rows >= k) & (rows < h - k)], cols[(cols >= k) & (cols < w - k)]
    if not len(rows) or not len(cols):
        return None
    return int(rows.min()), int(rows.max()), int(cols.min()), int(cols.max())


def steady_box(out, card, hz, thread, window, settings, name):
    """The minimap's box does not jump between images: over the rest before a turn, the turn (the game's images and the display's in between) and the rest after, its
    frame's lines are at one place in every image (to a pixel). The images between two game frames put the rooms where the game's own picture does: the same anchor to
    the screen's edge in widescreen (one shifted them by the 4:3 screen's gap to the edge, 16 game pixels or more): the blinking marker by the map's centre, which the
    rooms turn about, stays within 3 game pixels of one place (it is drawn at whole game pixels: the turn moves it by one or two)."""
    saved = {k: os.environ.get(k) for k in ("ROOD_WINDOW", "PRESENT_STEPS_SETTINGS")}
    os.environ["ROOD_WINDOW"], os.environ["PRESENT_STEPS_SETTINGS"] = window, settings
    try:
        r = PS.Run(out, card, hz, True, settings=f"render_thread {thread}\n", tag=f"minimap_steady_{thread}")
        try:
            g = r.g
            g.run(120)
            g.store("vs_main_settings.simpleMap", 3)
            g.store("vs_field_isMinimapVisible", 1)
            g.run(30)
            # (the marker is lit while bit 5 of the room's animation ticks is set: from 0x20 it is lit for the burst's first half, the turn's first images with it,
            # whatever the frame the checkpoint reaches the room at)
            g.store("vs_field_roomAnimationTicks", 0x20)
            frames = PS.burst(g, "steady", COUNT, lambda: turn(g), r.dir)
        finally:
            r.close()
        edges = [box_edges(f) for f in frames]
        found = [e for e in edges if e is not None]
        check(len(found) == len(frames) and len(set(found)) == 1,
              f"{name}, render thread {thread}: the minimap's frame is at one place in every image ({len(found)} of {len(frames)} found, {len(set(found))} places: {sorted(set(found))[:3]})")
        places = marker_places(frames)
        lit = [i for i, p in enumerate(places) if p is not None]
        at = [p for p in places if p is not None]
        spread = (round(max(p[0] for p in at) - min(p[0] for p in at), 1), round(max(p[1] for p in at) - min(p[1] for p in at), 1)) if at else None
        pixel = (found[0][3] - found[0][2]) / BOX_WIDTH if found else 1.0  # (output pixels a game pixel)
        native = (round(spread[0] / pixel, 1), round(spread[1] / pixel, 1)) if at else None
        early = sum(1 for p in places[:TURN_START] if p is not None)
        check(len(lit) >= 60 and early == TURN_START,
              f"{name}, render thread {thread}: the marker is found in {len(lit)} of {len(frames)} images, {early} of the first {TURN_START} (the turn starts with the burst)")
        check(at and native[0] <= 3.0 and native[1] <= 3.0,
              f"{name}, render thread {thread}: the rooms stay in the box where the game draws them (the marker's place varies by {spread} pixels, {native} game pixels)")
    finally:
        for k, v in saved.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v


# (window, the settings, a name): the slide in 4:3 and in 16:9
SLIDE_SETUPS = [(None, "", "4:3"), ("1280x720", "widescreen 1;aspect 2", "16:9")]
SLIDE_COUNT = 110  # images on the display: the map sliding out (4 game frames), gone, sliding back in (8) and resting
SLIDE_IN_AT = 38  # the burst's image about when the map is shown again (16 vsyncs at 144 Hz)


def slide_act(g):
    """The menu hides the map (vs_field_isMinimapVisible 0: it slides out, two of its 8 steps a game frame) and shows it again (one a frame)."""
    g.store("vs_field_isMinimapVisible", 0)
    g.run(16)
    g.store("vs_field_isMinimapVisible", 1)
    g.run(30)


def bare_act(g):
    """The same vsyncs with the map gone throughout (what is behind it, image for image: the room's own animation steps at the game's frames)."""
    g.store("vs_field_isMinimapVisible", 0)
    g.store("vs_field_minimapSlideFrame", 0)
    g.run(46)


def moving_run(frames, bare, lo, hi):
    """Over the images lo .. hi: the map's own pixels in the corner (where the image is not the one without the map), and the longest run of
    images each of which changes them (3 or more) from the image before: the map moving on every image at the display's rate (30 a second it
    moves on one image in five at 144 Hz: runs of one). (first, last) of that run, or None. (The box appearing or going, and the rooms moving
    outside the box's clip, are no run.)"""
    masks = [(corner(f) != corner(b)).any(axis=2) for f, b in zip(frames, bare)]
    changed = [i for i in range(max(lo, 1), min(hi, len(masks))) if int((masks[i] != masks[i - 1]).sum()) >= 3]
    best, start = None, None
    for k, i in enumerate(changed):
        if k == 0 or i != changed[k - 1] + 1:
            start = i
        if best is None or i - start > best[1] - best[0]:
            best = (start, i)
    return best


def slide(out, card, hz, window, settings, name, pics=None):
    """The map sliding out and back in (slide_act), drawn by rood.classic (hud_classic_minimap 1) and by the game's own draw (0), from one mark at
    the display's rate: every image's corner the same; the map moves on nearly every image while it slides, out and in; and on a display at twice
    the field rate every game-frame picture of the slide is one of the images (at the game's frames the map is where the game has it)."""
    r = PS.Run(out, card, hz, True, settings=settings.replace(";", "\n") + "\n", tag=f"minimap_slide_{name.replace(':', 'x')}", window=window)
    try:
        g = r.g
        setup()(g)
        g.mark()
        pics_by = {}
        for on in (1, 0):
            g.rewind()
            g.call("settings", apply=f"hud_classic_minimap {on}")
            PS.lead(g)

            pics_by[on] = PS.burst(g, f"slide{on}", SLIDE_COUNT, lambda: slide_act(g), r.dir)
        g.rewind()
        PS.lead(g)
        bare = PS.burst(g, "slide_bare", SLIDE_COUNT, lambda: bare_act(g), r.dir)
    finally:
        r.close()
    n = min(len(pics_by[1]), len(pics_by[0]), len(bare))
    differ = [i for i in range(n) if not np.array_equal(corner(pics_by[1][i]), corner(pics_by[0][i]))]
    moved = len({corner(f).tobytes() for f in pics_by[0][:n]})
    check(n >= SLIDE_COUNT - 4 and moved >= 12,
          f"{name}: the map slides out and in ({n} images, {moved} different corners)")
    if pics:
        from PIL import Image
        d = pathlib.Path(pics) / f"slide-{name.replace(':', 'x')}"
        shutil.rmtree(d, ignore_errors=True)
        d.mkdir(parents=True)
        for i in range(n):
            Image.fromarray(np.concatenate([corner(f) for f in (pics_by[1][i], pics_by[0][i])], axis=1)).save(d / f"{i:03d}.png")
    check(not differ, f"{name}: the map sliding out and in drawn by rood.classic is the game's own draw in every image ({len(differ)} of {n} differ: {differ[:6]})")
    for on in (1, 0):
        # (at 144 Hz a game frame is 4.8 images: out, the rooms are in sight for about 3 of its 4 frames; in, for about 5 of its 8)
        for lo, hi, way, least in ((0, SLIDE_IN_AT, "out", 10), (SLIDE_IN_AT, n, "in", 20)):
            run = moving_run(pics_by[on][:n], bare[:n], lo, hi)
            images = run[1] - run[0] + 1 if run else 0
            check(images >= least, f"{name}, {'rood.classic' if on else 'the game'}: the map slides {way} moving on every image "
                                   f"({images} images in a row, {run}; {least} or more)")
    PS.check_ticks(check, f"{name}: the slide", out, card, f"minimap_slide_{name.replace(':', 'x')}", setup(), slide_act, TICK_COUNT,
                   window=window, settings=settings.replace(";", "\n") + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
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
    moving, game, same_memory, state, _ = play(out, args.card, hz, "minimap")
    plain = display_only(out, args.card, hz, "minimap_nobox", simple_map=1)
    bare, bare_game, _, _, _ = play(out, args.card, hz, "minimap_nomap", visible=0)  # (the same turn without the minimap: what is behind it)
    n = min(len(moving), len(plain), len(bare))
    m = min(len(game), len(bare_game))
    check(n >= 100 and m >= 100, f"the runs gave their images ({len(moving)}, {len(plain)}, {len(bare)}; their game-frame pictures {len(game)}, {len(bare_game)})")

    # the box: every image of the framed run differs from the unframed one along a rectangle's edges, and nowhere else
    bad = []
    for i in range(n):
        total, on_edge, sides = frame_rectangle(corner(moving[i]), corner(plain[i]))
        if not (total > 0 and on_edge == total and sides >= 0.9):
            bad.append((i, total, on_edge, round(sides, 2)))
    check(not bad, f"the frame (the box) is drawn along a rectangle's edges in every image ({len(bad)} of {n} are not: {bad[:3]})")

    check(same_memory, f"the game's memory is the same, vsync by vsync, with and without drawing at the display's rate ({state.get('ticks')} ticks)")
    PS.check_ticks(check, "the turn", out, args.card, "minimap", setup(), turn, TICK_COUNT)
    on_rate, off_rate = layer_rate(moving[:n], bare[:n], hz), layer_rate(game[:m], bare_game[:m], hz)
    owner_box(out, args.card, hz)
    for window, settings, name in SLIDE_SETUPS:
        slide(out, args.card, hz, window, settings, name, args.pics)
    for window, settings, name in SHIFT_SETUPS:
        for thread in (0, 2):
            steady_box(out, args.card, hz, thread, window, settings, name)
    print(f"  the corner changes {on_rate} a second at the display's rate, {off_rate} in the game-frame pictures", flush=True)
    check(on_rate is not None and off_rate is not None and on_rate >= 40.0 and on_rate >= 2.0 * off_rate,
          f"the minimap changes on about twice the images or more while the camera turns ({on_rate} a second, the game's {off_rate})")
    check(off_rate is not None and off_rate <= 45.0, f"the game-frame pictures change only at the game's frames ({off_rate} a second)")
    if args.pics:
        for tag, frames in (("moving", moving), ("game", game), ("plain", plain)):
            d = pathlib.Path(args.pics) / tag
            shutil.rmtree(d, ignore_errors=True)
            d.mkdir(parents=True)
            from PIL import Image
            for i, f in enumerate(frames):
                Image.fromarray(corner(f)).save(d / f"{i:03d}.png")
    print("FAIL" if T.failures else "PASS", flush=True)
    return 1 if T.failures else 0


if __name__ == "__main__":
    sys.exit(main())
