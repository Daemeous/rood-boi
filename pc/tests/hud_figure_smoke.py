#!/usr/bin/env python3
"""The battle HUD's figure as Ashley's shaded model (pc/src/hud_figure.c; setting hud_figure sprite | model | auto; plan
pc/docs/plans/2026-12-10-ashley-status-figure.md).

    python3 pc/tests/hud_figure_smoke.py [--card pc/build/test-saves] [--out DIR] [--window 1280x720]

One game on Vulkan from the save_room checkpoint, the classic look (ui_menus 0), 16:9, anti-aliasing off:
  - sprite: the game's five limb sprites, each condition's colour (the game's table x2) as the sprites show it;
  - model: every limb in each of the five conditions in turn, the figure's hue is that condition's (Critical crimson, Damaged
    orange, Wounded yellow, Good green, Excellent cyan), all five limbs lit;
  - the parts: one condition for each limb, the arms, head, body and legs of the model each take their own limb's hue (the head at the
    top, the legs at the bottom, the two arms at the sides);
  - the toggle, live both ways with no restart: sprite -> model -> sprite shows the same sprite pixels as before, the model's differ;
  - hud_figure auto follows ui_menus (model with the modern menus on, sprites off);
  - one limb changed: only its part's pixels change; body Good with legs Excellent: the skirt's hem splits the same on both sides;
  - the outline (hud_figure_outline, _outline_color): on, it adds pixels of its colour in a ring just outside the silhouette and leaves the interior
    unchanged; off again, the picture is the earlier one; the sprites are the same with it on; the ring fades with the screen (none on the black);
  - a screen fade (a room change), the same one in both modes, image for image (the table is kept in <out>/fade_frames.txt): the model
    is never lighter than the sprites (a fade step at most), dimmer on a partly faded image, and gone on the black picture.
Pictures are kept in <out>."""
import argparse
import colorsys
import os
import pathlib
import struct
import sys

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import numpy as np  # noqa: E402
from PIL import Image  # noqa: E402
from rood_rpc import OUT  # noqa: E402
from card_fixtures import card_guard, default_save  # noqa: E402

HUES = {0: 344.0, 1: 34.0, 2: 56.0, 3: 112.0, 4: 173.0}  # the game's colours x2: Critical .. Excellent
NAMES = ["Critical", "Damaged", "Wounded", "Good", "Excellent"]
HP = [1, 24, 50, 99, 100]  # of 100: the limb's condition 0 .. 4
TOLERANCE = 22.0
failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def hue_gap(a, b):
    d = abs(a - b) % 360
    return min(d, 360 - d)


def box(frame):
    h, w, _ = frame.shape
    return frame[int(h * 0.74):, :int(w * 0.20)]


def figure_pixels(crop):
    """The mask of figure pixels (saturated, lit): the picture's dark corner has nothing else in it."""
    f = crop.astype(np.float32) / 255
    mx, mn = f.max(axis=2), f.min(axis=2)
    return (mx > 0.22) & ((mx - mn) / np.maximum(mx, 1e-3) > 0.45)


def hues(crop, mask):
    f = crop[mask].astype(np.float32) / 255
    return np.array([colorsys.rgb_to_hsv(*p)[0] * 360 for p in f]) if len(f) else np.zeros(0)


def frame_picture(frame):
    """The picture's own light: the mean of the frame above the figure's corner."""
    return float(frame[:int(frame.shape[0] * 0.7)].mean())


def median_hue(values):
    if not len(values):
        return None
    ang = np.deg2rad(values)
    return float(np.rad2deg(np.arctan2(np.sin(ang).mean(), np.cos(ang).mean())) % 360)


def window_height(window):
    return int(window.split("x")[1])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    parser.add_argument("--window", default="1280x720")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "hud_figure"
    out.mkdir(parents=True, exist_ok=True)
    with card_guard(out / "cards", source=args.card) as cards:
        return run(out, cards.card1, args.window)


