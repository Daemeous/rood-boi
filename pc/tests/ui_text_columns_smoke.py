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
before "class" is a word space of its line.

And a sentence beside a list is no row of it (Magic with no spell learned, which fast travel opens): "yet" in the information box's
"Ashley has yet to learn" starts at the offset of the class list's "(ATT)", and so does "(recovery)" in "any Shaman (recovery) spells.":
each was set in the list's column, a hole before it. Checked every game frame from the list sliding in, over its rows, to its sliding out,
with the classic look's drawing and the game's own: no word of the box stands further from the one before than the box's words do, and every
row's "(" keeps its offset from its row's start. And every image a 144 Hz display shows while the list slides in and out, the images between two
game frames too: the same of the sentence, and the gaps between the glyphs of every string on the screen stay what they are."""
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


def spaced(line):
    """A line's glyphs by x, and [(the glyph after spaces, the spaces the game left before it (its pixels), the laid-out ink gap)]."""
    glyphs = sorted((g for g in line["glyphs"] if g["rows"]), key=lambda g: g["x"])
    out = []
    for a, b in zip(glyphs, glyphs[1:]):
        left = b["x"] - a["x"] - a["advance"]
        if left >= 2.5 and not (a["picture"] or b["picture"] or a["icon"] or b["icon"]):
            out.append((b, left, min(r[1] for r in b["rows"]) - max(r[2] for r in a["rows"])))
    return glyphs, out


