#!/usr/bin/env python3
"""The image table (T5 slice 2, pc/src/image_table.h): every write into the texture space is named where the game made it.

    python3 pc/tests/image_table_smoke.py [--card pc/save/card1.mcd]

Boots (no snapshot: the table is host state and sees only the writes made since launch) through the logos and the title, Continue into the save room,
the field menu, and a warp into a fight with its enemies. After each stage RPC `images {table}` must count no unnamed write, and the names the stage's
loaders give must be among the owners (uploads that are held back by the classic layer or replayed by a script keep their names too).

With the field menu open (MAINMENU's row printer loaded and its menu rows set up) a classic panel draws scrolled end rows with the game's stepped end lines (d.menu_item, MAINMENU's row printer: its glyph sprites) in every colour the game has and past it (0..9) and
an unavailable one: their CLUTs lie along the font images' CLUT rows (interfaceImages.h vs_fontRowClut: colours 4..7 are font2's), so the
game goes on (a CLUT outside an image stops a test run) and the log names no image fault."""
import argparse
import os
import pathlib
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
os.environ.pop("ROOD_TEST_SNAPSHOT_DIR", None)  # (the table sees the writes of this launch only: boot, never resume)
import checkpoints  # noqa: E402
from audio_golden_smoke import fight  # noqa: E402
from test_saves import default_save  # noqa: E402
from rood_rpc import Game, save_copy  # noqa: E402

# (scroll rows: the end rows of a list, with the game's own stepped end lines (menu_end_fade 0), their words set by the row printer's glyph
# sprites, 58EC.c vs_mainMenu_renderRowLabel)
ROWS = ("local function draw(d) for c = 0, 9 do d.menu_item{x = 40, y = 20 + c * 16, w = 151, scroll = 1, text = 'Colour', color = c} end "
        "d.menu_item{x = 200, y = 20, w = 100, scroll = 2, text = 'Dim', unselectable = 1} end rood.draw.panel(draw, { classic = true }) return true")

# Names each stage must show (more may appear: what a stage uploads depends on the room and the enemies).
STAGES = {
    "title": {"title.background", "title.outlines_menu_bg", "title.menu_text_palette", "title.publisher_logo"},
    "save room": {"main.palette_bank", "room.texture", "model.texture", "interface.font0", "interface.icons"},
    "field menu": {"menu.background"},
    "fight": {"room.texture", "model.texture", "main.palette_bank"},
}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(tempfile.mkdtemp(prefix="image-table-"))
    save_copy(args.card, out / "card1.mcd")
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    def stage(game, name):
        table = game.call("images", table=True, reset=True)
        names = {image["name"] for image in table["list"] if image["fresh"]}
        print(f"[{name}] {table['writes']} writes, {table['named']} named, {table['unnamed']} unnamed, {table['images']} images, "
              f"{table['copies']} copies ({table['unowned_copies']} into no image), {table['fills']} fills; owners written: {', '.join(sorted(names))}")
        check(table["writes"] > 0, f"{name}: the stage wrote into the texture space")
        check(table["unnamed"] == 0, f"{name}: every write named (unnamed: {table['unnamed_last']})")
        check(table["dropped"] == 0, f"{name}: the table held every image")
        missing = STAGES[name] - names
        check(not missing, f"{name}: the loaders' names are owners (missing: {sorted(missing)})")

    (out / "settings.cfg").write_text("ui_menus 0\nmenu_end_fade 0\n")  # (the classic look: the rows' panel draws with the game's own row printer)
    game = Game.launch(card=str(out / "card1.mcd"), fast=True, log=out / "game.log", extra_env={"ROOD_SETTINGS": str(out / "settings.cfg")})
    try:
        checkpoints.title(game)
        stage(game, "title")
        end = checkpoints.CHECKPOINTS["save_room"][1]
        game.press("start", vsyncs=4, settle=90)
        for _ in range(2):  # Continue, the newest save
            game.press("circle", vsyncs=3, settle=90)
        game.run(end - game.status()["vsync"] + 120)
        stage(game, "save room")
        game.press("triangle", vsyncs=4, settle=90)
        reply = game.repl(op="eval", plugin="rood.classic", code=ROWS)
        check(reply.get("ok", True), f"field menu: the rows' panel is set ({str(reply)[:80]})")
        game.run(20)
        packets = game.call("hud", action="stats").get("panel_packets", {})
        check(packets.get("end", 0) > packets.get("start", 0), f"field menu: the panel drew its rows in the game's frame ({packets})")
        check(game.status().get("vsync", 0) > 0, "field menu: the game draws the rows in every colour and goes on")
        faults = [line for line in (out / "game.log").read_text(errors="replace").splitlines() if line.startswith("image:")]
        check(not faults, f"field menu: no image fault in the log ({faults[:3]})")
        game.repl(op="eval", plugin="rood.classic", code="rood.draw.panel(nil) return true")
        game.press("cross", vsyncs=3, settle=60)
        stage(game, "field menu")
        fight(game)
        game.run(300)
        stage(game, "fight")
    finally:
        game.close()
    print(f"{len(failures)} failure(s)" if failures else "image_table_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
