#!/usr/bin/env python3
"""ui_text's line layout keeps the columns the game pads its lists into (pc/src/ui_text.c, "columns").

    python3 pc/tests/ui_text_columns_smoke.py [--card pc/build/test-saves] [--out DIR]

The magic class list (MENU0: "WARLOCK   (ATT)", "SHAMAN    (REC)", "SORCERER  (AID)", "ENCHANTER (AFF)") is one string a row
with its names padded by spaces so that "(" starts every row at one column. A segment of the line layout starts after a gap of more
than three spaces only: SHAMAN's "(REC)" stayed at its column while SORCERER's and ENCHANTER's, one or two spaces off the name,
were set after the name in the font's advances and drifted left of it.

Checks (the line layout, the font, on the original Magic menu):
 - the game's own "(" of the rows start at one x (the list is padded to a column: the premise);
 - the laid-out "(" of every row starts at one x (within half a pixel), whatever the name before it;
 - a list with no column in it (the spell list after it) keeps its layout: no segment of it starts at a "(" it has not got.

And a page scrolling is not a list (the Quick Manual's Basic Controls, "Shortcuts to Magic"): its padded row "SORCERER [] [] WARLOCK",
drawn a line higher each step of the scroll, was recorded at every height it was drawn at in the last frames and counted as that many
rows of a list, which made "class" in "Open menus for each class of magic." (at WARLOCK's offset in its row) start a column: a hole
the width of the game's cells before it for the frames after each step. Checked every frame of three steps of the scroll: the gap
before "class" is a word space of its line."""
import argparse
import json
import re
import os
import pathlib
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from test_saves import default_save  # noqa: E402
import menu0_levelled_smoke as m  # noqa: E402

failures = []


