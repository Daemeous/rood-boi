#!/usr/bin/env python3
"""In the upgraded typography every glyph of a run of text in one palette is drawn in one full colour (pc/src/ui_text.c body_index):
its style's letters' body index of the CLUT, not the highest index its own original happens to use.

    python3 pc/tests/ui_text_body_colour_smoke.py [--card pc/build/test-saves] [--out DIR]

A thin letter's pixel original (i, l, t, f, the comma, the full stop) never reaches the index the letters' bodies use, and drawn up to its
own highest it was dimmer than the letters beside it: in "Assign Abilities to the ○, △, and □ buttons." most letters were 230, every
i and l 197, the full stop 214 and the button icons (the ramp's top) 255; "ABILITIES" in the menu rows had pale I's.

With ui_text font (sdf fields), the frame drawn again by the renderer (RPC ui_upscale redraw: the picture, at a 4x internal
resolution) and each laid-out glyph's peak colour measured in it, at the middle of its drawn ink's rows (the line report's rows),
clear of its neighbours:
 - Battle Abilities: its help's two lines (letters, the full stop, the commas and the ○ △ □ icons) and its menu rows (BATTLE / CHAIN /
   DEFENSE ABILITIES): every glyph of a line of one colour family has one peak colour, within PEAK_SPREAD of a straight line fitted
   along it (the rows' own fades from one end to the other are the game's: BATTLE ABILITIES keeps its);
 - the Quick Manual's Basic Controls page with "R2 button -Walk ...": the white letters one peak, the yellow word one peak, the two
   different (a coloured word stays coloured);
 - the Quick Manual's page's other lines (its headers in their bands among them): one peak colour each;
 - the opening's first talk bubble (the dialogue style, dark letters on the light bubble): its letters one darkest colour.
And ui_text original draws the same picture with the setting changed and back (the game's own glyphs, none of this)."""
import argparse
import json
import os
import pathlib
import struct
import sys

import numpy as np
from PIL import Image

os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402

failures = []
SCALE = 4          # the internal resolution (ROOD_SCALE): a thin stem a few pixels wide
PEAK_SPREAD = 8    # the most two glyphs' peaks of one colour differ (0..255): rounding and sampling, not a different index


