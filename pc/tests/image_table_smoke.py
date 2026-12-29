#!/usr/bin/env python3
"""The image table (T5 slice 2, pc/src/image_table.h): every write into the texture space is named where the game made it.

    python3 pc/tests/image_table_smoke.py [--card pc/build/test-saves]

Boots (no snapshot: the table is host state and sees only the writes made since launch) through the logos and the title, Continue into the save room,
the field menu, and a warp into a fight with its enemies. After each stage RPC `images {table}` must count no unnamed write, and the names the stage's
loaders give must be among the owners (uploads that are held back by the classic layer or replayed by a script keep their names too).

With the field menu open (MAINMENU's row printer loaded and its menu rows set up) a classic panel draws scrolled end rows with the game's stepped end lines (d.menu_item, MAINMENU's row printer: its glyph sprites) in every colour the game has and past it (0..9) and
an unavailable one: their CLUTs lie along the font images' CLUT rows (interfaceImages.h vs_fontRowClut: colours 4..7 are font2's), so the
game goes on (a CLUT outside an image stops a test run) and the log names no image fault.

At the title the images the host places (images.h pc_image_alloc, T5 S4) are tried through RPC `images {place, unplace, allocations}`: an image
takes a handle with its slot's generation and is listed (a name with quotes as it is) and its name is in the state digest by image name; a
second image of its name, a place another placed image or a pinned home holds, a place past the space's edge, a size past an int and a pinned
image's name are refused; a handle from before its image's free is refused and the next image in the slot has another; a rewind brings back the table as it was
marked (the table is game state). A host image (pc_image_host) is made, read back as written while a page of the space is
written, refused where its name or size is wrong, and given up. In the save room (the game's page retirements running) a GIM picture's image given up and asked for again the next
frame is kept, and another whose place it still holds goes to the free place offered; at every stage the only images the host placed are the
models' and weapons' textures ("model.<id>.texture", "weapon.<id>.texture": the save room and the fight have the models', by name; they are the
texture slots whose count of users is above 0, both ways (model_slots.py), so none leaks and none is missing; the title's card
sheet goes with its data; the screens that place images give them up as they close) and the effects' ("effect.<effect>.<n>", each in a
page the effects hold: vs_effects_loadedTextureSlots)."""
import argparse
import fnmatch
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
import model_slots  # noqa: E402
from test_saves import default_save  # noqa: E402
from rood_rpc import Game, RpcError, save_copy  # noqa: E402

# (scroll rows: the end rows of a list, with the game's own stepped end lines (menu_end_fade 0), their words set by the row printer's glyph
# sprites, 58EC.c vs_mainMenu_renderRowLabel)
ROWS = ("local function draw(d) for c = 0, 9 do d.menu_item{x = 40, y = 20 + c * 16, w = 151, scroll = 1, text = 'Colour', color = c} end "
        "d.menu_item{x = 200, y = 20, w = 100, scroll = 2, text = 'Dim', unselectable = 1} end rood.draw.panel(draw, { classic = true }) return true")

