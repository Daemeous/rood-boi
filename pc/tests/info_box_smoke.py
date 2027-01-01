#!/usr/bin/env python3
"""The battle text boxes' band and header lay out in the viewport, whatever its shape (battle_helpers.c pc_info_box_emit, info_box_*).

    python3 pc/tests/info_box_smoke.py [--card pc/build/test-saves] [--out DIR] [--keep-crops DIR]

A battle message ("No target in range!", the attack with no enemy in reach: the box with the CAUTION header) ends in the screen's last
lines darkened to black, its header (CAUTION, INFORMATION, CHECK) above its text. The renderer lays both out from the real UI viewport
(RPC ui_text overlay.view), not from 320 game pixels across a 4:3 or 16:9 guess. At 1440x1080 (4:3), 1920x1080, 2520x1080 (16:9 with
bars at the sides) and 1760x1216 (16:9 with bars above and below), render thread 2, the same session without the message and with it:
  - the viewport is the shape the window's setting makes (4:3, or 16:9);
  - the fade's column profile (the mean brightness of each pixel row over the view's middle, from the picture above to black) falls
    steadily from the picture to black: no pixel row steps by more than STEP_MAX of the picture's brightness, none is brighter than the
    one above by more than RISE_MAX, and no flat runs: the same in every shape (a fraction of a game pixel at every size);
  - the band is black across the whole viewport past the fade: the view's last rows, and its sides (outside the text and the header),
    hold nothing of the picture: no seam where a 4:3 or 16:9 guess ends;
  - the header sits at the viewport's left edge plus info_box_inset game pixels (the game pixel is the view's height / 240) in every
    shape, within HEADER_SLACK game pixels (its texture's own margin), and its top is where info_box_header_dy puts it from the box's
    settled top, and the text's first row the same distance below the header's in every shape (one origin for band, header and body);
  - the same in the stretch aspect mode (the view is the window, a 4:3 window with the 16:9 picture over it, and a 21:9 one with the 4:3
    picture): the inset is the same in output pixels as in the fit shapes (the stretched game pixel is not square); the header's own
    margin, inside its cell, is the picture's and stretches with it, so the slack is in the stretched game pixel's width.
--keep-crops saves the band's crop of each shape (game imagery: keep it out of git)."""
import argparse
import os
import pathlib
import shutil
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402

os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
from checkpoints import launch_at  # noqa: E402

STEP_MAX = 0.15  # the largest step between two pixel rows, as a fraction of the picture's brightness
RISE_MAX = 0.04  # and the largest rise
FLAT = 0.03      # a step under this repeats the row above
HEADER_SLACK = 2.0  # the header's ink from its place, game pixels across (the glyphs' margin in their cell, and the filter)
BLACK = 6        # the band's black: every channel at most this (the filter's rounding)
# (window, widescreen, aspect mode (0 fit, 1 stretch), the view's shape: width / height, None: the window's)
SHAPES = [("1440x1080", 0, 0, 4 / 3), ("1920x1080", 1, 0, 16 / 9), ("2520x1080", 1, 0, 16 / 9), ("1760x1216", 1, 0, 16 / 9),
          ("1440x1080", 1, 1, None), ("2520x1080", 0, 1, None)]


def number(g, key):
    """A setting's value as the settings line gives it."""
    return float(str(g.call("settings", get=key)["line"]).split()[-1])


