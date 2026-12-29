#!/usr/bin/env python3
"""Stroke matching in the upgraded typography (pc/src/ui_text.c stroke_thin, stroke_match; ui_text_stroke_match, default 0.25): a
glyph whose thinner standing strokes are thinner than its style's stems is emboldened by that much of half the difference, one rule
for every glyph from its own outline. The menu face's w (Asap Condensed Bold: its inner diagonals about half an n's stem, thinned
again by the menu's stretch and negative embolden) read as a pale letter among the stems beside it.

    python3 pc/tests/ui_text_stroke_match_smoke.py [--card pc/build/test-saves] [--out DIR] [--stroke-match X]

The Quick Manual's Basic Controls page ("R2 button -Walk, with directional buttons", "Rotate map clockwise", ...: menu style), with
ui_text font (sdf fields) at an internal resolution of 8 (a 4K picture's), the frame drawn again by the renderer (RPC ui_upscale
redraw) and measured in it, each glyph in its own drawn ink (the line report's rows):
 - the w's thinner standing strokes (across the middle of the x-height, each stroke a row crosses no longer than a 30-degree stroke
   would make it, at half the peak: their lower quartile) over the n's stem (the median), both medians over the page: between
   W_RATIO (at stroke matching 0 the w is four tenths of the n: too pale) and W_RATIO_MOST (at 0.5 it is too heavy);
 - the same frame with stroke matching 0 (RPC ui_text stroke_match; then the default again): the n's stem the same, the hyphens' and
   the commas' pixels the same (no standing strokes: a type's horizontals and its punctuation stay as they are), the w's thinner;
 - the HUD digits (RPC ui_text render of each digit box of the field UI page, both sizes): the same texels with stroke matching
   off, their style's match_strokes being off (Alegreya's thin and thick strokes are its design), and different with it turned
   on (the check sees the rule where it would apply);
 - the lines' least gap between neighbouring glyphs' ink (each row two glyphs share) at least LEAST_GAP, and no glyph's ink past
   the room its line has (the report's room).
--stroke-match sets ui_text_stroke_match for the run (0 or 0.5: the check of the w fails)."""
import argparse
import json
import math
import os
import pathlib
import struct
import sys

import numpy as np
from PIL import Image
from scipy.ndimage import distance_transform_edt

os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402

failures = []
SCALE = 8            # the internal resolution (ROOD_SCALE): a 4K picture's, a w's thin stroke a few pixels wide
UP = 4               # each crop upsampled (bilinear) before the cut at half the peak: widths not in whole pixels
W_RATIO = 0.46       # the least the w's thinner strokes over the n's stem (measured: stroke matching 0 0.40, 0.25 0.52)
W_RATIO_MOST = 0.63  # ... the most (0.35 0.58, 0.5 0.68: too heavy, the w and the hyphen beside it no longer the face's)
LEAST_GAP = 0.25     # game pixels: the least gap between two glyphs' ink in a row both have (none touch)
SAME = 2             # the most a hyphen's or comma's pixel differs with stroke matching off (0..255: none of its own)
UI_PAGE = 12         # the field UI page (768, 0), 4-bit: the HUD digits' boxes (ui_text_smoke check_digits)
CLUT_DIGITS = (223 << 6) | (832 >> 4)
DIGIT_SIZES = (("small", 0, 6, 10, 6), ("large", 64, 7, 12, 8))  # name, first u, box w, h, step


