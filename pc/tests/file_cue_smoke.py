#!/usr/bin/env python3
"""The file screens' two sounds stay apart: choosing a file plays the select sound, and the file's own done sound
(loaded, saved) starts only after the select sound has ended and file_cue_extra_ms more have passed.

    python3 pc/tests/file_cue_smoke.py [--card pc/build/test-saves] [--out DIR]

On the PS1 the memory card's access time stood between the two; the JSON saves finish in a frame, so the two sounds ran
together (the owner's report). The file step now waits on the select sound (main.c pc_file_cue_hold).

Continues from a private copy of the card into a temporary save folder (pc/save is never touched), watching the sound
driver's effect channels each vsync (RPC sfx: running, menu_vsync, file_cue) through:
  - the title's Continue > the list of saves > the newest save (TITLE 22C.c load);
  - DATA > SAVE > the NEW row at the save point (MENU7 260.c save);
  - DATA > LOAD > the newest save with file_cue_extra_ms 400 set over the settings RPC (MENU7 260.c load).
Checks for each: the select sound ran on a channel after the file was chosen, the done sound was played and never ran
while the select sound did, and it began at least file_cue_extra_ms after the select sound ended (the setting's own
beat, and file_cue_max_ms at most after the choice)."""
import argparse
import os
import pathlib
import shutil
import sys
import tempfile
import traceback

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, Game, save_copy  # noqa: E402
import card_fixtures as cf  # noqa: E402
import checkpoints  # noqa: E402
from ui_data_smoke import menu7_driver  # noqa: E402

SELECT, DONE = 5, 8  # VS_SFX_MENUSELECT, VS_SFX_FILEOPCOMPLETE (sfx.h)
DEFAULT_EXTRA_MS, DEFAULT_MAX_MS = 100, 2000


def vsyncs(ms):
    return ms * 60 // 1000


def trace(game, count):
    """Per vsync for `count` vsyncs: (vsync, the menu sounds running on a channel). Returns those and the last sfx reply."""
    rows = []
    reply = None
    for _ in range(count):
        reply = game.call("sfx")
        rows.append((game.status()["vsync"], set(reply["running"])))
        game.run(1)
    return rows, game.call("sfx")


def check_pair(check, what, rows, reply, extra_ms, chosen):
    """The select sound ran, the done sound came after it ended by at least extra_ms, and the two never overlapped."""
    selected = [v for v, running in rows if SELECT in running]
    done = [v for v, running in rows if DONE in running]
    cue = reply["file_cue"]
    check(reply["menu"][DONE] >= 1, f"{what}: the done sound was played ({reply['menu'][DONE]} times)")
    check(bool(selected), f"{what}: the select sound ran on an effect channel after the file was chosen "
                          f"(vsyncs {selected[:1]}..{selected[-1:]})")
    check(bool(done), f"{what}: the done sound ran on an effect channel (from vsync {done[:1]})")
    if not selected or not done:
        return
    both = [v for v, running in rows if SELECT in running and DONE in running]
    check(not both, f"{what}: no vsync with both sounds running ({both[:4]})")
    played = reply["menu_vsync"][DONE]
    check(played > selected[-1], f"{what}: the done sound is played (vsync {played}) after the select sound ends "
                                 f"(last running at {selected[-1]})")
    beat = played - cue["select_end"]
    # (the game looks at the channel once a game frame, this trace every vsync: a frame of two vsyncs apart at most)
    check(cue["select_end"] >= selected[-1] - 2 and beat >= vsyncs(extra_ms),
          f"{what}: the done sound starts {beat} vsyncs after the select sound ended (file_cue {cue}), "
          f"file_cue_extra_ms {extra_ms} is {vsyncs(extra_ms)}")
    check(played - chosen <= vsyncs(DEFAULT_MAX_MS) + 8,
          f"{what}: and within file_cue_max_ms of the choice ({played - chosen} vsyncs)")


def launch(out, name, env):
    lights = pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=out))
    env = dict(env, ROOD_WINDOW="960x720", ROOD_LIGHTS=str(lights), ROOD_GI="0")
    game = Game.launch(fast=True, log=out / f"{name}.log", extra_env=env,
                       socket_path=f"/tmp/rood-file-cue-{name}-{os.getpid()}.sock")
    game.call("graphics", interpolate=False)
    game.call("ui_menu", modern=False)
    return game


def run(cards, out, check):
    saves = out / "saves"
    imported = out / "import1.mcd"
    save_copy(cards.card1, imported)
    env = {"ROOD_CARD1": "", "ROOD_CARD2": "", "ROOD_SAVE_DIR": str(saves),
           "ROOD_SAVE_IMPORT1": str(imported), "ROOD_SAVE_IMPORT2": ""}
    game = launch(out, "cue", env)
    try:
        settings = game.call("settings", get="file_cue_extra_ms")
        check(settings.get("line") == f"file_cue_extra_ms {DEFAULT_EXTRA_MS}",
              f"the setting file_cue_extra_ms is {DEFAULT_EXTRA_MS} by default ({settings.get('line')})")

        # The title's Continue: Start, Circle (Continue), Circle on the newest save in the list.
        checkpoints._title(game)
        game.press("start", vsyncs=4, settle=90)
        game.press("circle", vsyncs=3, settle=90)
        game.call("sfx", reset=True)
        chosen = game.status()["vsync"]
        game.call("input", buttons=["circle"], vsyncs=3)
        rows, reply = trace(game, 150)
        check_pair(check, "title Continue > load", rows, reply, DEFAULT_EXTRA_MS, chosen)
        game.until(lambda: game.state()["player"] is not None, step=30, guard=120, what="the save room")
        game.run(120)

        # DATA > SAVE > the NEW row.
        menu = menu7_driver(game, "C", out, modern=False)
        menu.open_data()
        menu.chooser(0)
        menu.file_rows(0)
        game.call("sfx", reset=True)
        chosen = game.status()["vsync"]
        writes = menu.writes()
        game.call("input", buttons=["circle"], vsyncs=4)
        rows, reply = trace(game, 150)
        check(menu.writes() > writes, "DATA > SAVE wrote the save")
        check_pair(check, "DATA > SAVE", rows, reply, DEFAULT_EXTRA_MS, chosen)
        menu.back_out()

        # DATA > LOAD with a longer beat, set over RPC.
        game.call("settings", apply="file_cue_extra_ms 400")
        menu.open_data()
        menu.chooser(1)
        menu.file_rows(0)
        game.call("sfx", reset=True)
        chosen = game.status()["vsync"]
        game.call("input", buttons=["circle"], vsyncs=4)
        rows, reply = trace(game, 150)
        check_pair(check, "DATA > LOAD (file_cue_extra_ms 400)", rows, reply, 400, chosen)
    finally:
        game.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=None)
    parser.add_argument("--out")
    args = parser.parse_args()
    card = pathlib.Path(args.card) if args.card else cf.default_save()
    if not card.exists():
        print("SKIP: no memory card", card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "file_cue"
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True, exist_ok=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    try:
        with cf.card_guard(out / "cards", source=card) as cards:
            run(cards, out, check)
    except Exception as e:  # noqa: BLE001
        traceback.print_exc()
        check(False, f"{type(e).__name__}: {e}")
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
