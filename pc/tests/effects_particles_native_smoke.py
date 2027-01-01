#!/usr/bin/env python3
"""The effect particles on the game's fixed layers as the renderer's own (T24; game/battle/pc/draw_particles.zig, pc/src/effect_native.c
pc_particles_native_node and pc_particles_native_end; pc/docs/plans/2026-12-05-t24-effects.md).

    python3 pc/tests/effects_particles_native_smoke.py [--card CARD] [--out DIR]
    python3 pc/tests/effects_particles_native_smoke.py --record DIR      write the pictures for a later --against (run on the build before a change)
    python3 pc/tests/effects_particles_native_smoke.py --against DIR     compare the pictures with a recording

A particle node the game puts on a fixed layer (depth modes 5 to 8: the table's far end, or in front of all of it) was the last effect geometry
the game still built as screen polygons (one textured quad a tile, about the node's projected centre). It now goes to the renderer as the
world's nodes do: the centre in the world, the tiles' offsets at its depth, drawn from an effects list of its own that nothing of the room hides
(the game's layer never was), at the layer's slot of the table.

Scene: the battle of charge_skip_soak.py, the room's enemy casting Blasphemous Howl (action 144, whose ring is a mode 6 node: in front of the
table), the picture taken every other game frame of the cast, in 4:3 and in widescreen. Checks:
- over the cast the fixed layers' nodes are native (RPC prims `particle_layered` > 0) and no node is left to the game's draw items
  (`particle_items` 0);
- --against: each picture against a recording from the build before a change: the pixels further than one of the game's pixels from the
  recording's and more than 40 levels apart stay under BEYOND_SHIFT in 4:3 and in widescreen. (Against a build that still drew these nodes as
  screen polygons the pictures differ: the ring's edge by a pixel or two in 4:3, its place and width in widescreen, where that build's
  were wrong; the plan says by how much.)

Needs the pinned test saves (pc/build/test-saves); SKIP (77) without it. The pictures are game imagery: they stay in --out and the recording
directory, not in git."""
import argparse
import pathlib
import shutil
import sys
import tempfile

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402

