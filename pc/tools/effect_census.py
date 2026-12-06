#!/usr/bin/env python3
"""The T24 census (pc/docs/plans/2026-12-05-t24-effects.md): which game code still builds draw items, and how many, on real routes.

    ROOD_ARCH=64 pc/tools/effect_census.py [route ...] [--out DIR] [--json FILE]

The game's RPC `item_census` (draw_items.c) tallies every frame's draw items by the callers that made them while it is on. Each route
turns it on after its set-up, plays a stretch, reads the tally and turns it off; the callers' return addresses are named from the
binary's symbols (it is not position independent). The producer of a site is its innermost caller that is not the plumbing (the
item helpers); items are counted by that function. Per producer: items and triangles a frame it draws in (mean), its most in one
frame, the share of the route's frames it draws in. Routes:

  sky_town      Rue Vermillion (zone 32 room 0): the gradient sphere
  sky_forest    Snowfly Forest (zone 40 room 0): the flat backdrop and snow
  hit           a landed attack (present_steps.py's `hit` set-up): the sphere, the strike's effects
  casters       zone 48 room 10: the enemies cast at Ashley (spell and effect plugins)
  spell         Ashley casts the first spells of the Warlock school at the enemy in range (zone 9 room 18), through the menus
                (skip_charging_smoke.py's route); one game each, the tallies added (--spells N, default 4)
  panorama      the opening's burning town (zone 1 room 0), when the checkpoint reaches it

Needs the 64-bit build and the pinned test card (pc/build/test-card1.mcd). Output: one table per route on stdout, and with --json the
tallies. It writes no images."""
import argparse
import bisect
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))

# The helpers that make items for their callers (the plumbing): a producer is the first caller past them.
PLUMBING = ("pc_frame_", "census_", "pc_item_", "draw_items", "pc_draw_", "sprite_item", "backtrace")
KINDS = ("none", "tile", "sprite", "poly", "line", "area", "mode", "mask", "copy", "native", "screen", "sky", "weather", "bubble")


def symbols(binary):
    out = subprocess.run(["nm", "-n", "--defined-only", str(binary)], capture_output=True, text=True, check=True).stdout
    addrs, names = [], []
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1] in "tTwW":
            addrs.append(int(parts[0], 16))
            names.append(parts[2])
    return addrs, names


def name_of(table, address):
    addrs, names = table
    i = bisect.bisect_right(addrs, address - 1) - 1  # (a return address is past the call)
    return names[i] if i >= 0 else "?"


# The game's own code (the C units and the Zig ones named vs_ / func_ / plg): the stack scan also finds stale host return addresses (the
# overlay, the Lua host, the lists), so a producer is the innermost *game* caller past the plumbing; a producer inside the renderer's own
# native helpers (pc_particles_native_*, pc_shadow_native, ...) is native already and named as such.
GAME = re.compile(r"^(vs_(?!gte_)|func_|plg|primitive_|render_digit|renderDigit|sprite$|pc_(particles|shadow|object|room)_native)")


def producer(table, chain):
    names = [name_of(table, a) for a in chain]
    for n in names:
        if GAME.match(n) and not any(p in n for p in PLUMBING) and not (n.startswith("vs_battle_") and n.endswith("Item")):
            return n, names
    for n in names:
        if not any(p in n for p in PLUMBING) and not (n.startswith("vs_battle_") and n.endswith("Item")):
            return "(host) " + n, names
    return (names[0] if names else "?"), names


def tally(reply, table):
    frames = max(reply["frames"], 1)
    by = {}
    for s in reply["sites"]:
        name, chain = producer(table, s["at"])
        e = by.setdefault(name, {"items": 0, "triangles": 0, "frames": 0, "peak": 0, "kinds": [0] * 14, "chain": chain[:4]})
        e["items"] += s["items"]
        e["triangles"] += s["triangles"]
        e["frames"] = max(e["frames"], s["frames"])
        e["peak"] += s["peak"]  # (sites of one producer are drawn together: an upper bound of its peak)
        for k, v in enumerate(s["kinds"]):
            e["kinds"][k] += v
    rows = []
    for name, e in by.items():
        drawn = max(e["frames"], 1)
        rows.append({"producer": name, "frames_with": e["frames"], "share": round(e["frames"] / frames, 3), "items_per_frame": round(e["items"] / drawn, 1),
                     "triangles_per_frame": round(e["triangles"] / drawn, 1), "peak_items": e["peak"], "items": e["items"],
                     "kinds": {KINDS[k]: v for k, v in enumerate(e["kinds"]) if v}, "chain": e["chain"]})
    rows.sort(key=lambda r: -r["items"])
    return frames, rows


def show(route, frames, rows):
    print(f"\n== {route}: {frames} game frames ==")
    print(f"{'producer':58} {'share':>6} {'items/fr':>9} {'tris/fr':>8} {'peak':>5}  kinds")
    for r in rows:
        kinds = " ".join(f"{k}:{v}" for k, v in r["kinds"].items())
        print(f"{r['producer'][:58]:58} {r['share']:6.2f} {r['items_per_frame']:9.1f} {r['triangles_per_frame']:8.1f} {r['peak_items']:5d}  {kinds}")


