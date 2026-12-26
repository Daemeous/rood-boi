#!/usr/bin/env python3
"""The tests' pinned saves (run.py --save, card_fixtures.default_save, every suite's --card default): a native save
folder, pc/build/test-saves, made once from the pinned card pc/build/test-card1.mcd by the game's own import. Imports
nothing of the game's at load: a test sets ROOD_ARCH before it imports rood_rpc, which picks the binary then."""
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))


def _checkouts():
    """This checkout, then the main checkout (a worktree finds the pins made there)."""
    roots = [ROOT]
    common = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], cwd=ROOT,
                            capture_output=True, text=True).stdout.strip()
    if common and pathlib.Path(common).parent != ROOT:
        roots.append(pathlib.Path(common).parent)
    return roots


def default_card():
    """The tests' pinned card image: $ROOD_TEST_CARD, else pc/build/test-card1.mcd (here, else in the main checkout),
    never the player's live card. The pin is made once from pc/save/card1.mcd (a copy; replace it to re-pin). Only the
    source of the pinned saves (default_save) and the card fixtures that still edit card images (card_fixtures.py)
    read it."""
    env = os.environ.get("ROOD_TEST_CARD")
    if env:
        return pathlib.Path(env)
    roots = _checkouts()
    for root in roots:
        pinned = root / "pc/build/test-card1.mcd"
        if pinned.exists():
            return pinned
    for root in roots:
        live = root / "pc/save/card1.mcd"
        if live.exists():
            pinned = root / "pc/build/test-card1.mcd"
            pinned.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(live, pinned)
            return pinned
    return ROOT / "pc/build/test-card1.mcd"


def make_test_saves(card, folder):
    """The native saves of card image `card` as a save folder at `folder` (slot1/BASLUS-01040VAGn.json, as
    pc/src/memory_card.c keeps them): the game's own import (RPC card {import}, null renderer), in a process of its
    own (this one may not have chosen its binary yet). False when the game or the card is missing."""
    card, folder = pathlib.Path(card), pathlib.Path(folder)
    if not card.is_file():
        return False
    env = dict(os.environ, ROOD_ARCH=os.environ.get("ROOD_ARCH", "64"))
    made = subprocess.run([sys.executable, __file__, str(card), str(folder)], env=env)
    return made.returncode == 0 and folder.is_dir()


def _make(card, folder):
    import rood_rpc
    if not rood_rpc.BINARY.exists():
        print(f"test_saves: no game at {rood_rpc.BINARY}: no test saves made", file=sys.stderr)
        return 1
    folder.parent.mkdir(parents=True, exist_ok=True)
    work = pathlib.Path(tempfile.mkdtemp(prefix="test-saves-", dir=folder.parent))
    try:
        game = rood_rpc.Game.launch(headless="null", log=work / "game.log", extra_env={
            "ROOD_SAVE_DIR": str(work / "saves"), "ROOD_SAVE_IMPORT1": "", "ROOD_SAVE_IMPORT2": "",
            "ROOD_CARD1": str(work / "absent1.mcd"), "ROOD_CARD2": str(work / "absent2.mcd"),
            "ROOD_OUT": str(work), "ROOD_CONTENT": str(work / "content")})
        try:
            reply = game.call("card", slot=0, **{"import": str(card)})
        finally:
            game.close()
        saves = sorted((work / "saves/slot1").glob("BASLUS-01040VAG*.json"))
        if not saves:
            print(f"test_saves: no saves imported from {card}: {reply.get('message')}", file=sys.stderr)
            return 1
        (work / "fixture/slot1").mkdir(parents=True)
        for save in saves:
            shutil.copyfile(save, work / "fixture/slot1" / save.name)
        if not folder.exists():  # (else another run made it meanwhile)
            os.rename(work / "fixture", folder)
        print(f"test_saves: {len(saves)} save(s) of {card} in {folder}")
        return 0
    finally:
        shutil.rmtree(work, ignore_errors=True)


def default_save():
    """The tests' pinned saves: a native save folder ($ROOD_TEST_SAVES, else pc/build/test-saves here, else in the main
    checkout), the JSON saves Game.launch copies into each game's save root. Made once from the pinned card
    (default_card: the game's own import); replace or delete it to re-pin. Suites that expect the save room need a save
    made there. $ROOD_TEST_CARD alone (no $ROOD_TEST_SAVES) gives that card image instead, imported by each game."""
    env = os.environ.get("ROOD_TEST_SAVES")
    if env:
        return pathlib.Path(env)
    if os.environ.get("ROOD_TEST_CARD"):
        return pathlib.Path(os.environ["ROOD_TEST_CARD"])
    for root in _checkouts():
        pinned = root / "pc/build/test-saves"
        if pinned.is_dir():
            return pinned
    pinned = ROOT / "pc/build/test-saves"
    pinned.parent.mkdir(parents=True, exist_ok=True)
    make_test_saves(default_card(), pinned)
    return pinned


if __name__ == "__main__":
    # python3 pc/tests/test_saves.py CARD FOLDER: the card's saves as a native save folder
    sys.exit(_make(pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])))
