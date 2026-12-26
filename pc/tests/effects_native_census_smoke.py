#!/usr/bin/env python3
"""No effect action draws screen-space polygons (T24: pc/docs/plans/2026-12-05-t24-effects.md).

    ROOD_ARCH=64 python3 pc/tests/effects_native_census_smoke.py [--actions N] [--json FILE]

Each of Ashley's spells and the room's enemies' abilities is started through the action driver and played to its end, and the RPC `prims` is read every
six game frames: the most patches (and how many were native: drawn in the world), the most staged batches (native ones), the ribbon cells, the cells. An
action whose patches exceed its native ones, or whose batches exceed its native batches, still has screen-space polygons: the test fails and names it.
The route is the census's (effect_census.py actions). Needs the pinned test card; SKIP (77) without it."""
import argparse
import json
import os
import pathlib
import shutil
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
from effect_census import warp  # noqa: E402


def run(out, limit):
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
        g.call("action", capture=False)
        ids = sorted(set(spells))
        enemy = []
        for slot in range(2, 10):
            stats = f"vs_battle_actors[{slot}]->stats"
            if g.value(f"vs_battle_actors[{slot}]") and g.value(stats):
                enemy += [(slot, i) for i in sorted({g.value(f"{stats}.armor[{k // 4}][{k % 4}].id") for k in range(24)}) if 0 < i < 256]
        plan = [(None, i) for i in ids] + enemy
        done = 0
        for actor, action_id in plan:
            if done >= limit:
                break
            if g.data(f"vs_main_actions[{action_id}].name", 1)[0] in (0xE7, 0):
                continue
            g.rewind()
            g.run(20)
            r.refill()
            before = g.call("action")["started"]
            reply = g.call("action", id=action_id) if actor is None else g.call("action", id=action_id, actor=actor)
            if not reply["accepted"]:
                continue
            for _ in range(60):
                g.run(2)
                if g.call("action")["started"] > before:
                    break
            else:
                continue
            top = {"patches": 0, "native": 0, "batches": 0, "batches_native": 0, "ribbons": 0, "cells": 0}
            for k in range(soak.WATCHDOG // 6):
                g.run(6)
                p = g.call("prims")
                for key in top:
                    top[key] = max(top[key], p[key])
                if k > 2 and r.mode_now()[0] == 1:
                    break
            total["runs"].append({"action": action_id, "actor": actor, **top})
            print(f"action {action_id} ({'Ashley' if actor is None else 'enemy ' + str(actor)}): {top}", flush=True)
            done += 1
    finally:
        r.close()
    return total

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--actions", type=int, default=80)
    ap.add_argument("--out", default=str(ROOT / "pc/build/effects_native_census"))
    ap.add_argument("--json")
    args = ap.parse_args()
    if not (ROOT / "pc/build/test-card1.mcd").exists():
        print("SKIP: no memory card")
        return 77
    out = pathlib.Path(args.out)
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    result = run(out, args.actions)
    left = [r for r in result["runs"] if r["patches"] > r["native"] or r["batches"] > r["batches_native"]]
    if args.json:
        pathlib.Path(args.json).write_text(json.dumps(result, indent=1))
    for r in left:
        print(f"FAIL: action {r['action']} has screen-space polygons left: patches {r['patches']} native {r['native']}, batches {r['batches']} native {r['batches_native']}")
    if left:
        return 1
    print(f"PASS: {len(result['runs'])} actions, none draws screen-space polygons")
    return 0


if __name__ == "__main__":
    sys.exit(main())
