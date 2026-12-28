#!/usr/bin/env python3
"""The game's pictographs (○ × △ □ ← → ↑ ↓ ★ Lv. ...) are glyphs of their line in the upgraded typography (pc/src/ui_text.c
identify_picture, set_pens): each set after the letters before it with its own advance, its original drawn where the line set it.

    python3 pc/tests/ui_text_pictograph_smoke.py [--card pc/build/test-saves] [--out DIR]

No font draws them: the line layout once left them out of the line. The letters around one were set as if the pictograph's advance
were spaces of the font (narrower than the game's letters), while the pictograph stayed where the game's pen had put it: in the
upgraded typography the Abilities help ("... the ○, △, and □ buttons") drew its symbols over the words after them.

The button symbols △ □ ○ × are drawn as the PlayStation outline icons (the device's buttons with the prompts on) and the arrows as
the font's; ♪, Lv., ★ and ◼ stay the game's pictures. With ui_text original none of it: the game's text and symbols as the game
draws them.

With ui_text font (sdf fields), on the Equip screen, the item help texts (the user data layer's catalog, which takes only the pen move
0xFA and insertions of the codes) replaced by messages of the game's letters and pictographs, two lines each: a pictograph inside a
line, after a comma, two in a row, at a line's start, at its end, after a pen move. Checks, for every pictograph of every message:
 - it is in the line layout's report, a glyph of its line: an icon (icon: 1) for △ □ ○ × ← → ↑ ↓, else a picture (picture: 1);
 - drawn between its neighbours: the laid-out ink of the glyph before it ends before its ink starts, and its ink ends before the
   next glyph's starts (at least half a game pixel each side);
 - with a space between it and a neighbour, the gap is the line's word space (the median of its letters' gaps across a space) within
   2.5 game pixels; with none (a comma after it, two in a row), the game's own gap within 2.5.
And the game's own text: Battle Abilities' help, its ○ △ □ pictures of their line, each clear of its neighbours and no further from
them than the line's widest word space; with the text overlay holding it, no letter of the line is drawn into the picture by its
line's picture (ragged at the internal resolution). (No English text that types out has a pictograph: the dialogue has none.)
The places are measured from the report's laid-out ink (rows) of the letters and the pictograph's drawn ink; a pictograph the report
does not hold is drawn as the original at the game's pen, which the check takes from the game's advances."""
import argparse
import json
import os
import pathlib
import sys

os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
sys.path.insert(0, str(ROOT))
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from menu_nav import top_command  # noqa: E402
from tools.etc.vsString import encode_raw  # noqa: E402

failures = []
HELP_SLOTS = 679  # pc/src/item_catalog.h
PICTURES = {0xAD: "♪", 0xAE: "△", 0xAF: "□", 0xB0: "○", 0xB1: "×", 0xB2: "←", 0xB3: "→", 0xB4: "↑", 0xB5: "↓", 0xB6: "Lv.", 0xB7: "★"}
ICONS = {0xAE, 0xAF, 0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5}  # drawn as the button icons and the font's arrows; the rest the game's pictures
SP, NL, END = 0x8F, 0xE8, 0xE7


def t(s):
    return [SP if c == " " else encode_raw(c)[0] for c in s]


# Each message: lines of codes (the game's letters, spaces, pictographs and codes). The words are made up for the test.
MESSAGES = {
    "inside": [t("Pick the ") + [0xB0] + t(", ") + [0xAE] + t(", and ") + [0xAF] + t(" keys"),
               t("Move ") + [0xB2, 0xB3] + t(" to turn ") + [0xB3]],
    "codes": [[0xB1] + t(" backs out, then ") + [0xB2],
              t("Explosion") + [0xFA, 6, 0xB6] + t("3 then ") + [0xB4] + t(" or ") + [0xB5]],
}


