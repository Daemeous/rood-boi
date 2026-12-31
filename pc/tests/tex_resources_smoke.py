#!/usr/bin/env python3
"""The texture resources (T5-7b, pc/src/gpu_hw.c "the texture resources", vk_hw.c tex_pages / tex_palettes / tex_table).

    python3 pc/tests/tex_resources_smoke.py [--card pc/build/test-saves]

ROOD_TEX_CHECK=1 compares the page layer and palette every textured draw reads with the renderer's texture memory's own packed words,
decoded on their own (pc_tex_read; not tex_provider's decoded page and CLUT, which the resources are filled from). In the save room and with a menu open the game must print
"[tex] check: N boxes compared ..., 0 texels differ, ... M draws read the resources" at exit, with boxes compared, fills and draws > 0; and
RPC render_stats tex_unresolved: no draw, native list, atlas motion or ray draws without its resources made current.

The rewind case (gpu_hw.c tex_keep_floor, gpu_hw_photo.inc pc_hw_photo_rewind_restore_now): a rewind keeps only what its frames draw
with. A mark in the save room, then rooms warped through until the texture pools have turned over many times, then a rewind: the mark's
frames come back with their recordings' numbers from before, their draws resolved again. Before the floor, the next frames kept every
layer and palette slot stamped since the mark, the abandoned timeline's, and the fills they needed were refused (their draws
untextured): here the main menu, opened as the rewound game runs on. Checked after each rewind, a vsync at a time for STEPS vsyncs: no
fill refused and no draw, list or text left unresolved. Then the floor lets nothing go that a restored frame still draws: after each of
REWINDS rewinds in a row (each to the mark, older than the restore before it), the photo mode's render at the rewind (the restored
frames drawn again: gpu_hw_photo.inc photo_displayed_recording, with no vsync run) and the picture SETTLE vsyncs on are the first
rewind's. (The window itself keeps the abandoned timeline's last image until frames begun after the rewind are drawn:
pc_hw_restore_held.)

    --cases resources,rewind (the default: both)

Vulkan only (the resources are the Vulkan renderer's)."""
import argparse
import os
import pathlib
import re
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from rood_rpc import save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from analog_common import warp  # noqa: E402
from classic_parity import menu_close  # noqa: E402

ROOMS = [(9, 18), (48, 21)] * 6  # (the rewind case: warped through after the mark, each warp loads the room's pages again)
REWINDS = 3
STEPS = 60  # vsyncs stepped one at a time after each rewind
SETTLE = 20  # vsyncs after the rewind for the second picture


def resources(out, check):
    game = launch_at("save_room", card=out / "card1.mcd", fast=True, log=out / "game.log",
                     extra_env={"ROOD_TEX_CHECK": "1", "ROOD_GI": "1"})
    try:
        game.run(240)
        game.press("triangle", vsyncs=4, settle=60)
        game.run(120)
        stats = game.call("render_stats")
        ray_query = bool(game.call("graphics").get("lighting_caps", {}).get("ray_query"))
        reads = stats.get("tex_unresolved", {})
    finally:
        game.close()
    log = (out / "game.log").read_text(errors="replace")
    summary = re.findall(r"\[tex\] check: (\d+) boxes compared \((\d+) texels\), (\d+) texels differ, (\d+) boxes skipped, (\d+) fills, (\d+) draws read the resources, (\d+) native lists", log)
    check(bool(summary), "the check ran and reported at exit")
    if summary:
        boxes, texels, bad, skipped, fills, draws, lists = map(int, summary[-1])
        check(boxes > 50 and fills > 10, f"{boxes} boxes ({texels} texels) compared, {fills} fills, {skipped} skipped")
        check(bad == 0, f"0 texels differ ({bad})")
        check(draws > 50, f"{draws} draws read the resources")
        check(lists > 20, f"{lists} native lists read the resources")
    # What draws without its resources made current (RPC render_stats tex_unresolved; T5 slice 4, A5): nothing.
    pairs = stats.get("gi_tex_pairs", 0)
    if ray_query:
        check(pairs > 0, f"the rays (GI on) keep {pairs} page and palette pairs: their part of the count is measured")
        tables = re.findall(r"\[tex\] rays: (\d+) tables checked, (\d+) entries differ", log)
        check(bool(tables) and int(tables[-1][0]) > 10 and int(tables[-1][1]) == 0,
              f"the rays' resolved table, read back after every refresh, names their pairs' current layers and slots ({tables[-1] if tables else None})")
    else:
        print("SKIP (rays only): no ray query on this GPU, so no scene is captured and rays_full measures nothing; the other checks run")
    held = ("draws", "text", "lists", "atlas", "rays_full")
    check(bool(reads) and all(reads.get(k, -1) == 0 for k in held), f"nothing of {', '.join(held)} draws without its resources ({reads})")
    for line in [l for l in log.splitlines() if l.startswith(("[tex] logical page", "[tex] palette slot", "[tex] the rays' table"))][:8]:
        print(line)