def check(ok, what):
    print(("ok:   " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def frame(game, work, name):
    """The newest frame: the renderer's picture of it (VRAM, SCALE pixels a VRAM pixel) and its laid-out lines."""
    path = work / f"{name}.lines.json"
    game.call("ui_text", lines=str(path))
    lines = json.loads(path.read_text())["lines"]
    shot = work / f"{name}.ppm"
    info = game.call("ui_upscale", redraw=str(shot))
    image = np.asarray(Image.open(shot).convert("RGB")).astype(int)
    Image.fromarray(image.astype(np.uint8)).save(work / f"{name}.png")
    shot.unlink()
    return image, image.shape[1] // 1024, info["area"], lines


def text(line):
    return "".join(chr(g["c"]) for g in sorted(line["glyphs"], key=lambda g: g["x"]))


def peaks(image, scale, area, line, dark=False):
    """Each glyph of `line` with drawn ink in the displayed area: (character, x, the colour of its peak). The peak is the brightest
    pixel (dark: the darkest, dark letters on a light bubble) of its ink's rows, a quarter of a game pixel in from their ends (clear of
    its neighbours)."""
    out = []
    x0, y0, w, h = area
    for g in sorted(line["glyphs"], key=lambda g: g["x"]):
        best = None
        for y, a, b in g.get("rows") or []:
            if not (x0 <= a and b <= x0 + w and y0 <= y < y0 + h) or b - a < 0.75:
                continue
            row = image[int(y * scale), int(np.ceil((a + 0.25) * scale)):int(np.floor((b - 0.25) * scale)) + 1]
            if len(row):
                p = row[row.min(axis=1).argmin()] if dark else row[row.max(axis=1).argmax()]
                if best is None or (p.min() < best.min() if dark else p.max() > best.max()):
                    best = p
        if best is not None:
            out.append((chr(g["c"]), g["x"], tuple(int(v) for v in best)))
    return out


def family(rgb, dark=False):
    """A colour's family: "neutral" (white, grey, a pale tint), else its hue in sixths ("hue0" red, "hue1" yellow, ...)."""
    top, low = max(rgb), min(rgb)
    if dark or top == 0 or (top - low) / top < 0.35:
        return "neutral"
    r, g, b = (v / top for v in rgb)
    import colorsys
    return f"hue{int(colorsys.rgb_to_hsv(r, g, b)[0] * 6 + 0.5) % 6}"


def one_peak(name, glyphs, dark=False):
    """Every glyph of a colour family has one peak colour: each channel within PEAK_SPREAD of the line's colour where the glyph is (a
    straight line fitted across it by x: a row's own fade from one end to the other is the game's, a glyph off it is not). The
    families found (-> their brightest, dark: darkest, colour)."""
    groups = {}
    for c, x, rgb in glyphs:
        groups.setdefault(family(rgb, dark), []).append((c, x, rgb))
    for key, members in groups.items():
        if len(members) < 3:
            continue
        xs = np.array([m[1] for m in members], float)
        worst, off = 0.0, []
        for k in range(3):
            v = np.array([m[2][k] for m in members], float)
            kept = v < 255  # (a channel clipped at full is no measure: a row's fade runs into it)
            if kept.sum() < 3:
                continue
            fit = np.polyval(np.polyfit(xs[kept], v[kept], 1), xs[kept]) if np.ptp(xs[kept]) > 0 else np.full(kept.sum(), v[kept].mean())
            d = np.abs(v[kept] - fit)  # (how far each is from the line's colour where it is)
            worst = max(worst, float(d.max()))
            off += [members[i][0] for i in np.where(kept)[0][d > PEAK_SPREAD]]
        pick = min if dark else max
        colour = tuple(pick(m[2][j] for m in members) for j in range(3))
        check(worst <= PEAK_SPREAD, f"{name}: its {len(members)} glyphs of {key} drawn in one colour (about {colour}: the farthest "
                                    f"{worst:.0f} from the line's; off: {''.join(dict.fromkeys(off))!r})")
    return {k: (min if dark else max)(tuple(m[2]) for m in v) for k, v in groups.items()}


def launch(card, out, name, checkpoint="save_room"):
    card = card if checkpoint == "save_room" else None
    env = {"ROOD_WINDOW": "1280x720", "ROOD_SCALE": str(SCALE), "ROOD_GI": "0", "ROOD_OUT": os.environ.get("ROOD_OUT") or str(out)}
    g = launch_at(checkpoint, card=card, socket_path=f"/tmp/rood-colour-{name}-{os.getpid()}.sock", log=str(out / f"{name}.log"),
                  extra_env=env, fast=True)
    g.call("ui_menu", modern=False)
    g.call("graphics", ui_text="font", ui_text_layout="line", ui_text_field="sdf", interpolate=False, aa="off")
    return g


def abilities(card, out):
    """Battle Abilities: its help (letters, punctuation, the button icons) and its menu rows."""
    g = launch(card, out, "abilities")
    try:
        g.run(20)
        menu = lambda: g.value("vs_battle_menuState.currentMenu") & 0xFF
        for _ in range(5):
            if menu() != 0x3F:
                break
            g.press("triangle", vsyncs=3, settle=60)
        for _ in range(12):
            if g.value("vs_battle_submenuStates[0]") == 2:
                break
            g.press("down", vsyncs=3, settle=12)
        g.press("circle", vsyncs=3, settle=90)
        g.run(120)
        image, scale, area, lines = frame(g, out, "abilities")
        # ui_text original: the game's own glyphs, the same picture (of the help's box) whatever the upgraded typography would draw.
        g.call("graphics", ui_text="original")
        g.run(4)
        a, _, _, _ = frame(g, out, "abilities-original")
        g.call("graphics", ui_text="font")
        g.run(4)
        g.call("graphics", ui_text="original")
        g.run(4)
        b, _, _, _ = frame(g, out, "abilities-original-again")
    finally:
        g.close()
    help_lines = [ln for ln in lines if ln["style"] == "menu" and ("buttons." in text(ln) or "augment" in text(ln))]
    if help_lines:
        x0, y0, w, h = area
        top = int(max(min(ln["top"] for ln in help_lines) - 4, y0) * scale)
        box = (slice(top, int(min(y0 + h, top / scale + 40) * scale)), slice(int(x0 * scale), int((x0 + w) * scale)))
        check(np.array_equal(a[box], b[box]), "abilities, ui_text original: the help's box the same picture with the upgraded "
                                              "typography drawn between")
    rows = [ln for ln in lines if ln["style"] == "menu" and text(ln).endswith("ABILITIES")]
    check(len(help_lines) == 2, f"abilities: the help's two lines are laid out ({[text(ln) for ln in help_lines]})")
    check(len(rows) >= 3, f"abilities: the menu rows are laid out ({[text(ln) for ln in rows]})")
    for ln in help_lines + rows:
        glyphs = peaks(image, scale, area, ln)
        check(len(glyphs) >= len(ln["glyphs"]) - 1, f"abilities {text(ln)!r}: its glyphs measured ({len(glyphs)} of {len(ln['glyphs'])})")
        one_peak(f"abilities {text(ln)!r}", glyphs)
    fade = next((ln for ln in rows if text(ln) == "BATTLEABILITIES"), None)
    if check(fade is not None, "abilities: the BATTLE ABILITIES row is laid out"):
        reds = [rgb[0] for _, _, rgb in peaks(image, scale, area, fade)]
        check(len(reds) > 2 and reds[0] - reds[-1] >= PEAK_SPREAD, f"abilities BATTLE ABILITIES: its own fade along the row kept (red {reds})")
    if len(help_lines) == 2:  # (the two help lines: one palette)
        one_peak("abilities: the help's two lines", [x for ln in help_lines for x in peaks(image, scale, area, ln)])


def manual(card, out):
    """The Quick Manual's Basic Controls: a page with a yellow word among white letters."""
    g = launch(card, out, "manual")
    section = "rood_ovl_menu_menue_prg"

    def menue(name):
        return struct.unpack("<i", g.data(f"{section}:{name}", 4))[0]

    def wait(ready, vsyncs=600):
        for _ in range(vsyncs // 2):
            if ready():
                return True
            g.run(2)
        return ready()

    def walk_line(lines):
        return next((ln for ln in lines if "button" in text(ln) and "Walk" in text(ln)), None)

    try:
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
            return
        g.run(30)
        g.press("circle", vsyncs=3, settle=10)  # (topic 0, Basic Controls)
        if not check(wait(lambda: menue("_showMenuState") == 5), "manual: Basic Controls is open"):
            return
        found = None
        for _ in range(240):  # (a line at a time to "R2 button -Walk", then a few more: well inside the page)
            path = out / "find.json"
            g.call("ui_text", lines=str(path))
            if walk_line(json.loads(path.read_text())["lines"]):
                break
            g.press("down", vsyncs=3, settle=6)
        for _ in range(3):
            g.press("down", vsyncs=3, settle=6)
        g.run(40)
        image, scale, area, lines = frame(g, out, "manual")
        found = walk_line(lines)
    finally:
        g.close()
    if not check(found is not None, "manual: the page with \"R2 button -Walk\" is laid out"):
        return
    colours = one_peak(f"manual {text(found)!r}", peaks(image, scale, area, found))
    check("neutral" in colours and "hue1" in colours and colours["neutral"] != colours["hue1"],
          f"manual {text(found)!r}: its white letters and its yellow word keep their colours ({colours})")
    for ln in lines:  # (each line of the page: one palette)
        if ln is not found and ln["style"] == "menu" and len(ln["glyphs"]) >= 3:
            one_peak(f"manual {text(ln)!r}", peaks(image, scale, area, ln))


def dialogue(card, out):
    """The opening's first talk bubble: the dialogue style's letters."""
    g = launch(card, out, "dialogue", checkpoint="first_bubble")
    try:
        g.call("graphics", ui_bubbles="original")
        g.run(200)
        image, scale, area, lines = frame(g, out, "dialogue")
    finally:
        g.close()
    talk = [ln for ln in lines if ln["style"] == "dialogue" and ln["glyphs"]]
    if not check(bool(talk), f"dialogue: the bubble's lines are laid out ({len(talk)})"):
        return
    one_peak("dialogue: the bubble's lines", [x for ln in talk for x in peaks(image, scale, area, ln, dark=True)], dark=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--card", type=pathlib.Path, default=default_save())
    parser.add_argument("--out", type=pathlib.Path, default=OUT / "ui_text_body_colour")
    args = parser.parse_args()
    out = args.out
    out.mkdir(parents=True, exist_ok=True)
    card = out / "saves"
    save_copy(args.card, card)
    abilities(card, out)
    manual(card, out)
    dialogue(card, out)
    print("FAIL" if failures else "PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
