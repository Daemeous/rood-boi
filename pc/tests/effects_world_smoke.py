#!/usr/bin/env python3
"""The effect plugins' surfaces live in the world (T24; pc/src/effect_native.c pc_effect_patch_native, pc/src/prim_native.inc; pc/docs/plans/2026-12-05-t24-effects.md).

    python3 pc/tests/effects_world_smoke.py [--card CARD] [--out DIR] [--spell ID]

A spell's rings, grids and surfaces used to reach the renderer as screen points (what the game's camera projected): a free camera could not
move them. The game now hands over the control points in the world and the view that projected them, and the renderer draws the quads as polygons
of an effects list: the camera that draws is the picture's own, and the picture between two game frames blends the points' places.

One battle (the room of charge_skip_soak.py), Ashley casting a spell whose plugin draws a ring (the action driver), held mid-cast. Checks:
- the casts' patches are native: the RPC `prims` counts native patches made, and a game frame's render draws effect polygons (RPC render_stats);
- the effect's pixels, found as what the picture loses when effect_brightness is 0 at the same instant: at the game's camera they are there; a free camera
  (photo mode's, begun at the game's pose, then turned or moved) draws them elsewhere and in a different shape (a stuck screen-space effect would not
  move: its pixels are the same); turned away from the cast they are gone;
- an in-between picture (the replay at a fraction of the game frame, interpolation on) is not the picture of either frame it lies between, and the
  patches it blends are counted (RPC prims `blended`).

Spells 100, 114 and 97 (--spell) draw in an actor's bone space (the 0x20000 flag): the same checks hold for them, since the points are taken to the world
through the actor's matrix of the tick and blended between ticks as the actor's own pose is.

Spells 45, 78 and 98 (effect 45) draw ribbons (particleRender) whose width and curve samples are random each tick: the renderer gets each sample as a
point (the unjittered spline point, blended between ticks), the pixels the game drew it from that point (the tick's jitter, held) and its width, and builds
the ribbon's edges at whichever camera looks (RPC prims `ribbons`).

A ring's patch (spell 126's, most of the plugins') is kept as the ring's state, not as points: its centre, the rows' radius and height and the
columns' angles. An in-between image draws it at the fractional tick: its bones' rotations (the column's turn) are slerped and their scales (the
radius, the height) lerped, so a ring that turns fast turns along its arc and keeps its radius, where blended points went along the chord and
shortened it (RPC prims `rings`; anim_trace: the ring instance's palettes as drawn).

A grid's patch (grids.h: spells 58, 106, 114, 126 and 130 among Ashley's) is kept as the grid's state beside its points: its columns, rows, the waves'
amplitudes and phases. Ashley's grids are flat (amplitude 0), so the check gives the cast's definitions a wave first. An in-between image evaluates the points at the blended phases, so a wave keeps its height between ticks where blended points went
along the chord (RPC prims `grids`; anim_trace: the grid instances' palettes as drawn, flagged `wave`): the drawn points leave the chord, never by more
than a wave's arc can (half the chord), and land on the ticks' points at t = 0 and 1.

Needs the pinned test card (pc/build/test-card1.mcd); SKIP (77) without it. The pictures stay in --out."""
import argparse
import pathlib
import shutil
import sys
import tempfile
import time

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))

