#!/usr/bin/env python3
"""The texture resources' pools when full (pc/src/gpu_hw.c tex_alloc): a fill never lets the replay's recordings go, the slot a fill takes
from another palette is unbound from it, and the pictures are the ones a run with room to spare shows.

    python3 pc/tests/tex_pool_smoke.py [--card pc/build/test-saves] [--slots 48]

ROOD_TEX_SLOTS=N (56) gives the palette resources N slots, so the save room and its menu (many CLUTs) fill them all and every new palette
takes the slot used longest ago. Against a run with every slot, at the same vsyncs:
- RPC render_stats recordings_forgotten does not move while the menu is opened, held and closed (display-rate replay keeps its pair);
- fills_refused stays 0 (a frame's palettes always fit), and slots are taken while a native list's pairs are prepared (more pairs than free
  slots: a later pair never takes an earlier one's);
- ROOD_TEX_CHECK finds 0 texels and palette entries differing from the texture memory;
- display pacing (RPC present_stats, a simulated 144 Hz display) keeps every image in order and 144 / 59.94 images a field through the menu;
- the presented images match: after play, in the menu, and after a mark is restored, at once and after 120 more presents (the restore
  resolves its triangles' resources again as one prepared pass and keeps them as a kept recording's, so the fills that follow while its
  frames are shown take none of them); tex_unresolved draws and text are those of the run with every slot (no triangle loses its resources).
Vulkan only (the resources are the Vulkan renderer's)."""
import argparse
import os
import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from checkpoints import launch_at  # noqa: E402
from rood_rpc import save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402

SIM_HZ, FIELD_HZ = 144, 59.94  # a simulated display (present_pacing_smoke): the menu replayed at display rate


def run(out, label, card, slots):
    env = {"ROOD_TEX_CHECK": "1", "ROOD_GI": "0", "ROOD_PRESENT_SIM_HZ": str(SIM_HZ)}
    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"  # booted, not resumed: the title and the load fill the pool, and a resumed room alone does not
    if slots:
        env["ROOD_TEX_SLOTS"] = str(slots)
    game = launch_at("save_room", card=card, fast=True, log=out / f"{label}.log", extra_env=env)
    shots, stats = [], []
    try:
        game.call("graphics", interpolate=True, present_rate=0, present_pacing=1)
        game.run(240)
        stats.append(game.call("render_stats"))
        shots.append(game.present_screenshot(out / f"{label}-play.png"))
        game.call("present_stats", reset=True)
        game.press("triangle", vsyncs=4, settle=60)
        game.run(120)
        pacing = game.call("present_stats")
        shots.append(game.present_screenshot(out / f"{label}-menu.png"))
        game.press("triangle", vsyncs=4, settle=60)
        game.run(60)
        stats.append(game.call("render_stats"))
        game.pause(True)
        game.mark()
        game.pause(False)
        game.run(90)
        game.pause(True)
        game.rewind()
        game.wait_presents(10)
        shots.append(game.present_screenshot(out / f"{label}-rewind.png"))
        game.wait_presents(120)  # (the restored frames presented on: the held text's palettes prepared at every present meanwhile)
        shots.append(game.present_screenshot(out / f"{label}-rewind-later.png"))
        stats.append(game.call("render_stats"))
    finally:
        game.close()
    return shots, stats, pacing, (out / f"{label}.log").read_text(errors="replace")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--slots", type=int, default=56)  # (48: lists refused, the kept frames hold too much; 64: no slot taken mid-pass)
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(tempfile.mkdtemp(prefix="tex-pool-"))
    save_copy(args.card, out / "card1.mcd")
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    full_shots, full_stats, _, _ = run(out, "full", out / "card1.mcd", 0)
    shots, stats, pacing, log = run(out, "few", out / "card1.mcd", args.slots)
    fills = stats[-1].get("palette_fills", 0)
    check(fills > 2 * args.slots, f"{fills} palette fills over {args.slots} slots (the pool was filled and slots taken again)")
    forgotten = [s.get("recordings_forgotten", -1) for s in stats]
    check(forgotten[0] >= 0 and forgotten[1] == forgotten[0], f"no recordings let go across the menu (recordings_forgotten {forgotten})")
    per_field = pacing["images_per_field"]
    check(pacing["order_violations"] == 0 and abs(per_field["mean"] - SIM_HZ / FIELD_HZ) < 0.05,
          f"display pacing through the menu at {SIM_HZ} Hz: {pacing['order_violations']} order violations, {per_field['mean']:.3f} images a field "
          f"(want {SIM_HZ / FIELD_HZ:.3f}; counts {per_field['counts']})")
    check(stats[-1].get("fills_refused", -1) == 0, f"no fill refused ({stats[-1].get('fills_refused')})")
    taken = re.findall(r"\[tex\] pool: (\d+) layers and slots taken from a key, (\d+) of them while a pass was prepared", log)
    check(bool(taken) and int(taken[-1][1]) > 0,
          f"slots taken while a list, held text or the rays were prepared: {taken[-1] if taken else None} (the lists' pairs outnumber the free slots)")
    summary = re.findall(r"\[tex\] check: (\d+) boxes compared \((\d+) texels\), (\d+) texels differ", log)
    check(bool(summary) and int(summary[-1][0]) > 50 and int(summary[-1][2]) == 0, f"the check compared boxes, 0 texels differ ({summary[-1] if summary else None})")
    unresolved = [{k: s.get("tex_unresolved", {}).get(k, -1) for k in ("draws", "text")} for s in (full_stats[-1], stats[-1])]
    check(unresolved[1] == unresolved[0] and -1 not in unresolved[1].values(),
          f"no restored or presented triangle drew without its resources that drew with them with every slot ({unresolved[1]} vs {unresolved[0]})")
    for name, a, b in zip(("play", "menu", "rewind", "rewind-later"), full_shots, shots):
        diff = subprocess.run(["compare", "-metric", "AE", str(a), str(b), "null:"], capture_output=True, text=True).stderr.split()
        check(bool(diff) and diff[0] == "0", f"the {name} image matches the run with every slot ({diff[0] if diff else '?'} pixels differ: {a} vs {b})")
    for line in [l for l in log.splitlines() if l.startswith("[tex] ")][:8]:
        print(line)
    print(f"{len(failures)} failure(s)" if failures else "tex_pool_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