def check(ok, what):
    print(("ok:   " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def info_lines(game, work):
    """The information box's lines of the newest frame (menu style, below y 186), each its glyphs by x."""
    path = work / "lines.json"
    game.call("ui_text", lines=str(path))
    report = json.loads(path.read_text())
    path.unlink()
    return [sorted(line["glyphs"], key=lambda g: g["x"]) for line in report["lines"]
            if line["style"] == "menu" and line["top"] >= 186 and line["glyphs"]]


def drawn_ink(g):
    """The laid-out ink of a reported glyph: left and right edge (screen, game pixels)."""
    rows = g.get("rows") or []
    if not rows:
        return None
    return min(r[1] for r in rows), max(r[2] for r in rows)


def places(line_codes, glyphs, widths):
    """The drawn cells of the line `line_codes` from the report's `glyphs` of its line, in order: (code, report glyph or None, the
    game's x, spaced: a space or a pen move before it). A pictograph the report does not hold is drawn as the original at the game's
    pen. None: the report's line is not this one; a line typing out gives its cells so far."""
    gi, pen, spaced, drawn = 0, None, False, []
    i = 0
    while i < len(line_codes):
        c = line_codes[i]
        if c in (0xFA, 0xFB):
            if c == 0xFA and pen is not None:
                pen += line_codes[i + 1] - (256 if line_codes[i + 1] >= 240 else 0)
            spaced = spaced or c == 0xFA
            i += 2
            continue
        if c == SP:
            if pen is not None:
                pen += widths[c]
            spaced = True
            i += 1
            continue
        g = glyphs[gi] if gi < len(glyphs) else None
        if c in PICTURES and g is not None and (g.get("picture") or g.get("icon")):
            gi += 1
            drawn.append((c, g, g["x"], spaced))
            pen = g["x"]
        elif c in PICTURES:
            drawn.append((c, None, pen, spaced))
        else:
            if g is None and drawn:
                break  # (typing out: the line so far)
            if g is None or g.get("picture") or g.get("icon") or (pen is not None and abs(g["x"] - pen) > 0.5):
                return None
            gi += 1
            drawn.append((c, g, g["x"], spaced))
            pen = g["x"]
        pen = (pen if pen is not None else 0) + widths[c]
        spaced = False
        i += 1
    return drawn


def cell_inks(cell, widths):
    """A drawn cell's ink: laid out (the report's rows) and the game's; a pictograph not reported: the original's cell at the game's pen
    less a blank column each side (near enough to say whether it overlaps)."""
    c, g, x, _ = cell
    if g is not None:
        return drawn_ink(g), (g["ink"][0], g["ink"][2])
    return ((x + 1, x + widths[c] - 1),) * 2 if x is not None else (None, None)


def word_gaps(drawn, widths):
    """The laid-out gaps between two letters with a space between them, on this line."""
    gaps = []
    for p, q in zip(drawn, drawn[1:]):
        if q[3] and p[0] not in PICTURES and q[0] not in PICTURES:
            gaps.append(cell_inks(q, widths)[0][0] - cell_inks(p, widths)[0][1])
    return gaps


def measure(name, lines, codes, widths):
    """The checks of one message's lines; returns {(line, index): drawn left from the line's first ink} of its pictographs."""
    found = {}
    for n, line_codes in enumerate(codes):
        want = sum(1 for c in line_codes if c in PICTURES)
        hits = [places(line_codes, glyphs, widths) for glyphs in lines]
        hits = [h for h in hits if h is not None and sum(1 for d in h if d[0] in PICTURES) == want]
        if not check(bool(hits), f"{name} line {n + 1}: the line is in the report with its {want} pictographs"):
            continue
        drawn = hits[0]
        words = word_gaps(drawn, widths)
        word = sorted(words)[len(words) // 2] if words else None
        p = 0
        for j, cell in enumerate(drawn):
            if cell[0] not in PICTURES:
                continue
            what = f"{name} line {n + 1} {PICTURES[cell[0]]}"
            ink, game = cell_inks(cell, widths)
            if not check(ink is not None, f"{what}: drawn where its line puts it"):
                continue
            found[(n, p)] = ink[0] - cell_inks(drawn[0], widths)[0][0]  # (from the line's first ink: the box slides in)
            p += 1
            if check(cell[1] is not None, f"{what}: a glyph of its line in the layout's report"):
                icon = cell[0] in ICONS
                check(bool(cell[1].get("icon")) == icon and bool(cell[1].get("picture")) != icon,
                      f"{what}: drawn as {'an icon (the button symbol, the font arrow)' if icon else 'the game picture'} "
                      f"(icon {cell[1].get('icon')}, picture {cell[1].get('picture')})")
            for label, other, before in (("before", drawn[j - 1] if j else None, True), ("after", drawn[j + 1] if j + 1 < len(drawn) else None, False)):
                if other is None or cell_inks(other, widths)[0] is None:
                    continue
                o_ink, o_game = cell_inks(other, widths)
                gap = ink[0] - o_ink[1] if before else o_ink[0] - ink[1]
                game_gap = game[0] - o_game[1] if before else o_game[0] - game[1]
                check(gap >= 0.5, f"{what}: clear of the glyph {label} it (gap {gap:.2f})")
                if (cell if before else other)[3] and word is not None:  # (a space between: the line's word space)
                    check(abs(gap - word) <= 2.5, f"{what}: the space {label} it is the line's word space ({gap:.2f}, words {word:.2f})")
                else:  # (none: as close as the game's)
                    check(abs(gap - game_gap) <= 2.5, f"{what}: the gap {label} it is the game's ({gap:.2f}, the game's {game_gap:.2f})")
    return found


def abilities(card, out, env):
    """The game's own text: Battle Abilities' help (MENU2 battleAbilities: "... the ○, △, and □ buttons"), its pictographs each a
    picture of its line, clear of its neighbours and no further from them than the line's widest word space."""
    g = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=env)
    try:
        g.call("ui_menu", modern=False)
        g.call("settings", apply="ui_text font")
        g.call("settings", apply="ui_text_field sdf")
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
        lines = info_lines(g, out)
        before = g.call("ui_text")["overlay"]
        g.run(30)
        after = g.call("ui_text")["overlay"]
        g.present_screenshot(str(out / "abilities.png"))
    finally:
        g.close()
    # The letters beside a picture keep the window's resolution: a picture (the game's texels, drawn into the picture) drew after the
    # letters of its line held for the overlay and drew those it touched (the "b" after "□", the comma after "○") into the picture at the
    # internal resolution, their edges ragged (gpu_hw.c text_emit: a line's pictures draw first).
    if check(after["held"] >= 0 and after["presented"] > before["presented"], f"abilities: the text overlay holds the help ({after})"):
        check(after["baked_own"] == before["baked_own"],
              f"abilities: no held letter is drawn into the picture by its own line's picture ({after['baked_own'] - before['baked_own']} triangles in 30 frames)")
    symbol = lambda x: x.get("picture") or x.get("icon")
    held = [line for line in lines if any(symbol(x) for x in line)]
    if not check(bool(held), f"abilities: the help's pictographs are glyphs of their line ({len(lines)} lines in the box)"):
        return
    icons = [x for line in held for x in line if symbol(x)]
    check(len(icons) == 3 and all(x.get("icon") and not x.get("picture") for x in icons),
          f"abilities: its ○ △ □ drawn as the button icons ({[(hex(x['c']), x.get('icon'), x.get('picture')) for x in icons]})")
    for line in held:
        inks = [drawn_ink(x) for x in line]
        gaps = [b[0] - a[1] for a, b, x, y in zip(inks, inks[1:], line, line[1:]) if not symbol(x) and not symbol(y)]
        widest = max(gaps) if gaps else 0
        for j, x in enumerate(line):
            if not symbol(x):
                continue
            for o in (j - 1, j + 1):
                if 0 <= o < len(line):
                    gap = inks[j][0] - inks[o][1] if o < j else inks[o][0] - inks[j][1]
                    check(0.5 <= gap <= widest + 1.0, f"abilities U+{x['c']:04X}: clear of its neighbour, no further than a word space ({gap:.2f}, widest {widest:.2f})")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "ui_text_pictograph").resolve()
    out.mkdir(parents=True, exist_ok=True)
    card = out / "saves"
    save_copy(args.card, card)
    os.environ.pop("ROOD_SETTINGS", None)
    env = {"ROOD_WINDOW": "1920x1080", "ROOD_LIGHTS": str(out / "lights"), "ROOD_GI": "0"}
    for name, codes, typography in [(n, c, "font") for n, c in MESSAGES.items()] + [("inside", MESSAGES["inside"], "original")]:
        slot = bytes(codes[0] + [NL] + codes[1] + [END]).hex()
        layer = out / "user-data"  # the item help texts in the user data layer (ROOD_USER_DATA/catalogs/items.json): every slot the message
        (layer / "catalogs").mkdir(parents=True, exist_ok=True)
        (layer / "catalogs" / "items.json").write_text(json.dumps({"schema_version": 1, "table": "items",
                                                      "fields": {f"help.{n}": slot for n in range(HELP_SLOTS)}}))
        g = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=dict(env, ROOD_USER_DATA=str(layer)))
        try:
            widths = list(g.data("vs_battle_characterWidths", length=400))
            g.call("ui_menu", modern=False)
            g.call("settings", apply=f"ui_text {typography}")
            g.call("settings", apply="ui_text_field sdf")
            g.store("vs_main_settings.cursorMemory", 0)
            g.run(20)
            g.press("triangle", vsyncs=3, settle=10)  # (the Equip screen's weapon list: its help is read as the screen opens)
            g.run(40)
            top_command(g, 3)
            g.press("circle", vsyncs=3, settle=10)
            g.run(40)
            g.press("up", vsyncs=3, settle=10)
            g.press("up", vsyncs=3, settle=10)
            g.press("circle", vsyncs=3, settle=10)
            g.run(160)
            lines = info_lines(g, out)
            g.present_screenshot(str(out / f"{name}-{typography}.png"))
        finally:
            g.close()
        if typography == "original":  # (the game's text as the game draws it: not laid out, its pictographs the game's own)
            symbols = [hex(x["c"]) for line in lines for x in line if x.get("icon") or x.get("picture")]
            check(not symbols, f"{name}, ui_text original: no symbol drawn as an icon or moved, the game's own as it draws them ({symbols})")
            continue
        measure(name, lines, codes, widths)
    abilities(card, out, env)
    print("FAIL" if failures else "PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
