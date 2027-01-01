#!/usr/bin/env python3
"""The renderer's list ids are not the game's state: the game's state is the same whether or not a setting begins more lists.

    python3 pc/tests/render_ids_parity_smoke.py [--card pc/build/test-saves]

From one mark in the save room (Vulkan), the game runs TICKS vsyncs with the walls classic (no list for seeing Ashley through
walls), then again from the mark with the walls hole (gameplay_walls hole: a region list more for every room draw,
room_native.c hole_list). Every vsync's saved state must be the same but for the frame's draw items and packets (classic_parity's
state masks: they are the frame's output, not the game's state). The hole run must begin more lists than the classic run (RPC
render_stats lists_begun), or the check proves nothing.

Skipped without the card."""
import argparse
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402
import classic_parity  # noqa: E402

TICKS = 120
SETTINGS = "ui_menus 0\nwidescreen 0\nqol_skip_charging 0\ncamera_stick 0\ngameplay_walls classic\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    card = pathlib.Path(args.card)
    if not card.exists():
        print("SKIP: no test card", card)
        return 77
    failures = []

    def check(ok, what):
        print(("ok:   " if ok else "FAIL: ") + what)
        if not ok:
            failures.append(what)
        return ok

    work = OUT / "render_ids_parity"  # (the game's log stays for a failure)
    work.mkdir(parents=True, exist_ok=True)
    (work / "settings.cfg").write_text(SETTINGS)
    save_copy(card, work / "card.mcd")
    g = launch_at("save_room", card=str(work / "card.mcd"), fast=True, log=work / "game.log",
                  extra_env={"ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_TEST_INTERPOLATE": "0", "ROOD_GI": "0"})
    try:
        masks = classic_parity.state_masks(g)
        g.run(4)
        g.pause()
        g.mark()
        g.rewind()
        begun = lambda: g.call("render_stats")["lists_begun"]  # noqa: E731
        g.call("input", buttons=[], vsyncs=TICKS + 20)
        first = begun()
        g.digest("record", ticks=TICKS, masks=masks)
        g.until(lambda: g.digest("result")["recorded"] >= TICKS, guard=TICKS, what="the digest recorded")
        classic = begun() - first
        g.rewind()
        g.call("settings", apply=["gameplay_walls hole"])
        g.call("input", buttons=[], vsyncs=TICKS + 20)
        first = begun()
        g.digest("compare")
        g.until(lambda: g.digest("result")["ticks"] >= TICKS, guard=TICKS, what="the digest compared")
        result = g.digest("result")
        hole = begun() - first
        check(hole > classic, f"the walls hole begins more lists: {hole} against {classic} with the walls classic")
        check(result.get("error") == 0 and result.get("first_tick") == -1 and result.get("ticks") == result.get("recorded"),
              f"state parity, walls classic against hole: {result.get('ticks')} of {result.get('recorded')} vsyncs the same "
              f"(first difference {result.get('first_tick')} {result.get('first_pages')})")
    finally:
        g.close()
    print(f"{len(failures)} failure(s)" if failures else "PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
