#!/usr/bin/env python3
"""ui_text (pc/src/ui_text.c; README "2D / UI"): the game's text drawn from
open-licensed fonts.

    python3 pc/tests/ui_text_smoke.py [--card pc/build/test-saves] [--shots DIR]

Runs on the backend the environment selects (run.py: 32-bit GL, 64-bit GL,
or ROOD_RENDERER=vulkan). Comparisons use the same recorded frame drawn
twice (RPC ui_upscale redraw), once with ui_text original and once with
ui_text font, so nothing moves between the two images. Checks:

- default: ui_text font; with ui_text original set, nothing goes through the
  2D atlas (no lookups, no font regions): the original drawing path;
- the opening's first talk bubble (dialogue), and with a card (a copy of
  it) the save room's HUD (digits, RISK ZERO) and the in-game menu (menu
  rows, information box): the font changes the picture, only inside the
  glyph boxes the game drew (RPC ui_upscale mask), every glyph region is
  drawn from a font (none fell back), and each text block's ink keeps the
  original's extent within two PS1 pixels (the layout is the game's);
- original after font: the frame drawn with ui_text original again equals
  the first original drawing (those checks with ui_text_layout glyph);
- line layout (ui_text_layout line, set explicitly; the bubble, the next
  bubble with a comma and a period, the menu rows and information box, and
  the screens below): one
  recorded frame drawn original, glyph by glyph and as lines (RPC ui_text
  lines reports each laid-out glyph's ink row by row): only the lines
  change, neighbours' ink never comes within a quarter pixel on any row, the
  nearest approach between letters of a word deviates at most
  SPACING_SPREAD, each string keeps the game's alignment on its own new width
  (left strings start where the game's does, centred ones stay centred on its
  centre, right-aligned ones end where its end: 0.75 px) and no ink is outside
  its box (the window or bar drawn under it, else the room around the game's
  ink; the string's width is the font's own, not the game's), descenders reach below the baseline drawn whole
  and deeper than in the cells; bubbles both left (ui_text_bubble_align left)
  and centred on the game's line (centre); a bubble typing out, each way,
  shows each glyph, frame
  by frame, at the place it keeps (reveal order);
- the game's printers (pc_text_glyph): on the memory card screens (the
  title's Continue, TITLE.PRG, and the field's DATA > LOAD, MENU7.PRG: their
  own printers and advances, BATTLE.PRG's table not loaded at the title),
  the status screen, the equipment list, the setup menu in a workshop, the
  quick manual and one of its pages, and the magic menu in battle mode, every
  dialogue and menu glyph drawn belongs to a string a printer reported (none
  unexplained), and words stay whole: letters the game set next to each
  other stay close (at most WORD_GAP) and each space it left stays a space
  (at least WORD_GAP), with the line checks above (descenders whole both
  ways: glyph by glyph no longer cuts them at the cell);
- the title's Load list drawn by the shipped classic claim (the rood.classic file menu, as the game ships it: the title's own
  printer is held back, the claim reports each character it draws): every glyph a string's, words whole, even letter spacing,
  alignment and boxes as above (run_title_claim);
- small-capital words (ui_text_info_words: the equip screen's WEAPON ...
  ACCESSORY, its weapon list's HUMAN ... EVIL, ATTACK/STR, ORG/EQP; RPC
  ui_text lines' words): in both layouts each word's letter gaps are the
  font's own (its advances and kerning, as condensed) plus at most
  ui_text_info_tracking, evenly (INFO_GAP_TOL), the word stays within the
  game's ink extent (ui_text_info_slack and INFO_EDGE_TOL), and the letters
  set glyph by glyph in their own boxes would not be (their gaps stray from
  the font's by more than a pixel somewhere: what this replaces);
- text at the window's resolution (ui_text_overlay auto; the title's memory
  card screen in a 1920 x 1440 window, six times the PS1's): at internal
  resolution 4 text is held back and presented at the window's resolution,
  the same paused frame presented with the overlay off differs only on the
  text (each pixel of the window maps to a VRAM pixel the 2D path drew text
  into, a pixel around), and it is nearer (OVERLAY_NEARER of the mean
  difference on the text) to the picture drawn at internal resolution 6 (the
  window's own) than the 4x picture is; internal resolution 1 too (font text
  at 1x); 16:9 likewise; ui_text original holds nothing back and presents
  the same picture either way (frame-exact); in the save room with frame
  interpolation the HUD's held-back numbers present the same on every image;
- emote bubbles over actors (BATTLE.PRG vs_battle_drawActorMarker, pc/src/ui_emotes.c;
  every kind forced on the opening's actors: vs_battle_actorMarkers, vs_battle_actorMarkersHidden): with
  ui_text font and ui_bubbles vector the same recorded frame changes only
  inside the regions the 2D path drew from shapes and fonts, the balloons,
  dots and marks are drawn again (RPC ui_bubbles emotes), and with both
  options off none is;
- fixed labels (text baked into images): with ui_text font the HUD's HP and
  MP, the menu's header and the information box's INFORMATION are drawn
  from the font (RPC ui_text labels_drawn), never while it is original;
  HP drawn alone (RPC ui_text render) keeps its ink inside the label's box
  at the original's height;
- the L2 shortcut cross (held L2 in the save room): its labels (ITEMS,
  DEFENSE, CHAIN; BREAK ARTS when unlocked) and connector dots are drawn
  from the font, the same frame changing only inside the boxes the game
  drew; the dot drawn alone (RPC ui_text render) is a round disc in the
  original's place: centred on the original dot, symmetric, lettering
  colour inside a dark outline, inside its 6 x 6 box;
- HUD digits (RPC ui_text render of each digit box): every digit of each
  size keeps at least the digits style's aspect (DIGITS_ASPECT, less a
  small tolerance) of the width/height it has at aspect 1 (the font's own
  proportions), and neighbours at the game's advances (5 small, 6 large)
  never touch;
- signs beside replaced text (RPC ui_text signs_drawn): the memory card
  screens' (title and field) % and colons, drawn as the digits are, and
  the equip screen's material letters are drawn from the font; the digits'
  colon drawn alone (RPC ui_text render) is two dots, one above the other,
  centred in and inside its 3 x 8 box;
- settings: ui_text saves and loads (ROOD_SETTINGS); RPC ui_text style
  overrides apply;
- no shader errors, Vulkan validation messages (ROOD_VK_VALIDATE where the
  layer exists) or crashes.

--shots keeps side-by-side images (game imagery: keep it out of git)."""
import argparse
import json
import os
import pathlib
import struct
import sys

import numpy as np
from PIL import Image
from scipy import ndimage

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from checkpoints import launch_at  # noqa: E402
from rood_rpc import OUT, Game, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402

# ui_text's own drawing of the HUD's words and the C++ Travel prompt are what this tests: the
# shipped plugins stay off (rood.hud claims them with the modern look; hud_bench_smoke tests that).
os.environ.setdefault("ROOD_PLUGINS_SHIPPED", "")

failures = []


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what)
    if not ok:
        failures.append(what)
    return ok


def redraw(game, work, mode, name):
    game.call("graphics", ui_text=mode)
    path = work / f"{name}-{mode}.ppm"
    info = game.call("ui_upscale", redraw=str(path))
    image = np.asarray(Image.open(path))
    path.unlink()
    return image, info


def local_ink(image, rows, cols, contrast=40):
    """Text ink against the background around it (the median), bright or
    dark: a region mostly of background (below a baseline)."""
    luma = image[rows, cols, :3].astype(int) @ np.array([299, 587, 114]) // 1000
    return np.abs(luma - np.median(luma)) > contrast


def ink(image, polarity):
    """Text ink: dark pixels on a light bubble, bright ones on dark UI."""
    luma = image[..., :3].astype(int) @ np.array([299, 587, 114]) // 1000
    return luma < 90 if polarity == "dark" else luma > 170


