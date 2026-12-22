#!/usr/bin/env python3
"""The image table (T5 slice 2, pc/src/image_table.h): every write into the texture space is named where the game made it.

    python3 pc/tests/image_table_smoke.py [--card pc/save/card1.mcd]

Boots (no snapshot: the table is host state and sees only the writes made since launch) through the logos and the title, Continue into the save room,
the field menu, and a warp into a fight with its enemies. After each stage RPC `images {table}` must count no unnamed write, and the names the stage's
loaders give must be among the owners (uploads that are held back by the classic layer or replayed by a script keep their names too)."""
import argparse
import os
import pathlib
import shutil
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
os.environ.pop("ROOD_TEST_SNAPSHOT_DIR", None)  # (the table sees the writes of this launch only: boot, never resume)
import checkpoints  # noqa: E402
from audio_golden_smoke import fight  # noqa: E402
from port_arena_smoke import default_card  # noqa: E402
from rood_rpc import Game  # noqa: E402

# Names each stage must show (more may appear: what a stage uploads depends on the room and the enemies).
STAGES = {
    "title": {"title.background", "title.outlines_menu_bg", "title.menu_text_palette", "title.publisher_logo"},
    "save room": {"main.palette_bank", "room.texture", "model.texture", "interface.font0", "system.image0"},
    "field menu": {"menu.background"},
    "fight": {"room.texture", "model.texture", "main.palette_bank"},
}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_card()))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(tempfile.mkdtemp(prefix="image-table-"))
    shutil.copyfile(args.card, out / "card1.mcd")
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

    game = Game.launch(card=str(out / "card1.mcd"), fast=True, log=out / "game.log")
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