# Names each stage must show (more may appear: what a stage uploads depends on the room and the enemies).
STAGES = {
    "title": {"title.background", "title.outlines_menu_bg", "title.menu_text_palette", "title.publisher_logo"},
    "save room": {"main.palette_bank", "room.texture", "model.*.texture", "interface.font0", "interface.icons"},
    "field menu": {"menu.background"},
    "fight": {"room.texture", "model.*.texture", "main.palette_bank"},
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
        missing = {want for want in STAGES[name] if not any(fnmatch.fnmatchcase(owner, want) for owner in names)}
        check(not missing, f"{name}: the loaders' names are owners (missing: {sorted(missing)})")
        placed = game.call("images", allocations=True)
        models = [image["name"] for image in placed["live"] if image["name"].startswith(("model.", "weapon."))]
        others = [image["name"] for image in placed["live"] if not image["name"].startswith(("model.", "weapon.", "effect."))]
        check(placed["pinned"] > 0 and not others, f"{name}: the homes are pinned and the images placed are models', weapons' and effects' textures (others: {others})")
        held = game.value("vs_effects_loadedTextureSlots") & 0xFFFFFFFF
        stray = [image["name"] for image in placed["live"] if image["name"].startswith("effect.") and not image["retiring"]
                 and not held >> (image["x"] // 64 + 16 * (image["y"] // 256)) & 1]
        check(not stray, f"{name}: every effect image lies in a page the effects hold (effect_images.zig; not: {stray})")
        if any(want.startswith("model.") for want in STAGES[name]):
            check(bool(models), f"{name}: the models drawn have their textures placed, by name ({models})")
        _, leaked, bare = model_slots.mismatches(game)
        check(not leaked and not bare, f"{name}: the model and weapon images are the texture slots in use, both ways "
              f"(images at no used slot: {leaked}; used slots in no image: {bare})")

    def refused(game, why, **params):
        try:
            game.call("images", **params)
        except RpcError as error:
            return why in str(error)
        return False

    def placing(game):
        a = game.call("images", place={"name": "test.placed", "w": 64, "h": 256, "kind": 1, "depth": 0, "x": 640, "y": 256})["handle"]
        live = game.call("images", allocations=True)["live"]
        check(a > 0 and [(e["name"], e["handle"], e["generation"]) for e in live] == [("test.placed", a, a >> 16)] and a >> 16 >= 1,
              f"placing: an image takes a handle with its slot's generation and is listed ({a}, {live})")
        check(refused(game, "placed already", place={"name": "test.placed", "w": 4, "h": 4, "kind": 1, "x": 512, "y": 0}),
              "placing: a second image of a placed image's name is refused")
        check(refused(game, "another placed image", place={"name": "test.over", "w": 64, "h": 64, "kind": 1, "x": 672, "y": 300}),
              "placing: a place another placed image holds is refused")
        check(refused(game, "pinned image has this name", place={"name": "interface.icons", "w": 4, "h": 4, "kind": 1, "x": 512, "y": 0}),
              "placing: a pinned image's name is refused")
        check(refused(game, "a pinned image's home", place={"name": "test.over", "w": 4, "h": 4, "kind": 1, "x": 32, "y": 256}),
              "placing: a place a pinned home holds (interface.grid0's) is refused")
        check(refused(game, "no place in the space", place={"name": "test.over", "w": 100, "h": 4, "kind": 1, "x": 1000, "y": 0})
              and refused(game, "out of range", place={"name": "test.over", "w": 1 << 40, "h": 4, "kind": 1, "x": 0, "y": 0}),
              "placing: a place past the space's edge, and a size past an int, are refused")
        odd = 'test."quoted"\\name'
        c = game.call("images", place={"name": odd, "w": 4, "h": 4, "kind": 1, "x": 512, "y": 0})["handle"]
        names = [e["name"] for e in game.call("images", allocations=True)["live"]]
        check(odd in names, f"placing: a name with quotes and a backslash is listed as it is ({names})")
        game.call("images", unplace=c)
        digests = game.call("snapshot", action="hash", images=True)["images_by_name"]
        check("test.placed" in digests, f"placing: the state digest by image name has the placed image ({sorted(digests)[:8]}...)")
        game.call("snapshot", action="mark")
        game.call("images", unplace=a)
        check(refused(game, "before its image was freed", unplace=a), "placing: a handle from before its image's free is refused")
        b = game.call("images", place={"name": "test.placed", "w": 64, "h": 256, "kind": 1, "depth": 0, "x": 640, "y": 256})["handle"]
        check(b != a and b & 0xFFFF == a & 0xFFFF, f"placing: the next image in the slot has another generation ({a:#x}, then {b:#x})")
        game.call("snapshot", action="rewind")
        live = game.call("images", allocations=True)["live"]
        check([(e["name"], e["handle"]) for e in live] == [("test.placed", a)], f"placing: a rewind brings the table back as marked ({live})")
        game.call("images", unplace=a)

    def hosting(game):
        """A host image (images.h pc_image_host: words, no place in the space): made with its words, it is listed with no place and read back
        as written; a write into a page of the space leaves it; a page word of it, a second of its name and a size past a
        page are refused; given up, its name is free again. A placed image's words read the same way."""
        words = [(i * 2654435761 >> 9) & 0xFFFF for i in range(48 * 200)]
        a = game.call("images", host={"name": "test.host", "w": 48, "h": 200, "kind": 1, "depth": 0, "words": words})["handle"]
        listed = game.call("images", allocations=True)
        host = [(e["name"], e["handle"], e["w"], e["h"]) for e in listed["host"]]
        check(a > 0 and host == [("test.host", a, 48, 200)] and not any(e["name"] == "test.host" for e in listed["live"]),
              f"hosting: a host image takes a handle and is listed as a host image, not a placed one ({host})")
        back = game.call("images", read={"name": "test.host", "w": 48, "h": 200})["words"]
        check(back == words, f"hosting: its words read back as written ({sum(x != y for x, y in zip(back, words))} differ)")
        game.call("ui_upscale", poke=[640, 256, 64, 256, 0x1234])
        game.run(2)
        space = bytes.fromhex(game.call("texmem", x=640, y=256, w=64, h=256)["hex"])
        check(set(space[i] | space[i + 1] << 8 for i in range(0, len(space), 2)) == {0x1234}, "hosting: the page of the space is written")
        back = game.call("images", read={"name": "test.host", "x": 3, "y": 7, "w": 5, "h": 9})["words"]
        check(back == [words[(7 + r) * 48 + 3 + c] for r in range(9) for c in range(5)],
              "hosting: a write into the space leaves it, and a rectangle of it reads as written")
        check(refused(game, "host image has this name", host={"name": "test.host", "w": 4, "h": 4, "kind": 1})
              and refused(game, "host image has this name", place={"name": "test.host", "w": 4, "h": 4, "kind": 1, "x": 512, "y": 0}),
              "hosting: a second image of a host image's name is refused, host or placed")
        check(refused(game, "at most 64 words", host={"name": "test.big", "w": 65, "h": 4, "kind": 1}),
              "hosting: a host image past a page of the 4-bit mode is refused")
        check(refused(game, "a rectangle inside", read={"name": "test.host", "x": 40, "w": 9, "h": 1})
              and refused(game, "no image of this name", read={"name": "test.none", "w": 1, "h": 1}),
              "hosting: a read outside the image, or of no image, is refused")
        icons = game.call("images", read={"name": "interface.icons", "x": 0, "y": 0, "w": 64, "h": 224})["words"]
        space = bytes.fromhex(game.call("texmem", x=768, y=0, w=64, h=224)["hex"])
        check(any(icons) and icons == [space[i] | space[i + 1] << 8 for i in range(0, len(space), 2)],
              "hosting: a pinned image's words read the same way: the words at its home")
        game.call("images", unplace=a)
        check(not game.call("images", allocations=True)["host"] and refused(game, "before its image was freed", unplace=a),
              "hosting: given up, it is gone and its handle names no image")
        b = game.call("images", host={"name": "test.host", "w": 4, "h": 4, "kind": 1})["handle"]
        check(b != a and b & 0xFFFF == a & 0xFFFF and game.call("images", read={"name": "test.host", "w": 4, "h": 4})["words"] == [0] * 16,
              f"hosting: the next host image in the slot has another generation and starts with zero words ({a:#x}, then {b:#x})")
        game.call("images", unplace=b)

    def retiring(game):
        """A GIM picture given up and another loaded in the next frame (vs_render_releaseGimImageSet then vs_render_updateGimImageSet:
        gim_images.zig place, through pc_image_alloc_near): the same picture keeps its image; another whose place the given-up one still
        holds goes to a free place it is offered; neither faults."""
        def live():
            return {e["name"]: e for e in game.call("images", allocations=True)["live"]}

        picture = {"w": 64, "h": 255, "kind": 1, "depth": 0, "x": 576, "y": 256, "near": [640, 256]}
        a = game.call("images", place={"name": "gim.900", **picture})["handle"]
        game.call("images", release="gim.900")
        game.run(1)
        again = game.call("images", place={"name": "gim.900", **picture})["handle"]
        check(again == a and not live()["gim.900"]["retiring"], f"retiring: the same picture loaded the next frame keeps its image ({a:#x}, {again:#x})")
        game.call("images", release="gim.900")
        game.run(1)
        b = game.call("images", place={"name": "gim.901", **picture})["handle"]
        now = live()
        check(b and (now["gim.901"]["x"], now["gim.901"]["y"]) == (640, 256) and now["gim.900"]["retiring"],
              f"retiring: another picture loaded the next frame goes to the free place offered ({now})")
        check(refused(game, "another placed image", place={"name": "gim.902", **picture, "x": 640}),
              "retiring: a place a live (not retiring) image holds is still refused, offered places or not")
        game.run(8)
        check("gim.900" not in live(), "retiring: the given-up picture is freed after the game's retirement frames")
        game.call("images", unplace=b)

    (out / "settings.cfg").write_text("ui_menus 0\nmenu_end_fade 0\n")  # (the classic look: the rows' panel draws with the game's own row printer)
    game = Game.launch(card=str(out / "card1.mcd"), fast=True, log=out / "game.log", extra_env={"ROOD_SETTINGS": str(out / "settings.cfg")})
    try:
        checkpoints.title(game)
        stage(game, "title")
        placing(game)
        hosting(game)
        end = checkpoints.CHECKPOINTS["save_room"][1]
        game.press("start", vsyncs=4, settle=90)
        for _ in range(2):  # Continue, the newest save
            game.press("circle", vsyncs=3, settle=90)
        game.run(end - game.status()["vsync"] + 120)
        stage(game, "save room")
        retiring(game)
        game.press("triangle", vsyncs=4, settle=90)
        reply = game.repl(op="eval", plugin="rood.classic", code=ROWS)
        check(reply.get("ok", True), f"field menu: the rows' panel is set ({str(reply)[:80]})")
        game.run(20)
        packets = game.call("hud", action="stats").get("panel_packet_bytes", 0)
        check(packets > 0, f"field menu: the panel drew its rows in the game's frame ({packets} bytes of packets)")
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
