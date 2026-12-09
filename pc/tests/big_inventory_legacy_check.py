#!/usr/bin/env python3
"""The bigger bag's old saves on JSON saves (pc/src/bigbag.h, pc_bigbag_imported in bigbag_file.c).

Saves made by the bigger bag before the JSON saves keep its second half at the end of the storage sidecar, and a bag
file (RBAG) written against the save's game bytes. A --big-inventory build Continues each kind of old save; the
second half must be back in the bag (a weapon tagged "BBag" in slots 9-16 and an armour of material 0x7B7B in slots
17-32, as big_inventory_journey_check.py makes them) and the container must hold the player's items only:

  --rsav DIR     a save folder with BASLUS-01040VAG2.rsav/.container/.bigbag: converted to JSON by this build
                 (the bag file is written again against the JSON)
  --migrated DIR the same converted by a build without the bag first (JSON beside the RSAV, the bag file still
                 names the RSAV): taken back only because the storage still ends with the second half
  --card CARD    a card file with <card>.container2 and <card>.bigbag2, imported into a new save folder

Each input is copied first; nothing given is changed.

    ROOD_BINARY=pc/build/boot64_callo_biginv/rood_battle_probe \\
        python3 pc/tests/big_inventory_legacy_check.py [--rsav DIR] [--migrated DIR] [--card CARD]"""
import argparse
import pathlib
import shutil
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, Game  # noqa: E402
import checkpoints  # noqa: E402
import card_fixtures as cf  # noqa: E402

WEAPONS, ARMOR, BAG_BYTES = 0x0, 0xC80, 0x1D00
W_REC, A_REC = 0x20, 0x28
TAIL = [1, 1, 1, 0, 1, 0]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--rsav")
    parser.add_argument("--migrated")
    parser.add_argument("--card")
    args = parser.parse_args()
    out = OUT / "big_inventory_legacy"
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    failures = []

    def check(ok, what):
        print(("ok:   " if ok else "FAIL: ") + what, flush=True)
        if not ok:
            failures.append(what)

    def run(tag, saves, sidecar, import1=""):
        _, items = cf.parse_store(sidecar.read_bytes())
        want = [len(c) - (TAIL[i] if i < 6 else 0) for i, c in enumerate(items)]
        env = {"ROOD_CARD1": "", "ROOD_CARD2": "", "ROOD_SAVE_DIR": str(saves), "ROOD_SAVE_IMPORT1": import1,
               "ROOD_SAVE_IMPORT2": "", "ROOD_GI": "0", "ROOD_AUDIO": "none"}
        g = Game.launch(fast=True, log=out / f"{tag}.log", extra_env=env)
        try:
            g.call("ui_menu", modern=False)
            checkpoints._drive(g, "save_room", checkpoints.CHECKPOINTS["save_room"][1])
            counts = g.call("resident")["counts"]
            check(counts == want, f"{tag}: the container is the player's items ({counts}, want {want})")
            inv = g.data("vs_main_inventory", BAG_BYTES)
            check(any(inv[WEAPONS + i * W_REC + 8:WEAPONS + i * W_REC + 12] == b"BBag" for i in range(8, 16)),
                  f"{tag}: the tagged weapon is in the bag's second half")
            check(any(inv[ARMOR + i * A_REC + 36:ARMOR + i * A_REC + 38] == b"\x7b\x7b" for i in range(16, 32)),
                  f"{tag}: the tagged armour is in the bag's second half")
        finally:
            g.close()
        log = (out / f"{tag}.log").read_text(errors="replace")
        print("\n".join("    " + l for l in log.splitlines() if "[bigbag]" in l))

    if args.rsav:
        saves = out / "rsav"
        shutil.copytree(args.rsav, saves)
        run("RSAV folder", saves, saves / "slot1/BASLUS-01040VAG2.container")
        check((saves / "slot1/BASLUS-01040VAG2.json").exists(), "RSAV folder: converted to JSON")
    if args.migrated:
        saves = out / "migrated"
        shutil.copytree(args.migrated, saves)
        run("migrated by a plain build", saves, saves / "slot1/BASLUS-01040VAG2.container")
    if args.card:
        work = out / "card"
        work.mkdir()
        card = work / "import1.mcd"
        shutil.copyfile(args.card, card)
        for ext in (".container2", ".bigbag2"):
            shutil.copyfile(args.card + ext, str(card) + ext)
        run("card import", work / "saves", pathlib.Path(str(card) + ".container2"), import1=str(card))
        check((work / "saves/slot1/BASLUS-01040VAG2.bigbag").exists(), "card import: the bag file moved beside the JSON")
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
