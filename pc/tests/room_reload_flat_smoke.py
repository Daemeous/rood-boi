#!/usr/bin/env python3
"""Reloading rooms leaves nothing behind (player report: the frame rate fell in the Keep's run of identical corridor rooms and stayed low).

    python3 pc/tests/room_reload_flat_smoke.py [--card CARD] [--out DIR] [--rounds N]

From the save room, a round is the game's own door transition (RPC room_goto, scripts and enemies on) through
zone 29's rooms 6, 5, 4, 3, 2, 3, 4, 5, 6, 2 (rooms that share one room block: the disc is read into the same
memory each time and the room's meshes, texture effects and light caches are rebuilt or kept), then back to the
save room and 200 vsyncs. What the renderer and the matchers hold must be the same after every round as after the
second (the first warms the pipelines, the shadow atlas and the objects a first visit loads):
  - render_stats: meshes, mesh polygons, instances, lists;
  - the emissive matcher's texture uses (RPC emissive uses);
  - the frame's counted work per vsync (ROOD_PERF counters: passes, barriers, uploads, texels hashed), which does not
    depend on the machine's speed the way a time does;
  - the dynamic shadow casters;
  - what the traced lighting keeps (RPC render_stats gi_tex_pairs, gi_mover_entries: pages and palettes kept as resources, movers' acceleration structures);
  - the file checks a frame makes (ROOD_PERF counter file_stats): material detail's data files were stat'ed by every draw list, so a frame cost a
    stat per list, slow enough on Windows to cost 30 ms of every image (issue 28): at most two a vsync in every round;
  - the presenter's time (ROOD_PERF cpu_marks): the part of an image that holds the traced lighting update and the in-between image's drawing
    (gi_update; with the shadow-map path it is the replay's) stays within 3 times round 2's and 3 ms;
  - the process's resident memory (a bound, not equality: allocators move it a little).
Skips when the card or the disc has no zone 29.

    python3 pc/tests/room_reload_flat_smoke.py --tour [N]

The tour (Vulkan, the ray-query lighting engaged): the save room, then N rooms spread over every zone the disc has, then the save room again. The
(page, palette) pairs the rays keep as texture resources (render_stats gi_tex_pairs) were only ever added to, so a walk through the game left the last
room's behind every earlier room's, and every image refreshed all of them (and past the cap new ones were dropped without a word). Now:
  - the lighting is engaged: the save room keeps pairs;
  - back in the save room the table holds exactly what it did the first time (the others' were let go), though the tour kept more in between;
  - with the cap lowered (settings gi_tex_pairs_max, RPC settings) the table never holds more than the cap, and what did not fit is counted
    (gi_tex_pairs_dropped);
  - and raised again, the save room's own count returns."""
import argparse
import os
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402

ZONE = 29
ROUND = (6, 5, 4, 3, 2, 3, 4, 5, 6, 2)
SETTLE = 200
COUNTERS = ("passes", "barriers", "uploads", "upload_kb", "hashed_texels")
STATS_PER_VSYNC = 2.0
GI_FACTOR, GI_SLACK_MS = 3.0, 3.0
RSS_SLACK_MB = 24  # after the first round; a leak per reload would be several MB a round


def rss_mb(pid):
    try:
        for line in open(f"/proc/{pid}/status"):
            if line.startswith("VmRSS"):
                return int(line.split()[1]) / 1024
    except OSError:
        pass
    return None


def warp(g, zone, room, scripts):
    g.call("room_goto", zone=zone, room=room, enemies=scripts, scripts=scripts)
    for _ in range(80):
        g.run(20)
        if g.call("room_goto", action="status")["phase"] in (0, 4):
            return
    raise rood_rpc.RpcError(f"the warp to {zone}/{room} did not finish")


def sample(g, pid):
    g.call("perf", reset=True)
    g.run(SETTLE)
    perf = g.call("perf", reset=True)
    counts = perf.get("cpu_counts", {})
    stats = g.call("render_stats")
    row = {k: stats[k] for k in ("meshes", "mesh_polygons", "instances", "lists", "object_meshes_built") if k in stats}
    row["uses"] = len(g.call("emissive", action="uses", limit=1000000)["uses"])
    row["casters"] = g.call("hw_calls")["casters"]
    for name in COUNTERS:
        row[name] = round(counts.get(name, 0.0), 2)
    row["gi_tex_pairs"] = stats.get("gi_tex_pairs", 0)
    row["gi_mover_entries"] = stats.get("gi_mover_entries", 0)
    row["rss"] = rss_mb(pid)
    row["file_stats"] = counts.get("file_stats", 0.0)
    marks = perf.get("cpu_marks", {})
    row["gi_update_ms"] = marks.get("gi_update", 0.0) + marks.get("hw_target", 0.0)
    return row


