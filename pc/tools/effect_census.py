#!/usr/bin/env python3
"""The T24 census (pc/docs/plans/2026-12-05-t24-effects.md): which game code still builds draw items, and how many, on real routes.

    ROOD_ARCH=64 pc/tools/effect_census.py [route ...] [--out DIR] [--json FILE]

The game's RPC `item_census` (draw_items.c) tallies every frame's draw items by the callers that made them while it is on. Each route
turns it on after its set-up, plays a stretch, reads the tally and turns it off; the callers' return addresses are named from the
binary's symbols (the game gives them by the binary's own addresses). The producer of a site is its innermost caller that is not the plumbing (the
item helpers); items are counted by that function. Per producer: items and triangles a frame it draws in (mean), its most in one
frame, the share of the route's frames it draws in. Routes:

  sky_town      Rue Vermillion (zone 32 room 0): the gradient sphere
  sky_forest    Snowfly Forest (zone 40 room 0): the flat backdrop and snow
  hit           a landed attack (present_steps.py's `hit` set-up): the sphere, the strike's effects
  casters       zone 48 room 10: the enemies cast at Ashley (spell and effect plugins)
  spell         Ashley casts the first spells of the Warlock school at the enemy in range (zone 9 room 18), through the menus
                (skip_charging_smoke.py's route); one game each, the tallies added (--spells N, default 4)
  actions       the effect plugins: the spells of the four schools (with --arts the forty Break Arts after them) and the room's enemies'
                abilities, each started by the action driver (RPC `action`) and played to its end, plugin items folded by shared helper and by
                primitive (--actions N, default 36)
  panorama      the opening's burning town (zone 1 room 0), when the checkpoint reaches it

Needs the 64-bit build and the pinned test saves (pc/build/test-saves). Output: one table per route on stdout, and with --json the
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
from test_saves import default_save  # noqa: E402

# The helpers that make items for their callers (the plumbing): a producer is the first caller past them.
PLUMBING = ("pc_frame_", "census_", "pc_item_", "draw_items", "pc_draw_", "sprite_item", "backtrace")
KINDS = ("none", "tile", "sprite", "poly", "line", "area", "mode", "mask", "copy", "native", "screen", "sky", "weather", "bubble", "prim")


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
GAME = re.compile(r"^(vs_(?!gte_)|func_|plg|primitive_|render_digit|renderDigit|sprite$|pc_(particles|shadow|object|room)_native|pc\.draw_particles)")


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
        e = by.setdefault(name, {"items": 0, "triangles": 0, "frames": 0, "peak": 0, "kinds": [0] * 15, "chain": chain[:4]})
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


EFFECT_DIR = ROOT / "pc/src/game/EFFECT"
HELPER_DEFINE = re.compile(r"^#define\s+(VS_\w+)\s+(\w+)")
HELPER_INCLUDE = re.compile(r'^#include\s+"pc/src/game/EFFECT/(\w+)\.h"')
HELPER_ENTRY = re.compile(r"^(?:static\s+)?(?:inline\s+)?(?:void|int)\s+\*?(VS_\w+)\s*\(")


def helper_table():
    """{plugin function name: the shared helper header it is built from}: a plugin's source defines a header's entry macros
    (`#define VS_RING_FUNCTION vs_effects_plg065UpdateRing`) and includes the header, which then defines functions under those names."""
    entries = {}
    for header in EFFECT_DIR.glob("*.h"):
        macros = {m.group(1) for line in header.read_text().splitlines() if (m := HELPER_ENTRY.match(line))}
        if macros and "vs_effect_item(" in header.read_text():
            entries[header.stem] = macros
    table = {}
    for source in sorted(EFFECT_DIR.glob("PLG*.BIN/*.c")):
        plugin = source.parent.name[:6].lower()  # (a duplicate plugin, PLG290 from PLG045, builds the same functions)
        defined = {}
        for line in source.read_text().splitlines():
            m = HELPER_DEFINE.match(line)
            if m:
                defined[m.group(1)] = m.group(2)
                continue
            m = HELPER_INCLUDE.match(line)
            if m and m.group(1) in entries:
                for macro in entries[m.group(1)]:
                    if macro in defined:
                        table[f"{plugin}_{defined[macro]}"] = m.group(1)
    return table


def helper_rows(rows, table):
    """The producers folded by helper: a plugin's own renderer (not from a header) is 'plugin-local'; the game's other code keeps its name."""
    by = {}
    for r in rows:
        name = r["producer"].split(".")[0]
        if name.startswith("plg") and "_func_" in name:
            key = table.get(name, "plugin-local")
        else:
            continue
        e = by.setdefault(key, {"items": 0, "triangles": 0, "functions": 0, "plugins": set()})
        e["items"] += r["items"]
        e["triangles"] += r["triangles_per_frame"] * r["frames_with"]
        e["functions"] += 1
        e["plugins"].add(name[:6])
    return by


# The shared helpers by the primitive they are one of: a patch (rows of world points joined into quads), a ribbon (quads along a curve), a
# triangle mesh, lines. A plugin's own copy of the ring loop (no header) is a patch too.
FAMILY = {"grids": "patch", "tiledRings": "patch", "rotatingSurfaces": "patch", "rings": "patch", "surfaces": "patch", "mirroredSurfaces": "patch",
          "plugin-local": "patch (plugin-local copy)", "trails5": "ribbon", "trails9": "ribbon", "particleRender": "ribbon", "particleLineRender": "line", "meshes10": "mesh"}


def fold_runs(reply, table_of, symbol_table):
    """A route that ran actions (`runs`, each with its sites): the plugin items folded by helper and by primitive.
    Per helper: items, the actions that drew it, the plugin functions built from it, the most items one function made in a frame."""
    helpers, families = {}, {}
    for run in reply["runs"]:
        _, rows = tally({"frames": run["frames"], "sites": run["sites"]}, symbol_table)
        for r in rows:
            name = r["producer"].split(".")[0]
            if not (name.startswith("plg") and "_func_" in name):
                continue
            helper = table_of.get(name, "plugin-local")
            for key, into in ((helper, helpers), (FAMILY.get(helper, helper), families)):
                e = into.setdefault(key, {"items": 0, "actions": set(), "functions": set(), "peak": 0})
                e["items"] += r["items"]
                e["actions"].add(run["action"])
                e["functions"].add(name)
                e["peak"] = max(e["peak"], r["peak_items"])
    return helpers, families


def show_fold(title, fold):
    total = sum(e["items"] for e in fold.values()) or 1
    print(f"-- {title}")
    for key, e in sorted(fold.items(), key=lambda kv: -kv[1]["items"]):
        print(f"{key:28} {e['items']:7d} items {100 * e['items'] / total:5.1f}%  actions {len(e['actions']):3d}  functions {len(e['functions']):3d}  peak {e['peak']}")


def show(route, frames, rows):
    print(f"\n== {route}: {frames} game frames ==")
    print(f"{'producer':58} {'share':>6} {'items/fr':>9} {'tris/fr':>8} {'peak':>5}  kinds")
    for r in rows:
        kinds = " ".join(f"{k}:{v}" for k, v in r["kinds"].items())
        print(f"{r['producer'][:58]:58} {r['share']:6.2f} {r['items_per_frame']:9.1f} {r['triangles_per_frame']:8.1f} {r['peak_items']:5d}  {kinds}")


def start(out, tag, checkpoint="save_room", settings=""):
    import present_steps as PS
    card = None if checkpoint in ("title", "opening") else str(default_save())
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
    from rood_rpc import save_copy  # noqa: E402
    save_copy(default_save(), card)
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


ACTIONS = {"actions": 36, "arts": False, "enemy_ids": [], "enemy_actor": 3, "only_ids": False}


def route_actions(out):
    """The effect plugins: Ashley's spells of the four schools and the abilities of the room's enemies, each started through the action driver
    (the RPC `action`, as build_compare.py --casts drive does) and played until the battle is free again, with the census on through each.
    --actions N (default 36) is how many; the tallies are added, and each action's id is kept in the reply's `runs`."""
    import skip_charging_smoke as smoke
    import charge_skip_soak as soak
    import tempfile
    work = out / "actions"
    work.mkdir()
    card = work / "card1.mcd"
    from rood_rpc import save_copy  # noqa: E402
    save_copy(default_save(), card)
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
    r = soak.Soak("casts", snap, card, env, work, None, fast=True)
    g = r.g
    total = {"frames": 0, "sites": [], "runs": []}
    try:
        r.prepare()
        g.call("skip_charging", mode="skip", who="all", name=smoke.NAME_SECONDS)
        schools = (("warlock", 18), ("shaman", 6), ("sorcerer", 18), ("enchanter", 8))
        spells = []
        for name, size in schools:
            for i in g.data(f"vs_battle_{name}SpellIds", size):
                g.store(f"vs_main_actions[{i}].unlocked", 1)
                spells.append(i)
        g.run(4)
        g.pause()
        g.mark()
        g.call("action", capture=True)  # (a menu-driven cast of each kind of target leaves the state the driver replays)
        r.refill()
        r.shell("magick")
        for _ in range(6):
            if r.ui()["magick"].get("sub") == "warlock":
                break
            g.press("r2", vsyncs=3, settle=4)
        r.act("capture")
        arts = []
        if ACTIONS["arts"]:  # (a Break Art cast from the menus leaves the state of its kind of target; then every art is driven)
            try:
                art0, _ = r.learn_art()
                r.refill()
                r.art_menu(art0)
                r.act("art capture")
                arts = list(range(smoke.FIRST_ART, smoke.FIRST_ART + 40))
            except Exception as e:
                print(f"actions: no art captured ({e})", flush=True)
        g.call("action", capture=False)
        ids = sorted(set(spells)) + arts
        enemy = []
        for slot in range(2, 10):
            stats = f"vs_battle_actors[{slot}]->stats"
            if g.value(f"vs_battle_actors[{slot}]") and g.value(stats):
                enemy += [(slot, i) for i in sorted({g.value(f"{stats}.armor[{k // 4}][{k % 4}].id") for k in range(24)}) if 0 < i < 256]
        plan = ([] if ACTIONS["only_ids"] else [(None, i) for i in ids] + enemy) + [(ACTIONS["enemy_actor"], i) for i in ACTIONS["enemy_ids"]]
        done = 0
        for actor, action_id in plan:
            if done >= ACTIONS["actions"]:
                break
            try:
                if g.data(f"vs_main_actions[{action_id}].name", 1)[0] in (0xE7, 0):
                    continue
                g.rewind()
                g.run(20)
                r.refill()
                before = g.call("action")["started"]
                started = reply = g.call("action", id=action_id) if actor is None else g.call("action", id=action_id, actor=actor)
                if not reply["accepted"]:
                    print(f"action {action_id}: refused ({reply['why']})", flush=True)
                    continue
                for _ in range(60):
                    g.run(2)
                    if g.call("action")["started"] > before:
                        break
                else:
                    continue
                g.call("item_census", on=True, reset=True)
                for k in range(soak.WATCHDOG // 6):
                    g.run(6)
                    if k > 2 and r.mode_now()[0] == 1:
                        break
                if actor is not None and not started["carried"] and r.mode_now()[0] != 1:
                    print(f"action {action_id}: did not end; enemy {actor} does not carry it (the effect may wait for its carrier's own sequence)",
                          flush=True)
                reply = g.call("item_census", on=False)
                total["frames"] += reply["frames"]
                total["sites"] += reply["sites"]
                total["runs"].append({"action": action_id, "actor": actor, "frames": reply["frames"], "sites": reply["sites"]})
                print(f"action {action_id} ({'Ashley' if actor is None else 'enemy ' + str(actor)}): {reply['frames']} game frames", flush=True)
                done += 1
            except Exception as e:  # (an action that ends the game: the run so far is the route's tally)
                print(f"action {action_id}: the game ended ({e}); the tally stops here", flush=True)
                break
    finally:
        r.close()
    return total


ROUTES = {"actions": route_actions, "spell": route_spell, "sky_town": route_sky_town, "sky_forest": route_sky_forest, "hit": route_hit, "casters": route_casters, "panorama": route_panorama}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("routes", nargs="*", help=", ".join(ROUTES))
    ap.add_argument("--out", default=str(ROOT / "pc/build/effect_census"))
    ap.add_argument("--json")
    ap.add_argument("--spells", type=int, default=4)
    ap.add_argument("--actions", type=int, default=36)
    ap.add_argument("--enemy-ids", default="", help="actions: these action ids (A-B or a comma list) started by --enemy-actor too, after the room's own")
    ap.add_argument("--enemy-actor", type=int, default=3)
    ap.add_argument("--only-enemy-ids", action="store_true", help="actions: only the --enemy-ids (no spells, arts or the room's abilities)")
    ap.add_argument("--arts", action="store_true", help="actions: Ashley's Break Arts too (all forty, after the spells)")
    args = ap.parse_args()
    ROUTE_ARGS["spells"] = args.spells
    ACTIONS["actions"] = args.actions
    ACTIONS["arts"] = args.arts
    ACTIONS["enemy_actor"] = args.enemy_actor
    ACTIONS["only_ids"] = args.only_enemy_ids
    for part in filter(None, args.enemy_ids.split(",")):
        lo, _, hi = part.partition("-")
        ACTIONS["enemy_ids"] += list(range(int(lo), int(hi or lo) + 1))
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
        if reply.get("runs"):
            helpers, families = fold_runs(reply, helper_table(), table)
            show_fold("plugin items by shared helper", helpers)
            show_fold("plugin items by primitive", families)
    if args.json:
        pathlib.Path(args.json).write_text(json.dumps(results, indent=1))


if __name__ == "__main__":
    main()