def manual_pages(g, out, wait, menue):
    """The rest of Basic Controls, a page of tables and sentences: a line with no padding is never set in a table's column, and a table's
    columns hold; then Status's "EXCELLENT Excellent condition", a row one space wide of a padded table."""
    def scroll(steps):
        holes, tables, lines_seen = [], [], 0
        for step in range(steps):
            g.press("down", vsyncs=2, settle=2)
            for line in rows(g, out):
                glyphs, gaps = spaced(line)
                text = "".join(chr(x["c"]) for x in glyphs)
                if gaps and max(left for _, left, _ in gaps) < 12:  # (one space between its words: a sentence)
                    lines_seen += 1
                    usual = sorted(gap for *_, gap in gaps)[len(gaps) // 2]
                    if len(gaps) > 1:
                        holes += [(step, text, round(gap - usual, 1)) for _, _, gap in gaps if gap > usual + HOLE]
                for b, left, _ in gaps:
                    if left >= 15:
                        tables.append((step, text, round(line["top"]), round(b["x"], 1), round(min(r[1] for r in b["rows"]) - b["ink"][0], 2)))
        return holes, tables, lines_seen

    holes, tables, seen = scroll(150)
    check(seen >= 300 and not holes, f"Basic Controls: no word of a sentence is set apart ({seen} lines, {len(holes)} words apart: {sorted({h[1:] for h in holes})[:4]})")
    starts = [t for t in tables if t[1].startswith("SELECTbutton")]
    beside = {t[0] for t in tables if t[1].startswith(("-Notused-", "-Zoomin-"))}
    off = [t for t in starts if t[0] in beside and abs(t[4]) > 1.0]
    check(len([t for t in starts if t[0] in beside]) >= 5 and not off,
          f"Basic Controls: \"START button\" stands over its table's column ({len(starts)} sightings, {len(off)} off: {off[:2]})")
    g.press("cross", vsyncs=3, settle=10)
    wait(lambda: menue("_showMenuState") == 2)
    g.run(30)
    for _ in range(3):
        g.press("down", vsyncs=3, settle=12)
    g.press("circle", vsyncs=3, settle=10)
    wait(lambda: menue("_showMenuState") == 5)
    g.run(30)
    cells, whole = {}, 0
    for _ in range(40):
        g.press("down", vsyncs=2, settle=2)
        found = {}
        for line in rows(g, out):
            glyphs, gaps = spaced(line)
            text = "".join(chr(x["c"]) for x in glyphs)
            name = next((n for n in CONDITIONS if text.startswith(n) and text.endswith(("condition", "damaged", "injured"))), None)
            if name:
                found[name] = gaps[0][0]["pen"]
        if len(found) == len(CONDITIONS):
            whole += 1
            cells.update({n: max(abs(x - found["GOOD"]), cells.get(n, 0)) for n, x in found.items()})
            if whole == 1:
                g.present_screenshot(out / "manual_conditions.png")
    check(whole >= 3 and max(cells.values()) <= 1.5, f"Status: the conditions' words start at one x, EXCELLENT's after one space too ({whole} frames, {cells})")


CONDITIONS = ("EXCELLENT", "GOOD", "AVERAGE", "BAD", "DYING")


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
        manual_pages(g, out, wait, menue)
    finally:
        g.close()


SENTENCE = "Ashleyhasyettolearn"
CLASS_ROWS = ("WARLOCK(ATT)", "SHAMAN(REC)", "SORCERER(AID)", "ENCHANTER(AFF)")
HOLE = 3.0  # PS1 pixels: a word this much further from the one before than the words are is set apart (a column is some ten further)


def prose_beside_list(args, out):
    """Magic's class list and the information box under it, every game frame: the box's words are never set in the list's column."""
    for look, claim in (("the classic look's drawing", 1), ("the game's own drawing", 0)):
        tag = f"prose_{claim}"
        card = out / f"{tag}_saves"
        save_copy(args.card, card)
        env = {"ROOD_WINDOW": "1280x720", "ROOD_GI": "0", "ROOD_OUT": os.environ.get("ROOD_OUT") or str(out)}
        g = launch_at("save_room", card=card, log=str(out / f"{tag}.log"), extra_env=env, fast=True)
        gaps, offsets, words = [], {}, {}  # gaps: (step, frame, the word's line, its first letter's place in it, the gap)

        def watch(step, frames):
            for n in range(frames):
                g.run(1)
                lines = rows(g, out)
                for line in lines:
                    glyphs, between = word_gaps(line)
                    text = "".join(chr(x["c"]) for x in glyphs)
                    if any(x.islower() for x in text):  # (the box's words; the rows are capitals)
                        words[text] = words.get(text, 0) + 1
                        gaps.extend((step, n, text, glyphs.index(b), round(gap, 2)) for b, gap in between)
                for _, ink, text, first in parens(lines):
                    if first is not None:
                        offsets.setdefault(text, []).append((step, n, round(ink - first, 2)))

        try:
            g.call("ui_menu", modern=False)
            g.call("graphics", ui_text="font", ui_text_layout="line", interpolate=False, aa="off")
            g.call("settings", apply=["qol_fast_travel 1", f"hud_classic_menu_row {claim}", f"hud_classic_box_text {claim}"])
            g.store("vs_main_settings.cursorMemory", 0)
            g.run(4)
            g.press("triangle", vsyncs=3, settle=90)
            g.call("input", buttons=["circle"], vsyncs=3)
            watch("the list slides in", 70)
            for row in range(1, 4):
                g.call("input", buttons=["down"], vsyncs=3)
                watch(f"down to row {row}", 40)
            g.present_screenshot(out / f"{tag}_last_row.png")
            for row in range(2, -1, -1):
                g.call("input", buttons=["up"], vsyncs=3)
                watch(f"up to row {row}", 40)
            g.present_screenshot(out / f"{tag}_first_row.png")
            g.call("input", buttons=["cross"], vsyncs=3)
            watch("the list slides out", 50)
        finally:
            g.close()
        check(words.get(SENTENCE, 0) >= 60 and any("(recovery)" in t for t in words),
              f"{look}: the sentence is seen beside the list, and the Shaman's ({words.get(SENTENCE, 0)} frames)")
        usual = sorted(gap for *_, gap in gaps)[len(gaps) // 2] if gaps else 0
        apart = [x for x in gaps if x[4] > usual + HOLE]
        check(gaps and not apart, f"{look}: no word of the information box is set apart (the usual gap {usual}; {len(apart)} wider: {apart[:3]})")
        check(set(offsets) == set(CLASS_ROWS), f"{look}: the four rows are seen ({sorted(offsets)})")
        for text, seen in offsets.items():
            rest = [o for step, n, o in seen if step == "down to row 1" and n >= 30]
            moved = [x for x in seen if not rest or abs(x[2] - rest[0]) > 0.5]
            check(rest and not moved, f"{look}: '{text}' keeps its column in {len(seen)} frames ({len(moved)} off: {moved[:3]})")


def chosen_row(args, out):
    """The class chosen goes up to be the heading of its spells while the others leave: its "(AID)" stays where the list's column had it."""
    card = out / "chosen_saves"
    save_copy(args.card, card)
    env = {"ROOD_WINDOW": "1280x720", "ROOD_GI": "0", "ROOD_OUT": os.environ.get("ROOD_OUT") or str(out)}
    g = launch_at("save_room", card=card, log=str(out / "chosen.log"), extra_env=env, fast=True)
    seen = []

    def watch(step, frames):
        for n in range(frames):
            g.run(1)
            seen.extend((step, n, round(ink - first, 2)) for _, ink, text, first in parens(rows(g, out)) if text == "SORCERER(AID)" and first is not None)

    try:
        g.call("ui_menu", modern=False)
        g.call("graphics", ui_text="font", ui_text_layout="line", interpolate=False, aa="off")
        g.store("vs_main_settings.menuFlags", g.value("vs_main_settings.menuFlags") | 1)
        for i in range(256):
            g.store(f"vs_main_actions[{i}].unlocked", 1)
        g.store("vs_main_settings.cursorMemory", 0)
        g.run(4)
        g.press("triangle", vsyncs=3, settle=90)
        g.press("circle", vsyncs=3, settle=90)
        for _ in range(2):
            g.press("down", vsyncs=3, settle=17)
        watch("at rest", 10)
        g.call("input", buttons=["circle"], vsyncs=3)
        watch("the spells come", 90)
        g.present_screenshot(out / "chosen_heading.png")
        g.call("input", buttons=["cross"], vsyncs=3)
        watch("back to the classes", 90)
    finally:
        g.close()
    rest = seen[0][2] if seen else None
    moved = [x for x in seen if abs(x[2] - rest) > 0.5]
    check(len([x for x in seen if x[0] == "the spells come"]) >= 80 and not moved,
          f"the chosen class keeps its column as the spells' heading ({len(seen)} frames, {len(moved)} off: {moved[:3]})")


def prose_between_frames(args):
    """The same list sliding in and out on a 144 Hz display: every image of it, the ones between two game frames too."""
    import menu_present_smoke as P
    P.STRING_BREAK = 120.0  # (a word set in a column is still of its line)

    def at_magic(g):
        P.setup_command(g)
        P.top_command(g, 0)
        g.run(40)

    def in_magic(g):
        at_magic(g)
        g.call("input", buttons=["circle"], vsyncs=3)
        g.run(120)

    breaks = (6, 9, 12, 14)  # (the glyphs that start a word)
    alike = [SENTENCE.index(c) for c in SENTENCE]  # (the log names glyphs by their picture: the sentence by which of its letters are the same)
    for name, setup, button in (("magic_in", at_magic, "circle"), ("magic_out", in_magic, "cross")):
        P.SCENES[name] = (setup, P.act_button(button, 100), "Magic's class list", {"box": None, "count": 200})
        seen = P.string_gaps(P.glyph_log(args.card, 144, name, "2", "1280x960", "ui_text font;qol_fast_travel 1"))
        sentence = []
        for sightings in seen.values():
            for (letters, gaps), images in sightings.items():
                if gaps and len(letters) >= len(SENTENCE) and [letters.index(c) for c in letters[:len(SENTENCE)]] == alike:
                    sentence.append((images, [gaps[i - 1] for i in breaks]))
        shown = sum(n for n, _ in sentence)
        check(shown >= 10, f"144 Hz, {name}: the sentence is on {shown} images")
        holes = [(n, g) for n, g in sentence if g[1] > max(g[0], *g[2:]) + 4 * HOLE]  # (4 target pixels a PS1 pixel)
        check(not holes, f"144 Hz, {name}: \"yet\" is a word space from \"has\" on every image ({sum(n for n, _ in holes)} not: {holes[:2]})")
        bad = P.changing(seen)
        check(not bad, f"144 Hz, {name}: every string's glyphs keep their distances on every image ({len(bad)} strings change)")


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
    prose_beside_list(args, out)
    chosen_row(args, out)
    prose_between_frames(args)
    print("FAIL" if failures else "PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