def tour(args):
    """The tour: see the module's docstring."""
    out = pathlib.Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    (out / "settings.cfg").write_text("qol_skip_charging 0\nshader_reload 0\n")
    env = {"ROOD_RENDERER": "vulkan", "ROOD_GI": "1", "ROOD_WINDOW": "960x720", "ROOD_INTERPOLATE": "0", "ROOD_SETTINGS": str(out / "settings.cfg"),
           "ROOD_AUDIO": "none", "ROOD_OUT": str(out), "ROOD_CARD2": str(out / "absent-card2.mcd")}
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    g = launch_at("save_room", card=args.card, fast=True, log=out / "game.log", extra_env=env)
    try:
        rooms = [(r["zone"], r["room"]) for r in g.call("rooms")["rooms"]]
        g.call("graphics", interpolate=False)
        g.run(30)

        def pairs(zone, room):
            warp(g, zone, room, False)
            g.run(SETTLE)
            stats = g.call("render_stats")
            return stats.get("gi_tex_pairs", 0), stats.get("gi_tex_pairs_dropped", 0)

        home = pairs(ZONE, 0)[0]
        check(home > 0, f"the traced lighting keeps pairs in the save room ({home})")
        step = max(1, len(rooms) // args.tour)
        seen = [pairs(z, r)[0] for z, r in rooms[::step]]
        check(max(seen) > 0, f"the tour's rooms keep pairs (most {max(seen)} in {len(seen)} rooms)")
        again = pairs(ZONE, 0)[0]
        check(again == home, f"back in the save room the table holds {again} pairs (the first time {home}; the tour's rooms' were let go)")
        cap = max(16, home // 2)
        g.call("settings", apply=[f"gi_tex_pairs_max {cap}"])
        pairs(ZONE, 6)  # (a room the lighting builds, with the cap in force: a room it does not build leaves the table as it was)
        most, dropped = 0, 0
        for z, r in rooms[::step][:12] + [(ZONE, 0)]:
            n, dropped = pairs(z, r)
            print(f"  cap {cap}: room {z}/{r} keeps {n} pairs, {dropped} dropped so far", flush=True)
            most = max(most, n)
        check(most <= cap, f"with the cap at {cap} the table held at most {most}")
        check(dropped > 0, f"the pairs that did not fit are counted ({dropped} dropped)")
        g.call("settings", apply=["gi_tex_pairs_max 4096"])
        back = pairs(ZONE, 6)[0], pairs(ZONE, 0)[0]
        check(back[1] == home, f"with the cap raised again the save room's {back[1]} pairs are back to {home}")
    finally:
        g.close()
    print("PASS" if not failures else f"{len(failures)} failed")
    return 1 if failures else 0


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--tour", nargs="?", const=40, type=int, default=0, help="the pairs tour over N rooms (default 40)")
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", default=str(rood_rpc.OUT / "room_reload_flat_smoke"))
    parser.add_argument("--rounds", type=int, default=5)
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print(f"skip: no memory card {args.card}")
        return 0
    if args.tour:
        return tour(args)
    out = pathlib.Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    (out / "settings.cfg").write_text("qol_skip_charging 0\nshader_reload 0\n")
    env = {"ROOD_PERF": "1", "ROOD_INTERPOLATE": "0", "ROOD_SETTINGS": str(out / "settings.cfg"), "ROOD_AUDIO": "none",
           "ROOD_OUT": str(out), "ROOD_CARD2": str(out / "absent-card2.mcd")}
    if os.environ.get("ROOD_RENDERER") == "vulkan":
        env["ROOD_GI"] = "1"  # the shadow-map path (no ray queries), as on a card without ray tracing
        env["ROOD_VK_RT"] = "0"
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    g = launch_at("save_room", card=args.card, fast=True, log=out / "game.log", extra_env=env)
    rows = []
    try:
        pid = g.processes[0].pid
        zone_rooms = {(r["zone"], r["room"]) for r in g.call("rooms")["rooms"]}
        if not all((ZONE, room) in zone_rooms for room in set(ROUND) | {0}):
            print(f"skip: the disc has no zone {ZONE} rooms")
            return 0
        g.call("graphics", interpolate=False)
        # Ashley's HP full, so every round draws the same HUD: walking the round's doors regenerates HP, and a digit the HUD shows for the
        # first time (the font typography makes each glyph's image when it is first drawn) is an upload into the UI atlas, counted in
        # whichever round first shows it
        ashley = "vs_battle_actors[0]->stats"
        g.store(ashley + ".currentHP", g.value(ashley + ".maxHP"))
        g.run(30)
        for n in range(args.rounds):
            for room in ROUND:
                warp(g, ZONE, room, True)
            warp(g, ZONE, 0, False)
            rows.append(sample(g, pid))
            print(f"round {n + 1}: {rows[-1]}", flush=True)
    finally:
        g.close()
    # (round 1 warms: the pipelines, the shadow atlas, the objects the first visit loads; round 2 is the reference)
    base = rows[1]
    for n, row in enumerate(rows[2:], start=3):
        for key in base:
            if key in ("rss", "file_stats", "gi_update_ms"):
                continue
            tolerance = 2 if key in ("instances", "lists") else 0
            check(abs(row[key] - base[key]) <= tolerance, f"round {n} {key} {row[key]} (round 2 {base[key]})")
    for n, row in enumerate(rows, start=1):
        check(row["file_stats"] <= STATS_PER_VSYNC, f"round {n} file checks a vsync {row['file_stats']} (limit {STATS_PER_VSYNC})")
    for n, row in enumerate(rows[2:], start=3):
        limit = base["gi_update_ms"] * GI_FACTOR + GI_SLACK_MS
        check(row["gi_update_ms"] <= limit, f"round {n} the traced lighting and in-between drawing {row['gi_update_ms']:.2f} ms an image (round 2 {base['gi_update_ms']:.2f}, limit {limit:.2f})")
    if base["rss"] is not None:
        grown = rows[-1]["rss"] - base["rss"]
        check(grown <= RSS_SLACK_MB, f"resident memory grew {grown:.1f} MB over {len(rows) - 2} rounds (limit {RSS_SLACK_MB})")
    print("PASS" if not failures else f"{len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
