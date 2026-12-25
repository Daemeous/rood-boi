#!/usr/bin/env python3
"""The texture resources (T5-7b, pc/src/gpu_hw.c "the texture resources", vk_hw.c tex_pages / tex_palettes / tex_table).

    python3 pc/tests/tex_resources_smoke.py [--card pc/save/card1.mcd]

ROOD_TEX_CHECK=1 fills the page and palette resources for every textured draw and compares what the draw reaches with the sampled copy of VRAM (what the shaders
read; the draws read the resources whenever they are current). In the save room and with a menu open the game must print
"[tex] check: N boxes compared ..., 0 texels differ, ... M draws read the resources" at exit, with boxes compared, fills and draws > 0; and
RPC render_stats rect_reads: no draw, native list, atlas motion or ray reads the VRAM image's R16UI rectangle.
Vulkan only (the resources are the Vulkan renderer's)."""
import argparse
import pathlib
import re
import shutil
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from checkpoints import launch_at  # noqa: E402
from port_arena_smoke import default_card  # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_card()))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(tempfile.mkdtemp(prefix="tex-resources-"))
    shutil.copyfile(args.card, out / "card1.mcd")
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    game = launch_at("save_room", card=out / "card1.mcd", fast=True, log=out / "game.log",
                     extra_env={"ROOD_TEX_CHECK": "1", "ROOD_GI": "1"})
    try:
        game.run(240)
        game.press("triangle", vsyncs=4, settle=60)
        game.run(120)
        stats = game.call("render_stats")
        ray_query = bool(game.call("graphics").get("lighting_caps", {}).get("ray_query"))
        reads = stats.get("rect_reads", {})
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
    # What reads the VRAM image's R16UI rectangle (RPC render_stats rect_reads; T5 slice 4, A5): nothing, every reader is on the resources.
    pairs = stats.get("gi_tex_pairs", 0)
    if ray_query:
        check(pairs > 0, f"the rays (GI on) keep {pairs} page and palette pairs: their part of the count is measured")
    else:
        print("SKIP (rays only): no ray query on this GPU, so no scene is captured and rays_full measures nothing; the other checks run")
    held = ("draws", "text", "lists", "atlas", "rays_full")
    check(bool(reads) and all(reads.get(k, -1) == 0 for k in held), f"nothing of {', '.join(held)} reads the VRAM rectangle ({reads})")
    for line in [l for l in log.splitlines() if l.startswith("[tex] page")][:8]:
        print(line)
    print(f"{len(failures)} failure(s)" if failures else "tex_resources_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