def compare(game, work, name, shots, label, polarity):
    """Original and font drawings of the same frame (glyph by glyph in the
    original cells: ui_text_layout glyph; compare_lines checks line layout)."""
    game.call("graphics", ui_text="font", ui_text_layout="glyph")
    game.call("ui_upscale", mask=str(work / "mask.pgm"))  # clear
    game.run(6)  # frames drawn with the font (the mask accumulates)
    game.call("ui_upscale", mask=str(work / "mask.pgm"))
    mask = np.asarray(Image.open(work / "mask.pgm")) > 0
    original, info = redraw(game, work, "original", name)
    font, _ = redraw(game, work, "font", name)
    again, _ = redraw(game, work, "original", name + "-again")
    stats = game.call("ui_text")
    scale = original.shape[1] // 1024
    x, y, w, h = info["area"]
    x0, y0, x1, y1 = max(x, 0), max(y, 0), min(x + w, 1024), min(y + h, 512)
    a = original[y0 * scale:y1 * scale, x0 * scale:x1 * scale]
    b = font[y0 * scale:y1 * scale, x0 * scale:x1 * scale]
    c = again[y0 * scale:y1 * scale, x0 * scale:x1 * scale]
    m = mask[y0:y1, x0:x1]
    # One VRAM pixel of slack: a primitive's box is rounded outwards.
    grown = ndimage.binary_dilation(m, iterations=1)
    big = np.repeat(np.repeat(grown, scale, axis=0), scale, axis=1)
    diff = np.any(a != b, axis=2)
    outside = int((diff & ~big).sum())
    check(int(diff.sum()) > 0, f"{label} {name}: the font changes the text ({int(diff.sum())} pixels)")
    check(outside == 0, f"{label} {name}: nothing changes outside the glyph boxes ({outside} pixels)")
    check(np.array_equal(a, c), f"{label} {name}: original after font draws the same picture")
    check(stats["regions"] > 0 and stats["failed"] == 0,
          f"{label} {name}: {stats['regions']} glyph regions drawn from fonts, {stats['failed']} fell back")
    # Layout: each text block (glyph boxes joined into words and lines)
    # keeps its ink extent within two PS1 pixels.
    blocks, count = ndimage.label(ndimage.binary_dilation(grown, iterations=3))
    ia, ib = ink(a, polarity), ink(b, polarity)
    worst, measured = 0, 0
    for k, sl in enumerate(ndimage.find_objects(blocks), 1):
        region = (blocks[sl] == k) & grown[sl]
        big_region = np.repeat(np.repeat(region, scale, axis=0), scale, axis=1)
        outer = (slice(sl[0].start * scale, sl[0].stop * scale), slice(sl[1].start * scale, sl[1].stop * scale))
        pa, pb = ia[outer] & big_region, ib[outer] & big_region
        if pa.sum() < 8 * scale * scale or pb.sum() < 8 * scale * scale:
            continue
        ya, xa = np.where(pa)
        yb, xb = np.where(pb)
        edges = [abs(xa.min() - xb.min()), abs(xa.max() - xb.max()), abs(ya.min() - yb.min()),
                 abs(ya.max() - yb.max())]
        worst = max(worst, max(edges) / scale)
        measured += 1
    check(measured > 0 and worst <= 2.0,
          f"{label} {name}: text blocks keep their extent ({measured} blocks, worst edge {worst:.1f} PS1 pixels)")
    if shots:
        side = np.concatenate([a, np.full((a.shape[0], 8, 3), 255, np.uint8), b], axis=1)
        image = Image.fromarray(side)
        if image.width > 1600:
            image = image.resize((1600, image.height * 1600 // image.width), Image.LANCZOS)
        image.save(shots / f"{label}-{name}.jpg", quality=82)


def lines_report(game, work):
    """RPC ui_text lines: the lines laid out in the newest frame that drew
    text (per glyph: the original's place, advance and ink; the laid-out pen
    and ink per half row, [y, x0, x1], screen PS1 pixels)."""
    path = work / "lines.json"
    game.call("ui_text", lines=str(path))
    report = json.loads(path.read_text())
    path.unlink()
    return report["lines"]


def drawn_ink(g):
    """A laid-out glyph's ink extent from its rows: x0, x1, deepest y."""
    rows = g["rows"]
    return min(r[1] for r in rows), max(r[2] for r in rows), max(r[0] for r in rows) + 0.25


def segments(lines):
    """Each run of glyphs set together (a line or a column of it), by x."""
    out = {}
    for line in lines:
        for g in line["glyphs"]:
            if g["rows"]:
                out.setdefault(g["seg"], (line, []))[1].append(g)
    return [(line, sorted(gs, key=lambda g: g["x"])) for line, gs in out.values()]


DESCENDERS = set(map(ord, "gjpqy"))
DESCENT_ROWS = 6  # ui_text.c: rows below the 12-pixel cell a glyph may reach
SPACING_SPREAD = 0.75  # PS1 pixels: the standard deviation of the gaps between letters of a word


def check_layout(lines, what):
    """The typography of laid-out lines (RPC ui_text lines): letters never touch, the gaps between a word's letters are even, each
    string keeps the alignment the layout read off the game's placement and stays inside its box."""
    # Neighbours' ink never meets (row by row: slanted letters may share columns), and the gaps
    # between the letters of a word are even.
    overlaps, gaps, starts, ends, widths, aligns = [], [], [], [], [], {}
    for ln, gs in segments(lines):
        k = ln["k"]
        for p, q in zip(gs, gs[1:]):
            left = {round(r[0] * 4): r[2] for r in p["rows"]}
            shared = [r[1] - left[round(r[0] * 4)] for r in q["rows"] if round(r[0] * 4) in left]
            if shared:
                overlaps.append(min(shared) / k)
            spaced = (q["x"] - p["x"]) / k - p["advance"] >= 2.5
            if not spaced and shared:  # the nearest approach of a letter to the next
                gaps.append(min(shared) / k)
        l0, l1, o0, o1 = drawn_ink(gs[0])[0], drawn_ink(gs[-1])[1], gs[0]["ink"][0], gs[-1]["ink"][2]
        # the alignment the layout read off the game's placement (ui_text.c fit_string) holds on the string's own new width
        align, (room0, room1), box = gs[0]["align"], gs[0]["room"], gs[0]["box"]
        if align == "centre":
            starts.append(abs((l0 + l1) - (o0 + o1)) / 2 / k)
        elif align == "right":
            starts.append(abs(l1 - o1) / k)
        else:
            starts.append(abs(l0 - o0) / k)
        aligns[align] = aligns.get(align, 0) + 1
        # ... and no ink outside the string's box (the window or bar drawn under it, else the room around the game's ink)
        past = max(room0 - l0, l1 - room1)
        if box[2] > box[0]:
            past = max(past, box[0] - l0, l1 - box[2])
        ends.append(past / k)
        widths.append(((l1 - l0) - (o1 - o0)) / k)
    check(not overlaps or min(overlaps) >= 0.25,
          f"{what}: letters never touch ({len(overlaps)} neighbours, narrowest gap "
          f"{min(overlaps, default=0):.2f} PS1 pixels)")
    if len(gaps) >= 4:
        spread = float(np.std(gaps))
        check(spread <= SPACING_SPREAD,
              f"{what}: even spacing between letters (nearest approach {np.mean(gaps):.2f} PS1 pixels, "
              f"deviation {spread:.2f}, at most {SPACING_SPREAD})")
    check(max(starts) <= 0.75,
          f"{what}: {len(starts)} lines keep the game's alignment (left starts, centred centres, right ends where its "
          f"did; within {max(starts):.2f} PS1 pixels; {aligns})")
    check(max(ends) <= 0.05,
          f"{what}: no ink outside its string's box ({len(ends)} strings; furthest {max(ends):.2f} PS1 pixels past; "
          f"widths {min(widths):+.1f}..{max(widths):+.1f} against the game's)")


def compare_lines(game, work, name, shots, label, polarity, align="left"):
    """ui_text_layout line on one recorded frame, drawn original, glyph by
    glyph and as lines (the frame holds both kinds of quads): what the lines
    change stays on the lines, letters never touch, spacing is even,
    descenders reach below the baseline undistorted, every line starts where
    the game's does and never runs past its end."""
    game.call("graphics", ui_text="font", ui_text_layout="line", ui_text_bubble_align=align)
    game.run(6)
    everything = lines_report(game, work)
    lines = [line for line in everything if line["style"] in ("dialogue", "menu")]
    if not check(bool(lines), f"{label} {name}: lines laid out ({len(lines)})"):
        return

    def draw(text, layout, suffix):
        game.call("graphics", ui_text=text, ui_text_layout=layout)
        path = work / f"{name}-{suffix}.ppm"
        info = game.call("ui_upscale", redraw=str(path))
        image = np.asarray(Image.open(path))
        path.unlink()
        return image, info

    original, info = draw("original", "line", "original")
    glyph, _ = draw("font", "glyph", "glyph")
    line, _ = draw("font", "line", "line")
    again, _ = draw("original", "line", "again")
    game.call("graphics", ui_text="font", ui_text_layout="line")
    scale = original.shape[1] // 1024
    x, y, w, h = info["area"]
    x0, y0, x1, y1 = max(x, 0), max(y, 0), min(x + w, 1024), min(y + h, 512)

    def crop(image):
        return image[y0 * scale:y1 * scale, x0 * scale:x1 * scale]

    a, b, c, d = crop(original), crop(glyph), crop(line), crop(again)
    check(np.array_equal(a, d), f"{label} {name}: original after line layout draws the same picture")
    moved = int(np.any(b != c, axis=2).sum())
    check(moved > 0, f"{label} {name}: line layout changes the glyph-by-glyph picture ({moved} pixels)")
    # What changes is on the lines: each glyph's original cell with the rows below it its descender reaches
    # glyph by glyph (DESCENT_ROWS), and its laid-out ink (a pixel around).
    allowed = np.zeros((y1 - y0, x1 - x0), bool)
    for ln in lines:
        k = ln["k"]
        for g in ln["glyphs"]:
            boxes = [(g["x"], ln["top"], g["x"] + 12 * k, ln["top"] + (12 + DESCENT_ROWS) * k)]
            if g["rows"]:
                gx0, gx1, deep = drawn_ink(g)
                boxes.append((gx0, min(r[0] for r in g["rows"]), gx1, deep))
            for bx0, by0, bx1, by1 in boxes:
                allowed[max(int(np.floor(by0)) - 1 - y0, 0):max(int(np.ceil(by1)) + 1 - y0, 0),
                        max(int(np.floor(bx0)) - 1 - x0, 0):max(int(np.ceil(bx1)) + 1 - x0, 0)] = True
    big = np.repeat(np.repeat(allowed, scale, axis=0), scale, axis=1)
    outside = int((np.any(b != c, axis=2) & ~big).sum())
    check(outside == 0, f"{label} {name}: nothing but the lines changes from glyph by glyph ({outside} pixels)")
    check_layout(lines, f"{label} {name}")
    # Descenders below the baseline, drawn whole, as lines and glyph by glyph (no longer cut at the cell).
    ia, ib, ic = ink(a, polarity), ink(b, polarity), ink(c, polarity)
    found = deeper = whole = 0
    shallow = []
    for ln in lines:
        k = ln["k"]
        for g in ln["glyphs"]:
            if g["c"] not in DESCENDERS or not g["rows"] or ln["style"] != "menu":
                continue
            gx0, gx1, deep = drawn_ink(g)
            found += 1
            if deep < ln["base"] + 1.0 * k:
                continue
            cols = slice(int((gx0 - x0) * scale), int(np.ceil((gx1 - x0) * scale)))
            rows = slice(int((ln["base"] - y0) * scale), int(np.ceil((deep + 1 - y0) * scale)))
            # Glyph by glyph the descender is in the glyph's own cell's columns (a few pixels from the line's).
            near = slice(max(int((g["x"] - 2 * k - x0) * scale), 0), int(np.ceil((g["x"] + 14 * k - x0) * scale)))
            below_line, below_glyph = np.where(local_ink(c, rows, cols))[0], np.where(local_ink(b, rows, near))[0]
            if len(below_line) and below_line.max() / scale >= deep - ln["base"] - 1.0:
                whole += 1
            # (within a PS1 pixel: a glyph condensed into its cell has a thinner tail, a j's fades sooner)
            if len(below_line) and len(below_glyph) and below_glyph.max() >= below_line.max() - scale:
                deeper += 1
            else:
                shallow.append((chr(g["c"]), round(ln["top"]), round(g["x"]),
                                int(below_line.max()) if len(below_line) else None,
                                int(below_glyph.max()) if len(below_glyph) else None))
    if found:
        check(whole == found and deeper == found,
              f"{label} {name}: {found} descenders reach below the baseline drawn whole, as lines ({whole}) and "
              f"glyph by glyph ({deeper}{'; not: ' + str(shallow) if shallow else ''})")
    if shots:
        side = np.concatenate([a, np.full((a.shape[0], 8, 3), 255, np.uint8), b,
                               np.full((a.shape[0], 8, 3), 255, np.uint8), c], axis=1)
        image = Image.fromarray(side)
        if image.width > 2400:
            image = image.resize((2400, image.height * 2400 // image.width), Image.LANCZOS)
        image.save(shots / f"{label}-{name}-lines-{align}.jpg", quality=85)


LETTER_GAP = 2.25  # PS1 pixels: letters and digits of a word at most this far apart
WORD_GAP = 2.5  # and words at least this far


def word_gaps(lines):
    """(widest gap inside a word, narrowest gap at a space, neighbour pairs) of laid-out lines (RPC ui_text lines): see check_words."""
    worst_word, worst_space, pairs = 0.0, 1e9, 0
    for ln in lines:
        k = ln["k"]
        gs = sorted((g for g in ln["glyphs"] if g["rows"]), key=lambda g: g["x"])
        for p, q in zip(gs, gs[1:]):
            if p["str"] != q["str"]:
                continue
            left = {round(r[0] * 4): r[2] for r in p["rows"]}
            shared = [r[1] - left[round(r[0] * 4)] for r in q["rows"] if round(r[0] * 4) in left]
            if not shared:
                continue
            gap = min(shared) / k
            pairs += 1
            if (q["x"] - p["x"]) / k - p["advance"] < 3:
                if chr(p["c"]).isalnum() and chr(q["c"]).isalnum():
                    boxes = (drawn_ink(q)[0] - drawn_ink(p)[1]) / k
                    worst_word = max(worst_word, min(gap, boxes))
            else:
                worst_space = min(worst_space, gap)
    return worst_word, worst_space, pairs


def check_words(lines, label):
    """Words stay whole: on each line (by x), letters and digits the game set
    without a space between them (their gap after the printer's advance
    under half a space) keep their ink within LETTER_GAP of each other (on
    the rows they share, or between their ink boxes: an F's arm over an a;
    punctuation, ' / : ., may stand further off); neighbours with a space at
    least WORD_GAP apart on every row they share."""
    worst_word, worst_space, pairs = word_gaps(lines)
    check(pairs > 0 and worst_word <= LETTER_GAP and (worst_space == 1e9 or worst_space >= WORD_GAP),
          f"{label}: words stay whole ({pairs} neighbours; widest gap in a word {worst_word:.2f}, narrowest space "
          f"{worst_space if worst_space < 1e9 else 0:.2f} PS1 pixels)")


# Screens of the game's other printers (from the save room; "warp": the workshop "Metal Works", zone 45 room 0;
# ("pick", ROW): the cursor moved to the menu row reading ROW, then Circle).
SCREENS = [
    ("status", [("triangle", 90), ("pick", "STATUS", 120)]),
    ("equip", [("triangle", 90), ("pick", "ITEMS", 90), ("pick", "EQUIP", 120)]),
    ("equip-weapons", [("circle", 120)]),  # (continues the equip screen: the weapon list, CLASS/AFFINITY/TYPE)
    ("load", [("triangle", 90), ("pick", "DATA", 90), ("pick", "LOAD", 150)]),  # (the list of saves comes straight up)
    ("manual", [("triangle", 90), ("pick", "QUICKMANUAL", 150)]),
    ("manual-page", [("pick", "BASICCONTROLS", 150)]),  # (continues the quick manual)
    ("workshop", ["warp", ("triangle", 90), ("pick", "ITEMS", 90), ("pick", "SETUP", 120)]),
    ("battle", [("circle", 90), ("triangle", 90), ("pick", "BATTLEABILITIES", 90),
                ("pick", "CHAINABILITIES", 120)]),  # battle mode
]


def pick(game, work, row, settle):
    """Move the menu cursor (the yellow hand left of the selected row) to the
    row reading `row` (RPC ui_text lines: each line's text and place), then
    Circle."""
    for _ in range(16):

        game.call("graphics", ui_text="font", ui_text_layout="line")
        game.run(2)
        lines = [ln for ln in lines_report(game, work) if ln["style"] == "menu" and ln["glyphs"]]
        rows = {"".join(chr(g["c"]) for g in sorted(ln["glyphs"], key=lambda g: g["x"])): ln for ln in lines}
        if row not in rows:
            break
        image, info = redraw(game, work, "font", "pick")
        scale = image.shape[1] // 1024
        r, g, b = (image[..., k].astype(int) for k in range(3))
        target = rows[row]
        # The hand is a triangle above-left of the selected row, its tip on the row's middle; the levels above
        # keep theirs further left (the game draws into two buffers 320 pixels apart: the report's and the
        # redrawn frame may be either).
        x0 = min(gl["x"] for gl in target["glyphs"]) % 320
        hand = (r > 180) & (g > 110) & (b < 100) & (r - b > 110)
        near = np.zeros(hand.shape, bool)
        for buffer in (0, 320):
            near[:, max(int((buffer + x0 - 16) * scale), 0):int((buffer + x0) * scale)] = True
        rows_of_area = np.zeros(hand.shape, bool)  # (the rest of the picture is VRAM's other pages)
        rows_of_area[int(info["area"][1] * scale):int((info["area"][1] + info["area"][3]) * scale)] = True
        ys = np.where(hand & near & rows_of_area)[0]
        if not len(ys):
            game.run(10)  # (no hand yet: the menu still sliding in)
            continue
        y = float(ys.max()) / scale  # its tip
        selected = min(lines, key=lambda ln: abs(ln["top"] + 8 - y))
        if selected is target:
            game.press("circle", vsyncs=3, settle=settle)
            return True
        game.press("down" if selected["top"] < target["top"] else "up", vsyncs=3, settle=20)
    check(False, f"menu row {row} picked")
    return False


def check_printers(game, work, name, shots):
    """One screen: every glyph a printer's (none unexplained), words whole,
    and the line checks (compare_lines)."""
    game.call("graphics", ui_text="font", ui_text_layout="line")
    game.run(6)
    path = work / "lines.json"
    game.call("ui_text", lines=str(path))
    report = json.loads(path.read_text())
    path.unlink()
    lines = [line for line in report["lines"] if line["style"] in ("dialogue", "menu")]
    text = " / ".join("".join(chr(g["c"]) for g in sorted(line["glyphs"], key=lambda g: g["x"])) for line in lines)
    check(bool(lines) and report["unexplained"] == 0,
          f"{name}: every glyph belongs to a printer's string ({report['unexplained']} unexplained; '{text[:120]}')")
    check_words(lines, name)
    compare_lines(game, work, name, shots, "menu", "bright", "left")
    check_legacy_bound(game, work, name)


def check_legacy_bound(game, work, name):
    """ui_text_line_slack 1 (the old bound, a data setting): every string's ink ends at most that far (and a little: 1.5) after the game's,
    each left-aligned; back at the default (-1) the strings are free of it again (the font's own widths)."""
    try:
        game.call("ui_text", line_slack=1.0)
        game.run(6)
        lines = [line for line in lines_report(game, work) if line["style"] in ("dialogue", "menu")]
        past = [(drawn_ink(gs[-1])[1] - gs[-1]["ink"][2]) / ln["k"] for ln, gs in segments(lines)]
        aligns = {gs[0]["align"] for _, gs in segments(lines)}
        check(bool(past) and max(past) <= 1.5 and aligns <= {"left"},
              f"{name}: ui_text_line_slack 1 keeps the old bound ({len(past)} strings end at most {max(past, default=0):.2f} PS1 pixels "
              f"past the game's; alignments {sorted(aligns)})")
    finally:
        game.call("ui_text", line_slack=-1.0)
        game.run(6)


# (The other lanes compare how text is drawn INTO the target, mask against mask: they run with the overlay off, which a window that
# is not the target's resolution turns on by default; the overlay lane below tests it.)
OVERLAY_WINDOW = (1920, 1440)
OVERLAY_NEARER = 0.6  # the overlay's mean difference on the text from the 6x picture, at most this share of the 4x's


def present(game, work, name):
    game.wait_presents(3)
    path = work / f"{name}.png"
    game.present_screenshot(path)
    image = np.asarray(Image.open(path).convert("RGB")).astype(int)
    path.unlink()
    return image


def text_mask(game, work, image_shape, mask):
    """Window pixels over VRAM pixels the 2D path drew text into (a pixel
    around): the presented view (RPC ui_text overlay view) maps the display
    area (RPC ui_upscale display)."""
    vx, vy, vw, vh = game.call("ui_text")["overlay"]["view"]
    dx, dy, dw, dh = game.call("ui_upscale")["display"]
    grown = ndimage.binary_dilation(mask, iterations=1)
    ys, xs = np.mgrid[0:image_shape[0], 0:image_shape[1]]
    inside = (xs >= vx) & (xs < vx + vw) & (ys >= vy) & (ys < vy + vh)
    u = np.clip(dx + ((xs - vx) * dw) // max(vw, 1), 0, 1023)
    v = np.clip(dy + ((ys - vy) * dh) // max(vh, 1), 0, 511)
    return inside & grown[v, u]


def paused_text_once(game, work, label, off, region):
    """The text of `off` (the overlay turned off, the game paused) against the game's own: drawn once, as the game draws it into the
    target with the overlay off (the same screen four game frames on). Drawn twice its glyph edges are heavier (more ink): the
    double-drawn list of saves was 22.3 levels off on average with 19.7 more ink; drawn once the worst was 0.99 and 0.12."""
    game.run(4)
    own = present(game, work, f"{label}-own")
    d = float(np.abs(off - own).max(axis=2)[region].mean())
    ink = float(np.abs((off @ np.array([299, 587, 114]))[region].mean() - (own @ np.array([299, 587, 114]))[region].mean()) / 1000)
    check(d <= 2 and ink <= 0.5, f"overlay {label}: paused and turned off, the text drawn once, as the game draws it (mean change {d:.2f}, "
          f"ink {ink:.2f})")


def run_overlay(work, card, shots):
    """ui_text_overlay at a window six times the PS1's."""
    copy = work / "card.mcd"
    save_copy(card, copy)
    extra = {"ROOD_WINDOW": f"{OVERLAY_WINDOW[0]}x{OVERLAY_WINDOW[1]}", "ROOD_SCALE": "4"}
    (work / "settings.cfg").unlink(missing_ok=True)  # (the other lanes turn the overlay off: persisted)
    game = launch(work, copy, "overlay", extra, checkpoint="title")
    try:
        game.call("graphics", interpolate=False, aa="off")
        game.press("start", vsyncs=4, settle=60)
        game.press("circle", vsyncs=4, settle=150)  # Continue: the list of saves
        check(game.call("graphics")["ui_text_overlay"] == "auto", "overlay: default ui_text_overlay auto")
        # Original: nothing held back, the same picture either way.
        game.call("graphics", ui_text="original", ui_text_overlay="auto")
        game.run(8)
        held = game.call("ui_text")["overlay"]["held"]
        first = present(game, work, "overlay-original-auto")
        game.call("graphics", ui_text_overlay="off")
        again = present(game, work, "overlay-original-off")
        check(held == -1 and np.array_equal(first, again),
              f"overlay: ui_text original holds nothing back (held {held}) and presents the same picture "
              f"({int(np.any(first != again, axis=2).sum())} pixels differ)")

        def drawn(scale, widescreen=False):
            """A frame at internal resolution `scale` with the overlay on, then off (the same paused frame)."""
            game.call("graphics", ui_text="font", ui_text_layout="line", ui_text_overlay="auto", scale=scale,
                      widescreen=widescreen)
            game.call("ui_upscale", mask=str(work / "mask.pgm"))  # clear
            game.run(8)
            game.call("ui_upscale", mask=str(work / "mask.pgm"))
            mask = np.asarray(Image.open(work / "mask.pgm")) > 0
            on = present(game, work, f"overlay-{scale}x-on")
            stats = game.call("ui_text")["overlay"]
            region = text_mask(game, work, on.shape, mask)
            game.call("graphics", ui_text_overlay="off")
            off = present(game, work, f"overlay-{scale}x-off")
            return on, off, stats, region

        def only_text(label, on, off, region):
            diff = np.any(on != off, axis=2)
            outside = int((diff & ~region).sum())
            check(diff.any() and outside == 0, f"overlay {label}: presented at the window's resolution, the same "
                  f"frame changes only on the text ({int(diff.sum())} pixels, {outside} outside)")

        a4, o4, stats, region = drawn(4)
        check(stats["held"] > 0, f"overlay 4x: text held back for the window ({stats['held']} triangles)")
        only_text("4x", a4, o4, region)
        paused_text_once(game, work, "4x", o4, region)
        game.call("graphics", ui_text_overlay="off", scale=6)
        game.run(8)
        o6 = present(game, work, "overlay-6x-off")
        held6 = game.call("ui_text")["overlay"]["held"]
        check(held6 == -1, f"overlay 6x: the target as fine as the window: nothing held back ({held6})")

        def error(image):
            return float(np.abs(image - o6).sum(axis=2)[region].mean())

        check(error(a4) <= OVERLAY_NEARER * error(o4),
              f"overlay 4x: nearer the 6x picture on the text ({error(a4):.2f} vs {error(o4):.2f} at 4x)")
        # A target FINER than the window (8x in a window of 6x): the glyph edges are one internal pixel wide, and the post
        # chain (FXAA, the downsample) softens them when the text is drawn into it. The overlay draws them at the window's own
        # resolution after it, as it does for a coarser target (the user's report: the fonts not crisp). Before: nothing held.
        a8, o8, stats, region8 = drawn(8)
        check(stats["held"] > 0, f"overlay 8x: text held back for the window though the target is finer ({stats['held']} triangles)")
        only_text("8x", a8, o8, region8)
        # (an 8x target downsampled to the window's 6x is as sharp as the overlay's own text: the two are within noise of each other, 7.54 against 7.41 on this
        # machine at every commit back to 2026-11-21, so the overlay may not be worse than 5% over what the finer target gives, and the 4x check above is the one
        # that shows the overlay's gain)
        check(error(a8) <= 1.05 * error(o8),
              f"overlay 8x: as near the 6x picture on the text ({error(a8):.2f} vs {error(o8):.2f} drawn into the 8x target)")
        a1, o1, stats, region1 = drawn(1)
        check(stats["held"] > 0, f"overlay 1x: font text held back for the window ({stats['held']} triangles)")
        only_text("1x", a1, o1, region1)
        # (text something drew over is drawn into the 1x picture: nearer than the 4x picture, not by as much)
        check(error(a1) < error(o4),
              f"overlay 1x: nearer the 6x picture on the text ({error(a1):.2f}) than the 4x picture ({error(o4):.2f})")
        w4, wo4, stats, region_w = drawn(4, widescreen=True)
        check(stats["held"] > 0 and stats["view"][2] * 9 == stats["view"][3] * 16,
              f"overlay 16:9: text held back ({stats['held']}) in a 16:9 view ({stats['view']})")
        only_text("16:9", w4, wo4, region_w)
        game.call("graphics", widescreen=False)
        if shots:
            for name, image in (("4x-overlay", a4), ("4x-off", o4), ("6x-off", o6), ("1x-overlay", a1)):
                Image.fromarray(image.astype(np.uint8)).save(shots / f"overlay-{name}.png")
    finally:
        game.close()
    log_clean(game, "overlay")
    # Frame interpolation: images between the game's frames keep the held-back HUD numbers.
    save_copy(card, copy)
    game = launch(work, copy, "overlay-field", extra, checkpoint="save_room")
    try:
        game.call("graphics", interpolate=True, present_rate=1, aa="off", ui_text="font", ui_text_overlay="auto")
        game.call("ui_upscale", mask=str(work / "mask.pgm"))  # clear
        game.run(10)
        game.call("ui_upscale", mask=str(work / "mask.pgm"))
        mask = np.asarray(Image.open(work / "mask.pgm")) > 0
        images = []
        for _ in range(4):
            game.run(1)
            images.append(present(game, work, "overlay-field"))
        stats = game.call("ui_text")["overlay"]
        vx, vy, vw, vh = stats["view"]
        # The HUD's lettering (HP / MP and their numbers, top left): its bright pixels on the first image
        # (the scene behind its edges moves between images).
        hud = text_mask(game, work, images[0].shape, mask)
        hud[vy + vh // 6:] = False
        hud[:, vx + vw // 2:] = False
        lettering = hud & (images[0] @ np.array([299, 587, 114]) > 180000)
        worst = max(int(np.abs(image - images[0])[lettering].max()) for image in images[1:])
        check(stats["held"] > 0 and lettering.sum() > 1000 and worst <= 8,
              f"overlay: interpolated images keep the held-back HUD text ({stats['held']} triangles held, "
              f"{int(lettering.sum())} lettering pixels, worst change {worst})")
        paused_list(game, work, "field")
    finally:
        game.close()
    log_clean(game, "overlay-field")
    # The same with no frame keeping its opening, nor one from the frame before (memory run out): the picture under the UI is the live
    # target, which the text held back is drawn into when the overlay turns off, so it is not drawn again over it. (The live target lacks
    # what only records draw, so this picture is not the composed one: only the text is compared.)
    save_copy(card, copy)
    game = launch(work, copy, "overlay-no-opening", {**extra, "ROOD_TEST_NO_OPENING": "1"}, checkpoint="save_room")
    try:
        game.call("graphics", interpolate=True, present_rate=1, aa="off", ui_text="font", ui_text_overlay="auto")
        game.run(14)
        paused_list(game, work, "no opening", same_picture=False)
    finally:
        game.close()
    log_clean(game, "overlay-no-opening")
    # One frame in two without its opening (ROOD_TEST_DROP_OPENING, as when its page cannot be made): such a frame is drawn again from the
    # frame before it (its opening and its draws: the target as this frame opened), so the list of saves, whose hand and rows only records
    # draw, is the same picture at each game frame as with every opening kept (the two runs are the same from the same state). The live
    # target under the records, the picture without an opening, showed the screen before the list: its background record over the rows.
    lists = {}
    for label, env in (("kept", {}), ("dropped", {"ROOD_TEST_DROP_OPENING": "1"})):
        save_copy(card, copy)
        game = launch(work, copy, f"overlay-openings-{label}", {**extra, **env}, checkpoint="save_room")
        try:
            game.call("graphics", interpolate=True, present_rate=1, aa="off", ui_text="font", ui_text_overlay="auto")
            game.run(14)
            lists[label] = list_of_saves(game, work, label)
        finally:
            game.close()
        log_clean(game, f"overlay-openings-{label}")
    check(lists["kept"][1] == 0 and lists["dropped"][1] >= len(lists["dropped"][0]) // 2,
          f"openings: frames without theirs drawn from the frame before ({lists['dropped'][1]} with one in two dropped over "
          f"{len(lists['dropped'][0])} game frames, {lists['kept'][1]} with all kept)")
    differ = [int(np.any(kept != dropped, axis=2).sum()) for kept, dropped in zip(lists["kept"][0], lists["dropped"][0])]
    check(max(differ) == 0, f"openings: the list of saves with one in two dropped is the picture with all kept at each of "
          f"{len(differ)} game frames (pixels differing: {differ})")
    run_msaa_restart(work, card, extra)
    run_paused_field_toggle(work, card, extra)
    run_glyph_restart(work, card, extra)


def run_paused_field_toggle(work, card, extra):
    """The game paused in the field, no menu, the overlay turned off and on again: the frame on the display is presented again with the text
    it held drawn into it, so only the HUD's text changes (its corner: HP / MP and their numbers, top left), nothing of the scene, and turned on
    again it is the first picture exactly. In the save room and in Snowfly Forest (zone 40 room 0), whose sparkles (the game's weather) fill
    the view. The toggle comes right after the steps that reach the room, the picture an in-between of the last two frames: that image is
    drawn once, and was not drawn again when the overlay turned off, so its text stayed held for the window (nothing changed). (Reported once
    as the whole scene a little off, about 170k pixels, the sparkles different: not seen since.)"""
    copy = work / "card.mcd"
    for label, room in (("save room", None), ("snowfly", (40, 0))):
        save_copy(card, copy)
        game = launch(work, copy, f"overlay-paused-{label.replace(' ', '-')}", extra, checkpoint="save_room")
        try:
            game.call("graphics", ui_text="font", ui_text_overlay="auto")
            game.run(60)
            if room:
                game.call("room_goto", zone=room[0], room=room[1], enemies=False, scripts=False)
                for _ in range(90):
                    game.run(20)
                    if game.call("room_goto", action="status")["phase"] in (0, 4):
                        break
                game.run(60)
            st = game.state()
            here = (st["zone"], st["room"])
            on = present(game, work, f"paused-{label}-on")
            held = game.call("ui_text")["overlay"]
            game.call("graphics", ui_text_overlay="off")
            off = present(game, work, f"paused-{label}-off")
            game.call("graphics", ui_text_overlay="auto")
            again = present(game, work, f"paused-{label}-again")
        finally:
            game.close()
        log_clean(game, f"overlay-paused-{label}")
        vx, vy, vw, vh = held["view"]
        hud = np.zeros(on.shape[:2], bool)
        hud[vy:vy + vh // 6, vx:vx + vw // 2] = True
        diff = np.any(on != off, axis=2)
        outside = int((diff & ~hud).sum())
        check((room is None or here == room) and held["held"] > 0 and diff[hud].any() and outside == 0,
              f"paused {label}: the overlay turned off changes only the HUD's text ({held['held']} triangles held, {int(diff.sum())} pixels, "
              f"{outside} outside its corner; room {here})")
        changed = int(np.any(on != again, axis=2).sum())
        check(changed == 0, f"paused {label}: turned off and on again, the first picture ({changed} pixels changed)")


def run_msaa_restart(work, card, extra):
    """MSAA on, the field drawn into the multisampled scope, no text held over the frame (overlay off: holding it resolves the scope to
    draw it, at the restart), and the 2D atlas started afresh mid-frame (RPC ui_upscale full "sprite": at the HUD's first sprite found
    in it, the scope still open): the frame in progress opens again there (forget_recordings), its opening the target with the scope
    resolved into it. That frame, paused while Ashley walks, its own draws drawn again from its opening (RPC ui_upscale redraw, scene)
    is the live target (RPC gpu_dump) over its drawing area, in the same run. (Taken before the resolve, the opening lacked the room
    drawn before the restart, and the frame drawn from it showed the field without it.)"""
    copy = work / "card.mcd"
    save_copy(card, copy)
    game = launch(work, copy, "overlay-msaa", extra, checkpoint="save_room")
    try:
        game.call("graphics", interpolate=True, present_rate=1, aa="msaa4", ui_text="font", ui_text_overlay="off")
        game.run(60)
        game.call("input", buttons=["left"], vsyncs=30)  # (walking: each frame's room is not the one under it, in the buffer it draws over)
        game.run(12)
        before = game.call("ui_upscale")["resets"]
        game.call("ui_upscale", full="sprite")
        game.run(1)
        resets = game.call("ui_upscale")["resets"] - before
        area = game.call("ui_upscale", redraw=str(work / "redraw.ppm"), scene=True)["area"]
        redrawn = np.asarray(Image.open(work / "redraw.ppm").convert("RGB")).astype(int)
        game.call("gpu_dump", path=str(work / "live.ppm"))
        live = np.asarray(Image.open(work / "live.ppm").convert("RGB")).astype(int)
    finally:
        game.close()
    log_clean(game, "overlay-msaa")
    check(resets == 1, f"msaa: the atlas started afresh mid-frame once ({resets} resets)")
    scale = live.shape[1] // 1024
    x, y, w, h = area
    part = (slice(y * scale, (y + h) * scale), slice(x * scale, (x + w) * scale))
    differ = np.any(redrawn[part] != live[part], axis=2)
    check(w * h >= 320 * 200 and not differ.any(), f"msaa: the frame of the restart drawn again from its opening is the live target over "
          f"its area {area} ({int(differ.sum())} pixels differing)")


def run_glyph_restart(work, card, extra):
    """The field's HUD text held over the frame (the overlay) and the 2D atlas started afresh mid-frame (RPC ui_upscale full "glyph": at
    the frame's first glyph image found in it, the HUD's numbers already held; "sprite": at its first sprite): the images the held text
    samples stay where they are in the atlas, so it is drawn later at the output's resolution as without the restart, and no glyph shows
    an image that took its place (a digit drew as another glyph). Its lettering (the HUD's letters and numbers with three pixels round
    them: their edges) is that of the same run without the restart, in the frame of the restart and the one after. (Drawn first, into
    the target, as before, the held text's edges were its target's resolution for that frame: about 3000 pixels of them differed; the
    scene behind the HUD is not compared: what moves in it between runs is not the game's frames' own.)"""
    copy = work / "card.mcd"
    fields = {}
    for label, full in (("whole", None), ("glyph", "glyph"), ("sprite", "sprite")):
        save_copy(card, copy)
        game = launch(work, copy, f"overlay-glyph-{label}", extra, checkpoint="save_room")
        try:
            game.call("graphics", interpolate=True, present_rate=1, aa="off", ui_text="font", ui_text_overlay="auto")
            game.run(60)
            before = game.call("ui_upscale")["resets"]
            if full:
                game.call("ui_upscale", full=full)
            images = []
            for i in range(2):
                game.run(1)
                images.append(present(game, work, f"glyph-{label}-{i}"))
            view = game.call("ui_text")["overlay"]["view"]
            fields[label] = images, game.call("ui_upscale")["resets"] - before, view
        finally:
            game.close()
        log_clean(game, f"overlay-glyph-{label}")
    vx, vy, vw, vh = fields["whole"][2]
    for label in ("glyph", "sprite"):
        check(fields["whole"][1] == 0 and fields[label][1] == 1,
              f"{label}: the atlas started afresh mid-frame once ({fields[label][1]} resets; {fields['whole'][1]} without asking)")
        differ, letters = [], 0
        for whole, restarted in zip(fields["whole"][0], fields[label][0]):
            hud = np.zeros(whole.shape[:2], bool)
            hud[vy:vy + vh // 6, vx:vx + vw // 2] = True  # (the HUD: HP / MP and their numbers, top left)
            lettering = ndimage.binary_dilation(hud & (whole @ np.array([299, 587, 114]) > 180000), iterations=3) & hud
            letters = max(letters, int(lettering.sum()))
            differ.append(int(np.any(whole != restarted, axis=2)[lettering].sum()))
        check(letters > 10000 and max(differ) == 0, f"{label}: the HUD's lettering and its edges after the restart are those without it "
              f"({letters} pixels; differing {differ})")


def list_of_saves(game, work, label, frames=6, full=None):
    """DATA > LOAD's list of saves presented at `frames` game frames in a row, and the frames drawn again from the frame before's opening meanwhile
    (`full`: the atlas found full there first, RPC ui_upscale full)."""
    from menu_nav import DATA_COMMAND, top_command
    game.press("triangle", vsyncs=3, settle=60)
    top_command(game, DATA_COMMAND)
    game.press("circle", vsyncs=3, settle=60)
    game.press("down", vsyncs=3, settle=10)
    game.press("circle", vsyncs=3, settle=150)
    if full:
        game.call("ui_upscale", full=full)
    before = game.call("render_stats")["derived_openings"]
    images = []
    for i in range(frames):
        game.run(2)
        images.append(present(game, work, f"openings-{label}-{i}"))
    return images, game.call("render_stats")["derived_openings"] - before


def paused_list(game, work, label, same_picture=True):
    """DATA > LOAD, its list of saves (the file menu's hand and rows only their records draw), the game paused and the overlay turned off: the
    frame on the display is presented again with the text it held drawn into it once, its hand and rows as they were (no frame of the text
    alone, whose picture is the target's), and turned on again it is the first picture exactly."""
    from menu_nav import DATA_COMMAND, top_command
    game.press("triangle", vsyncs=3, settle=60)
    top_command(game, DATA_COMMAND)
    game.press("circle", vsyncs=3, settle=60)
    game.press("down", vsyncs=3, settle=10)
    game.press("circle", vsyncs=3, settle=150)
    game.call("ui_upscale", mask=str(work / "mask.pgm"))  # clear
    game.run(8)
    game.call("ui_upscale", mask=str(work / "mask.pgm"))
    mask = np.asarray(Image.open(work / "mask.pgm")) > 0
    on = present(game, work, "overlay-load-on")
    held = game.call("ui_text")["overlay"]["held"]
    region = text_mask(game, work, on.shape, mask)
    game.call("graphics", ui_text_overlay="off")
    off = present(game, work, "overlay-load-off")
    game.call("graphics", ui_text_overlay="auto")
    again = present(game, work, "overlay-load-again")
    diff = np.any(on != off, axis=2)
    outside = int((diff & ~region).sum())
    if same_picture:
        check(held > 0 and diff.any() and outside == 0, f"overlay {label}: the list of saves paused, turned off, changes only on the text "
              f"({held} triangles held, {int(diff.sum())} pixels, {outside} outside)")
        changed = int(np.any(on != again, axis=2).sum())
        check(changed == 0, f"overlay {label}: the list of saves paused, turned off and on again, is the first picture ({changed} pixels changed)")
    else:
        check(held > 0, f"overlay {label}: text held back on the list of saves ({held} triangles)")
    game.call("graphics", ui_text_overlay="off")  # (for the game's own text to compare with)
    paused_text_once(game, work, f"{label} list of saves", off, region)


def run_screens(work, card, shots):
    """The title's memory card screen, then each screen of SCREENS."""
    copy = work / "card.mcd"
    save_copy(card, copy)
    game = launch(work, copy, "title", checkpoint="title")
    try:
        game.call("graphics", interpolate=False, aa="off", ui_text_overlay="off")
        game.call("ui_text", forget_signs=True)  # (only this screen's)
        game.press("start", vsyncs=4, settle=60)
        game.press("circle", vsyncs=4, settle=150)  # Continue: the list of saves
        check_printers(game, work, "title-load", shots)
        check_signs(game, "title-load")
    finally:
        game.close()
    log_clean(game, "title")
    run_title_claim(work, card)
    game = None
    for name, steps in SCREENS:
        if not name.startswith(("manual-", "equip-")):  # (a page continues the screen before)
            if game:
                game.close()
                log_clean(game, "screens")
            save_copy(card, copy)
            game = launch(work, copy, "screens", checkpoint="save_room")
            game.call("graphics", interpolate=False, aa="off", ui_text_overlay="off")
            game.call("ui_text", forget_signs=True)  # (only this screen's: not the boot's memory card screen)
        for step in steps:
            if step == "warp":
                game.call("room_goto", zone=45, room=0)
                for _ in range(60):
                    game.run(20)
                    if game.call("room_goto", action="status")["phase"] in (0, 4):
                        break
                game.run(60)
                check((game.state()["zone"], game.state()["room"]) == (45, 0), f"{name}: in the workshop")
                continue
            if step[0] == "pick":
                pick(game, work, step[1], step[2])
            else:
                game.press(step[0], vsyncs=3, settle=step[1])
        check_printers(game, work, name, shots)
        check_signs(game, name)
        check_info_words(game, work, name)
    if game:
        game.close()
        log_clean(game, "screens")


def run_title_claim(work, card):
    """The title's Load list as the game ships it: drawn by the classic claim (the rood.classic plugin's file menu, at display rate), not
    by the title's own printer. Every glyph still belongs to a string (the claim reports each character it draws as a printer does:
    the title overlay holds no advance table of BATTLE's, the strings come from the reports alone), the words stay whole, and the
    letters of each word are evenly spaced, never touching, each string inside its bar (the saves' names, Game loaded., Empty)."""
    copy = work / "card.mcd"
    save_copy(card, copy)
    plugins = work / "plugins"
    plugins.mkdir(exist_ok=True)
    game = launch(work, copy, "title-claim", checkpoint="title",
                  extra={"ROOD_PLUGINS_SHIPPED": str(ROOT / "pc/plugins"), "ROOD_PLUGINS": str(plugins)})
    try:
        game.call("graphics", interpolate=False, aa="off", ui_text_overlay="off")
        game.call("ui_text", forget_signs=True)
        game.press("start", vsyncs=4, settle=60)
        game.press("circle", vsyncs=4, settle=150)  # Continue: the list of saves
        game.call("graphics", ui_text="font", ui_text_layout="line")
        game.run(6)
        path = work / "lines.json"
        game.call("ui_text", lines=str(path))
        report = json.loads(path.read_text())
        path.unlink()
        lines = [line for line in report["lines"] if line["style"] in ("dialogue", "menu")]
        text = " / ".join("".join(chr(g["c"]) for g in sorted(line["glyphs"], key=lambda g: g["x"])) for line in lines)
        check("Blackmarket" in text.replace(" ", ""), f"title load (claim): the file list is drawn ('{text[:100]}')")
        check(bool(lines) and report["unexplained"] == 0,
              f"title load (claim): every glyph belongs to a string ({report['unexplained']} unexplained)")
        check_words(lines, "title load (claim)")
        check_layout(lines, "title load (claim)")
    finally:
        game.close()
    log_clean(game, "title-claim")


def check_reveal(game, work, frames=90, align="centre"):
    """A talk bubble typing out (line layout, centred: the whole line comes
    from the game's text box): every frame's glyphs of a line are the first
    ones of the finished line, each at the place it keeps."""
    game.call("graphics", ui_text="font", ui_text_layout="line", ui_text_bubble_align=align)
    game.run(4)  # (frames laid out before the change)
    history = []
    for _ in range(frames):
        game.run(1)
        frame = {}
        for line in lines_report(game, work):
            if line["style"] != "dialogue" or not line["glyphs"]:
                continue
            base = line["glyphs"][0]["x"]  # (the game draws into two buffers: places relative to the line)
            frame[(round(line["top"], 2), round(base % 320, 2))] = [
                (round(g["x"] - base, 3), round(g["pen"] - base, 3), g["c"]) for g in line["glyphs"]]
        history.append(frame)
    final = history[-1]
    counts = sorted({len(glyphs) for frame in history for key, glyphs in frame.items() if key in final})
    def same(glyphs, kept):  # (to float rounding: the two buffers are 320 pixels apart)
        return len(glyphs) <= len(kept) and all(
            c == d and abs(x - u) < 0.01 and abs(p - q) < 0.01 for (x, p, c), (u, q, d) in zip(glyphs, kept))

    moved = [(n, key, glyphs, final[key][:len(glyphs)]) for n, frame in enumerate(history)
             for key, glyphs in frame.items() if key in final and not same(glyphs, final[key])]
    stable = not moved
    if moved:
        print("moved:", moved[0])
    text = " / ".join("".join(chr(c) for _, _, c in glyphs) for glyphs in final.values())
    check(len(counts) >= 4 and stable,
          f"reveal ({align}): a bubble types out ({len(counts)} lengths seen, '{text}'), each glyph appearing where "
          f"it stays")


UI_PAGE = 12  # the field UI page (768, 0), 4-bit
CLUT_DIGITS = (223 << 6) | (832 >> 4)
CLUT_LABELS = (223 << 6) | (864 >> 4)


def render(game, work, region, factor=8):
    """RPC ui_text render: the region's font texels as (h, w) PS1 colours."""
    path = work / "render.raw"
    reply = game.call("ui_text", render=list(region), factor=factor, path=str(path))["render"]
    if not reply["ok"]:
        return None
    texels = np.fromfile(path, "<u2").reshape(reply["h"], reply["w"])
    path.unlink()
    return texels


def luma(texels):
    t = texels.astype(int)
    return (t & 31) * 299 + (t >> 5 & 31) * 587 + (t >> 10 & 31) * 114


def bright(texels):
    """The lettering, its anti-aliased edge included: neither the outline's
    colour (the darkest drawn) nor the colour key."""
    y = luma(texels)
    lit = y[texels != 0]
    return (texels != 0) & (y > lit.min()) if len(lit) else np.zeros(texels.shape, bool)


def check_digits(game, work):
    """Each digit size: drawn at the style's aspect and at aspect 1 (the
    font's own proportions, as wide as the box allows, shorter), the ink's
    width/height compared; neighbours at the game's advances."""
    aspect = {st["name"]: st for st in game.call("ui_text")["styles"]}["digits"]["aspect"]
    factor = 8

    def draw(name, u, w, h, step):
        inks = {}
        for d in range(10):
            texels = render(game, work, (UI_PAGE, CLUT_DIGITS, u + step * d, 0, u + step * d + w - 1, h - 1), factor)
            if texels is None:
                return None
            inks[d] = bright(texels)
        return inks

    def ratio(ink):
        ys, xs = np.where(ink)
        return (xs.max() - xs.min() + 1) / (ys.max() - ys.min() + 1)

    for name, u, w, h, step, advance in (("small", 0, 6, 10, 6, 5), ("large", 64, 7, 12, 8, 6)):
        inks = draw(name, u, w, h, step)
        if not check(inks is not None, f"digits {name}: drawn from the font"):
            return
        game.call("ui_text", style="digits", aspect=1.0)
        natural = draw(name, u, w, h, step)
        game.call("ui_text", style="digits", aspect=aspect)
        kept = {d: ratio(inks[d]) / ratio(natural[d]) for d in range(10)}
        worst = min(kept, key=kept.get)
        check(kept[worst] >= aspect - 0.08,
              f"digits {name}: every digit keeps at least {aspect} - 0.08 of the font's proportions "
              f"(least: {worst}, {kept[worst]:.2f})")
        gap = min(advance * factor + np.where(inks[b].any(0))[0].min() - np.where(inks[a].any(0))[0].max() - 1
                  for a, b in zip(range(9), range(1, 10)))
        check(gap >= 1, f"digits {name}: neighbours at the game's advance {advance} never touch "
                        f"(narrowest gap {gap / factor:.2f} PS1 pixels)")


DESCENDING = (3, 4, 5, 7, 9)  # the digits font's old-style figures that reach below the baseline


def check_digit_shapes(game, work):
    """The HUD digits keep the font's own figures (the 5's bowl, the 7's
    tail): each size drawn alone (RPC ui_text render, 8 texels a PS1 pixel),
    how far a descending figure's lettering reaches below the 0's, over the
    0's height, is the font's own (PIL's outlines of the same file, at the
    default instance), within 0.04: nothing squeezed below the baseline
    while the rest keeps its scale. With ui_text_descender_lift 0 (squeezed
    only) the large size's do not (the check sees the flattened 5)."""
    from PIL import ImageFont
    st = {s["name"]: s for s in game.call("ui_text")["styles"]}["digits"]
    font = ImageFont.truetype(str(ROOT / st["font"]), 400)
    box = {d: font.getbbox(str(d), anchor="ls") for d in range(10)}  # (left, top, right, bottom) from the baseline
    want = {d: (box[d][3] - box[0][3]) / (box[0][3] - box[0][1]) for d in DESCENDING}
    factor = 8

    def reach(u, w, h):
        out = {}
        for d in (0,) + DESCENDING:
            texels = render(game, work, (UI_PAGE, CLUT_DIGITS, u + d * (w if u == 0 else 8), 0,
                                         u + d * (w if u == 0 else 8) + w - 1, h - 1), factor)
            if texels is None:
                return None
            ys = np.where(bright(texels).any(1))[0]
            out[d] = (ys.min(), ys.max())
        top0, bottom0 = out[0]
        return {d: (out[d][1] - bottom0) / (bottom0 - top0 + 1) for d in DESCENDING}

    for name, u, w, h in (("small", 0, 6, 10), ("large", 64, 7, 12)):
        got = reach(u, w, h)
        if not check(got is not None, f"digit shapes {name}: drawn from the font"):
            return
        off = {d: got[d] - want[d] for d in DESCENDING}
        worst = max(off, key=lambda d: abs(off[d]))
        check(abs(off[worst]) <= 0.04,
              f"digit shapes {name}: the descending figures reach below the 0 as the font's own do (worst {worst}: "
              f"{got[worst]:.3f} vs {want[worst]:.3f}; all {', '.join(f'{d} {got[d]:.2f}/{want[d]:.2f}' for d in DESCENDING)})")
    game.call("ui_text", descender_lift=0)
    got = reach(64, 7, 12)
    game.call("ui_text", descender_lift=1)
    check(got is not None and abs(got[5] - want[5]) > 0.04,
          f"digit shapes: squeezed only (ui_text_descender_lift 0) the large 5 is flattened, which the check sees "
          f"({got and round(got[5], 3)} vs {want[5]:.3f})")


# Small-capital words (ui_text.c pc_ui_text_word_quad) each screen must show, set as words.
INFO_WORDS = {"equip": {"WEAPON", "SHIELD", "R.ARM", "HEAD", "BODY", "LEGS", "ACCESSORY"},
              "equip-weapons": {"HUMAN", "BEAST", "UNDEAD", "PHANTOM", "DRAGON", "EVIL", "RANGE", "RISK",
                                "ATTACK/STR", "ATTACK/INT", "AGILITY", "ORG/EQP"}}
INFO_GAP_TOL = 0.02  # PS1 pixels: a letter gap's departure from the font's own + the word's tracking
INFO_EDGE_TOL = 0.3  # PS1 pixels beyond the game's ink extent (+ ui_text_info_slack): centring's rounding


def check_info_words(game, work, name):
    if name not in INFO_WORDS:
        return
    tunables = game.call("ui_text")["tunables"]
    slack, most = tunables["info_slack"], tunables["info_tracking"]
    for layout in ("glyph", "line"):
        game.call("graphics", ui_text="font", ui_text_layout=layout)
        game.run(4)
        path = work / "words.json"
        game.call("ui_text", lines=str(path))
        words = {w["text"]: w for w in json.loads(path.read_text())["words"]}
        path.unlink()
        label = f"{name} ({layout})"
        missing = INFO_WORDS[name] - set(words)
        check(not missing, f"{label}: small-capital words set as words ({sorted(missing)} missing)")
        worst, worst_cell, worst_edge, over = 0.0, 0.0, 0.0, []
        for text in INFO_WORDS[name] & set(words):
            w = words[text]
            letters = w["letters"]
            if w["tracking"] > most + 1e-4:
                over.append(text)
            for a, b in zip(letters, letters[1:]):
                gap, font_gap = b["ink"][0] - a["ink"][1], b["font"][0] - a["font"][1]
                worst = max(worst, abs(gap - font_gap - w["tracking"]))
                worst_cell = max(worst_cell, abs(b["cell"][0] - a["cell"][1] - font_gap))
            ox0, ox1, ex0, ex1 = w["original"][0], w["original"][2], w["extent"][0], w["extent"][2]
            worst_edge = max(worst_edge, ox0 - ex0 - slack, ex1 - ox1 - slack)
        check(worst <= INFO_GAP_TOL and not over,
              f"{label}: letter gaps are the font's own + the word's even tracking (worst {worst:.3f} PS1 pixels; "
              f"tracking over ui_text_info_tracking {most}: {over})")
        check(worst_edge <= INFO_EDGE_TOL,
              f"{label}: words within the game's extent + ui_text_info_slack {slack} (worst {worst_edge:.2f})")
        check(worst_cell > 1.0, f"{label}: glyph by glyph in their boxes the gaps would stray "
                                f"({worst_cell:.2f} PS1 pixels from the font's)")
    # Off: the letters drawn glyph by glyph again (no words drawn).
    game.call("ui_text", info_words=0)
    before = game.call("ui_text")["word_glyphs"]
    game.run(4)
    after = game.call("ui_text")["word_glyphs"]
    game.call("ui_text", info_words=1)
    check(after == before, f"{name}: ui_text_info_words 0 sets no words ({after - before} glyphs)")
    game.call("graphics", ui_text="font", ui_text_layout="line")


# Signs beside replaced text, drawn from the font too (RPC ui_text signs_drawn): the memory card screens'
# MAP:34% and times (the % from the info style's page, the colon from the digits'; both as the digits),
# the equip screen's material letters (the card's Bronze, Wood and Leather).
SIGNS = {"title-load": ":%", "load": ":%", "equip": "BWL"}


def check_signs(game, name):
    if name not in SIGNS:
        return
    drawn = game.call("ui_text")["signs_drawn"]
    check(set(SIGNS[name]) == set(drawn),
          f"{name}: these signs and only these drawn from the font as signs ({SIGNS[name]!r}: {drawn!r})")


def check_colon_render(game, work):
    """The digits' colon (3 x 8 at (248, 8)): two dots from the font, one
    above the other, centred in the box, inside it."""
    factor = 8
    texels = render(game, work, (UI_PAGE, CLUT_DIGITS, 248, 8, 250, 15), factor)
    if not check(texels is not None, "colon: drawn from the font"):
        return
    inside = bright(texels)
    dots, count = ndimage.label(inside)
    check(count == 2, f"colon: two dots ({count})")
    if count != 2:
        return
    (ya, xa), (yb, xb) = ndimage.center_of_mass(inside, dots, [1, 2])
    middle = texels.shape[1] / 2 - 0.5
    check(abs(xa - middle) <= factor * 0.5 and abs(xb - middle) <= factor * 0.5 and abs(ya - yb) >= 2 * factor,
          f"colon: the dots one above the other, centred ({xa / factor:.2f}, {xb / factor:.2f} of 3; "
          f"{abs(ya - yb) / factor:.2f} apart)")
    drawn = np.where(texels != 0)
    check(drawn[0].min() > 0 and drawn[0].max() < texels.shape[0] - 1, "colon: inside its box")


def check_label_render(game, work):
    """HP alone: ink inside its box, at the original's height."""
    texels = render(game, work, (UI_PAGE, CLUT_LABELS, 144, 0, 159, 8), 8)
    if not check(texels is not None, "label HP: drawn from the font"):
        return
    ink = bright(texels)
    ys, xs = np.where(ink)
    height = (ys.max() - ys.min() + 1) / 8
    check(xs.min() >= 8 and xs.max() < texels.shape[1] - 8 and ys.min() >= 8 and ys.max() < texels.shape[0] - 8,
          "label HP: the lettering stays inside the box's outline")
    check(5.5 <= height <= 8.0, f"label HP: lettering {height:.1f} PS1 pixels tall (the original's 7)")


def check_material_render(game, work):
    """The item lists' material letters (7 x 7: W L B I H S D at (216 + 8 column, 200 + 8 row), the info
    style): each drawn from the font with its lettering whole, inside the box's outline (top and bottom
    included: it was once fitted to the 7 rows of the original's ink and cut there)."""
    factor = 8
    for i, letter in enumerate("WLBIHSD"):
        u, v = 216 + i // 3 * 8, 200 + i % 3 * 8
        texels = render(game, work, (UI_PAGE, (223 << 6) | (912 >> 4), u, v, u + 6, v + 6), factor)
        if not check(texels is not None, f"material {letter}: drawn from the font"):
            continue
        ys, xs = np.where(bright(texels))
        edge = factor // 2
        check(len(ys) > 0 and ys.min() >= edge and ys.max() < texels.shape[0] - edge
              and xs.min() >= edge and xs.max() < texels.shape[1] - edge,
              f"material {letter}: the lettering stays inside the box's outline "
              f"(rows {ys.min() / factor:.2f}..{(ys.max() + 1) / factor:.2f} of 7)")


BATTLE_PAGE = 0x17  # the battle page (448, 256), 4-bit
CLUT_CROSS = (220 << 6) | (976 >> 4)  # the L2 shortcut cross's labels and dots
CROSS_WORDS = {"ITEMS", "DEFENSE", "CHAIN"}  # Break Arts may be locked on the card's save
DOT = "\u2022"  # ui_labels.h's connector dot


def check_cross(game, work, shots):
    """The L2 shortcut cross: labels and dots from the font (frame-exact
    against the original), and the dot drawn alone as a disc."""
    game.call("input", buttons=["l2"], vsyncs=230)  # released after compare's frames
    game.run(200)
    step = game.value("vs_battle_shortcutHudAnimationStep")
    if not check(step != 10, f"cross: the L2 shortcut cross is open (animation step {step})"):
        return
    compare(game, work, "cross", shots, "cross", "bright")
    drawn = set(game.call("ui_text")["labels_drawn"])
    check(CROSS_WORDS <= drawn and DOT in drawn, f"cross: labels and dots drawn from the font ({sorted(drawn)})")
    texels = render(game, work, (BATTLE_PAGE, CLUT_CROSS, 192, 128, 197, 133), 8)
    if not check(texels is not None and texels.shape == (48, 48), "cross dot: drawn alone from the font"):
        game.run(150)
        return
    inside = bright(texels)
    drawn_px = texels != 0
    ys, xs = np.where(inside)
    oy, ox = np.where(drawn_px)
    # The original dot: lettering 2 x 2 at (194..195, 130..131) in a ring of outline, centred 3 PS1 pixels into
    # the box each way (24 texels at 8x); the disc's centre within half a PS1 pixel of it.
    cy, cx = ys.mean() + 0.5, xs.mean() + 0.5
    check(abs(cx - 24) <= 4 and abs(cy - 24) <= 4,
          f"cross dot: the disc is centred on the original dot ({cx / 8:.2f}, {cy / 8:.2f} of 6)")
    wide, tall = xs.max() - xs.min() + 1, ys.max() - ys.min() + 1
    check(abs(wide - tall) <= 1 and 12 <= wide <= 24,
          f"cross dot: round, about the original's 2 PS1 pixels across ({wide / 8:.2f} x {tall / 8:.2f})")
    sym = np.array_equal(inside, inside[::-1, :]) and np.array_equal(inside, inside[:, ::-1])
    check(sym, "cross dot: the disc is symmetric")
    check(oy.min() > 0 and ox.min() > 0 and oy.max() < 47 and ox.max() < 47 and (drawn_px & ~inside).any(),
          "cross dot: an outline around it, inside the 6 x 6 box")
    game.run(150)  # released: the cross closes


def launch(work, card, label, extra=None, checkpoint=None):
    settings = work / "settings.cfg"
    env = {"ROOD_OUT": str(work), "ROOD_SETTINGS": str(settings), **(extra or {})}
    if os.environ.get("ROOD_RENDERER") == "vulkan" and os.environ.get("VK_LAYER_PATH"):
        env.setdefault("ROOD_VK_VALIDATE", "1")
    kwargs = dict(socket_path=f"/tmp/rood-text-{os.getpid()}-{label}.sock", log=str(work / f"{label}.log"),
                  extra_env=env, card=str(card) if card else None, fast=True)
    # A test checkpoint (checkpoints.py): booted, or its validated save state.
    return launch_at(checkpoint, **kwargs) if checkpoint else Game.launch(**kwargs)


def log_clean(game, label):
    log = pathlib.Path(game.log).read_text(errors="replace")
    check("[crash]" not in log and "[gl] shader" not in log and "[vk] validation:" not in log
          and "[gl] link" not in log and "cannot load font" not in log,
          f"{label}: no crash, shader error, validation message or missing font")
    if "[vk] validation:" in log or "[crash]" in log:
        print("\n".join(line for line in log.splitlines() if "validation" in line or "crash" in line)[:4000])


def run_emotes(work, shots):
    """The emote bubbles, each kind, on the opening's actors."""
    game = launch(work, None, "emotes", checkpoint="first_bubble")
    try:
        game.call("graphics", interpolate=False, aa="off", ui_text_overlay="off", ui_text="original", ui_bubbles="original")
        game.run(200)
        game.store_data("vs_battle_actorMarkersHidden", bytes(2))  # (the scene keeps them off)
        before = game.call("ui_bubbles")["emotes"]
        for kind in range(1, 8):
            game.store_data("vs_battle_actorMarkers", bytes([0] + [kind] * 15))
            game.call("graphics", ui_text="original", ui_bubbles="original")
            game.run(4)
            plain, info = redraw(game, work, "original", f"emote-{kind}-plain")
            if kind == 1:
                check(game.call("ui_bubbles")["emotes"] == before,
                      f"emotes: nothing drawn again while ui_text and ui_bubbles are original ({before})")
            game.call("graphics", ui_text="font", ui_bubbles="vector")
            game.call("ui_upscale", mask=str(work / "mask.pgm"))  # clear
            game.run(4)
            game.call("ui_upscale", mask=str(work / "mask.pgm"))
            mask = np.asarray(Image.open(work / "mask.pgm")) > 0
            game.call("graphics", ui_bubbles="vector")
            drawn, _ = redraw(game, work, "font", f"emote-{kind}")
            game.call("graphics", ui_bubbles="original")
            again, _ = redraw(game, work, "original", f"emote-{kind}-again")
            scale = drawn.shape[1] // 1024
            big = np.repeat(np.repeat(ndimage.binary_dilation(mask, iterations=1), scale, 0), scale, 1)
            diff = np.any(drawn != again, axis=2)
            check(diff.any() and not (diff & ~big).any(),
                  f"emotes {kind}: shapes and fonts change only the regions drawn from them ({int(diff.sum())} pixels, "
                  f"{int((diff & ~big).sum())} outside)")
            x, y, w, h = info["area"]
            crop = (slice(y * scale, (y + h) * scale), slice(x * scale, (x + w) * scale))
            if shots:
                Image.fromarray(np.concatenate([again[crop], drawn[crop]], axis=1)).save(shots / f"emote-{kind}.png")
            del plain
        game.store_data("vs_battle_actorMarkers", bytes(16))
        after = game.call("ui_bubbles")["emotes"]
        check(after["balloons"] > before["balloons"] and after["dots"] > before["dots"]
              and after["marks"] > before["marks"], f"emotes: balloons, dots and marks drawn again ({after})")
    finally:
        game.close()
    log_clean(game, "emotes")


def run_bubble(work, shots):
    """New Game: the opening's first talk bubble."""
    (work / "settings.cfg").write_text("ui_text original\n")  # the default is font: the original path is checked from a start with it
    game = launch(work, None, "bubble", checkpoint="first_bubble")  # New Game, Circle, 2200 vsyncs
    try:
        g = game.call("graphics")
        check(g.get("ui_text") == "original", f"bubble: ui_text original from the settings file ({g.get('ui_text')})")
        check(g.get("ui_text_layout") == "line", f"bubble: default ui_text_layout line ({g.get('ui_text_layout')})")
        check(g.get("ui_text_bubble_align") == "centre",
              f"bubble: default ui_text_bubble_align centre ({g.get('ui_text_bubble_align')})")
        game.call("graphics", interpolate=False, aa="off", ui_text_overlay="off")  # SMAA would blend beyond the glyph boxes
        game.run(200)  # the duke's first line waits for a button
        s = game.call("ui_upscale")
        t = game.call("ui_text")
        check(s["lookups"] == 0 and t["regions"] == 0,
              f"bubble: while ui_text is original nothing uses the 2D atlas ({s['lookups']} lookups, "
              f"{t['regions']} font regions)")
        compare(game, work, "bubble", shots, "dialogue", "dark")
        compare_lines(game, work, "bubble", shots, "dialogue", "dark", "left")
        compare_lines(game, work, "bubble", shots, "dialogue", "dark", "centre")
        game.press("circle", vsyncs=3, settle=0)  # the next line ("Not yet, sir.") types out
        check_reveal(game, work, align="left")
        compare_lines(game, work, "bubble2", shots, "dialogue", "dark", "centre")
        compare_lines(game, work, "bubble2", shots, "dialogue", "dark", "left")
        game.press("circle", vsyncs=3, settle=0)  # and the next ("Put out the fires, ..."), centred
        check_reveal(game, work, frames=450, align="centre")
        styles = {st["name"]: st for st in game.call("ui_text")["styles"]}
        check(styles["dialogue"]["loaded"] is True, "bubble: the dialogue font is loaded")
    finally:
        game.close()
    log_clean(game, "bubble")


def run_save(work, card, shots):
    """The save room: HUD, then the in-game menu."""
    copy = work / "card.mcd"
    save_copy(card, copy)
    (work / "settings.cfg").write_text("ui_text original\n")  # the default is font: the original path is checked from a start with it
    game = launch(work, copy, "save", checkpoint="save_room")
    settings = work / "settings.cfg"
    try:
        game.call("graphics", interpolate=False, aa="off", ui_text_overlay="off")  # SMAA would blend beyond the glyph boxes
        if check(bool(game.state().get("player")), "save: in the save room"):
            s = game.call("ui_upscale")
            check(s["lookups"] == 0, f"save: ui_text original leaves 2D alone ({s['lookups']} lookups)")
            check(game.call("ui_text")["labels_drawn"] == [], "save: no label drawn from a font while original")
            compare(game, work, "hud", shots, "hud", "bright")
            drawn = game.call("ui_text")["labels_drawn"]
            check("HP" in drawn and "MP" in drawn, f"save: HUD labels drawn from the font ({drawn})")
            check_digits(game, work)
            check_digit_shapes(game, work)
            check_label_render(game, work)
            check_colon_render(game, work)
            check_material_render(game, work)
            check_cross(game, work, shots)
            game.press("triangle", vsyncs=3, settle=60)
            game.press("circle", vsyncs=3, settle=60)
            game.press("circle", vsyncs=3, settle=60)  # Battle Abilities > Chain Abilities (information box)
            compare(game, work, "menu", shots, "menu", "bright")
            compare_lines(game, work, "menu", shots, "menu", "bright", "centre")  # (menus stay left)
            drawn = game.call("ui_text")["labels_drawn"]
            check("MENU" in drawn and "INFORMATION" in drawn, f"save: menu labels drawn from the font ({drawn})")
            styles = {st["name"]: st for st in game.call("ui_text")["styles"]}
            check(all(styles[n]["loaded"] is True for n in ("menu", "info", "digits")),
                  "save: menu, info and digits fonts are loaded")
        # A style override (RPC ui_text, as the settings keys) applies.
        before = game.call("ui_text")["styles"][1]["stretch"]
        after = game.call("ui_text", style="menu", stretch=before + 0.1)["styles"][1]["stretch"]
        check(abs(after - before - 0.1) < 1e-6, f"save: ui_text style override ({before} -> {after})")
        game.call("ui_text", style="menu", stretch=before)
        # Every limit of the line layout is a setting: shown (RPC ui_text), settable, saved where it differs, with these defaults.
        limits = {"line_slack": -1.0, "min_gap": 0.5, "box_margin": 1.0, "unboxed_room": 4.0, "align_tolerance": 1.5, "align_edge": 8.0}
        shown = game.call("ui_text")["tunables"]
        check(all(abs(shown.get(k, 99) - v) < 1e-6 for k, v in limits.items()), f"save: the line layout's limits and their defaults {limits} ({ {k: shown.get(k) for k in limits} })")
        game.call("ui_text", **{k: v + 1.0 for k, v in limits.items()})
        game.call("settings", action="save")
        text = settings.read_text()
        check(all(f"ui_text_{k} {v + 1.0:g}" in text for k, v in limits.items()), "save: the line layout's limits saved where they differ")
        game.call("ui_text", **limits)
        game.call("settings", action="save")
        check(not any(f"ui_text_{k} " in settings.read_text() for k in limits), "save: ... and not saved at their defaults")
        # Settings persist (only the option; the style is back to its default).
        game.call("graphics", ui_text="original")  # (font is the default: only the other value is written)
        game.call("settings", action="save")
        text = settings.read_text()
        check("ui_text original" in text and "ui_text_menu_stretch" not in text, "save: ui_text saved")
        game.call("graphics", ui_text="font")
        game.call("settings", action="load")
        check(game.call("graphics")["ui_text"] == "original", "save: ui_text loads back")
        game.call("graphics", ui_text_layout="glyph")
        game.call("settings", action="save")
        check("ui_text_layout glyph" in settings.read_text(), "save: ui_text_layout saved")
        game.call("graphics", ui_text_layout="line")
        game.call("settings", action="load")
        check(game.call("graphics")["ui_text_layout"] == "glyph", "save: ui_text_layout loads back")
        game.call("graphics", ui_text_layout="line", ui_text_bubble_align="left")
        game.call("settings", action="save")
        check("ui_text_bubble_align left" in settings.read_text(), "save: ui_text_bubble_align saved")
        game.call("graphics", ui_text_bubble_align="centre")
        game.call("settings", action="load")
        check(game.call("graphics")["ui_text_bubble_align"] == "left", "save: ui_text_bubble_align loads back")
        check(game.call("ui_text", bubble_align="centre")["bubble_align"] == "centre",
              "save: RPC ui_text bubble_align sets it")
        game.call("graphics", ui_text="original")
        game.run(4)
    finally:
        game.close()
    log_clean(game, "save")


# ---- HUD typography (settings ui_text_<style>_<field>; ui_text.c status words, labels, popups) ----

PTR = 8 if os.environ.get("ROOD_ARCH") == "64" else 4  # host pointers (the label pool)
LABEL_SIZE = 24  # D_800F1BAC_t
# Battle popups' regions as the game draws them (BATTLE.PRG): the status changes' words (vs_battle_drawActorStatusLabel,
# vs_battle_labelCaptionRects: x, y, w; 12 rows, battle page, CLUT (976, 220)), a stat change's word, sign and digits
# (vs_battle_drawValueLabelCaption, vs_battle_drawActorValueLabel), the equipment class words and small digits (vs_battle_drawEquipmentStatChange).
POPUP_WORDS = [(0, 64, 24), (24, 64, 20), (44, 64, 24), (224, 64, 16), (212, 76, 32), (68, 64, 40), (108, 64, 30),
               (138, 64, 50), (188, 64, 36), (0, 76, 52), (52, 76, 30), (144, 88, 58), (120, 76, 60), (180, 76, 30),
               (104, 88, 32), (0, 88, 16), (20, 88, 20), (40, 88, 30), (72, 88, 32), (102, 76, 16), (220, 100, 18),
               (152, 52, 28), (180, 52, 40), (220, 52, 30), (216, 28, 28)]
CLASS_WORDS = [(72, 160, 32), (76, 168, 28), (78, 176, 26), (78, 184, 26), (82, 192, 22), (82, 200, 22),
               (82, 208, 22), (104, 160, 28), (104, 168, 26), (104, 176, 30), (104, 184, 36), (104, 192, 32),
               (104, 200, 18), (144, 160, 30), (144, 168, 14), (144, 176, 18), (144, 184, 26), (144, 192, 26),
               (144, 200, 22), (144, 208, 36)]
CLUT_POPUP = (220 << 6) | (976 >> 4)
CLUT_CLASSES = (223 << 6) | (848 >> 4)
CLUT_INFO = (223 << 6) | (864 >> 4)


def popup_regions():
    """Every popup region: (name, page, CLUT, u0, v0, u1, v1)."""
    out = [(f"word {u},{v}", BATTLE_PAGE, CLUT_POPUP, u, v, u + w - 1, v + 11) for u, v, w in POPUP_WORDS]
    out += [(f"class {u},{v}", UI_PAGE, CLUT_CLASSES, u, v, u + w - 1, v + 7) for u, v, w in CLASS_WORDS]
    out += [(f"sign {u}", UI_PAGE, CLUT_INFO, u, 76, u + 7, 85) for u in (154, 162)]
    out += [(f"popup digit {d}", UI_PAGE, CLUT_DIGITS, 64 + 8 * d, 0, 71 + 8 * d, 11) for d in range(10)]
    out += [(f"small digit {d}", UI_PAGE, CLUT_DIGITS, 6 * d, 0, 6 * d + 5, 9) for d in range(10)]
    return out


def check_popup_edges(game, work):
    """Buff and stat popups (STR -up, Paralysis, STR +1, WEAPON HUMAN +1, ...): each region drawn from the font
    alone (RPC ui_text render, 8 texels a PS1 pixel, every texel with any coverage) has no ink in its first or
    last column or row: the text, its outline and that outline's anti-aliased edge stay inside the box the game
    draws it in, nothing is cut at its edges."""
    drawn, cut = 0, []
    for name, page, clut, u0, v0, u1, v1 in popup_regions():
        path = work / "edge.raw"
        reply = game.call("ui_text", render=[page, clut, u0, v0, u1, v1], factor=8, path=str(path))["render"]
        if not reply["ok"]:
            continue
        texels = np.fromfile(path, "<u2").reshape(reply["h"], reply["w"])
        path.unlink()
        drawn += 1
        edges = {"left": texels[:, 0], "right": texels[:, -1], "top": texels[0], "bottom": texels[-1]}
        touched = [k for k, e in edges.items() if (e != 0).any()]
        if touched:
            cut.append(f"{name} ({', '.join(touched)})")
    check(drawn >= 40, f"popups: {drawn} popup regions drawn from the font")
    check(not cut, f"popups: no ink at any region's edges ({len(cut)} cut: {cut[:8]})")


def label(kind, actor=0, a=0, frame=10, c=0, e=0, text=b"", wait=-1):
    """A D_800F1BAC_t record (BATTLE.PRG's popups): kind 4 timing words (c: TOO FAST!, FAST!, -, SLOW!, TOO
    SLOW!), 5 the chain count (c chains), 1 a number (e >= 3: a stat change)."""
    return struct.pack("<hhhhBBBBHBBhh4s", 0, 0, 0, wait, kind, actor, a, frame, c, e, len(text), 0, 0,
                       text.ljust(4, b"\0"))


class Popups:
    """The battle popups' pool (vs_battle_floatingLabels): records written as the game would add them."""

    def __init__(self, game):
        self.g = game
        self.pool = "vs_battle_floatingLabels[0]"

    def set(self, *records):
        self.g.store_data(self.pool, b"".join(records))
        self.g.store_data("vs_battle_floatingLabelCount", struct.pack("<h", len(records)))

    def show(self, *records, vsyncs=3):
        for _ in range(vsyncs):  # (each vsync: the records as written, drawn in the next frame)
            self.set(*records)
            self.g.run(1)

    def show_in_both_buffers(self, *records):
        """The records shown until their status words are drawn (RPC ui_text status_glyphs counts them: popups written fresh, as after
        the settings file's poll they are, are first drawn in the third game frame after), then until both game buffers are redrawn."""
        glyphs = self.g.call("ui_text")["status_glyphs"]

        def words():
            if self.g.call("ui_text")["status_glyphs"] > glyphs:
                return True
            self.set(*records)
            return False

        self.g.until(words, step=1, guard=60, what="the status words drawn")
        target = self.g.status()["battle_frame"] + 2

        def drawn():
            if self.g.status()["battle_frame"] >= target:
                return True
            self.set(*records)
            return False

        self.g.until(drawn, step=1, guard=60, what="both game buffers redrawn")

    def clear(self):
        self.g.store("vs_battle_floatingLabelCount", 0)
        self.g.run(2)


def status_words(game):
    words = {}
    for s in game.call("ui_text")["status"]:  # (newest first)
        words.setdefault(s["text"], s)
    return words


def status_style(game):
    return {st["name"]: st for st in game.call("ui_text")["styles"]}["status"]


def reloaded_style(game):
    """The status style once the game has looked at the settings file again (its twice-a-second
    poll, waited for by RPC status polls.files instead of guessed): exactly what the file says."""
    game.wait_polled("files")
    return status_style(game)


def word_box(image, scale, status, pad=2):
    """A status word's laid-out extent in a picture of the game's 320 x 240 (scale: window pixels per PS1 pixel)."""
    x0, y0, x1, y1 = status["extent"]
    bx, by = status["x"], status["y"]
    return (slice(max(int((by + y0 - pad) * scale), 0), int((by + y1 + pad) * scale)),
            slice(max(int((bx + x0 - pad) * scale), 0), int((bx + x1 + pad) * scale)))


def check_status_words(game, work, settings, shots):
    """The battle's status words (SLOW!, 3 CHAINS: ui_text.c pc_text_status) in their own style, and its
    settings changed live (the settings file re-read): an edit changes the drawing without a restart."""
    pop = Popups(game)
    slow, chains = label(4, c=3, frame=10), label(5, c=3, frame=10)
    styles = {st["name"]: st for st in game.call("ui_text")["styles"]}
    st, lab = styles["status"], styles["labels"]
    check(st["font"] == lab["font"] and st["stretch"] == lab["stretch"] and st["stroke"] == lab["stroke"]
          and st["outline"] == 1, f"status: the HUD labels' typography by default ({st['font']}, stretch "
                                  f"{st['stretch']}, stroke {st['stroke']}; labels {lab['font']}, {lab['stretch']})")
    game.call("graphics", ui_text="original")
    pop.show(slow, chains)
    check(not status_words(game) and game.call("ui_text")["status_glyphs"] == 0,
          "status: ui_text original sets nothing")
    original = np.asarray(Image.open(game.present_screenshot(work / "status-original.png")).convert("RGB")).astype(int)
    game.call("graphics", ui_text="font")
    pop.show(slow, chains)
    words = status_words(game)
    if not check("SLOW!" in words and "3 CHAINS" in words, f"status: SLOW! and 3 CHAINS set as words ({list(words)})"):
        return
    before = game.call("ui_text")["status_glyphs"]
    pop.show(slow, chains)
    check(game.call("ui_text")["status_glyphs"] > before, "status: their glyphs drawn from the status style")
    font = np.asarray(Image.open(game.present_screenshot(work / "status-font.png")).convert("RGB")).astype(int)
    scale = font.shape[1] / 320
    for text, w in words.items():
        o0, oy0, o1, oy1 = w["original"]
        x0, y0, x1, y1 = w["extent"]
        centre = abs((o0 + o1) - (x0 + x1)) / 2
        check(centre <= 0.75, f"status {text}: centred where the game centres it ({centre:.2f} PS1 pixels off)")
        check(0.85 <= (y1 - y0) / (oy1 - oy0) <= 1.4,
              f"status {text}: the original's cap height at size 1 ({y1 - y0:.1f} vs {oy1 - oy0:.1f} PS1 pixels)")
        box = word_box(font, scale, w)
        diff = np.any(np.abs(font[box] - original[box]) > 24, axis=2)
        check(diff.mean() > 0.05, f"status {text}: the picture changes there ({diff.mean():.2f} of the word's box)")
    if shots:
        Image.fromarray(np.concatenate([original, font], axis=1).astype(np.uint8)).save(shots / "status-words.png")
    # Live: the settings file edited while the game runs (bigger, wider apart), then the defaults again.
    settings.write_text("ui_text font\nui_text_status_size 1.5\nui_text_status_tracking 0.12\n")
    st = reloaded_style(game)
    check(abs(st["size"] - 1.5) < 1e-6 and abs(st["tracking"] - 0.12) < 1e-6,
          f"settings: the status style takes the settings file's values without a restart ({st})")
    # Layout is reported when the back buffer is drawn. Wait for the next
    # game frame as well so the presented picture uses the edited drawing.
    pop.show_in_both_buffers(slow, chains)
    game.wait_presents()
    bigger = status_words(game)
    big = np.asarray(Image.open(game.present_screenshot(work / "status-big.png")).convert("RGB")).astype(int)
    if check("SLOW!" in bigger, "settings: SLOW! set again"):
        a, b = words["SLOW!"]["extent"], bigger["SLOW!"]["extent"]
        tall, wide = (b[3] - b[1]) / (a[3] - a[1]), (b[2] - b[0]) / (a[2] - a[0])
        check(1.35 <= tall <= 1.65 and wide > tall, f"settings: SLOW! drawn 1.5 times as tall ({tall:.2f}) and wider "
                                                     f"apart ({wide:.2f} as wide)")
        box = word_box(big, scale, bigger["SLOW!"])
        diff = np.any(np.abs(big[box] - font[box]) > 24, axis=2)
        check(diff.mean() > 0.05, f"settings: the edit changes the picture ({diff.mean():.2f} of the word's box)")
    if shots:
        Image.fromarray(np.concatenate([font, big], axis=1).astype(np.uint8)).save(shots / "status-settings.png")
    settings.write_text("ui_text font\nui_text_status_size 1\nui_text_status_tracking 0.02\n")
    st = reloaded_style(game)
    check(abs(st["size"] - 1.0) < 1e-6, f"settings: back to the defaults ({st['size']})")
    check_status_phrases(game)
    # RPC ui_text sets a style's field as the settings key does.
    game.call("ui_text", style="status", stroke=1.5)
    check(abs(status_style(game)["stroke"] - 1.5) < 1e-6, "settings: RPC ui_text sets the status stroke")
    game.call("ui_text", style="status", stroke=1)
    pop.clear()


PHRASES = {3: "RIGHT ON!", 5: "WELL TIMED!"}  # success variants the game prints as two words (rood.dev.show)


def check_status_phrases(game):
    """Two-word status words (the game's spawner through RPC hud show: RIGHT ON!, WELL TIMED! at x 5, TOO
    SLOW!): the game pads the words with narrow blanks (three), set as one space of the font's (ui_text_word_space)
    so the words read as one phrase (laid out no wider than 1.15 of the original's ink at size 1), and kept on
    the 320-pixel screen with their outline at size 1 and at size 1.6 (wider than the screen's left margin
    allows centred on the game's place)."""
    def phrase(args):
        game.call("hud", action="clear")
        game.call("hud", action="show", kind="status", **args)
        game.run(6)
        return status_words(game)

    shows = [({"timing": "success", "variant": v}, t) for v, t in PHRASES.items()] + [({"timing": "too_slow"}, "TOO SLOW!")]
    for size in (1.0, 1.6):
        game.call("ui_text", style="status", size=size)
        for args, text in shows:
            words = phrase(args)
            w = words.get(text)
            if not check(w is not None, f"status {text} (size {size}): set as one phrase, one space ({list(words)})"):
                continue
            x0, x1, o0, o1 = w["extent"][0], w["extent"][2], w["original"][0], w["original"][2]
            if size == 1.0:
                check((x1 - x0) / (o1 - o0) <= 1.15, f"status {text}: the words a space apart, laid out "
                                                     f"{(x1 - x0) / (o1 - o0):.2f} of the original's width")
            check(w["x"] + x0 >= 1 and w["x"] + x1 <= 319,
                  f"status {text} (size {size}): on the screen with its outline ({w['x'] + x0:.1f}..{w['x'] + x1:.1f})")
    game.call("ui_text", style="status", size=1.0)
    game.call("hud", action="clear")


def check_travel_prompt(game, work, shots):
    """The Travel prompt (fast_travel_prompt.cpp, modern UI): over the picture like the HUD's words, in the HUD
    labels' font with an outline and no plate (qol_fast_travel_prompt_backdrop 0); backdrop 1 puts the plate
    back; the classic look draws none."""
    ft = game.call("fast_travel")
    if not check(not ft["why"], f"prompt: travel offered on the save room's Circle ('{ft['why']}')"):
        return
    game.call("button_prompts", button_prompts="auto")
    game.call("button_prompts", device="playstation", variant=4)

    def frames(vsyncs=20):
        n = game.call("fast_travel")["prompt_drawn"]
        game.run(vsyncs)
        return game.call("fast_travel")["prompt_drawn"] - n

    game.call("ui_menu", modern=False)
    check(frames() == 0, "prompt: the classic look draws none")
    game.call("ui_menu", modern=True)
    check(frames() > 0, "prompt: drawn with the modern UI")
    ft = game.call("fast_travel")
    check(ft["prompt_backdrop"] is False, "prompt: no backdrop by default (qol_fast_travel_prompt_backdrop 0)")
    check(ft["prompt_stroke"] > 0, f"prompt: outlined ({ft['prompt_stroke']:.1f} px)")
    check(ft["prompt_font"] == "labels", f"prompt: in the HUD labels' font ({ft['prompt_font']})")

    def shots_of(name):
        """The picture with the prompt and without it (the same frame otherwise), and the prompt's box."""
        game.call("fast_travel", set={"prompt": True})
        game.run(6)
        on = np.asarray(Image.open(game.present_screenshot(work / f"prompt-{name}.png")).convert("RGB")).astype(int)
        box = [int(round(v)) for v in game.call("fast_travel")["prompt_box"]]
        game.call("fast_travel", set={"prompt": False})
        game.run(6)
        off = np.asarray(Image.open(game.present_screenshot(work / f"prompt-{name}-off.png")).convert("RGB")).astype(int)
        game.call("fast_travel", set={"prompt": True})
        x0, y0, x1, y1 = box
        if shots:
            Image.fromarray(on[max(y0 - 20, 0):y1 + 20, max(x0 - 20, 0):x1 + 20].astype(np.uint8)).save(
                shots / f"prompt-{name}.png")
        return on[y0:y1, x0:x1], off[y0:y1, x0:x1]

    def changed(on, off):
        return np.any(np.abs(on - off) > 12, axis=2)

    on, off = shots_of("bare")
    bare = float(changed(on, off).mean()) if on.size else 0.0
    check(0.05 < bare < 0.8, f"prompt: drawn over the picture, no plate ({bare:.2f} of its box changes)")
    game.call("fast_travel", set={"prompt_backdrop": True})
    # The plate is the menus' panel colour (the theme's, tinted per area), so where the room behind is
    # already within a few levels of it (a dark corner) the plate changes nothing: measured against that
    # known colour, not as a share of the whole box (which follows the room's lighting). The plate covers
    # the box: every pixel the panel colour would change, it changes; its margins are the panel colour.
    panel = np.array(list(bytes.fromhex(game.call("ui_menu")["theme"]["panel"][1:7])))
    on, off = shots_of("plate")
    k = game.call("fast_travel")["picture"][3] / 720
    pad = int(12 * k)  # qol_fast_travel_prompt_pad_x (12 layout units)
    visible = np.any(np.abs(off - panel) > 12, axis=2)  # where the room differs from the panel colour
    covered = float(changed(on, off)[visible].mean()) if visible.mean() > 0.1 else 0.0
    margin = on[3:-3, 3:pad - 4] if on.shape[0] > 6 and pad > 7 else on[:0]  # left of the icon's outline
    edge = float(np.median(np.abs(margin - panel).max(axis=2))) if margin.size else 255.0
    check(covered > 0.95 and covered > bare + 0.3 and edge <= 3
          and game.call("fast_travel")["prompt_backdrop"] is True,
          f"prompt: qol_fast_travel_prompt_backdrop 1 draws the plate ({covered:.2f} of the box's "
          f"{visible.mean():.2f} that differs from the panel colour {panel.tolist()} changes; its margin "
          f"{edge:.0f} levels from it)")
    game.call("fast_travel", set={"prompt_backdrop": False})
    game.call("ui_menu", modern=False)


def run_hud(work, card, shots):
    """The save room: the battle's popups and status words, the Travel prompt; settings changed live."""
    copy = work / "card.mcd"
    save_copy(card, copy)
    settings = work / "settings.cfg"
    game = launch(work, copy, "hud", {"ROOD_WINDOW": "960x720"}, checkpoint="save_room")
    try:
        game.call("graphics", interpolate=False, aa="off", ui_text_overlay="off", ui_text="font")
        game.run(4)
        check_popup_edges(game, work)
        check_status_words(game, work, settings, shots)
        check_travel_prompt(game, work, shots)
        game.call("graphics", ui_text="original")
        game.run(4)
    finally:
        game.close()
        settings.unlink(missing_ok=True)
    log_clean(game, "hud")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--card", type=pathlib.Path, default=default_save())
    parser.add_argument("--shots", type=pathlib.Path)
    parser.add_argument("--parts", help="only these, comma separated: bubble, emotes, hud, save, screens, overlay")
    args = parser.parse_args()
    card = args.card if args.card and args.card.exists() else None
    if args.shots:
        args.shots.mkdir(parents=True, exist_ok=True)
    work = OUT / "ui-text"
    work.mkdir(parents=True, exist_ok=True)
    (work / "settings.cfg").unlink(missing_ok=True)
    parts = set(args.parts.split(",")) if args.parts else {"bubble", "emotes", "hud", "save", "screens", "overlay"}
    if "bubble" in parts:
        run_bubble(work, args.shots)
    if "emotes" in parts:
        run_emotes(work, args.shots)
    if card:
        if "hud" in parts:
            run_hud(work, card, args.shots)
        if "save" in parts:
            run_save(work, card, args.shots)
        if "screens" in parts:
            run_screens(work, card, args.shots)
        if "overlay" in parts:
            run_overlay(work, card, args.shots)
    else:
        print("note: no memory card: the talk bubble only")
    if failures:
        print(f"{len(failures)} check(s) failed")
        return 1
    print("PASS: ui_text_smoke")
    return 0


if __name__ == "__main__":
    sys.exit(main())
