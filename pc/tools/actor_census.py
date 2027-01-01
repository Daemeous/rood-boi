#!/usr/bin/env python3
"""The census of the actors' textures drawn without an actor's native list (pc/docs/plans/2026-12-29-actors-by-image-handle.md S2).

    ROOD_ARCH=64 pc/tools/actor_census.py [route ...] [--out DIR] [--json FILE]

While the game's RPC `item_census` (draw_items.c) is on, every textured primitive the walk sends that samples a model's, a weapon's or an
ETM's image (boot_sdk.c pc_image_actor_meets) is counted by the item being drawn (its site, named from the binary's symbols as
effect_census.py names them) or as raw (drawn outside any item, the first few kept); every textured polygon of a list that is not an
actor's or the room's is counted by the list's kind when it samples one (render.c render_lists_census); and every take of the model builders
(actor_native.c pc_object_native_take) is counted by builder and outcome: listed (drawn by the native list), hidden (photo mode or the studio
hid it), no renderer, no matrices, refused. The builders write no packets, so a take that is not listed draws nothing at all. Routes:

  fight      zone 48 room 10 with its enemies: they fight Ashley for a minute
  strike     zone 9 room 18: Ashley strikes the enemy in range
  opening    the opening (cutscene player, scene "opening"): the actors' frames moved from the ETMs (the blink)
  story      a story scene (cutscene player, scene "z009r01")
  status     the menus' models: Status, then its equipment page
  ending     zone 63 room 0 with its scripts (the ending's shade, whose polygons read on into the model's texture above its own: a
             span twin)
  photo      photo mode entered in the save room, held for a while (it draws the frame it holds: the census counts the game frames
             before and after it)

Needs the 64-bit build and the pinned test saves (pc/build/test-saves). Prints one table per route; --json writes the tallies. Exits 1 when
a route could not run or drew an actor mesh with no twin (images {twins} faults, S2's fault: 0 on every route)."""
import argparse
import json
import os
import pathlib
import shutil
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import effect_census as EC  # noqa: E402

ACTOR = ("model", "weapon", "etm")
BUILDERS = ("flat", "coloured", "flat overrides", "coloured overrides")
LISTS = {5: "effect shadow", 6: "effect platform", 7: "effect sprites", 8: "effect patches", 9: "studio stage", 10: "studio model",
         11: "rejected actors"}


def window(g, *args):
    """effect_census's window, and the twin faults so far (images {twins} faults: actor meshes drawn from the space for want of a twin,
    S2's fault; 0 on every route, and in this test run each would have stopped the game: ROOD_TEST)."""
    reply = EC.window(g, *args)
    reply["twin_faults"] = g.call("images", twins=True)["faults"]
    return reply


def route_fight(out):
    r = EC.start(out, "fight")
    try:
        EC.warp(r.g, 48, 10, enemies=True)
        return window(r.g, 3600)
    finally:
        r.close()


def route_strike(out):
    import present_steps as PS
    r = EC.start(out, "strike")
    try:
        g = r.g
        EC.warp(g, 9, 18, enemies=True)
        g.press("circle", 3, 30)
        g.run(560)
        PS.enemy_near(g)

        def strikes():
            for _ in range(4):
                g.call("input", buttons=["circle"], vsyncs=3)
                g.run(30)
                g.call("input", buttons=["circle"], vsyncs=3)
                g.run(120)
        return window(g, 0, strikes)
    finally:
        r.close()


def scene(out, tag, name, frames, checkpoint="save_room"):
    r = EC.start(out, tag, checkpoint=checkpoint)
    try:
        g = r.g
        g.call("cutscene", action="start", scene=name)
        g.run(120)
        return window(g, frames)
    finally:
        r.close()


def route_opening(out):
    return scene(out, "opening", "opening", 2400, checkpoint="title")


def route_story(out):
    return scene(out, "story", "z009r01", 1800)


def route_status(out):
    import classic_parity as cp
    r = EC.start(out, "status")
    try:
        g = r.g

        def menus():
            cp.status_open(g)
            g.run(240)
            cp.status_into(g, "circle", cp.STATUS_EQUIPMENT, opened=True)
            g.run(240)
        return window(g, 0, menus)
    finally:
        r.close()


def route_ending(out):
    r = EC.start(out, "ending")
    try:
        g = r.g
        g.call("room_goto", zone=63, room=0, cell=[2, 0, 2], enemies=False, scripts=True)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        return window(g, 600)
    finally:
        r.close()


def route_photo(out):
    r = EC.start(out, "photo")
    try:
        g = r.g
        g.run(60)

        def photo():
            g.run(120)  # (the frame photo mode holds: its items and lists are the game's last frame before it)
            g.call("system", key="f12", down=True)
            g.wait_presents(2)
            g.call("system", key="f12", down=False)
            g.wait_presents(240)
            g.call("system", key="f12", down=True)
            g.wait_presents(2)
            g.call("system", key="f12", down=False)
            g.wait_presents(30)
            g.run(60)
        return window(g, 0, photo)
    finally:
        r.close()


