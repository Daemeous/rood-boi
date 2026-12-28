#!/usr/bin/env python3
"""Draw items set the draw state and draw their rectangles and polygons as items, not as GP0 words (B9 slices 2 to 4,
pc/docs/plans/2026-12-22-off-the-ps1-remaining.md).

    python3 pc/tests/item_state_smoke.py --card CARD [--out DIR]

A state item (the drawing area, a draw mode, the mask bit, a copy), an item's texture window, the mode set before a textured polygon, the mode a
flat item draws with and the mode a bracketed or AFTER item leaves are applied by the item walk as they are (draw_items.c draw_one,
boot_runtime.c pc_draw_state_*). RPC draw_state reports the walk's running state, the commands the GPU decoder took for items by class, and
the primitives drawn in the inherited mode by where they were drawn. A tile or a sprite, a polygon or a screen quad is drawn from its
fields (boot_runtime.c pc_draw_item_rect, pc_draw_item_poly), as the decoder drew its packet.

1. The title, its menu and its LOAD's list of saves walked; the save room with MENU7's Data list of saves: the decoder takes no
   state command, no rectangle and no polygon for an item (state 0, rect 0, poly 0) while it still takes their lines; primitives drawn in
   the inherited mode in the walk, among a text record's published items and in kept runs (the draws at once).
2. Inheritance at a draw at once (RPC item_draw): a mode item sets the blend, and a semi-transparent tile that carries no mode draws with it
   (adding: 96 + 32 = 128; subtracting: 96 - 32 = 64).
3. A save state taken with the game paused between two game frames resumes, in a new process, with the walk's running draw state as it was
   (the draw mode's page and blend, the texture window, the mask bits, the drawing area): the state the next item inherits.
SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import sys
import tempfile
import time

import numpy as np
from PIL import Image

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402

failures = []
STATE_KEYS = ("mode", "blend", "window", "mask_set", "mask_check", "area")


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def route_counts(out, card):
    """1: the commands decoded for items and the inherited primitives over the title, its LOAD and the save room's Data list."""
    from checkpoints import launch_at
    import classic_parity as cp
    words, inh = {}, {}

    def add(g):
        s = g.call("draw_state")
        for total, part in ((words, s["item_words"]), (inh, s["inherited"])):
            for k, v in part.items():
                total[k] = total.get(k, 0) + v

    g = launch_at("title", card=str(card), fast=True, log=out / "game-counts.log", extra_env={"ROOD_OUT": str(out)})
    try:
        g.call("draw_state", reset=True)
        g.run(60)
        g.press("start", vsyncs=4, settle=90)
        g.press("circle", vsyncs=3, settle=90)
        for b in ("down",) * 4 + ("up",) * 4:
            g.press(b, vsyncs=3, settle=6)
        g.run(40)
        add(g)
    finally:
        g.close()
    g = launch_at("save_room", card=str(card), fast=True, log=out / "game-room.log", extra_env={"ROOD_OUT": str(out)})
    try:
        g.call("draw_state", reset=True)
        g.run(60)
        cp.data_files_open(g)
        g.run(60)
        add(g)
    finally:
        g.close()
    print(f"  counts: {words} inherited {inh}", flush=True)
    check(words["line"] > 0, f"the decoder drew the items' lines ({words})")
    check(words["state"] == 0, f"the decoder took no state command for an item ({words['state']})")
    check(words["rect"] == 0, f"the decoder took no rectangle for an item: tiles and sprites are drawn from their fields ({words['rect']})")
    check(words["poly"] == 0, f"the decoder took no polygon for an item: polygons and screen quads are drawn from their fields ({words['poly']})")
    check(inh["walk"] > 0, f"primitives drawn in the inherited mode in the walk ({inh['walk']})")
    check(inh["published"] > 0, f"... among a text record's published items ({inh['published']})")
    check(inh["kept"] > 0, f"... in kept runs, the draws at once ({inh['kept']})")