def start(out, tag, checkpoint="save_room", settings=""):
    import present_steps as PS
    card = None if checkpoint in ("title", "opening") else str(ROOT / "pc/build/test-card1.mcd")
    return PS.Run(out, card, 144, True, checkpoint=checkpoint, settings=settings, tag=tag)


def warp(g, zone, room, enemies=False):
    g.call("room_goto", zone=zone, room=room, enemies=enemies, scripts=False)
    for _ in range(80):
        g.run(20)
        if g.call("room_goto", action="status")["phase"] in (0, 4):
            break
    g.run(60)


def window(g, frames_to_run, action=None):
    g.call("item_census", on=True, reset=True)
    (action or (lambda: g.run(frames_to_run)))()
    return g.call("item_census", on=False)


def route_sky_town(out):
    r = start(out, "sky_town")
    try:
        warp(r.g, 32, 0)
        return window(r.g, 120)
    finally:
        r.close()


def route_sky_forest(out):
    r = start(out, "sky_forest")
    try:
        warp(r.g, 40, 0)
        return window(r.g, 240)
    finally:
        r.close()


def route_hit(out):
    import present_steps as PS
    r = start(out, "hit")
    try:
        g = r.g
        warp(g, 9, 18, enemies=True)
        g.press("circle", 3, 30)
        g.run(560)
        PS.enemy_near(g)
        g.store("randIndex", 0)

        def strike():
            g.call("input", buttons=["circle"], vsyncs=3)
            g.run(30)
            g.call("input", buttons=["circle"], vsyncs=3)
            g.run(90)
        return window(g, 0, strike)
    finally:
        r.close()


def route_casters(out):
    r = start(out, "casters")
    try:
        g = r.g
        warp(g, 48, 10, enemies=True)
        return window(g, 3600)
    finally:
        r.close()


def route_panorama(out):
    r = start(out, "panorama", checkpoint="opening")
    try:
        return window(r.g, 600)
    finally:
        r.close()


ROUTE_ARGS = {"spells": 4}


def route_spell(out):
    import skip_charging_smoke as smoke
    import tempfile
    work = out / "spell"
    work.mkdir()
    card = work / "card1.mcd"
    shutil.copyfile(ROOT / "pc/build/test-card1.mcd", card)
    env = {"ROOD_WINDOW": "960x720", "ROOD_LIGHTS": tempfile.mkdtemp(prefix="lights-", dir=work), "ROOD_PREFABS": str(work / "prefabs"),
           "ROOD_LIGHTING": str(work / "lighting"), "ROOD_GI": "0", "ROOD_OUT": str(work)}
    (work / "prefabs").mkdir()
    (work / "lighting").mkdir()
    from checkpoints import launch_at
    snap = work / "room.snap"
    g = launch_at("save_room", card=card, fast=True, log=work / "boot.log", extra_env=env)
    try:
        warp(g, *smoke.ROOM, enemies=True)
        g.run(smoke.APPROACH)
        g.call("snapshot", action="save", path=str(snap))
    finally:
        g.close()
    total = {"frames": 0, "sites": []}
    for k in range(ROUTE_ARGS["spells"]):
        r = smoke.Run("off", snap, card, env, work, None, fast=True)
        try:
            r.prepare()
            r.shell("magick")
            for _ in range(6):
                if r.ui()["magick"].get("sub") == "warlock":
                    break
                r.g.press("r2", vsyncs=3, settle=4)
            spells = next(s["spells"] for s in r.ui()["magick"]["schools"] if s.get("id") == "warlock")
            if k >= len(spells):
                break
            r.g.store(f"vs_main_actions[{spells[k]['id']}].unlocked", 1)
            for _ in range(k):
                r.g.press("down", vsyncs=3, settle=4)
            r.g.call("item_census", on=True, reset=True)
            try:
                r.act(f"spell {k}")
            finally:
                reply = r.g.call("item_census", on=False)
            print(f"spell {k}: id {spells[k]['id']}, {reply['frames']} frames")
            total["frames"] += reply["frames"]
            total["sites"] += reply["sites"]
        finally:
            r.close()
    return total


ROUTES = {"spell": route_spell, "sky_town": route_sky_town, "sky_forest": route_sky_forest, "hit": route_hit, "casters": route_casters, "panorama": route_panorama}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("routes", nargs="*", help=", ".join(ROUTES))
    ap.add_argument("--out", default=str(ROOT / "pc/build/effect_census"))
    ap.add_argument("--json")
    ap.add_argument("--spells", type=int, default=4)
    args = ap.parse_args()
    ROUTE_ARGS["spells"] = args.spells
    binary = os.environ.get("ROOD_SYMBOLS") or ROOT / "pc/build/boot64/rood_battle_probe"
    table = symbols(binary)
    out = pathlib.Path(args.out)
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    results = {}
    for name in args.routes or list(ROUTES):
        try:
            reply = ROUTES[name](out)
        except Exception as e:  # a route that cannot run is reported, the others still measured
            import traceback
            traceback.print_exc()
            print(f"route {name}: {e}")
            continue
        frames, rows = tally(reply, table)
        results[name] = {"frames": frames, "producers": rows, "raw": reply}
        show(name, frames, rows)
    if args.json:
        pathlib.Path(args.json).write_text(json.dumps(results, indent=1))


if __name__ == "__main__":
    main()