def route_control(out):
    """The raw path's controls: one sprite drawn outside any item reading Ashley's model image (model.0, found by name) must
    count one raw model sample; the same sprite reading a place no actor's image holds (the frame's own rows) must count none."""
    r = EC.start(out, "control")
    try:
        g = r.g
        g.run(60)
        place = next(e for e in g.call("images", allocations=True)["live"] if e["name"] == "model.0.texture")
        x, y = place["x"], place["y"]
        off = g.call("item_census", on=True, reset=True, raw_control=[640, 0])
        off = g.call("item_census", on=False)
        if off["actor_raw"] != [0, 0, 0]:
            raise SystemExit(f"control: a sprite reading (640, 0) counted {off['actor_raw']}, not none")
        g.call("item_census", on=True, reset=True, raw_control=[x + 8, y + 8])
        on = g.call("item_census", on=False)
        on["twin_faults"] = g.call("images", twins=True)["faults"]
        if on["actor_raw"] != [1, 0, 0]:
            raise SystemExit(f"control: a sprite reading model.0 at ({x + 8}, {y + 8}) counted {on['actor_raw']}, not [1, 0, 0]")
        print(f"control: a sprite reading model.0 at ({x + 8}, {y + 8}) counted {on['actor_raw']}; at (640, 0) {off['actor_raw']}")
        return on
    finally:
        r.close()


ROUTES = {"fight": route_fight, "strike": route_strike, "opening": route_opening, "story": route_story, "status": route_status,
          "ending": route_ending, "photo": route_photo, "control": route_control}


def tally(reply, table):
    by = {}
    for s in reply["sites"]:
        if not s.get("actor"):
            continue
        name, chain = EC.producer(table, s["at"])
        e = by.setdefault(name, {"actor": [0, 0, 0], "chain": chain[:4], "last": s.get("actor_last")})
        for k in range(3):
            e["actor"][k] += s["actor"][k]
    return sorted(({"producer": n, **e} for n, e in by.items()), key=lambda r: -sum(r["actor"]))


def show(route, reply, rows):
    print(f"\n== {route}: {reply['frames']} game frames ==")
    print("items that sample an actor's texture, by producer (model, weapon, ETM primitives):")
    for r in rows:
        last = r["last"] or {}
        print(f"  {r['producer'][:60]:60} {r['actor']}  {' < '.join(r['chain'][1:3])}  last: place {last.get('place')} "
              f"depth {last.get('depth')}")
    if not rows:
        print("  none")
    print(f"raw primitives that sample one (model, weapon, ETM): {reply['actor_raw']}")
    for s in reply["actor_raw_samples"]:
        print(f"  {ACTOR[s['kind'] - 1]}: place {s['place']} depth {s['depth']} immediate {s['immediate']}")
    print(f"twin faults (actor meshes with no twin, drawn from the space; must be 0): {reply['twin_faults']}")
    lists = reply["actor_lists"]
    print("polygons of other lists that sample one (model, weapon, ETM): "
          + (", ".join(f"{LISTS.get(int(k), k)} {v}" for k, v in lists.items()) or "none"))
    print("model builders' takes:")
    for b, t in zip(BUILDERS, reply["native_take"]):
        print(f"  {b:20} " + "  ".join(f"{k} {v}" for k, v in t.items()))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("routes", nargs="*", help=", ".join(ROUTES))
    ap.add_argument("--out", default=str(ROOT / "pc/build/actor_census"))
    ap.add_argument("--json")
    args = ap.parse_args()
    binary = os.environ.get("ROOD_SYMBOLS") or ROOT / "pc/build/boot64/rood_battle_probe"
    table = EC.symbols(binary)
    out = pathlib.Path(args.out)
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    results, failed = {}, []
    for name in args.routes or list(ROUTES):
        try:
            reply = ROUTES[name](out)
        except Exception as e:  # a route that cannot run is reported, the others still measured; the run fails at the end
            import traceback
            traceback.print_exc()
            print(f"route {name}: {e}")
            failed.append(f"{name}: {e}")
            continue
        if reply["twin_faults"]:
            failed.append(f"{name}: {reply['twin_faults']} twin faults")
        rows = tally(reply, table)
        results[name] = {"frames": reply["frames"], "producers": rows, "raw": reply["actor_raw"], "raw_samples": reply["actor_raw_samples"],
                         "lists": reply["actor_lists"], "takes": reply["native_take"], "twin_faults": reply["twin_faults"]}
        show(name, reply, rows)
    if args.json:
        pathlib.Path(args.json).write_text(json.dumps(results, indent=1))
    if failed:
        print("FAIL: " + "; ".join(failed))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