def route_now(out, card):
    """2: a tile without a mode drawn at once inherits the mode item's blend before it."""
    from checkpoints import launch_at
    g = launch_at("title", card=str(card), fast=True, log=out / "game-now.log", extra_env={"ROOD_OUT": str(out)})
    try:
        g.run(30)
        g.call("draw_state", reset=True)
        base_x, base_y = 640, 256  # (VRAM the title does not use)
        cases = {"adding": (0x20, 128), "subtracting": (0x40, 64)}
        items = []
        for k, (mode, _) in enumerate(cases.values()):
            x = 8 + 40 * k
            items += [{"kind": "tile", "xy": [x, 8], "size": [32, 32], "rgb": [96, 96, 96], "mode": 0},
                      {"kind": "mode", "mode": mode},
                      {"kind": "tile", "xy": [x + 4, 12], "size": [24, 24], "rgb": [32, 32, 32], "semi": True}]
        g.call("item_draw", area_x=base_x, area_y=base_y, area_w=128, area_h=64, offset_x=base_x, offset_y=base_y, items=items)
        path = out / "target.ppm"
        g.call("gpu_dump", path=str(path))
        image = np.asarray(Image.open(path).convert("RGB")).astype(int)
        path.unlink()
        scale = image.shape[1] // 1024
        for k, (name, (_, want)) in enumerate(cases.items()):
            x, y = base_x + 8 + 40 * k + 8, base_y + 20
            got = int(np.median(image[y * scale:(y + 8) * scale, x * scale:(x + 8) * scale, 1]))
            check(abs(got - want) <= 8, f"draw at once: a tile with no mode after a mode item {name} draws with its blend ({got}, {want} wanted)")
        inh = g.call("draw_state")["inherited"]
        check(inh["now"] >= 2, f"the tiles were drawn in the inherited mode at once ({inh['now']})")
    finally:
        g.close()


def route_saved(out, card):
    """3: the walk's running draw state through a save state, into a new process."""
    from checkpoints import launch_at
    import rood_rpc
    g = launch_at("title", card=str(card), fast=True, log=out / "game-saved.log", extra_env={"ROOD_OUT": str(out)})
    snap = out / "item-state.state"
    try:
        g.run(60)
        g.press("start", vsyncs=4, settle=90)
        g.press("circle", vsyncs=3, settle=90)  # (LOAD's list of saves: a draw state of its own)
        g.pause(True)
        before = {k: v for k, v in g.call("draw_state").items() if k in STATE_KEYS}
        g.call("snapshot", action="save", path=str(snap))
        deadline = time.monotonic() + 60
        while not snap.exists() and time.monotonic() < deadline:
            time.sleep(0.1)
        check(before == {k: v for k, v in g.call("draw_state").items() if k in STATE_KEYS}, "the save left the draw state as it was")
    finally:
        g.close()
    print(f"  saved: {before}", flush=True)
    check((before["mode"] & 0x1ff) != 0 or before["window"] != 0 or before["area"]["frame"] != -1,
          "the state saved is one a new game does not begin with (a page, a window or a frame named)")
    f = rood_rpc.Game.launch(snapshot=snap, card=str(card), fast=True, log=out / "game-resumed.log",
                             socket_path=f"/tmp/rood-item-state-{os.getpid()}.sock")
    try:
        after = {k: v for k, v in f.call("draw_state").items() if k in STATE_KEYS}
        print(f"  resumed: {after}", flush=True)
        for k in STATE_KEYS:
            check(after[k] == before[k], f"resumed in a new process: {k} as saved ({after[k]}, {before[k]} saved)")
    finally:
        f.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--card", default=str(default_save()))
    ap.add_argument("--out", default=None)
    args = ap.parse_args()
    card = pathlib.Path(args.card)
    if not card.exists():
        print("SKIP: no pinned test card")
        return 77
    out = pathlib.Path(args.out) if args.out else pathlib.Path(tempfile.mkdtemp(prefix="item-state-"))
    out.mkdir(parents=True, exist_ok=True)
    route_counts(out, card)
    route_now(out, card)
    route_saved(out, card)
    print(f"{len(failures)} failure(s)" if failures else "item_state_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