SPELL = 126  # a spell whose plugin draws rings (prims_native_smoke's first)
ATTACHED = (58, 97, 100, 101, 102, 114)  # spells whose plugins draw in an actor's space (the 0x20000 flag): RPC prims `attached`
PARTICLES = (45, 78, 98)  # spells whose plugins draw ribbons with random jitter (particleRender): RPC prims `ribbons`
TRAILS = (122,)  # spells whose plugins draw trails (ribbons the game staged as polygons): RPC prims `batches_native`
FRAMES = 40  # steps of two game frames to look for the moment the ring is up
CAPABILITIES = ["game.pause", "camera", "post", "ui.hide", "capture", "input.capture"]
PLUGIN = "test.photo"
NUDGE = "local p = rood.camera.get() return rood.camera.set { yaw = p.yaw, pitch = p.pitch }"  # (a render, the camera where it was)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
    parser.add_argument("--out")
    parser.add_argument("--spell", type=int, default=SPELL)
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

    out = (pathlib.Path(args.out) if args.out else OUT / "effects_world").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    card = out / "card1.mcd"
    shutil.copyfile(args.card, card)
    plugins = out / "plugins"
    shutil.copytree(ROOT / "pc/tests/lua/plugins/test.photo", plugins / "test.photo")
    (out / "settings.cfg").write_text("render_thread 2\naa off\ninterpolate 0\naspect 4:3\nui_menus 0\npresent_pacing 1\n")
    env = {"ROOD_WINDOW": "960x720", "ROOD_SCALE": "1", "ROOD_GI": "0", "ROOD_LIGHTS": tempfile.mkdtemp(prefix="lights-", dir=out),
           "ROOD_PREFABS": str(out / "prefabs"), "ROOD_LIGHTING": str(out / "lighting"), "ROOD_OUT": str(out), "ROOD_PLUGINS": str(plugins),
           "ROOD_PLUGIN_DATA": str(out / "plugin_data"), "ROOD_PHOTOS": str(out / "photos"), "ROOD_PAUSED_REDRAW_HZ": "60",
           "ROOD_SETTINGS": str(out / "settings.cfg"), "ROOD_PRESENT_SIM_HZ": "144"}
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
    r = soak.Soak("effects_world", snap, card, env, out, None, fast=True)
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

        def value(code):
            reply = g.repl("eval", session="effects-world", plugin=PLUGIN, code=code)
            if not reply.get("ok"):
                raise RuntimeError(f"{code}: {reply.get('error')}")
            return reply["results"][0] if reply.get("results") else None

        def rendered(code):
            before = g.call("photo")["renders"]
            result = value(code)
            deadline = time.time() + 30
            while g.call("photo")["renders"] <= before:
                if time.time() > deadline:
                    raise RuntimeError(f"no render for {code}")
                time.sleep(0.01)
            g.wait_presents(2)
            return result

        def picture(name):
            path = out / f"{name}.ppm"
            path.unlink(missing_ok=True)
            g.call("present_dump", path=str(path))
            deadline = time.time() + 30
            while not path.exists() or path.stat().st_size == 0:
                if time.time() > deadline:
                    raise RuntimeError("no frame presented")
                time.sleep(0.05)
            time.sleep(0.1)
            return image(path).astype(int)

        def burst(tag, count, frames):
            """`count` presented images while the game runs `frames` game frames from the moment the ring is up (as the held moment's: the
            patches made and drawn), so every image of the burst can hold them. (From a fixed 8 vsyncs after the cast's start the burst
            ended before the ring rose when its images were in-between ones: with interpolation the display's images of a game frame are
            several, and 40 of them reached about 8 game frames, against 20 without.) Its game vsync."""
            base = out / f"burst-{tag}"
            for old in out.glob(f"burst-{tag}.*.ppm"):
                old.unlink()
            g.rewind()
            g.run(20)
            r.refill()
            before = g.call("action")["started"]
            g.call("action", id=args.spell)
            for _ in range(60):
                g.run(2)
                if g.call("action")["started"] > before:
                    break
            for _ in range(FRAMES):
                g.run(2)
                prims = g.call("prims")
                if prims["native"] > 0 and prims["cells"] >= 24:
                    break
            vsync = g.status()["vsync"]
            g.call("present_dump", path=str(base), count=count)
            g.run(frames)
            paths = [pathlib.Path(f"{base}.{i:04d}.ppm") for i in range(count)]
            for _ in range(120):
                if all(p.exists() for p in paths):
                    break
                g.run(1)
            time.sleep(0.2)
            return vsync, [image(p).astype(int) for p in paths if p.exists()]

        def inbetween(action_id):
            """The patches' pixels (a cast with effect_brightness 1 against the same cast at 0, image by image) change at every presented image when
            the display shows in-between frames (interpolation: several images a game frame) and at the game's frames alone without."""
            result = {}
            for interp in (0, 1):
                g.call("graphics", interpolate=bool(interp), present_rate=0, present_pacing=1)
                on_vsync, with_effect = burst(f"on{interp}", 40, 24)
                g.call("settings", apply="effect_brightness 0")
                off_vsync, without = burst(f"off{interp}", 40, 24)
                g.call("settings", apply="effect_brightness 1")
                check(on_vsync == off_vsync, f"interpolation {interp}: both bursts start at the game vsync the ring is up ({on_vsync}, {off_vsync})")
                n = min(len(with_effect), len(without))
                masks = [np.abs(with_effect[i] - without[i]).max(axis=2) > 8 for i in range(n)]
                area = int(sum(m.sum() for m in masks) / max(n, 1))
                steps = [int((masks[i] != masks[i + 1]).sum()) for i in range(n - 1)]  # (a pixel that changed)
                moved = sum(1 for k in steps if k >= 3)
                result[interp] = (area, moved, n)
                print(f"      interpolation {interp}: {n} images, the patches cover {area} pixels, their mask changed between {moved} of {n - 1} neighbouring images", flush=True)
            check(result[1][0] > 50 and result[0][0] > 50, f"the patches are in the pictures ({result[0][0]} and {result[1][0]} pixels)")
            check(result[1][1] > result[0][1] * 1.5, f"in-between frames move the patches between images ({result[1][1]} changes with interpolation against {result[0][1]} without)")
            g.call("graphics", interpolate=False)

        def arc(action_id):
            """The ring's in-between palettes (anim_trace) turn it along its arc: at blend t a bone's column 0 (the radius, turned to its
            column's angle) has the lerped length and has turned t of the way between the two ticks' directions."""
            path = out / "ring-trace.bin"
            g.call("settings", apply="effect_brightness 1")
            g.call("graphics", interpolate=True, present_rate=0, present_pacing=1)
            g.rewind()
            g.run(20)
            r.refill()
            before = g.call("action")["started"]
            g.call("action", id=action_id)
            for _ in range(60):
                g.run(2)
                if g.call("action")["started"] > before:
                    break
            for _ in range(FRAMES):
                g.run(2)
                if g.call("prims")["rings"] > 0 and g.call("prims")["cells"] >= 24:
                    break
            print(f"      prims at the trace's start: {g.call('prims')}", flush=True)
            g.call("anim_trace", path=str(path), count=120, effects=True)
            g.run(40)
            for _ in range(120):
                if g.call("anim_trace")["remaining"] == 0:
                    break
                g.run(1)
            import anim_trace

            worst_radius, worst_angle, widest, samples = 0.0, 0.0, 0.0, 0
            for frame in anim_trace.read(str(path)):
                for ins in frame["instances"]:
                    if ins["bones"] not in (27, 48) or not ins["has_prev"] or not ins["blended"]:
                        continue
                    if not np.allclose(ins["cur"][:, 9:], ins["cur"][0, 9:], atol=1e-3):
                        continue  # (a ring's bones are all at its centre)
                    t = frame["t"]
                    for b in range(ins["bones"]):
                        w, n, d = (a[b, :9].reshape(3, 3)[:, 0] for a in (ins["prev"], ins["cur"], ins["drawn"]))
                        lw, ln, ld = (float(np.linalg.norm(v)) for v in (w, n, d))
                        if min(lw, ln) < 5 or abs(lw - ln) > 0.1 * max(lw, ln):
                            continue
                        uw, un, ud = w / lw, n / ln, d / ld
                        whole = float(np.arccos(np.clip(uw @ un, -1, 1)))
                        if whole < 0.05:
                            continue
                        part = float(np.arccos(np.clip(uw @ ud, -1, 1)))
                        worst_radius = max(worst_radius, abs(ld - (lw + (ln - lw) * t)) / ln)
                        worst_angle = max(worst_angle, abs(part - whole * t))
                        widest = max(widest, whole)
                        samples += 1
            print(f"      {samples} blended ring bones; the widest turn between two ticks {np.degrees(widest):.1f} degrees "
                  f"(blended points would have shortened its radius {100 * (1 - np.cos(widest / 2)):.1f}%); worst radius error {100 * worst_radius:.3f}%, worst angle error "
                  f"{np.degrees(worst_angle):.2f} degrees", flush=True)
            import collections
            print("      instances by bones:", dict(collections.Counter(i["bones"] for f in anim_trace.read(str(path)) for i in f["instances"])), flush=True)
            check(samples > 20, f"the ring's blended bones are in the trace ({samples})")
            check(worst_radius < 0.005, f"the in-between ring keeps the lerped radius ({100 * worst_radius:.3f}% off)")
            check(worst_angle < 0.03 * max(widest, 0.1) + 0.01, f"the in-between ring has turned the fraction t of its two ticks' angle ({np.degrees(worst_angle):.2f} degrees off)")
            g.call("graphics", interpolate=False)

        def waves(action_id):
            """The grid's in-between palettes (anim_trace, instances flagged `wave`) are the waves at the blended phases. The cast's definitions are
            given a wave (Ashley's grids are flat): an amplitude of 96 units across and along, and a phase step of 700 4096ths a tick and a column, the
            same for both, so each point goes round a circle of radius 96 by 61.5 degrees a tick (plus the grid's own linear motion). The in-between
            point is then off the chord between its ticks' points by exactly 96 (cos((t - 1/2) d) - cos(d / 2)) (13.5 units half way; blended points: 0)."""
            path = out / "grid-trace.bin"
            amplitude, step = 96, 700
            g.call("settings", apply="effect_brightness 1")
            g.call("graphics", interpolate=True, present_rate=0, present_pacing=1)
            g.rewind()
            g.run(20)
            r.refill()
            before = g.call("action")["started"]
            grids = g.call("prims")["grids"]
            g.call("action", id=action_id)
            for _ in range(60):
                g.run(2)
                if g.call("action")["started"] > before:
                    break
            for _ in range(FRAMES * 2):
                g.run(2)
                if g.call("prims")["grids"] > grids + 2:
                    break
            # (vs_effects_ParticleDefinition: 204 bytes, vectorRanges at 52 (0: the waves' amplitude, 1: their phase step); block5Data: a count,
            # then the definitions)
            import struct
            definitions = g.value("vs_effects_package->block5Data->count")
            for k in range(min(definitions, 64)):
                g.store_data("vs_effects_package->block5Data->count", struct.pack("<12h", *([amplitude] * 6 + [step] * 6)), offset=4 + 204 * k + 52)
            g.run(8)
            g.call("anim_trace", path=str(path), count=240, effects=True)
            g.run(80)
            for _ in range(240):
                if g.call("anim_trace")["remaining"] == 0:
                    break
                g.run(1)
            import anim_trace

            d = step * 2 * np.pi / 4096
            points, matched, instances, off = 0, 0, 0, 0.0
            for frame in anim_trace.read(str(path)):
                t = frame["t"]
                for ins in frame["instances"]:
                    if not ins["wave"] or not ins["has_prev"] or not ins["blended"]:
                        continue
                    instances += 1
                    w, n, drawn = ins["prev"][:, 9:], ins["cur"][:, 9:], ins["drawn"][:, 9:]
                    deviation = np.linalg.norm(drawn - (w + (n - w) * t), axis=1)
                    expected = amplitude * (np.cos((t - 0.5) * d) - np.cos(d / 2))
                    points += len(deviation)
                    matched += int((np.abs(deviation - expected) < 2.0).sum())
                    off = max(off, float(deviation.max()))
            share = matched / max(points, 1)
            print(f"      {instances} blended grid instances, {points} points; {matched} ({100 * share:.0f}%) off their chord by the wave's arc "
                  f"(13.5 units half way), the farthest {off:.1f}", flush=True)
            check(instances > 4, f"the grid's blended instances are in the trace ({instances})")
            check(share > 0.8, f"the in-between grid is the waves at the blended phases, not the chord ({100 * share:.0f}% of the points on the arc)")
            g.call("graphics", interpolate=False)

        # the cast, to the held moment
        g.rewind()
        g.run(20)
        r.refill()
        before = g.call("action")["started"]
        check(g.call("action", id=args.spell)["accepted"], f"spell {args.spell} starts")
        for _ in range(60):
            g.run(2)
            if g.call("action")["started"] > before:
                break
        prims = {"native": 0}
        for _ in range(FRAMES):  # (the held moment: a frame the ring is up in)
            g.run(2)
            prims = g.call("prims")
            if prims["native"] > 0 and prims["cells"] >= 24:
                break
        if args.spell not in PARTICLES:
            check(prims["native"] > 0, f"the patches are native: {prims['native']} made this frame ({prims['patches']} patches, {prims['cells']} cells)")
        if args.spell in TRAILS:
            for _ in range(FRAMES):  # (a frame the trail is up in)
                if prims["batches_native"] > 0:
                    break
                g.run(2)
                prims = g.call("prims")
            check(prims["batches_native"] > 0, f"the trails are world-space polygons too ({prims['batches_native']} native batches of {prims['batches']})")
        if args.spell in PARTICLES:
            # a ribbon is its samples in the world, which the renderer blends between ticks, and widths in pixels (RENDER_POLY_RIBBON): the tick's random
            # jitter is held in pixels, so it changes at ticks only, and the renderer builds the edges facing whichever camera looks
            for _ in range(FRAMES * 2):
                g.run(2)
                prims = g.call("prims")
                if prims["ribbons"] > 0:
                    break
            check(prims["ribbons"] > 0, f"the ribbons are camera-facing polygons ({prims['ribbons']} cells of {prims['cells']})")
            if failures:
                print(f"{len(failures)} failure(s)")
                return 1
            print("PASS: the ribbons are held as points and pixels")
            return 0
        if args.spell in ATTACHED:
            check(prims["attached"] > 0, f"the patches attached to an actor are in the world too ({prims['attached']} made)")
        stats = g.call("render_stats")
        check(stats["effect_polygons"] > 0, f"the frame's render draws {stats['effect_polygons']} effect polygons from lists")
        inbetween(args.spell)
        ringed = prims["rings"] > 0

        for capability in ("game.pause", "camera", "post", "ui.hide", "capture", "input.capture"):
            g.call("lua", action="grant", plugin=PLUGIN, capability=capability)

        poses = [
            ("pose0", NUDGE),
            ("turned", "return rood.camera.orbit(25, 8)"),
            ("moved", "return rood.camera.orbit(-30, -6)"),
            ("away", "local p = rood.camera.get() return rood.camera.set { yaw = p.yaw + 180, pitch = p.pitch }"),
        ]

        def held_pictures(brightness, suffix):
            # The held frame retains the colors submitted by the game. Record
            # both versions of the same cast before beginning their camera holds.
            g.rewind()
            g.call("settings", apply=f"effect_brightness {brightness}")
            g.run(20)
            r.refill()
            before = g.call("action")["started"]
            g.call("action", id=args.spell)
            for _ in range(60):
                g.run(2)
                if g.call("action")["started"] > before:
                    break
            for _ in range(FRAMES):
                g.run(2)
                prims = g.call("prims")
                if prims["native"] > 0 and prims["cells"] >= 24:
                    break
            # The rings of spell 126 are still fading in when their first
            # native cells appear. Hold after their colors become visible.
            g.run(12 if args.spell == SPELL else 4)
            value("rood.game.pause()")
            rendered("rood.ui.hide()")
            rendered("assert(rood.camera.begin()) return true")
            held_vsync = g.status()["vsync"]
            pictures = {}
            for tag, code in poses:
                rendered(code)
                rendered(NUDGE)
                pictures[tag] = (picture(tag + suffix), g.call("render_stats")["effect_polygons"])
            rendered("rood.camera.finish() return true")
            value("rood.ui.show() rood.game.resume() return true")
            return held_vsync, pictures

        on_vsync, with_effect = held_pictures(1, "")
        off_vsync, without_effect = held_pictures(0, "-off")
        check(on_vsync == off_vsync, f"both pictures hold the same game vsync ({on_vsync}, {off_vsync})")

        def effect_mask(tag):
            picture_on, polys = with_effect[tag]
            picture_off, _ = without_effect[tag]
            return np.abs(picture_on - picture_off).max(axis=2) > 8, polys

        def centre(mask):
            ys, xs = np.nonzero(mask)
            return (float(xs.mean()), float(ys.mean())) if len(xs) else (0.0, 0.0)

        base, polys = effect_mask("pose0")
        check(base.sum() > 200, f"at the game's pose the effect has {int(base.sum())} pixels ({polys} effect polygons drawn)")
        c0 = centre(base)
        for tag in ("turned", "moved"):
            mask, polys = effect_mask(tag)
            c = centre(mask)
            overlap = (mask & base).sum() / max(1, min(mask.sum(), base.sum()))
            print(f"      {tag}: {int(mask.sum())} pixels, {polys} polygons, centre {c0[0]:.0f},{c0[1]:.0f} -> {c[0]:.0f},{c[1]:.0f}, overlap {overlap:.2f}", flush=True)
            check(mask.sum() > 100 and polys > 0, f"{tag}: a free camera draws the effect ({int(mask.sum())} pixels, {polys} polygons)")
            check(abs(c[0] - c0[0]) + abs(c[1] - c0[1]) > 6 or overlap < 0.8, f"{tag}: the effect moved with the camera (its pixels' centre {c0[0]:.0f},{c0[1]:.0f} -> {c[0]:.0f},{c[1]:.0f})")
        away, _ = effect_mask("away")
        check(away.sum() < base.sum() / 4, f"turned away from the cast the effect is gone ({int(away.sum())} pixels against {int(base.sum())})")
        if ringed:
            arc(args.spell)
        if g.call("prims")["grids"] > 0:
            waves(args.spell)
    finally:
        r.close()
    if failures:
        print(f"{len(failures)} failure(s)")
        return 1
    print("PASS: the effect plugins' surfaces live in the world")
    return 0


if __name__ == "__main__":
    sys.exit(main())
