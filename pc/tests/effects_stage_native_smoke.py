#!/usr/bin/env python3
"""The effect plugins' trails, ribbons, lines and meshes as the renderer's own (T24; pc/src/prim_native.inc pc_prim_stage_ribbon and
pc_prim_stage_polygon, pc/src/effect_native.c, native.geom ribbon_main; pc/docs/plans/2026-12-05-t24-effects.md).

    python3 pc/tests/effects_stage_native_smoke.py [--card CARD] [--out DIR]
    python3 pc/tests/effects_stage_native_smoke.py --record DIR      write the pictures for a later --against (run on the build before a change)
    python3 pc/tests/effects_stage_native_smoke.py --against DIR     compare the pictures with a recording

The game used to build these as screen polygons (each corner where its camera put it, a ribbon's edges from the screen angles of its segments) and
the renderer took them back into the world. It now hands over the samples in the world (a trail's spline samples, a particle ribbon's curve with the
tick's random jitter, a mesh's vertices), the widths in pixels, the colours, the texels and each segment's slot, and the renderer makes the
polygons at the draw: a ribbon's edges come from its samples' projections at whatever camera looks.

Scene: the battle of charge_skip_soak.py, Ashley casting spell 122 (trails5's trails) and spell 98 (particleRender's ribbons), each from the same
state, the picture taken at fixed game frames of the cast, in 4:3 and in widescreen. Checks:
- the casts' staged batches are all drawn from effects lists (RPC prims: batches_native equals batches) and hold ribbon cells (`ribbons`);
- the effect is in the pictures (the casts with effect_brightness 0 draw other pictures);
- --against: each 4:3 picture against a recording from the build before (the screen-polygon path): the pixels further than one of the game's
  pixels from the recording's and more than 40 levels apart stay under BEYOND_SHIFT (an edge moves by a pixel where the renderer's angle and its
  cosine round otherwise than the game's 4096ths of a turn and its tables, a mesh's corners are its exact vertices; nothing is moved, missing or
  extra). The widescreen pictures are compared and printed, not checked: there the game's edges were offsets in its narrowed pixels, stretched
  across by 4/3 on the screen, and the renderer's keep the ribbon's width in every direction.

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

SPELLS = (122, 98)  # trails5's trails; particleRender's ribbons
TICKS = {122: (10, 14, 18, 22, 26, 30, 32, 34, 36, 38, 40), 98: (64, 66, 68, 70, 72, 74, 76, 78, 80)}  # game frames after the cast starts: 122 its crystal, then its trails from 32; 98 its ribbons from 64
BEYOND_SHIFT = 150  # pixels of the 960 x 720 picture further than one game pixel from the recording's (> 40 levels); measured at most 75 (2026-12-20)


def beyond_shift(was, now):
    """The pixels of `now` further than one of the game's pixels (a 224-line picture's) from every pixel of `was` that close, by more than 40 levels."""
    reach = max(1, round(now.shape[0] / 224))
    best = np.full(now.shape[:2], 999)
    for dy in range(-reach, reach + 1):
        for dx in range(-reach, reach + 1):
            shifted = np.roll(np.roll(was, dy, 0), dx, 1)
            best = np.minimum(best, np.abs(shifted - now).max(axis=2))
    return int((best > 40).sum())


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

    record = pathlib.Path(args.record or args.against) if (args.record or args.against) else None
    if record:
        record.mkdir(parents=True, exist_ok=True)
    out = (pathlib.Path(args.out) if args.out else OUT / "effects_stage_native").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    def session(wide):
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
        r = soak.Soak("effects_stage", snap, card, env, where, None, fast=True)
        g = r.g
        r.prepare()
        g.call("skip_charging", mode="skip", who="all", pin=smoke.PIN, name=smoke.NAME_SECONDS)
        for name, size in (("warlock", 18), ("shaman", 6), ("sorcerer", 18), ("enchanter", 8)):
            for i in g.data(f"vs_battle_{name}SpellIds", size):
                g.store(f"vs_main_actions[{i}].unlocked", 1)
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
        return r, where

    def cast(r, where, spell, name):
        """The pictures at TICKS of a cast from the marked state, and what the RPC prims saw over it."""
        g = r.g
        g.rewind()
        g.run(20)
        r.refill()
        before = g.call("action")["started"]
        g.call("action", id=spell)
        for _ in range(60):
            g.run(2)
            if g.call("action")["started"] > before:
                break
        pictures, batches, native, ribbons, done, seen = [], 0, 0, 0, 0, []
        for tick in TICKS[spell]:
            while done < tick:
                g.run(2)
                done += 1
                prims = g.call("prims")
                batches += prims["batches"]
                native += prims["batches_native"]
                ribbons += prims["ribbons"]
                if prims["ribbons"]:
                    seen.append(done)
            path = where / f"{name}-{tick}.ppm"
            path.unlink(missing_ok=True)
            g.call("present_dump", path=str(path))
            for _ in range(300):
                if path.exists() and path.stat().st_size > 0:
                    break
                g.wait_presents(1)
            pictures.append(image(path).astype(int))
        print(f"      spell {spell}: ribbon cells at game frames {seen}", flush=True)
        return pictures, batches, native, ribbons

    for wide in (False, True):
        tag = "16:9" if wide else "4:3"
        r, where = session(wide)
        try:
            # (every lit cast first, then the dark ones: a recording made without the dark casts sees the same sequence of casts)
            lit = {spell: cast(r, where, spell, f"spell{spell}") for spell in SPELLS}
            for spell in SPELLS:
                shots, batches, native, ribbons = lit[spell]
                name = f"{tag} spell {spell}"
                if not args.record:
                    check(batches > 0 and native == batches, f"{name}: the staged batches are drawn from effects lists ({native} of {batches} over the cast)")
                    check(ribbons > 0, f"{name}: the ribbons are the renderer's ({ribbons} ribbon cells over the cast)")
                    r.g.call("settings", apply="effect_brightness 0")
                    dark, _, _, _ = cast(r, where, spell, f"spell{spell}-off")
                    r.g.call("settings", apply="effect_brightness 1")
                    drawn = sum(int((np.abs(a - b).max(axis=2) > 8).sum()) for a, b in zip(shots, dark))
                    check(drawn > 500, f"{name}: the effect is in the pictures ({drawn} pixels over {len(TICKS[spell])} ticks)")
                key = f"spell{spell}-{'wide' if wide else '43'}"
                if args.record:
                    np.savez(record / f"{key}.npz", *shots)
                    print(f"recorded {key}")
                elif args.against:
                    was = np.load(record / f"{key}.npz")
                    for k, tick in enumerate(TICKS[spell]):
                        old = was[f"arr_{k}"].astype(int)
                        if old.shape != shots[k].shape:
                            check(False, f"{name} tick {tick}: the picture's size is the recording's ({shots[k].shape} against {old.shape})")
                            continue
                        differ = int((np.abs(old - shots[k]).max(axis=2) > 0).sum())
                        far = beyond_shift(old, shots[k])
                        line = f"{name} tick {tick}: {far} pixels beyond a one-pixel shift of the recording's ({differ} differ at all)"
                        if wide:  # (reported: see the docstring)
                            print("      " + line, flush=True)
                        else:
                            check(far <= BEYOND_SHIFT, line)
        finally:
            r.close()
    if failures:
        print(f"{len(failures)} failure(s)")
        return 1
    print("PASS: the trails, ribbons, lines and meshes are the renderer's")
    return 0


if __name__ == "__main__":
    sys.exit(main())