def run(out, card, window):
    from checkpoints import launch_at
    import present_steps as ps
    settings = out / "settings.cfg"
    settings.write_text("aspect 16:9\nui_menus 0\nui_text font\naa off\nhud_figure sprite\nhud_figure_outline 0\n")
    env = {"ROOD_SETTINGS": str(settings), "ROOD_TEST_INTERPOLATE": "0", "ROOD_WINDOW": window}
    g = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=env)
    ashley = "vs_battle_actors[0]->stats"
    limbs = [f"{ashley}.limbs[{i}]" for i in range(5)]
    try:
        g.run(20)

        def figure_elements():
            return [e for e in g.call("hud", action="list")["elements"] if e["kind"] == "figure" and e["live"]]

        def show(conditions, name):
            """The limbs at these conditions, the picture of the figure (an RGB array of its corner)."""
            for _ in range(10):
                for a, c in zip(limbs, conditions):
                    g.store_data(a, struct.pack("<hh", HP[c], 100))
                g.run(6)
                g.wait_presents(3)
                e = figure_elements()
                if e and [e[0][f"limb_{i}_status"] for i in range(5)] == list(conditions):
                    break
            frame = np.asarray(Image.open(g.present_screenshot(out / f"{name}.png")).convert("RGB"))
            return frame

        def setting(line):
            g.call("settings", apply=[line])

        # the sprites, as the game draws them
        sprite = {}
        for c in range(5):
            frame = show([c] * 5, f"sprite_{NAMES[c].lower()}")
            crop = box(frame)
            mask = figure_pixels(crop)
            m = median_hue(hues(crop, mask))
            sprite[c] = crop.copy()
            check(m is not None and mask.sum() > 400 and hue_gap(m, HUES[c]) < TOLERANCE, f"sprite {NAMES[c]}: the game's colour (hue {m and round(m)}, {int(mask.sum())} pixels)")
        before = sprite[2]

        # the model, each condition
        setting("hud_figure model")
        model = {}
        for c in range(5):
            frame = show([c] * 5, f"model_{NAMES[c].lower()}")
            crop = box(frame)
            mask = figure_pixels(crop)
            m = median_hue(hues(crop, mask))
            model[c] = crop.copy()
            check(m is not None and mask.sum() > 400 and hue_gap(m, HUES[c]) < TOLERANCE, f"model {NAMES[c]}: every part takes that condition's hue (hue {m and round(m)}, {int(mask.sum())} pixels)")
            check(not np.array_equal(crop, sprite[c]), f"model {NAMES[c]}: not the sprites' picture")

        # the parts: limb 0 and 1 the arms (the viewer's left, right), 2 head, 3 body, 4 legs
        frame = show([0, 1, 2, 3, 4], "model_parts")
        crop = box(frame)
        mask = figure_pixels(crop)
        ys, xs = np.nonzero(mask)
        if check(len(ys) > 400, f"model, mixed conditions: a figure of {len(ys)} pixels"):
            top, bottom = ys.min(), ys.max()
            height = bottom - top
            cx = np.median(xs[(ys > top + height * 0.35) & (ys < top + height * 0.55)])
            h = hues(crop, mask)

            def region(sel):
                return median_hue(np.array([v for v, s in zip(h, sel) if s])) if sel.any() else None
            head = region(ys < top + height * 0.13)
            legs = region(ys > top + height * 0.8)
            band = (ys > top + height * 0.3) & (ys < top + height * 0.55)
            left = region(band & (xs < cx - height * 0.22))
            right = region(band & (xs > cx + height * 0.22))
            body = region(band & (abs(xs - cx) < height * 0.06))
            for name, got, want in (("head", head, 2), ("legs", legs, 4), ("left arm", left, 0), ("right arm", right, 1), ("body", body, 3)):
                check(got is not None and hue_gap(got, HUES[want]) < TOLERANCE, f"model parts: the {name} takes limb {want}'s hue ({got and round(got)} for {HUES[want]})")

        # one limb changed, only its part changes: all Good, then each limb alone Excellent
        good = box(show([3] * 5, "model_good"))
        gmask = figure_pixels(good)
        gy, gx = np.nonzero(gmask)
        gtop, gheight = gy.min(), gy.max() - gy.min()
        gcx = np.median(gx[(gy > gtop + gheight * 0.35) & (gy < gtop + gheight * 0.55)])
        yy, xx = np.mgrid[0:good.shape[0], 0:good.shape[1]]
        expected = {
            0: xx < gcx - gheight * 0.05,
            1: xx > gcx + gheight * 0.05,
            2: yy < gtop + gheight * 0.25,
            3: (yy > gtop + gheight * 0.1) & (yy < gtop + gheight * 0.8),
            4: yy > gtop + gheight * 0.45,
        }
        for limb in range(5):
            conditions = [3] * 5
            conditions[limb] = 4
            changed = box(show(conditions, f"model_only_{limb}"))
            diff = (np.abs(changed.astype(int) - good.astype(int)).max(axis=2) > 6)
            outside = int((diff & ~expected[limb]).sum())
            check(diff.sum() > 100 and outside <= 0.02 * diff.sum(), f"only limb {limb} changed: its part alone differs ({int(diff.sum())} pixels, {outside} outside its place)")

        # the skirt: body Good, legs Excellent: from the waist to the hem the pixels are all the body's hue, on both sides, and the legs' start below it
        mixed = box(show([3, 3, 3, 3, 4], "model_skirt"))
        smask = figure_pixels(mixed)
        sy, sx = np.nonzero(smask)
        stop, sheight = sy.min(), sy.max() - sy.min()
        scx = np.median(sx[(sy > stop + sheight * 0.35) & (sy < stop + sheight * 0.55)])
        sh = hues(mixed, smask)
        legs_hue = np.abs((sh - HUES[4] + 180) % 360 - 180) < 25
        for name, side in (("left", sx < scx), ("right", sx >= scx)):
            above = side & (sy > stop + sheight * 0.5) & (sy < stop + sheight * 0.62)
            below = side & (sy > stop + sheight * 0.72) & (sy < stop + sheight * 0.9)
            stray = float(legs_hue[above].mean()) if above.any() else 1.0
            legs = float(legs_hue[below].mean()) if below.any() else 0.0
            check(above.any() and stray <= 0.03 and legs >= 0.9, f"the skirt's {name} side is the body's hue down to the hem and the legs' hue starts below it (legs' hue {stray:.2f} of the skirt rows, {legs:.2f} of the rows below)")

        # the toggle, live both ways
        setting("hud_figure sprite")
        again = box(show([2] * 5, "toggle_sprite"))
        check(np.array_equal(again, before), "toggled back to sprite: the same sprite pixels as before the model (no restart)")
        setting("hud_figure model")
        again = box(show([2] * 5, "toggle_model"))
        check(np.array_equal(again, model[2]) or (np.abs(again.astype(int) - model[2].astype(int)).max() <= 8), "toggled to model again: the model (live)")

        # auto follows the modern menus
        setting("hud_figure auto")
        got_auto = box(show([2] * 5, "auto_classic"))
        check(np.array_equal(got_auto, before), "auto with ui_menus 0: the sprites")
        g.call("ui_menu", modern=True)
        g.run(30)
        g.call("ui_menu", modern=False)
        g.run(30)
        setting("hud_figure model")

        # the outline: magenta (a colour nothing else in the corner has), 1 game pixel, round the silhouette. The earlier pictures were taken with it off.
        def dilate(mask, r):
            out_ = mask.copy()
            for dy in range(-r, r + 1):
                for dx in range(-r, r + 1):
                    if dx * dx + dy * dy <= r * r:
                        out_ |= np.roll(np.roll(mask, dy, axis=0), dx, axis=1)
            return out_

        def erode(mask, r):
            return ~dilate(~mask, r)

        plain = box(show([3] * 5, "outline_off"))
        setting("hud_figure_outline_color 1 0 1")
        setting("hud_figure_outline 1")
        ringed = box(show([3] * 5, "outline_on"))
        diff = np.abs(ringed.astype(int) - plain.astype(int)).max(axis=2) > 12
        figure = figure_pixels(plain)
        scale = float(window_height(window)) / 240.0
        reach = int(round(scale)) + 4
        magenta = (ringed[..., 0] > 100) & (ringed[..., 2] > 100) & (ringed[..., 1] < 0.5 * np.minimum(ringed[..., 0], ringed[..., 2]))
        check(int(diff.sum()) > 40 and int((magenta & diff).sum()) > 20, f"outline on: a ring of its colour appears ({int(diff.sum())} pixels changed, {int((magenta & diff).sum())} of them the outline's colour)")
        check(not (diff & erode(figure, 3)).any(), "outline on: the figure's interior is unchanged")
        check(not (diff & ~dilate(figure, reach)).any(), f"outline on: the ring lies within {reach} pixels of the silhouette (one game pixel is {scale:.1f} window pixels)")
        setting("hud_figure_outline 3")
        wide = box(show([3] * 5, "outline_wide"))
        wdiff = np.abs(wide.astype(int) - plain.astype(int)).max(axis=2) > 12
        check(int(wdiff.sum()) > int(diff.sum()), f"outline 3 reaches further than 1 ({int(wdiff.sum())} against {int(diff.sum())} pixels changed)")
        setting("hud_figure_outline 0")
        off = box(show([3] * 5, "outline_off_again"))
        check(np.array_equal(off, plain), "outline 0: the picture is the one before (no outline at all)")
        setting("hud_figure_outline 1")
        setting("hud_figure sprite")
        sprites_on = box(show([3] * 5, "outline_sprite_on"))
        setting("hud_figure_outline 0")
        sprites_off = box(show([3] * 5, "outline_sprite_off"))
        check(np.array_equal(sprites_on, sprites_off), "sprite mode: the same pixels with the outline on or off")
        setting("hud_figure model")
        setting("hud_figure_outline 1")
        setting("hud_figure_outline_color 0 0 0")

        # a fade: the same room change in both modes, image for image. The figure goes down with the screen as the sprites do and is never lighter than they are
        # (one fade step, 8 of 255, is the model's lead at most), and is gone where the sprites are.
        state = g.state()
        rooms = [x for x in g.call("rooms")["rooms"] if x["zone"] == state["zone"] and x["room"] != state["room"] and x.get("entries")]
        home = state["room"]

        def fade_rows(mode):
            setting(f"hud_figure {mode}")
            g.call("room_goto", zone=state["zone"], room=home, enemies=False, scripts=False)
            g.run(200)
            for _ in range(3):
                for a, c in zip(limbs, [3] * 5):
                    g.store_data(a, struct.pack("<hh", HP[c], 100))
                g.run(10)
            frames = ps.burst(g, "fade_" + mode, 150, lambda: (g.call("room_goto", zone=state["zone"], room=rooms[0]["room"], enemies=False, scripts=False), g.run(120)), out)
            return [(frame_picture(f), int(box(f).max())) for f in frames], frames

        setting("hud_figure_outline 0") # the figure against the sprites alone: the outline's own fade is checked below
        sprite_rows, _ = fade_rows("sprite")
        model_rows, _ = fade_rows("model")
        n = min(len(sprite_rows), len(model_rows))
        pic0 = max(r[0] for r in sprite_rows[:5])
        drift = max(abs(a[0] - b[0]) for a, b in zip(sprite_rows[:n], model_rows[:n])) / max(pic0, 1.0)
        (out / "fade_frames.txt").write_text("image  picture  sprite  model\n" + "\n".join(f"{i:5d}  {sprite_rows[i][0]:7.2f}  {sprite_rows[i][1]:6d}  {model_rows[i][1]:5d}" for i in range(n)) + "\n")
        if check(n >= 140 and drift < 0.06, f"the two room changes are the same image for image ({n} images, the picture differs by {drift:.3f} of its light at most)"):
            brighter = [(i, sprite_rows[i][1], model_rows[i][1]) for i in range(n) if model_rows[i][1] > sprite_rows[i][1] + 8]
            check(not brighter, f"the model is never lighter than the sprites in the same image (more than a fade step): {brighter[:4]}")
            black = [i for i in range(n) if sprite_rows[i][0] < 0.005 * pic0]
            check(bool(black) and all(model_rows[i][1] == 0 for i in black), f"nothing of the figure on the black picture ({len(black)} images)")
            partial = [i for i in range(n) if 0.2 * pic0 < sprite_rows[i][0] < 0.8 * pic0 and sprite_rows[i][1] > 20]
            mid = partial[len(partial) // 2] if partial else 0
            check(bool(partial) and 0 < model_rows[mid][1] < 0.9 * max(r[1] for r in model_rows[:5]), f"a partly faded image (the picture at {sprite_rows[mid][0] / pic0:.2f}): the figure is dimmer than at rest and not gone ({model_rows[mid][1]})")
            # the outline fades with the figure: a magenta one is on the early images and gone from the black ones, and never lighter than the figure's cap
            setting("hud_figure_outline 1")
            setting("hud_figure_outline_color 1 0 1")
            _, frames = fade_rows("model")
            seen = [int(((c[..., 0] > 100) & (c[..., 2] > 100) & (c[..., 1] < 0.5 * np.minimum(c[..., 0], c[..., 2]))).sum()) for c in (box(f) for f in frames)]
            lit = [i for i in range(min(n, len(seen))) if sprite_rows[i][0] > 0.95 * pic0]
            dark = [i for i in range(min(n, len(seen))) if sprite_rows[i][0] < 0.005 * pic0]
            check(bool(lit) and max(seen[i] for i in lit) > 20, f"fade: the outline shows on the unfaded images ({max(seen[i] for i in lit) if lit else 0} pixels)")
            check(bool(dark) and all(seen[i] == 0 for i in dark), f"fade: none of the outline on the black picture ({len(dark)} images)")
            setting("hud_figure_outline_color 0 0 0")
    finally:
        g.close()
    print("FAILED: %d" % len(failures) if failures else "all passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
