#!/usr/bin/env python3
"""GPU time per pass in two scenes at 3840x2160 with a user's settings (ROOD_PERF; RPC perf): Ashley standing in a
save point, and a spell cast in battle. Not pass/fail: it prints a table of GPU ms per timed frame, per pass, and
how many times each pass ran per timed frame.

    ROOD_ARCH=64 python3 pc/tests/gpu_scene_bench.py [--scene save|spell|both] [--spell ID] [--settings FILE]
                                                      [--seconds 6] [--size 3840x2160] [--out DIR]

The game runs in real time (the display simulated at 60 Hz), so the numbers are what a player's machine would
see per refresh, less the monitor's own vsync wait."""
import argparse
import json
import os
import pathlib
import shutil
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from checkpoints import launch_at  # noqa: E402
from rood_rpc import save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402


def sample(g, seconds, label, rows):
    g.call("perf", reset=True)
    g.call("present_stats", reset=True)
    time.sleep(seconds)
    perf = g.call("perf", reset=True)
    st = g.call("present_stats")
    sec, runs = perf.get("sections", {}), perf.get("section_runs", {})
    rows.append((label, perf, st))
    print(f"--- {label}: GPU {perf['gpu_ms']:.2f} ms avg, {perf['gpu_max_ms']:.2f} max over {perf['frames']} timed frames "
          f"({perf['frames'] / seconds:.1f}/s); presents {st.get('presents_per_second', 0):.1f}/s fields "
          f"{st.get('fields_per_second', 0):.1f}/s; present interval max {st.get('interval_ms', {}).get('max', 0):.1f} ms, "
          f"over 18/25/40/100 ms: " + "/".join(str(st.get('interval_ms', {}).get(f'over_{k}', 0)) for k in (18, 25, 40, 100)), flush=True)
    for name, ms in sorted(sec.items(), key=lambda kv: -kv[1]):
        print(f"      {name:18s} {ms:8.3f} ms/frame  x{runs.get(name, 0):.2f}/frame", flush=True)
    cpu, marks = perf.get("cpu_sections", {}), perf.get("cpu_marks", {})
    counts = perf.get("cpu_counts", {})
    if counts:
        print("      per frame: " + ", ".join(f"{k} {v:.1f}" for k, v in counts.items() if k in ("passes", "barriers", "gpu_copies")), flush=True)
    if cpu:
        print("      cpu ms/vsync: " + ", ".join(f"{k} {v:.2f}" for k, v in sorted(cpu.items(), key=lambda kv: -kv[1]) if v >= 0.05), flush=True)
    if marks:
        print("      cpu marks ms/image: " + ", ".join(f"{k} {v:.2f}" for k, v in sorted(marks.items(), key=lambda kv: -kv[1]) if k != "images" and v >= 0.05), flush=True)
    for k in ("gi_traced", "gi_reused", "gi_gpu_ms", "gi_interval"):
        if k in perf:
            print(f"      {k} {perf[k]}")
    return perf


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--scene", default="both")
    parser.add_argument("--spell", type=int, default=-1)
    parser.add_argument("--dump", default="", help="instead of timing: a picture of the scene (the save point, or the cast) paused, at this path")
    parser.add_argument("--dump-after", type=int, default=60, help="game frames after the cast starts")
    parser.add_argument("--list", action="store_true")
    parser.add_argument("--settings", default="")
    parser.add_argument("--set", action="append", default=[], help="settings lines appended (after --settings)")
    parser.add_argument("--seconds", type=float, default=6)
    parser.add_argument("--size", default="3840x2160")
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", default="")
    parser.add_argument("--away", type=int, default=0, help="save scene: alternate standing in the save point and this many world units away (a control)")
    parser.add_argument("--cold-cast", action="store_true", help="delete the Vulkan pipeline cache (ROOD_VK_PIPELINE_CACHE must name a scratch file) before the cast's own launch, so the first cast compiles with a cold cache")
    parser.add_argument("--window", action="store_true", help="a real desktop window and its real vsync/compositor, not the headless simulated display")
    args = parser.parse_args()
    out = pathlib.Path(args.out or tempfile.mkdtemp(prefix="gpu-bench-")).resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    card = out / "saves"
    save_copy(args.card, card)
    for d in ("prefabs", "lighting", "lights", "photos", "plugin_data"):
        (out / d).mkdir()
    if args.settings:
        lines = [x for x in pathlib.Path(args.settings).read_text().splitlines() if not x.startswith(("display", "dev_window"))]
        (out / "settings.cfg").write_text("\n".join(lines) + "\n")
    else:
        (out / "settings.cfg").write_text("")
    with open(out / "settings.cfg", "a") as f:
        for line in args.set:
            f.write(line + "\n")
    env = {"ROOD_WINDOW": args.size, "ROOD_GI": "1", "ROOD_PERF": "1",
           "ROOD_SETTINGS": str(out / "settings.cfg"), "ROOD_LIGHTS": str(out / "lights"), "ROOD_PREFABS": str(out / "prefabs"),
           "ROOD_LIGHTING": str(out / "lighting"), "ROOD_OUT": str(out), "ROOD_PHOTOS": str(out / "photos"),
           "ROOD_PLUGIN_DATA": str(out / "plugin_data")}
    if not args.window:
        env["ROOD_PRESENT_SIM_HZ"] = "60"
    rows = []
    if args.scene in ("save", "both"):
        g = launch_at("save_room", card=card, fast=False, window=args.window, log=out / "save.log", extra_env=env)
        try:
            g.pause(False)
            time.sleep(8)  # the traced light settles
            if args.dump:
                g.pause()
                path = pathlib.Path(args.dump)
                path.unlink(missing_ok=True)
                g.call("present_dump", path=str(path))
                for _ in range(100):
                    if path.exists() and path.stat().st_size > 0:
                        break
                    time.sleep(0.1)
                time.sleep(0.3)
                return 0
            if args.away:
                import struct
                axis = (448, 576)  # the save point's axis in the first save room
                for k in range(3):
                    for label, dx in (("save point", 0), ("away", args.away)):
                        g.store_data("vs_actors_actorRecords[0]->instance.position", struct.pack("<hhh", axis[0] + dx, 0, axis[1]))
                        time.sleep(3)
                        sample(g, args.seconds, label, rows)
            else:
                sample(g, args.seconds, "save point", rows)
        finally:
            g.close()
    if args.scene in ("spell", "both"):
        import skip_charging_smoke as smoke
        import charge_skip_soak as soak
        import effect_census as census
        g = launch_at("save_room", card=card, fast=True, log=out / "warp.log", extra_env=env)
        snap = out / "room.snap"
        try:
            census.warp(g, *smoke.ROOM, enemies=True)
            g.run(smoke.APPROACH)
            g.call("snapshot", action="save", path=str(snap))
        finally:
            g.close()
        if args.cold_cast:
            cache = os.environ.get("ROOD_VK_PIPELINE_CACHE", "")
            if not cache or cache == "0":
                sys.exit("--cold-cast needs ROOD_VK_PIPELINE_CACHE=<scratch file>")
            pathlib.Path(cache).unlink(missing_ok=True)
        r = soak.Soak("gpu_bench", snap, card, env, out, None, fast=False, window=args.window)
        g = r.g
        try:
            r.prepare()
            g.call("skip_charging", mode="skip", who="all", pin=smoke.PIN, name=smoke.NAME_SECONDS)
            spells = []
            for name, size in (("warlock", 18), ("shaman", 6), ("sorcerer", 18), ("enchanter", 8)):
                for i in g.data(f"vs_battle_{name}SpellIds", size):
                    g.store(f"vs_main_actions[{i}].unlocked", 1)
                    spells.append(i)
            g.run(4)
            g.pause()
            g.mark()
            g.call("action", capture=True)
            r.refill()
            r.shell("magick")
            for _ in range(6):
                if r.ui()["magick"].get("sub") == "warlock":
                    break
                g.press("r2", vsyncs=3, settle=4)
            if args.list:
                for school in r.ui()["magick"]["schools"]:
                    print(school.get("id"), [(x["id"], x.get("name")) for x in school["spells"]])
                return 0
            r.act("capture")
            g.call("action", capture=False)
            g.rewind()
            g.run(20)
            r.refill()
            before = g.call("action")["started"]
            print("cast", g.call("action", id=args.spell), flush=True)
            for _ in range(60):
                g.run(2)
                if g.call("action")["started"] > before:
                    break
            if args.dump:
                g.run(args.dump_after)
                path = pathlib.Path(args.dump)
                path.unlink(missing_ok=True)
                g.call("present_dump", path=str(path))
                for _ in range(100):
                    if path.exists() and path.stat().st_size > 0:
                        break
                    time.sleep(0.1)
                time.sleep(0.3)
                return 0
            g.pause(False)
            for k in range(8):
                sample(g, 0.6, f"spell {args.spell} +{k * 0.6:.1f}s", rows)
                rs = g.call("render_stats")
                print("      render_stats", {key: rs[key] for key in ("native_triangles", "translucent_polygons", "effect_polygons", "effect_markers", "legacy_effect_triangles", "instances") if key in rs}, flush=True)
        finally:
            g.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
