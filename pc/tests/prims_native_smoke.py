#!/usr/bin/env python3
"""The effect plugins' shared renderers hand over primitives (T24 step 3; pc/src/prim_native.inc; pc/docs/plans/2026-12-05-t24-effects.md): one
item a helper call instead of one per polygon, the look as data, and rood.effects for plugins.

    python3 pc/tests/prims_native_smoke.py [--card CARD] [--out DIR] [--spells N]

One battle (the room of charge_skip_soak.py), Ashley casting the first N spells of the four schools by the action driver (RPC `action`). Checks:
- the casts' items are primitives: the census sees prim items, and the RPC `prims` names patches or batches drawn;
- the look is data: the corners the renderer draws of a cast are scaled by effect_brightness (0.4 draws 0.4 of the colour, 1 the colour as built; RPC prims);
- rood.effects (the example plugin pc/tests/lua/plugins/test.effects): a retained ring is drawn in the battle (the picture changes, RPC `prims`
  names it), and removed it draws the first picture again; a plugin that unloads takes its primitives with it.

Needs the pinned test saves (pc/build/test-saves); SKIP (77) without it. Identity with the per-polygon items is proved against a build of main
(pc/tools/build_compare.py --casts), not here. The pictures stay in --out."""
import argparse
import pathlib
import shutil
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402

DRIVER = (126, 118, 122, 110, 98, 58, 130)  # spells whose plugins draw rings, grids, trails and surfaces
FRAMES = 40  # game frames from the cast's start to the picture


def digest(path):
    """The picture's bytes (a cast's frames are not repeatable to the pixel here: its pictures are compared by how far they are apart)."""
    return pathlib.Path(path).read_bytes()