HOWL, CASTER = 144, 3  # Blasphemous Howl, by the room's enemy in slot 3
TICKS = tuple(range(2, 82, 2))  # game frames after the cast starts
BEYOND_SHIFT = 0  # pixels of a picture further than one game pixel from the recording's (> 40 levels)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    parser.add_argument("--record")
    parser.add_argument("--against")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    import skip_charging_smoke as smoke
    import charge_skip_soak as soak
    import effect_census as census
    from checkpoints import launch_at
    from rood_rpc import OUT
    from sky_native_smoke import image
    from effects_stage_native_smoke import beyond_shift

    record = pathlib.Path(args.record or args.against) if (args.record or args.against) else None
    if record:
        record.mkdir(parents=True, exist_ok=True)
    out = (pathlib.Path(args.out) if args.out else OUT / "effects_particles_native").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    def cast(wide):
        """The pictures at TICKS of Howl from the room's state, and the particle nodes the RPC prims saw over them."""
        tag = "wide" if wide else "43"
        where = out / tag
        where.mkdir()
        card = where / "card1.mcd"
        from rood_rpc import save_copy  # noqa: E402
        save_copy(args.card, card)
        (where / "settings.cfg").write_text("render_thread 2\naa off\nui_menus 0\npresent_pacing 1\nshader_reload 0\n"
                                            + ("" if wide else "aspect 4:3\n"))
        env = {"ROOD_WINDOW": "1280x720" if wide else "960x720", "ROOD_SCALE": "1", "ROOD_GI": "0", "ROOD_LIGHTS": tempfile.mkdtemp(prefix="lights-", dir=where),
               "ROOD_PREFABS": str(where / "prefabs"), "ROOD_LIGHTING": str(where / "lighting"), "ROOD_OUT": str(where), "ROOD_AUDIO": "none",
               "ROOD_SETTINGS": str(where / "settings.cfg"), "ROOD_TEST_INTERPOLATE": "0"}
        if wide:
            env["ROOD_WIDESCREEN"] = "1"
        (where / "prefabs").mkdir()
        (where / "lighting").mkdir()
        snap = where / "room.snap"
        g = launch_at("save_room", card=card, fast=True, log=where / "boot.log", extra_env=env)
        try:
            census.warp(g, *smoke.ROOM, enemies=True)
            g.run(smoke.APPROACH)
            g.call("snapshot", action="save", path=str(snap))
        finally:
            g.close()
        r = soak.Soak("effects_particles", snap, card, env, where, None, fast=True)
        g = r.g
        try:
            r.prepare()
            g.call("skip_charging", mode="skip", who="all", pin=smoke.PIN, name=smoke.NAME_SECONDS)
            for name, size in (("warlock", 18), ("shaman", 6), ("sorcerer", 18), ("enchanter", 8)):
                for i in g.data(f"vs_battle_{name}SpellIds", size):
                    g.store(f"vs_main_actions[{i}].unlocked", 1)
            g.run(4)
            g.pause()
            g.mark()
            g.call("action", capture=True)  # (a menu-driven cast leaves the state the driver replays, as the census's route has it)
            r.refill()
            r.shell("magick")
            for _ in range(6):
                if r.ui()["magick"].get("sub") == "warlock":
                    break
                g.press("r2", vsyncs=3, settle=4)
            r.act("capture")
            g.call("action", capture=False)
            g.rewind()
            g.run(20)
            r.refill()
            before = g.call("action")["started"]
            if not check(g.call("action", id=HOWL, actor=CASTER)["accepted"], "Blasphemous Howl is accepted"):
                return [], {}
            for _ in range(60):
                g.run(2)
                if g.call("action")["started"] > before:
                    break
            seen = {"particle_nodes": 0, "particle_layered": 0, "particle_items": 0}
            layered_at, pictures, done = [], [], 0
            g.call("prims")  # (the counts since the last read)
            for tick in TICKS:
                while done < tick:
                    g.run(2)
                    done += 1
                    prims = g.call("prims")
                    for key in seen:
                        seen[key] += prims.get(key, 0)
                    if prims.get("particle_layered"):
                        layered_at.append(done)
                path = where / f"howl-{tick}.ppm"
                path.unlink(missing_ok=True)
                g.call("present_dump", path=str(path))
                for _ in range(300):
                    if path.exists() and path.stat().st_size > 0:
                        break
                    g.wait_presents(1)
                pictures.append(image(path).astype(np.int16))
            print(f"      {tag}: fixed-layer nodes at game frames {layered_at}; {seen}", flush=True)
            return pictures, seen
        finally:
            r.close()

    for wide in (False, True):
        tag = "16:9" if wide else "4:3"
        shots, seen = cast(wide)
        if not shots:
            continue
        key = f"howl-{'wide' if wide else '43'}"
        if args.record:
            np.savez_compressed(record / f"{key}.npz", *shots)
            print(f"recorded {key}")
            continue
        check(seen["particle_layered"] > 0, f"{tag}: the fixed layers' nodes are native ({seen['particle_layered']} of {seen['particle_nodes']} nodes over the cast)")
        check(seen["particle_items"] == 0, f"{tag}: no node is left to the game's draw items ({seen['particle_items']})")
        if args.against:
            was = np.load(record / f"{key}.npz")
            worst, differing = 0, 0
            for k, tick in enumerate(TICKS):
                old = was[f"arr_{k}"].astype(np.int16)
                if old.shape != shots[k].shape:
                    check(False, f"{tag} tick {tick}: the picture's size is the recording's ({shots[k].shape} against {old.shape})")
                    continue
                differ = int((np.abs(old - shots[k]).max(axis=2) > 0).sum())
                far = beyond_shift(old.astype(int), shots[k].astype(int))
                worst, differing = max(worst, far), differing + (differ > 0)
                if differ:
                    print(f"      {tag} tick {tick}: {differ} pixels differ, {far} beyond a one-pixel shift", flush=True)
            check(worst <= BEYOND_SHIFT, f"{tag}: the {len(TICKS)} pictures against the recording's: {differing} differ, at most {worst} pixels beyond a one-pixel shift")
    if failures:
        print(f"{len(failures)} failure(s)")
        return 1
    print("PASS: the fixed layers' particles are the renderer's")
    return 0


if __name__ == "__main__":
    sys.exit(main())