def check(ok, what):
    print(("ok:   " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def text(line):
    return "".join(chr(g["c"]) for g in sorted(line["glyphs"], key=lambda g: g["x"]))


def frame(game, work, name):
    """The newest frame: the renderer's picture of it (grey, SCALE pixels a VRAM pixel) and its laid-out menu lines' glyphs with ink
    in the displayed area."""
    path = work / f"{name}.lines.json"
    game.call("ui_text", lines=str(path))
    shot = work / f"{name}.ppm"
    info = game.call("ui_upscale", redraw=str(shot))
    image = np.asarray(Image.open(shot).convert("L")).astype(float)
    Image.fromarray(image.astype(np.uint8)).save(work / f"{name}.png")
    shot.unlink()
    x0, y0, w, h = info["area"]
    lines = []
    for ln in json.loads(path.read_text())["lines"]:
        if ln["style"] != "menu":
            continue
        glyphs = [g for g in sorted(ln["glyphs"], key=lambda g: g["x"]) if g.get("rows")
                  and all(x0 <= a and b <= x0 + w and y0 <= y < y0 + h for y, a, b in g["rows"])]
        if glyphs:
            lines.append(dict(ln, glyphs=glyphs))
    return image, image.shape[1] // 1024, lines


def own(image, scale, glyph, y0, y1):
    """The crop of `image` between rows y0..y1 (VRAM) around `glyph`'s ink, each picture row kept inside the glyph's own ink at that
    row (its report row's span, a quarter of a game pixel more each side): a neighbour's ink does not count as its."""
    rows = sorted(glyph["rows"])
    left = min(r[1] for r in rows) - 0.5
    right = max(r[2] for r in rows) + 0.5
    top, bottom = int(math.floor(y0 * scale)), int(math.ceil(y1 * scale))
    crop = image[top:bottom, int(left * scale):int(math.ceil(right * scale))].copy()
    for i in range(crop.shape[0]):
        y = (top + i + 0.5) / scale
        near = min(rows, key=lambda r: abs(r[0] - y))
        if abs(near[0] - y) > 0.75:
            crop[i] = 0
            continue
        a = int((near[1] - 0.25 - left) * scale)
        b = int(math.ceil((near[2] + 0.25 - left) * scale))
        crop[i, :max(a, 0)] = 0
        crop[i, b:] = 0
    return crop


def strokes(image, scale, glyph, line, x_height, peak, bg):
    """`glyph`'s standing strokes' widths (game pixels), across the middle two fifths of the x-height, sorted."""
    pad = 1.5
    y0, y1 = line["base"] - x_height * 0.7, line["base"] - x_height * 0.3
    crop = own(image, scale, glyph, y0 - pad, y1 + pad)
    if crop.size == 0:
        return []
    big = np.asarray(Image.fromarray(crop.astype(np.float32)).resize((crop.shape[1] * UP, crop.shape[0] * UP), Image.BILINEAR))
    inside = big > bg + (peak - bg) * 0.5
    depth = distance_transform_edt(inside, sampling=1 / (scale * UP))
    longest = 1 / math.sin(math.radians(30))
    out = []
    for y in range(int(pad * scale * UP), big.shape[0] - int(pad * scale * UP)):
        deepest, run = 0.0, 0
        for v in list(depth[y]) + [0.0]:
            if v > 0:
                deepest, run = max(deepest, v), run + 1
            elif run:
                if run / (scale * UP) <= longest * 2 * deepest + 0.25:
                    out.append(2 * deepest)
                deepest, run = 0.0, 0
    return sorted(out)


def measure(image, scale, lines):
    """{w, n}: the w's thinner strokes (lower quartile) and the n's stem (median), medians over the page (game pixels)."""
    tall = [ln["base"] - min(r[0] for r in g["rows"]) for ln in lines for g in ln["glyphs"] if chr(g["c"]) in "xnouvwz"]
    x_height = float(np.median(tall))
    peak = max(image[int(y * scale), int(a * scale):int(b * scale) + 1].max() for ln in lines for g in ln["glyphs"]
               for y, a, b in g["rows"])
    bg = float(np.median(image[int((lines[0]["top"] - 2) * scale)]))
    found = {"w": [], "n": []}
    for ln in lines:
        for g in ln["glyphs"]:
            c = chr(g["c"])
            if c in found:
                s = strokes(image, scale, g, ln, x_height, peak, bg)
                if s:
                    found[c].append(s[len(s) // 4] if c == "w" else s[len(s) // 2])
    return {c: float(np.median(v)) if v else float("nan") for c, v in found.items()}, {c: len(v) for c, v in found.items()}


def gaps(lines):
    """The least gap between neighbouring glyphs' ink (game pixels, rows both have) and the lines whose ink runs past their room."""
    least, past = math.inf, []
    for ln in lines:
        gl = ln["glyphs"]
        for a, b in zip(gl, gl[1:]):
            right = {round(y * 4): x1 for y, _, x1 in a["rows"]}
            for y, x0, _ in b["rows"]:
                if round(y * 4) in right:
                    least = min(least, x0 - right[round(y * 4)])
        for g in gl:
            room = g.get("room")
            if room and (min(r[1] for r in g["rows"]) < room[0] - 0.01 or max(r[2] for r in g["rows"]) > room[1] + 0.01):
                past.append(text(ln))
                break
    return least, past


def boxes(lines, chars):
    """The VRAM boxes of the glyphs `chars` (their ink, a quarter of a game pixel out, cut short of their neighbours' ink)."""
    out = []
    for ln in lines:
        gl = ln["glyphs"]
        for i, g in enumerate(gl):
            if chr(g["c"]) not in chars:
                continue
            x0 = min(r[1] for r in g["rows"]) - 0.25
            x1 = max(r[2] for r in g["rows"]) + 0.25
            if i:
                x0 = max(x0, max(r[2] for r in gl[i - 1]["rows"]) + 0.1)
            if i + 1 < len(gl):
                x1 = min(x1, min(r[1] for r in gl[i + 1]["rows"]) - 0.1)
            out.append((chr(g["c"]), x0, min(r[0] for r in g["rows"]) - 0.5, x1, max(r[0] for r in g["rows"]) + 0.5))
    return out


def digit_texels(game, work):
    """Each HUD digit box drawn from the font (RPC ui_text render, factor 8): {(size, digit): texels} (None: not drawn)."""
    out = {}
    for name, u, w, h, step in DIGIT_SIZES:
        for d in range(10):
            path = work / "digit.raw"
            box = [UI_PAGE, CLUT_DIGITS, u + step * d, 0, u + step * d + w - 1, h - 1]
            reply = game.call("ui_text", render=box, factor=8, path=str(path))["render"]
            out[(name, d)] = np.fromfile(path, "<u2").reshape(reply["h"], reply["w"]) if reply["ok"] else None
            if path.exists():
                path.unlink()
    return out


def digits(game, work):
    """The HUD digits: the same with stroke matching on and off (their style's match_strokes off), different with it turned on."""
    style = {st["name"]: st for st in game.call("ui_text")["styles"]}["digits"]
    check(style.get("match_strokes") == 0, f"the digits style's match_strokes is off ({style.get('match_strokes')})")
    on = digit_texels(game, work)
    if not check(all(v is not None for v in on.values()), "the HUD digits drawn from the font"):
        return
    match = float(game.call("ui_text")["tunables"]["stroke_match"])
    game.call("ui_text", stroke_match=0)
    off = digit_texels(game, work)
    game.call("ui_text", stroke_match=match)
    differ = [k for k in on if off[k] is None or not np.array_equal(on[k], off[k])]
    check(not differ, f"stroke matching {match}: the HUD digits the same texels as with it off (differ: {differ})")
    game.call("ui_text", style="digits", match_strokes=True)
    turned = digit_texels(game, work)
    game.call("ui_text", style="digits", match_strokes=False)
    changed = [k for k in on if turned[k] is not None and not np.array_equal(on[k], turned[k])]
    check(match <= 0 or len(changed) >= 5, f"with the digits' match_strokes on they would change ({len(changed)} of 20 boxes)")


def manual_page(card, out, match):
    env = {"ROOD_WINDOW": "1280x720", "ROOD_SCALE": str(SCALE), "ROOD_GI": "0", "ROOD_OUT": os.environ.get("ROOD_OUT") or str(out)}
    g = launch_at("save_room", card=card, socket_path=f"/tmp/rood-stroke-{os.getpid()}.sock", log=str(out / "manual.log"),
                  extra_env=env, fast=True)
    section = "rood_ovl_menu_menue_prg"

    def menue(name):
        return struct.unpack("<i", g.data(f"{section}:{name}", 4))[0]

    def wait(ready, vsyncs=600):
        for _ in range(vsyncs // 2):
            if ready():
                return True
            g.run(2)
        return ready()

    try:
        g.call("ui_menu", modern=False)
        g.call("graphics", ui_text="font", ui_text_layout="line", ui_text_field="sdf", interpolate=False, aa="off")
        default = float(g.call("ui_text")["tunables"]["stroke_match"])
        check(abs(default - 0.25) < 1e-6, f"stroke matching's default is 0.25 ({default})")
        if match is not None:
            g.call("ui_text", stroke_match=match)
        matched = float(g.call("ui_text")["tunables"]["stroke_match"])
        g.run(20)
        digits(g, out)
        g.store("vs_main_settings.menuFlags", g.value("vs_main_settings.menuFlags") | 1 << 9)  # (the QUICK MANUAL command)
        g.store("vs_main_settings.cursorMemory", 0)
        g.run(2)
        g.press("triangle", vsyncs=3, settle=10)
        wait(lambda: g.value("vs_battle_menuState.currentMenu") == 0 and g.data("vs_battle_menuItems", 4) != bytes(4)
             and struct.unpack("<i", g.data("vs_menu_mainMenuCursorAnimation", 4))[0] >= 0)
        for _ in range(12):
            if g.value("vs_battle_submenuStates[0]") == 9:
                break
            g.press("up", vsyncs=3, settle=6)
        g.press("circle", vsyncs=3, settle=10)
        if not check(wait(lambda: g.value("vs_battle_menuState.currentMenu") == 0x4A and menue("_showMenuState") == 2
                          and g.value("vs_mainMenu_itemsListRow") == 17), "manual: the Quick Manual's topics are listed"):
            return None
        g.run(30)
        g.press("circle", vsyncs=3, settle=10)  # (topic 0, Basic Controls)
        if not check(wait(lambda: menue("_showMenuState") == 5), "manual: Basic Controls is open"):
            return None
        for _ in range(240):  # (a line at a time to "R2 button -Walk", then a few more: the clockwise lines above it in view)
            path = out / "find.json"
            g.call("ui_text", lines=str(path))
            if any("Walk" in text(ln) for ln in json.loads(path.read_text())["lines"]):
                break
            g.press("down", vsyncs=3, settle=6)
        for _ in range(3):
            g.press("down", vsyncs=3, settle=6)
        g.run(40)
        shown = frame(g, out, "manual")
        g.call("ui_text", stroke_match=0)
        g.run(8)
        off = frame(g, out, "manual-off")
        g.call("ui_text", stroke_match=matched)
        return matched, shown, off
    finally:
        g.close()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--card", type=pathlib.Path, default=default_save())
    parser.add_argument("--out", type=pathlib.Path, default=OUT / "ui_text_stroke_match")
    parser.add_argument("--stroke-match", type=float, default=None)
    args = parser.parse_args()
    if not args.card.exists():
        print("SKIP: no test card")
        return 77
    out = args.out
    out.mkdir(parents=True, exist_ok=True)
    card = out / "saves"
    save_copy(args.card, card)
    got = manual_page(card, out, args.stroke_match)
    if got is None:
        print("FAIL")
        return 1
    matched, (image, scale, lines), (image_off, _, lines_off) = got
    page = " / ".join(text(ln) for ln in lines)
    if not check(any("clockwise" in text(ln) for ln in lines) and any("Walk" in text(ln) for ln in lines),
                 f"manual: the page with the clockwise lines and \"Walk\" is laid out ({page})"):
        print("FAIL")
        return 1
    on, count = measure(image, scale, lines)
    zero, _ = measure(image_off, scale, lines_off)
    ratio = on["w"] / on["n"]
    check(count["w"] >= 3 and count["n"] >= 3, f"the page's w's and n's measured ({count})")
    check(W_RATIO <= ratio <= W_RATIO_MOST, f"stroke matching {matched}: the w's thinner strokes {on['w']:.2f} px over the n's stem "
                                            f"{on['n']:.2f}: {ratio:.2f} (within {W_RATIO}..{W_RATIO_MOST}; off: "
                                            f"{zero['w'] / zero['n']:.2f})")
    check(abs(on["n"] - zero["n"]) <= 0.02, f"the n's stem the same with stroke matching off ({on['n']:.3f}, {zero['n']:.3f} px)")
    if matched > 0:
        check(zero["w"] < on["w"], f"the w's thinner strokes thinner with stroke matching off ({zero['w']:.2f} < {on['w']:.2f} px)")
    same_lines = [text(a) for a in lines] == [text(b) for b in lines_off]
    if check(same_lines, "the same lines laid out with stroke matching off"):
        worst, n = 0.0, 0
        for c, x0, y0, x1, y1 in boxes(lines, "-,"):
            box = (slice(int(y0 * scale), int(math.ceil(y1 * scale))), slice(int(math.ceil(x0 * scale)), int(x1 * scale)))
            worst, n = max(worst, float(np.abs(image[box] - image_off[box]).max(initial=0))), n + 1
        check(n >= 3 and worst <= SAME, f"the hyphens and commas ({n}) drawn the same with stroke matching off (the most a pixel "
                                        f"differs: {worst:.0f})")
    least, past = gaps(lines)
    check(least >= LEAST_GAP, f"the least gap between two glyphs' ink {least:.2f} game px (at least {LEAST_GAP})")
    check(not past, f"no line's ink past its room ({past})")
    print("FAIL" if failures else "PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
