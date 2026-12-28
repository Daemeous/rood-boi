#!/usr/bin/env python3
"""The texture memory's digest by name (image_table.c pc_vram_images_digest, RPC snapshot {action: hash, images: true}) follows the
images the host places as they come and go: the words they cover are taken from the image table at each hash.

    python3 pc/tests/image_digest_smoke.py [--card CARD]

- two processes boot to the title and Continue into the save room with the same input; one hashes at the title first (no model
  images placed then), the other first in the save room while an image is placed there, then frees it: their digests of the save
  room ("unnamed", the words no image covers, and each image's) agree
- then a word of the freed image's place changed: the digest of the words no image covers changes (the word is in a digest)
Skips without the card."""
import argparse
import pathlib
import shutil
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import checkpoints  # noqa: E402
from analog_common import Checks  # noqa: E402
from rood_rpc import Game  # noqa: E402
from rood_rpc import save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402

PLACES = ((640, 256), (704, 256), (768, 256), (832, 256), (896, 256), (960, 256), (640, 0), (704, 0))


def digest(game):
    return game.call("snapshot", action="hash", images=True)


def to_save_room(game, hash_at_title):
    checkpoints.title(game)
    title = digest(game) if hash_at_title else None
    end = checkpoints.CHECKPOINTS["save_room"][1]
    game.press("start", vsyncs=4, settle=90)
    for _ in range(2):  # Continue, the newest save
        game.press("circle", vsyncs=3, settle=90)
    game.run(end - game.status()["vsync"] + 120)
    return title


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 0
    out = pathlib.Path(tempfile.mkdtemp(prefix="image-digest-"))
    check = Checks()
    rooms = {}
    try:
        for leg, early in (("hashed at the title", True), ("hashed in the save room only", False)):
            work = out / ("early" if early else "late")
            work.mkdir()
            save_copy(args.card, work / "card1.mcd")
            game = Game.launch(card=str(work / "card1.mcd"), fast=True, log=work / "game.log")
            try:
                title = to_save_room(game, early)
                vsync = game.status()["vsync"]
                handle = place = None
                if not early:
                    # the first hash of this process while an image is placed there, then the image freed
                    for x, y in PLACES:
                        try:
                            handle = game.call("images", place={"name": "test.digest", "w": 64, "h": 64, "kind": 1, "depth": 0, "x": x, "y": y})["handle"]
                            place = (x, y)
                            break
                        except Exception:
                            continue
                    check(handle, f"an image placed in the save room at {place}")
                    if handle:
                        digest(game)
                        game.call("images", unplace=handle)
                room = digest(game)
                rooms[leg] = (vsync, room)
                models = [e["name"] for e in game.call("images", allocations=True)["live"]]
                print(f"[{leg}] vsync {vsync}, placed {models}, unnamed {room['images_by_name']['unnamed']}"
                      + (f" (title: {title['images_by_name']['unnamed']})" if title else ""))
                if handle:
                    # a word of the freed image's place changed
                    before = room["images_by_name"]["unnamed"]
                    game.call("ui_upscale", poke=[place[0] + 5, place[1] + 7, 1, 1, 4660])
                    after = digest(game)["images_by_name"]["unnamed"]
                    check(before != after, f"a word of a freed image's place changed is in the digest of the words no image covers ({before} -> {after})")
            finally:
                game.close()
        (va, a), (vb, b) = rooms.values()
        check(va == vb and a["images_by_name"]["unnamed"] == b["images_by_name"]["unnamed"],
              f"the save room's digest of the words no image covers is the same whether or not the title was hashed first "
              f"(vsync {va}, {vb}: {a['images_by_name']['unnamed']}, {b['images_by_name']['unnamed']})")
        names = {k for k in a["images_by_name"]} | {k for k in b["images_by_name"]}
        differ = sorted(k for k in names if a["images_by_name"].get(k) != b["images_by_name"].get(k))
        check(not differ, f"the save room's digests by image name agree too (differ: {differ[:6]})")
    finally:
        shutil.rmtree(out, ignore_errors=True)
    return check.finish("image_digest_smoke")


if __name__ == "__main__":
    sys.exit(main())