def check(ok, what):
    print(("ok:   " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def rows(game, work):
    path = work / "lines.json"
    game.call("ui_text", lines=str(path))
    report = json.loads(path.read_text())
    path.unlink()
    return [line for line in report["lines"] if line["style"] == "menu"]


def parens(lines):
    """Per row with a "(": the game's x of it and the laid-out ink's left edge (PS1 pixels), and the row's text."""
    out = []
    for line in lines:
        glyphs = sorted(line["glyphs"], key=lambda g: g["x"])
        text = "".join(chr(g["c"]) for g in glyphs)
        if not re.fullmatch(r"[A-Z]+\([A-Z]{3}\)", text):
            continue  # (the class rows: not the help line)
        first = min((r[1] for g in glyphs for r in g["rows"]), default=None)
        for g in glyphs:
            if g["c"] == ord("(") and g["rows"]:
                out.append((g["x"], min(r[1] for r in g["rows"]), text, first))
                break
    return out


def word_gaps(line):
    """A line's glyphs by x, and its gaps between words (where the game's cells skip one or more): (the glyph after it, the ink gap)."""
    glyphs = sorted((g for g in line["glyphs"] if g["rows"]), key=lambda g: g["x"])
    gaps = [(b, min(r[1] for r in b["rows"]) - max(r[2] for r in a["rows"])) for a, b in zip(glyphs, glyphs[1:]) if b["x"] - a["x"] >= 12]
    return glyphs, gaps


def manual_scroll(args, out):
    """The Quick Manual's "Shortcuts to Magic" scrolled a line at a time: "class" never starts a column."""
    card = out / "manual_saves"
    save_copy(args.card, card)
    env = {"ROOD_WINDOW": "1280x720", "ROOD_GI": "0", "ROOD_OUT": os.environ.get("ROOD_OUT") or str(out)}
    g = launch_at("save_room", card=card, socket_path=f"/tmp/rood-columns-{os.getpid()}.sock", log=str(out / "manual.log"),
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

    def find():
        """Whether the SORCERER row is laid out, and the word gaps of "Open menus for each class of magic." (None: not)."""
        lines = rows(g, out)
        sorcerer = any("SORCERER" in "".join(chr(x["c"]) for x in sorted(l["glyphs"], key=lambda x: x["x"])) for l in lines)
        for line in lines:
            glyphs, gaps = word_gaps(line)
            if "eachclassofmagic" in "".join(chr(x["c"]) for x in glyphs):
                return sorcerer, gaps
        return sorcerer, None

    try:
        g.call("ui_menu", modern=False)
        g.call("graphics", ui_text="font", ui_text_layout="line", interpolate=False, aa="off")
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
                          and g.value("vs_mainMenu_itemsListRow") == 17), "the Quick Manual's topics are listed"):
            return
        g.run(30)
        g.press("circle", vsyncs=3, settle=10)  # (topic 0, Basic Controls)
        if not check(wait(lambda: menue("_showMenuState") == 5), "Basic Controls is open"):
            return
        g.run(30)
        sorcerer, gaps = find()
        for _ in range(400):  # (down a line at a time to where "class of magic" comes in under the SORCERER row)
            if gaps and sorcerer:
                break
            g.press("down", vsyncs=3, settle=12)
            sorcerer, gaps = find()
        if not check(bool(gaps and sorcerer), "the page scrolls to \"Open menus for each class of magic.\" under the class row"):
            return
        frames, wide = 0, []
        for step in range(3):
            g.press("down", vsyncs=2, settle=0)
            for n in range(12):  # (every frame of the step and after it: a row's records live 6 game frames)
                g.run(1)
                sorcerer, gaps = find()
                if not gaps or not sorcerer:
                    continue
                frames += 1
                before = [gap for b, gap in gaps if chr(b["c"]) == "c"]
                others = [gap for b, gap in gaps if chr(b["c"]) != "c"]
                if before and others and before[-1] > max(others) + 1.0:
                    wide.append((step, n, round(before[-1], 2), round(max(others), 2)))
        check(frames >= 12, f"frames with the class row and the line both laid out: {frames}")
        check(not wide, f"the gap before \"class\" is a word space of its line in every frame of the scroll ({len(wide)} frames wider: {wide[:4]})")
    finally:
        g.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "ui_text_columns").resolve()
    out.mkdir(parents=True, exist_ok=True)
    card = out / "saves"
    save_copy(args.card, card)
    env = {"ROOD_WINDOW": "1280x720", "ROOD_GI": "0"}
    if not os.environ.get("ROOD_OUT"):
        env["ROOD_OUT"] = str(out)
    os.environ.pop("ROOD_SETTINGS", None)
    s = m.Session(out, card, env, True)
    try:
        g = s.g
        g.call("ui_menu", modern=False)
        g.call("graphics", ui_text="font", ui_text_layout="line", interpolate=False, aa="off")
        g.store("vs_main_settings.menuFlags", g.value("vs_main_settings.menuFlags") | 1)
        g.run(2)
        g.press("triangle", vsyncs=3, settle=10)
        s.wait_ready(m.MAGIC_ITEM)
        s.nav(range(0, 10), m.MAGIC_ITEM)
        g.press("circle", vsyncs=3, settle=0)
        slide = []  # per game frame: {row text: "(" ink - row's first ink} of the rows seen
        for _ in range(40):
            g.run(1)
            slide.append({t: round(i - f, 2) for _, i, t, f in parens(rows(g, out)) if f is not None})
        s.wait_ready(m.WARLOCK_ITEM)
        g.run(30)
        s.frame("class_list")
        found = parens(rows(g, out))
        for x, ink, text, _ in found:
            print(f"      '{text}': game x {x:.1f}, laid-out ink {ink:.2f}")
        check(len(found) >= 4, f"the class list's rows with a column are found ({len(found)})")
        check(len({round(x, 1) for x, _, _, _ in found}) == 1, "the game pads every row's \"(\" to one x")
        spread = max(i for _, i, _, _ in found) - min(i for _, i, _, _ in found) if found else 99
        check(spread <= 0.5, f"the laid-out \"(\" start at one x (spread {spread:.2f} PS1 pixels)")
        # the list slides in with its rows staggered: nothing moves relative to its row (the abbreviation's offset from the row's start
        # is the one it has at rest, in every frame, for every row)
        rest = {t: round(i - f, 2) for _, i, t, f in found if f is not None}
        check(len(rest) >= 4, f"the rows at rest: {rest}")
        seen = [f for f in slide if f]
        check(len(seen) >= 6, f"the rows are seen in {len(seen)} frames of the slide")
        bad = [(n, t, o, rest[t]) for n, f in enumerate(slide) for t, o in f.items() if t in rest and abs(o - rest[t]) > 0.5]
        check(not bad, f"during the slide every row's abbreviation keeps its offset from the row's start ({len(bad)} off: {bad[:4]})")
        full = [f for f in seen if len(f) >= 4]
        check(len(full) >= 3, f"frames of the slide with all four rows laid out as columns: {len(full)} of {len(seen)}")
    finally:
        s.close()
    manual_scroll(args, out)
    print("FAIL" if failures else "PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