def shot(window, wide, aspect, card, out):
    """The scene without the message and with it: two pictures, the view in them, the settings read."""
    work = out / f"{window}_w{wide}_a{aspect}"
    (work / "prefabs").mkdir(parents=True)
    (work / "plugins").mkdir()
    (work / "settings.cfg").write_text(f"ui_menus 0\nrender_thread 2\nwidescreen {wide}\naspect {aspect if wide or aspect else '4:3'}\n")
    env = {"ROOD_WINDOW": window, "ROOD_LIGHTS": str(work / "lights"), "ROOD_PREFABS": str(work / "prefabs"), "ROOD_GI": "0",
           "ROOD_OUT": str(work), "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_TEST_INTERPOLATE": "0", "ROOD_PLUGINS": str(work / "plugins"),
           "ROOD_RENDER_THREAD": "2"}
    g = launch_at("save_room", card=card, fast=True, log=work / "game.log", extra_env=env)
    try:
        g.call("room_goto", zone=9, room=18, enemies=True, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(30)
        g.press("circle", vsyncs=3, settle=40)  # the weapon drawn
        g.run(100)  # (the scene settled)
        bare = np.asarray(Image.open(g.present_screenshot(str(work / "bare.ppm"))).convert("RGB")).astype(float)
        g.press("circle", vsyncs=3, settle=10)  # attack: no target in reach
        g.run(50)
        view = [float(v) for v in g.call("ui_text")["overlay"]["view"]]
        shown = np.asarray(Image.open(g.present_screenshot(str(work / "box.ppm"))).convert("RGB")).astype(float)
        look = {k: number(g, k) for k in ("info_box_inset", "info_box_header_dy")}
        return shown, bare, view, look
    finally:
        g.close()


def fade_ratio(shown, bare, x0, x1, y0, h):
    """The fade's rows: the picture's brightness with the box over the same picture without it (the mean of each pixel row over
    columns x0 .. x1), relative to the rows just above the fade, from there to the first black row; the view's rows y0 .. y0 + h."""
    a, b = shown[:, x0:x1].mean(axis=(1, 2)), bare[:, x0:x1].mean(axis=(1, 2))
    ratio = a / np.maximum(b, 1e-6)
    above = float(np.median(ratio[y0 + int(0.80 * h):y0 + int(0.815 * h)]))
    first = y0 + int(0.815 * h)
    last = next((y for y in range(first, y0 + h) if ratio[y] < 0.02 * above), None)
    if last is None or above < 0.2:
        return None, None, None
    rows = ratio[first:last + 1] / above
    start = next(i for i, r in enumerate(rows) if r < 0.97)  # (the fade's first row, with the row above it)
    return rows[max(start - 1, 0):], first + max(start - 1, 0), last


def crop(shown, view, path):
    x, y, w, h = (int(v) for v in view)
    Image.fromarray(shown[y + int(h * 0.78):y + int(h * 0.92), x:x + int(w * 0.5)].astype("uint8")).save(path)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="keep the work here")
    parser.add_argument("--keep-crops", help="save the band's crop of each shape here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "info_box"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    card = out / "saves"
    save_copy(args.card, card)
    failures = 0

    def check(ok, message):
        nonlocal failures
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        failures += not ok

    drops = []  # per shape: the text's first row below the header's, game pixels (one origin: the same in every shape)
    for window, wide, aspect, shape in SHAPES:
        shown, bare, view, look = shot(window, wide, aspect, card, out)
        window_w, window_h = (int(v) for v in window.split("x"))
        shape = shape or window_w / window_h  # (stretched: the view is the window)
        scale = shown.shape[1] / window_w
        vx, vy, vw, vh = (int(round(v * scale)) for v in view)
        game = vh / 240.0  # (a game pixel in the picture's pixels)
        tag = f"{window}" + (" stretched" + (" 16:9" if wide else " 4:3") if aspect else "")
        if args.keep_crops:
            pathlib.Path(args.keep_crops).mkdir(parents=True, exist_ok=True)
            crop(shown, (vx, vy, vw, vh), pathlib.Path(args.keep_crops) / f"band_{tag}.png")
        check(abs(vw / vh - shape) < 0.03 and vx >= 0 and vy >= 0 and vx + vw <= shown.shape[1] and vy + vh <= shown.shape[0],
              f"{tag}: the viewport {vw}x{vh} at {vx},{vy} is {shape:.2f} wide and inside the window")
        ratio, first, last = fade_ratio(shown, bare, vx + int(0.30 * vw), vx + int(0.90 * vw), vy, vh)
        check(ratio is not None and len(ratio) >= 8, f"{tag}: the fade is on screen ({0 if ratio is None else len(ratio)} pixel rows)")
        if ratio is None or len(ratio) < 8:
            continue
        steps = -np.diff(ratio)[:-1]  # (the last step, to the black beyond the fade, is the fade's own end)
        step = float(np.abs(steps).max())
        flat = float((np.abs(steps) < FLAT).mean())
        print(f"      {tag}: rows {first}..{last} ratio " + " ".join(f"{r:.2f}" for r in ratio), flush=True)
        check(ratio[0] > 0.80 and ratio[-1] < 0.25, f"{tag}: it starts near the picture ({ratio[0]:.2f}) and ends near black ({ratio[-1]:.2f})")
        check(float(steps.min()) > -RISE_MAX, f"{tag}: monotonic: no row brighter than the one above it by {RISE_MAX} ({-float(steps.min()):.3f})")
        check(step <= STEP_MAX, f"{tag}: no step between pixel rows over {STEP_MAX} of the picture ({step:.3f})")
        check(flat <= 0.3, f"{tag}: no flat runs ({flat:.2f} of the rows repeat the one above)")
        # black past the fade, across the whole view: its last rows, and the sides below the fade (the text and the header are between)
        end = vy + vh
        rows = shown[min(last + 2, end - 1):end]
        left = shown[last + 2:end, vx:vx + max(2, int(1.5 * game))]
        right = shown[last + 2:end, vx + vw - max(2, int(3.0 * game)):vx + vw]
        check(rows.size and float(shown[end - max(2, int(2 * game)):end, vx:vx + vw].max()) <= BLACK,
              f"{tag}: black across the whole view in its last rows (max {float(shown[end - max(2, int(2 * game)):end, vx:vx + vw].max()):.0f})")
        check(left.size and right.size and float(max(left.max(), right.max())) <= BLACK,
              f"{tag}: black at the view's sides under the fade, no seam (max {float(max(left.max(), right.max())):.0f})")
        # the header: the leftmost bright ink in the band's rows within the view's left fifth
        top = first
        band = shown[top:top + int(30 * game), vx:vx + int(0.2 * vw)]
        lit = band.min(axis=2) > 110
        cols = np.nonzero(lit.any(axis=0))[0]
        place = look["info_box_inset"]
        got = None if not len(cols) else cols.min() / game
        # (the place is the inset in output pixels; the ink's margin past it is drawn in the picture's game pixels, which the stretch
        # mode widens or narrows: the view's width over 320 game pixels, or the widescreen 426.67, against its height over 240)
        across = (vw / vh) * (240 / 320) * (0.75 if wide else 1.0) if aspect else 1.0
        margin = None if got is None else (got - place) / across
        check(got is not None and 0 <= margin <= HEADER_SLACK,
              f"{tag}: the header's ink starts {got if got is None else round(got, 2)} game pixels from the view's left edge "
              f"(info_box_inset {place}, then {margin if margin is None else round(margin, 2)} of its own margin in game pixels "
              f"{across:.2f} as wide, within {HEADER_SLACK})")
        rows_lit = band.min(axis=2) > 110
        header_row = next((i for i in range(rows_lit.shape[0]) if rows_lit[i].any()), None)
        body = shown[top:end, vx + int(0.30 * vw):vx + int(0.70 * vw)].min(axis=2) > 110
        body_row = next((i for i in range(body.shape[0]) if body[i].any() and (header_row is None or i > header_row + 10 * game)), None)
        if header_row is not None and body_row is not None:
            drops.append((tag, (body_row - header_row) / game))
    spread = max(d for _, d in drops) - min(d for _, d in drops) if drops else None
    check(len(drops) == len(SHAPES) and spread is not None and spread <= 1.0,
          f"the text's first row sits the same distance under the header's in every shape ({', '.join(f'{t}: {d:.1f}' for t, d in drops)})")
    print("FAIL" if failures else "PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
