#!/usr/bin/env python3
"""A shared image claims its home over a picture the draws name by handle (boot_sdk.c pc_image_move_tenants).

    python3 pc/tests/image_tenant_smoke.py [--card pc/build/test-saves]

Game Over shows a GIM picture in page 0x1F (gim.9, its palette at 960,511) and gives its page up while it goes on drawing it; Continue's
LOAD menu (MENU7) then asks for its card sheet at its home, 800,256, over it. Here page 0x1D's reservation is held so the LOAD menu's own
reservation fails (vs_render_reserveTexturePages refuses it; the loader goes on regardless, as the game's do): only the claim itself can
make room. Game Over holds 0x1A-0x1C, and 0x1C-0x1F lie under the card sheet and the end screen's palettes (768,496..511), so the one
lent page left is 0x19: the picture and its palette move there, handles kept, at their places in their page; the card sheet is at its
home, and the LOAD menu opens and runs with no image fault. Run again with 0x19 holding a placed image too: no lent page is free, and the
rest of the space is not known free (the game's uploads that are not yet images), so the picture stays and the claim faults naming it."""
import argparse
import pathlib
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import checkpoints  # noqa: E402
import classic_parity as cp  # noqa: E402
import rood_rpc  # noqa: E402
from test_saves import default_save  # noqa: E402

SHARED_HOMES = [(800, 256, 224, 256), (832, 256, 192, 256), (768, 496, 256, 16), (768, 511, 160, 1)]  # (image_homes.h pc_image_shared)


def overlaps(a, b):
    return a[0] < b[0] + b[2] and b[0] < a[0] + a[2] and a[1] < b[1] + b[3] and b[1] < a[1] + a[3]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no saves", args.card)
        return 77
    out = pathlib.Path(tempfile.mkdtemp(prefix="image-tenant-"))
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    def scenario(full):
        """full: page 0x19 holds a placed image too, so no lent page is free"""
        tag = "0x19 taken: " if full else ""
        game = checkpoints.launch_at("save_room", card=args.card, fast=True, log=out / f"game{int(full)}.log")

        def live():
            return {e["name"]: e for e in game.call("images", allocations=True)["live"]}

        try:
            game.run(30)
            game.store("vs_battle_actors[0]->stats->currentHP", 0)
            game.until(lambda: cp.data_state(game) == 2 and cp.ovl(game, "menu7", "color1") == 128, step=1, what="Game Over's choices")
            before = live()
            picture = before.get("gim.9")
            check(picture is not None and (picture["x"], picture["y"]) == (960, 256) and "gim.9.palette" in before,
                  f"{tag}Game Over's picture is in page 0x1F ({picture})")
            game.store("vs_render_legacyTexturePageReservations[29]", 5)  # (page 0x1D held: the LOAD menu's reservation fails)
            others = []
            if full:
                game.call("images", place={"name": "test.page19", "w": 64, "h": 256, "kind": 1, "depth": 0, "x": 576, "y": 256})
                others.append((576, 256, 64, 256))
            game.run(27)
            game.call("input", buttons=["circle"], vsyncs=3)
            if full:
                try:
                    game.until(lambda: "card.sheet" in live(), step=1, guard=120, what="the LOAD menu's card sheet")
                    game.run(60)
                except rood_rpc.RpcError:
                    pass
                lines = (out / "game1.log").read_text(errors="replace").splitlines()
                faults = [line for line in lines if line.startswith("image:")]
                check(faults == ["image: no free lent page for an image drawn by handle under a shared image's home: gim.9"],
                      f"{tag}with no lent page free the picture stays, and the claim faults naming it ({faults[:2]})")
                return
            game.until(lambda: "card.sheet" in live(), step=1, guard=120, what="the LOAD menu's card sheet")
            game.run(60)
            now = live()
            sheet = now.get("card.sheet")
            check(sheet is not None and (sheet["x"], sheet["y"]) == (800, 256), f"{tag}the card sheet is at its home ({sheet})")
            flags = game.data("vs_render_legacyTexturePageReservations", 33)
            for name, y in (("gim.9", 256), ("gim.9.palette", 511)):
                moved = now.get(name)
                if not moved:
                    check(False, f"{tag}{name} is still placed under the LOAD menu ({sorted(now)})")
                    continue
                rect = (moved["x"], moved["y"], moved["w"], moved["h"])
                pages = range(moved["x"] >> 6, (moved["x"] + moved["w"] - 1 >> 6) + 1)
                check(moved["handle"] == before[name]["handle"] and moved["x"] & 63 == 0 and moved["y"] & 255 == y & 255,
                      f"{tag}{name} moved at its place in its page, its handle kept ({moved})")
                check((moved["x"], moved["y"]) == (576, y), f"{tag}{name} lies in page 0x19, the one lent page free ({rect})")
                check(not (moved["y"] >= 256 and any(9 <= p <= 15 and flags[16 + p] for p in pages)),
                      f"{tag}{name} lies in no page the game holds ({[flags[16 + p] for p in pages if 9 <= p <= 15]})")
                check(not any(overlaps(rect, h) for h in SHARED_HOMES + others),
                      f"{tag}{name} lies under no shared image's home and no other image ({rect})")
            faults = [line for line in (out / f"game{int(full)}.log").read_text(errors="replace").splitlines() if line.startswith("image:")]
            check(not faults and game.status().get("vsync", 0) > 0, f"{tag}the LOAD menu opened and runs, no image fault ({faults[:2]})")
        finally:
            game.close()

    scenario(False)
    scenario(True)
    if failures:
        print(f"FAIL image tenant: {len(failures)} check(s)")
        return 1
    print("image_tenant_smoke: all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