def rewind(out, check):
    g = launch_at("save_room", card=out / "card1.mcd", fast=True, log=out / "rewind.log",
                     extra_env={"ROOD_WINDOW": "960x720", "ROOD_GI": "0"},
                     socket_path=f"/tmp/rood-rewind-keep-{os.getpid()}.sock")

    def stats():
        s = g.call("render_stats")
        u = s["tex_unresolved"]
        return s["fills_refused"], u["draws"] + u["lists"] + u["text"]

    def photo(name):
        """The photo mode's render of the held game (no vsync run), the HUD hidden."""
        def lua(code):
            r = g.repl("eval", session="rewind-keep", plugin="rood.photo", code=code)
            if not r.get("ok"):
                raise rood_rpc.RpcError(f"{code}: {r.get('error')}")
        vsync = g.status()["vsync"]
        lua("return rood.game.pause()")
        deadline = time.monotonic() + 30
        while g.call("photo")["phase"] != "held" and time.monotonic() < deadline:
            time.sleep(0.02)
        lua("return rood.ui.hide { hud = true }")
        g.wait_presents(8)
        picture = shot(name)
        lua("rood.ui.show() rood.game.resume() return true")
        g.wait_presents(4)
        check(g.status()["vsync"] == vsync, f"{name}: drawn with no vsync run (vsync {vsync})")
        return picture

    def shot(name):
        p = out / f"{name}.ppm"
        p.unlink(missing_ok=True)
        g.call("present_dump", path=str(p))
        for _ in range(400):
            if p.exists() and p.stat().st_size:
                break
            time.sleep(0.05)
        time.sleep(0.2)
        return p.read_bytes()

    try:
        g.run(60)
        g.mark()
        for zone, room in ROOMS:
            check(warp(g, zone, room), f"warped to zone {zone} room {room}")
        st = g.call("render_stats")
        print("pool turned over: page fills", st["page_fills"], "palette fills", st["palette_fills"], flush=True)
        first = None
        for r in range(1, REWINDS + 1):
            g.rewind()
            at = photo(f"rewind-{r}-photo")
            refused0, unresolved0 = stats()
            affected = 0
            g.call("input", vsyncs=3, buttons=["triangle"])  # (the main menu: its pages and palettes filled in the frames after the rewind)
            for v in range(STEPS):
                g.run(1)
                refused, unresolved = stats()
                affected += refused > refused0 or unresolved > unresolved0
                refused0, unresolved0 = refused, unresolved
                if v + 1 == SETTLE:
                    settled = shot(f"rewind-{r}-settled")
            menu_close(g)
            check(affected == 0, f"rewind {r}: no fill refused and nothing unresolved in the {STEPS} vsyncs after it "
                                 f"(vsyncs with either: {affected})")
            if first is None:
                first = (at, settled)
            else:
                check(at == first[0], f"rewind {r}: the restored frames drawn again as at the first rewind")
                check(settled == first[1], f"rewind {r}: {SETTLE} vsyncs on, the picture of the first rewind's")
            if r < REWINDS:  # (the timeline abandoned again: the next rewind is to a mark older than this restore)
                for zone, room in ROOMS[:2]:
                    warp(g, zone, room)
    finally:
        g.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--cases", default="resources,rewind")
    args = parser.parse_args()
    cases = set(args.cases.split(","))
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(tempfile.mkdtemp(prefix="tex-resources-"))
    save_copy(args.card, out / "card1.mcd")
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    if "resources" in cases:
        resources(out, check)
    if "rewind" in cases:
        rewind(out, check)
    print(f"{len(failures)} failure(s)" if failures else "tex_resources_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