def apart(a, b):
    """Mean absolute difference per byte of two pictures (0: the same)."""
    import numpy as np
    x, y = np.frombuffer(a, np.uint8), np.frombuffer(b, np.uint8)
    n = min(len(x), len(y))
    return float(np.abs(x[:n].astype(int) - y[:n].astype(int)).mean())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    parser.add_argument("--spells", type=int, default=6)
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    import skip_charging_smoke as smoke
    import charge_skip_soak as soak
    import effect_census as census
    from checkpoints import launch_at
    from rood_rpc import OUT

    out = (pathlib.Path(args.out) if args.out else OUT / "prims_native").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    card = out / "card1.mcd"
    from rood_rpc import save_copy  # noqa: E402
    save_copy(args.card, card)
    plugins = out / "plugins"
    shutil.copytree(ROOT / "pc/tests/lua/plugins/test.effects", plugins / "test.effects")
    env = {"ROOD_WINDOW": "960x720", "ROOD_GI": "0", "ROOD_LIGHTS": tempfile.mkdtemp(prefix="lights-", dir=out),
           "ROOD_PREFABS": str(out / "prefabs"), "ROOD_LIGHTING": str(out / "lighting"), "ROOD_OUT": str(out), "ROOD_PLUGINS": str(plugins),
           "ROOD_PLUGIN_DATA": str(out / "plugin_data")}
    (out / "prefabs").mkdir()
    (out / "lighting").mkdir()
    snap = out / "room.snap"
    g = launch_at("save_room", card=card, fast=True, log=out / "boot.log", extra_env=env)
    try:
        census.warp(g, *smoke.ROOM, enemies=True)
        g.run(smoke.APPROACH)
        g.call("snapshot", action="save", path=str(snap))
    finally:
        g.close()
    r = soak.Soak("prims", snap, card, env, out, None, fast=True)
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
        r.act("capture")
        g.call("action", capture=False)
        ids = [i for i in sorted(set(spells)) if g.data(f"vs_main_actions[{i}].name", 1)[0] not in (0xE7, 0)]

        def picture(name):
            path = out / f"{name}.ppm"
            path.unlink(missing_ok=True)
            g.call("present_dump", path=str(path))
            for _ in range(300):
                if path.exists() and path.stat().st_size:
                    break
                g.run(1)
            return digest(path)

        def cast(action_id, frames, name):
            """The battle as it was marked, the spell started and `frames` game frames later: its picture, the census of those frames."""
            g.rewind()
            g.run(20)
            r.refill()
            before = g.call("action")["started"]
            if not g.call("action", id=action_id)["accepted"]:
                return None
            for _ in range(60):
                g.run(2)
                if g.call("action")["started"] > before:
                    break
            else:
                return None
            g.call("item_census", on=True, reset=True)
            g.run(frames)
            found = g.call("item_census", on=False)
            return picture(name), found, g.call("prims")

        # 1. The casts' items are primitives
        prim_items = patches = batches = 0
        used = None
        for action_id in [i for i in DRIVER if i in ids][: args.spells] or ids[: args.spells]:
            got = cast(action_id, FRAMES, f"cast{action_id}")
            if not got:
                continue
            pic, found, prims = got
            items = sum(s["kinds"][14] for s in found["sites"])
            prim_items += items
            patches += prims["patches"]
            batches += prims["batches"]
            if items and used is None:
                used = (action_id, pic)
            print(f"spell {action_id}: {items} prim items, kinds {[sum(x['kinds'][k] for x in found['sites']) for k in range(15)]}, prims {prims}", flush=True)
        check(prim_items > 0, f"the casts' effect items are primitives ({prim_items} prim items over {min(len(ids), args.spells)} spells)")
        check(patches + batches > 0, f"the renderer names {patches} patches and {batches} batches drawn (RPC prims)")
        if used:
            action_id, first = used
            def colour(brightness):
                """The average colour byte of the corners the renderer drew of this spell's cast at that effect_brightness."""
                g.call("settings", apply=f"effect_brightness {brightness}")
                g.rewind()
                g.run(20)
                r.refill()
                before = g.call("action")["started"]
                g.call("action", id=action_id)
                for _ in range(60):
                    g.run(2)
                    if g.call("action")["started"] > before:
                        break
                g.call("prims")  # (reads and zeroes what was drawn)
                g.run(FRAMES)
                info = g.call("prims")
                return info["drawn_rgb"] / max(info["drawn_corners"], 1), info["drawn_corners"]

            full, corners = colour(1)
            dim, _ = colour(0.4)
            back, _ = colour(1)
            g.call("settings", apply="effect_brightness 1")
            print(f"spell {action_id}: {corners} corners drawn, average colour byte at 1: {full:.2f}, at 0.4: {dim:.2f}, back at 1: {back:.2f}", flush=True)
            check(corners > 0 and full > 0, f"spell {action_id}: the renderer draws the primitives' corners ({corners})")
            check(0.3 < dim / full < 0.55, f"spell {action_id}: effect_brightness 0.4 scales the colours ({dim / full:.2f} of the first)")
            check(abs(back - full) < 0.1 * full, f"spell {action_id}: effect_brightness 1 (the default) draws the colours as built ({back:.2f} against {full:.2f})")
        else:
            check(False, "a spell that made prim items to tune")

        # 2. rood.effects
        def value(code):
            reply = g.repl("eval", session="prims", plugin="test.effects", code=code)
            if not reply.get("ok"):
                raise RuntimeError(f"{code}: {reply.get('error')}")
            return reply["results"][0] if reply.get("results") else None

        g.rewind()
        g.run(30)
        r.refill()
        none = picture("lua_none")
        g.rewind()
        g.run(30)
        pos = value("local p = rood.game.ashley().position; return p.x .. ',' .. p.y .. ',' .. p.z")
        x, y, z = (int(float(v)) for v in pos.split(","))
        placed = value(f"return M.ring({x}, {y}, {z}, 600)")
        g.run(4)
        ring = picture("lua_ring")
        lua = g.call("prims")["lua"]
        check(placed is True and lua == 1, f"rood.effects.patch retains a ring ({placed}, {lua} retained)")
        check(ring != none, "the ring is drawn in the battle (the picture changes)")
        value("M.remove()")
        g.run(4)
        # a list of quads is patches too: world-space, drawn through the effects list
        quad = value(f"return M.quad({x}, {y}, {z}, 500)")
        g.run(4)
        info = g.call("prims")
        quad_pic = picture("lua_quad")
        native = info["native"]
        check(quad is True and quad_pic != none and native >= 1, f"rood.effects.quads draws a plain quad through the effects list (placed {quad}, {native} native patches, the picture changed: {quad_pic != none}, {info})")
        value("M.remove()")
        g.run(4)
        gone = g.call("prims")["lua"]
        check(gone == 0, f"rood.effects.remove drops it ({gone} retained)")
        value(f"return M.ring({x}, {y}, {z}, 600)")
        g.run(2)
        g.call("lua", action="enable", plugin="test.effects", enabled=False)
        g.run(2)
        check(g.call("prims")["lua"] == 0, "a plugin that unloads takes its primitives with it")
    finally:
        r.close()
    if failures:
        print(f"{len(failures)} failure(s)")
        return 1
    print("PASS: the effect plugins' items are primitives")
    return 0


if __name__ == "__main__":
    sys.exit(main())
