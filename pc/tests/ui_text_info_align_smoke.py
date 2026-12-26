#!/usr/bin/env python3
"""ui_text keeps a left-aligned line of the information box left, whatever its width (pc/src/ui_text.c fit_string, ui_text_align_*).

    python3 pc/tests/ui_text_info_align_smoke.py [--card pc/build/test-saves] [--out DIR]

The information box (text box 7, 256 game pixels across, its text from x = 16) holds two-line messages with both lines at the
left margin; the game centres a line only with the justify code of its text (_printVariableWidthFont). The line layout used to read the
alignment off the string's gaps to its box: a left-aligned line that fills the box leaves gaps either side of nearly the same size
and was set centred (ink width ~222-228), or as ending at the box's right edge (ink width ~232 and up), its start moved right
while the message's second line stayed at the margin.

With ui_text font (and the sdf fields), on the Equip screen, the item help texts (the game's own catalog slots in memory) replaced
by two-line messages made of the game's letters: the first line's width swept across 200..260 game pixels, the second always short.
Checks, at every width:
 - both lines of the message are laid out in the information box;
 - both start at the same x (the first letters are the same: within half a pixel), and where the game's lines start (its first ink
   to the laid-out one: the same offset for both lines within half a pixel);
 - the layout took them as left (its report's align "left", what the printer said, told: 1).
A positive control is the old reading: a width in 218..234 is among those swept."""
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
WIDTHS = [202, 214, 222, 226, 230, 234, 242, 254]  # (the first line's width in game pixels: 222..230 read as centred, 232 up as right-aligned)
SHORT = 120  # the second line's width
HELP_SLOTS, HELP_BYTES = 679, 96  # pc/src/item_catalog.h


def check(ok, what):
    print(("ok:   " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def message(widths, width):
    """The game's codes of a line of letters as wide as `width` (its advances) or just under it."""
    codes, total = [], 0
    for code in encode_raw("Mighty warriors of old ride on " * 20):
        if total + widths[code] > width:
            break
        codes.append(code)
        total += widths[code]
    while codes and codes[-1] == 0x8F:
        codes.pop()
    total = sum(widths[c] for c in codes)
    for code in sorted(set(encode_raw("iltfjrIJ.")), key=lambda c: -widths[c]):  # (the narrow letters close the gap to the width)
        if total + widths[code] <= width:
            codes.append(code)
            total += widths[code]
    return bytes(codes), total


def info_lines(game, work):
    """The information box's lines of the newest frame, by line (top): (first ink of the game's, the laid-out left, align, told)."""
    path = work / "lines.json"
    game.call("ui_text", lines=str(path))
    report = json.loads(path.read_text())
    path.unlink()
    found = {}
    for line in report["lines"]:
        glyphs = [g for g in line["glyphs"] if g["ink"][1] >= 186]
        if line["top"] < 186 or line["style"] != "menu" or not glyphs:
            continue
        first = min(g["ink"][0] for g in glyphs)
        found[(round(line["top"]), int(first // 300))] = (first, min(g["left"] for g in glyphs), glyphs[0]["align"], glyphs[0].get("told", 0), max(g["ink"][2] for g in glyphs) - first)
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "ui_text_info_align").resolve()
    out.mkdir(parents=True, exist_ok=True)
    card = out / "saves"
    save_copy(args.card, card)
    os.environ.pop("ROOD_SETTINGS", None)
    env = {"ROOD_WINDOW": "1920x1080", "ROOD_LIGHTS": str(out / "lights"), "ROOD_GI": "0"}
    g = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=env)
    try:
        widths = list(g.data("vs_battle_characterWidths", length=400))  # (the game's advances, to build the messages)
    finally:
        g.close()
    swept = []
    for width in WIDTHS:
        first, w1 = message(widths, width)
        second, _ = message(widths, SHORT)
        slot = (first + b"\xe8" + second + b"\xe7").hex()
        layer = out / "user-data"  # the item help texts in the user data layer (ROOD_USER_DATA/catalogs/items.json): every slot the message
        (layer / "catalogs").mkdir(parents=True, exist_ok=True)
        (layer / "catalogs" / "items.json").write_text(json.dumps({"schema_version": 1, "table": "items",
                                                      "fields": {f"help.{n}": slot for n in range(HELP_SLOTS)}}))
        g = launch_at("save_room", card=card, fast=True, log=out / "game.log",
                      extra_env=dict(env, ROOD_USER_DATA=str(layer)))
        try:
            g.call("ui_menu", modern=False)
            g.call("settings", apply="ui_text font")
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
            g.run(160)  # (the message types out)
            lines = info_lines(g, out)
            g.present_screenshot(str(out / f"w{w1}.png"))
        finally:
            g.close()
        both = [(a, b) for (top, side), a in lines.items() if top == 190
                for (top2, side2), b in lines.items() if top2 == 203 and side2 == side]
        if not check(bool(both), f"width {w1}: both lines of the message are laid out in the box ({len(lines)} lines)"):
            continue
        a, b = both[0]
        swept.append(round(a[4]))
        offsets = (a[1] - a[0], b[1] - b[0])
        check(abs(a[1] - b[1]) <= 0.5, f"width {a[4]:.0f}: both lines start at one x ({a[1]:.1f}, {b[1]:.1f})")
        check(abs(offsets[0] - offsets[1]) <= 0.5 and abs(offsets[0]) <= 4,
              f"width {a[4]:.0f}: each starts where the game's does (offsets {offsets[0]:.1f}, {offsets[1]:.1f})")
        check(a[2] == "left" and b[2] == "left" and a[3] == 1, f"width {a[4]:.0f}: set left ({a[2]}, {b[2]}, printer said {a[3]})")
    check(any(222 <= w <= 230 for w in swept) and any(w >= 232 for w in swept),
          f"the sweep covers the widths the box's gaps read as centred and as right-aligned ({swept})")
    print("FAIL" if failures else "PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
