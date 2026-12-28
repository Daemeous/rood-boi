#!/usr/bin/env python3
"""Light drawn by adding blends is added over the lit picture, not lit with it (vk_hw.h vk_target fx, scaled.frag
surface_colour); everything else the semi-transparent draws make stays lit with the scene.

    python3 pc/tests/effects_lighting_smoke.py [--card SAVES] [--out DIR]

Vulkan only (skipped on GL). Continues from a copy of the pinned saves (test_saves.default_save) into the save room (zone 9 room 17), path GI off,
depth of field off, exposure manual except for the exposure check, and compares the room's baked light at 1.0 and 0.3 (RPC
room_settings baked_lighting) from the same marked state, frame for frame:

- pillar: the save point's light column (semi-transparent texels: an effect over Ashley, the floor and the wall) adds as
  much blue at baked 0.3 as at 1.0 (within 5%): its pixels' blue less that of a ring around them, over 6 presented frames.
  Lit with the surface under it (before), it lost 70%.
- exposure: with auto exposure on at baked 0.3 (the eye adapted: AUTO_SETTLE frames, then the same frames from the marked
  state), the column's light grows by the boost (its pixels' linear blue against manual exposure's, over 2^EV, within
  AUTO_KEEP):
  the eye's boost takes effects and room alike. Held back by the boost (before), a save circle washed out against the floor
  under it wherever the view was dark. The boost must be at least AUTO_EV.
- burn: under a tonemapper that bends a curve (filmic) the column's light burns toward white as it gets brighter: its brightest
  tenth's red over blue (linear) rises at least BURN_RISE times from exposure 0 to +BURN_EV (scaled.frag glow_burn). With the
  colour's ratios kept for the light as for a surface (before) it stayed the same blue at any strength, and a save circle lost
  its white core; tonemap_ratio_smoke holds the surfaces to their ratios.
- shadow: a character's drop shadow (a darkening blend, RPC graphics drop_shadows 1 against 3: off) is lit with the floor, as
  on main: the pixels it darkens by more than 4% at 1.0 (the knight's, away from the column: no adding blend over them, so
  they are main's to the bit), their mean with the shadows over without; the share it takes at 0.3 against 1.0 is main's
  under this lane's setup, 0.940 (within 2%; not 1: the room's light is not all scaled by baked_lighting, a constant term
  such as the haze stays). Composed over the light at its own value (an earlier version of this change) it took 1.33
  times the share at 0.3: darker as the room was.
- overlap: Ashley's drop shadow under the column's front (walked 18 frames toward the camera from the marked state: a
  subtracting blend where the column's adding one is): what it takes off at 0.3 against 1.0 lies between the knight's (the
  floor's light alone: the shadow lit with the floor) and the pixels' own (shadows off: the floor's light and the column's),
  3% either way. A record of one flag (an earlier version) left it unlit there: it took off 0.509 as much at 0.3, the
  pixels themselves keeping 0.438, more of them than they hold.
- saturated: the column's pixels whose colour is at the top (a channel at 250 or more at 1.0, the shadows off) keep their
  value at 0.3 (at least 85%), never above it (the light is taken off the colour and added back: where the colour
  saturated, the rest is lit darker, not brighter).
- identity: at baked 0.999 the present pass lights the picture (its lit branch on) with lighting that changes nothing (no
  lights, GI off), so the picture is the one at 1.0 (where the branch is off), as on main: the record taken off and added
  back changes nothing. With Ashley's drop shadow over the column's light (an adding blend, then a subtracting one: the record
  held at most the colour), at internal scale 4 and at 8 (a window pixel averaging 2 x 2 target texels: the record read
  through the colour's own footprint). Emissive texels off (RPC graphics emissive 0: the lit branch puts their emission in,
  the save point's floor ring). Not compared: pixels within 2 of one at or above 0.8 in either picture (the lit branch's
  soft shoulder, scaled.frag, as on main: the column's top, about 2200 pixels). At most IDENTITY_PIXELS of the rest differ
  by more than 2 (main 0c89607c4 measured 13 at both scales in this setup; this branch 12 and 10).
- copy: a frame-buffer copy (a copy item, RPC item_draw) carries the effects record with the colour. With the game paused, an
  adding grey quad (B + F, 48) is drawn on a stretch of floor and that place copied onto another: at baked 0.3 the quad's
  light shows unlit at its own place (more than 20 over the place without it), and the copy shows what its source shows
  (within COPY_DIFF on average), not the quad's light lit with the floor (a record the copy did not carry: about 0.3 of it).
- resolution: a change of the internal resolution (RPC graphics scale) with the game paused at 0.3 keeps the picture
  (the live target scaled): the column adds the same blue after it (within 5%).
"""
import argparse
import os
import pathlib
import shutil
import sys
import tempfile
import time

import numpy as np
from PIL import Image
from scipy import ndimage

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from test_saves import default_save  # noqa: E402

BAKED = (1.0, 0.3)
FRAMES = 6
PILLAR_KEEP = 0.05  # the column's added blue at 0.3 against 1.0 (measured 1.012; lit with the surface 0.30)
AUTO_SETTLE = 240  # frames for the auto exposure to settle
AUTO_KEEP = 0.1  # the column's gain under the auto exposure against the boost (held back by it, before: 0.5)
AUTO_EV = 0.5  # the auto exposure's boost at 0.3, at least (else the exposure check proves nothing)
BURN_EV, BURN_RISE = 2.0, 1.25
SHADOW_MAIN = 0.940  # the knight's drop shadow: the share it takes at 0.3 against 1.0 on main (eabd59fa9, 0c89607c4) in this setup
SHADOW_BAND = 0.02
OVERLAP_SLACK = 0.03  # the shadow at the column's foot: taken off at 0.3 against 1.0, between the knight's and the pixels' own
SATURATED_KEEP = 0.85  # the column's saturated pixels' value at 0.3 against 1.0, at least
RESOLUTION_KEEP = 0.05  # the column's added blue after a change of resolution against before
IDENTITY_PIXELS = 20  # pixels (below the shoulder) differing by more than 2 between baked 0.999 and 1.0; main measured 13
COPY_DIFF = 3  # the copy's mean difference from its source at baked 0.3, at most


def frames(g, d, count):
    d.mkdir(parents=True, exist_ok=True)
    g.call("present_dump", path=str(d / "f.ppm"), count=count)
    g.run(count)
    deadline = time.time() + 120
    while len(list(d.glob("f*.ppm"))) < count and time.time() < deadline:
        time.sleep(0.2)
    files = sorted(d.glob("f*.ppm"))
    assert len(files) == count, f"{len(files)} of {count} frames dumped into {d}"
    return np.stack([np.asarray(Image.open(f).convert("RGB"), np.float32) for f in files])


def pillar(stacks):
    """The column's added blue per baked value: the pixels that are clearly blue at 1.0 in the column's part of the view, less
    the ring around them."""
    ref = stacks[BAKED[0]].mean(0)
    h, w = ref.shape[:2]
    box = np.zeros((h, w), bool)
    box[int(h * 0.2):int(h * 0.56), int(w * 0.37):int(w * 0.57)] = True  # the column above the floor (1280x720: 150..400, 480..720)
    blue = ref[..., 2] - 0.5 * (ref[..., 0] + ref[..., 1])
    mask = ndimage.binary_opening((blue > 30) & box, iterations=2)
    ring = ndimage.binary_dilation(mask, iterations=25) & ~ndimage.binary_dilation(mask, iterations=8) & box
    assert mask.sum() > 2000 and ring.sum() > 2000, f"the column's pixels: {mask.sum()}, ring {ring.sum()}"
    return {b: float(a[:, mask, 2].mean() - a[:, ring, 2].mean()) for b, a in stacks.items()}, mask, ring


def column_box(shape):
    h, w = shape[:2]
    box = np.zeros((h, w), bool)
    box[int(h * 0.2):int(h * 0.75), int(w * 0.37):int(w * 0.57)] = True  # the column, Ashley in it
    return box


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--card", default=str(default_save()))
    ap.add_argument("--out", type=pathlib.Path, default=OUT / "effects_lighting")
    args = ap.parse_args()
    if os.environ.get("ROOD_RENDERER", "vulkan") != "vulkan":
        print("SKIP effects_lighting_smoke: Vulkan only")
        return 0
    if not args.card or not pathlib.Path(args.card).exists():
        print("SKIP effects_lighting_smoke: no saves", args.card)
        return 0
    out = args.out
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    card = save_copy(args.card, out / "saves")
    (out / "settings.cfg").write_text("aspect 16:9\n")
    env = {"ROOD_WINDOW": "1280x720", "ROOD_GI": "0", "ROOD_LIGHTS": tempfile.mkdtemp(prefix="lights-", dir=out),
           "ROOD_OUT": str(out), "ROOD_RENDERER": "vulkan", "ROOD_SETTINGS": str(out / "settings.cfg")}
    failures = []

    def check(ok, message):
        print(("ok   " if ok else "FAIL ") + message, flush=True)
        if not ok:
            failures.append(message)

    g = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=env)
    try:
        state = g.state()
        assert (state["zone"], state["room"]) == (9, 17), f"Continue leads to zone {state['zone']} room {state['room']}"
        g.call("post", layer="gameplay", set={"exposure_mode": "manual", "dof": False}, snap=True)
        g.run(30)
        g.mark()
        stacks = {}
        for b in BAKED:
            g.rewind()
            g.call("room_settings", baked_lighting=b)
            g.run(20)
            stacks[b] = frames(g, out / f"pillar_b{b}", FRAMES)
        added, column, ring = pillar(stacks)
        ratio = added[BAKED[1]] / added[BAKED[0]]
        check(abs(ratio - 1.0) <= PILLAR_KEEP,
              f"pillar: the column adds {added[BAKED[0]]:.1f} blue at baked {BAKED[0]}, {added[BAKED[1]]:.1f} at {BAKED[1]} "
              f"({ratio:.3f}; within {PILLAR_KEEP:.0%} of 1)")
        low = BAKED[1]
        g.call("post", layer="gameplay", set={"exposure_mode": "auto"}, snap=True)
        g.rewind()
        g.call("room_settings", baked_lighting=low)
        g.run(AUTO_SETTLE)  # the eye adapts to the dark room
        g.rewind()
        g.call("room_settings", baked_lighting=low)
        g.run(20)
        ev = float(g.call("post").get("ev", 0.0))
        auto = frames(g, out / f"pillar_auto_b{low}", FRAMES)
        g.call("post", layer="gameplay", set={"exposure_mode": "manual"}, snap=True)
        check(ev >= AUTO_EV, f"exposure: auto exposure raises the room at baked {low} by {ev:.2f} EV (at least {AUTO_EV})")
        dim, bright = stacks[low].mean(0)[column][:, 2], auto.mean(0)[column][:, 2]
        free = (dim >= 24) & (bright <= 235)  # (enough levels to tell, and not at the top)
        gain = float(np.median((bright[free] / dim[free]) ** 2.2)) / 2.0 ** ev if free.sum() > 500 else 0.0
        check(abs(gain - 1.0) <= AUTO_KEEP, f"exposure: at baked {low} auto exposure's {ev:.2f} EV brightens the column's light by "
              f"{gain:.3f} of what it brightens the room ({int(free.sum())} pixels; within {AUTO_KEEP:.0%} of 1)")
        burnt = {}
        for ev in (0.0, BURN_EV):
            g.rewind()
            g.call("post", layer="gameplay", set={"exposure_mode": "manual", "tonemapper": "filmic", "exposure": ev}, snap=True)
            g.call("room_settings", baked_lighting=low)
            g.run(20)
            burnt[ev] = frames(g, out / f"burn_{ev}", FRAMES).mean(0)
        top = column & (burnt[0.0][..., 2] >= np.percentile(burnt[0.0][column][:, 2], 90))
        share = {ev: float(((a[top][:, 0] / 255) ** 2.2).mean() / ((a[top][:, 2] / 255) ** 2.2).mean()) for ev, a in burnt.items()}
        check(share[BURN_EV] >= share[0.0] * BURN_RISE, f"burn: the brightest light's red over blue is {share[0.0]:.3f} at 0 EV, "
              f"{share[BURN_EV]:.3f} at +{BURN_EV:g} under filmic ({share[BURN_EV] / share[0.0]:.2f} times; at least {BURN_RISE})")
        g.call("post", layer="gameplay", set={"tonemapper": "none", "exposure": 0.0}, snap=True)
        shadow = {}
        for b in BAKED:
            pair = {}
            for mode in (1, 3):
                g.rewind()
                g.call("room_settings", baked_lighting=b)
                g.call("graphics", drop_shadows=mode)
                g.run(20)
                pair[mode] = frames(g, out / f"shadow_b{b}_m{mode}", FRAMES).mean(0)
            shadow[b] = pair
        g.call("graphics", drop_shadows=0)
        luma = {b: {m: v @ np.float32([0.299, 0.587, 0.114]) for m, v in pair.items()} for b, pair in shadow.items()}
        on, off = luma[BAKED[0]][1], luma[BAKED[0]][3]
        shadowed = ndimage.binary_opening(on < off * 0.96, iterations=1) & (off > 8)
        inside = column_box(on.shape)
        mask = shadowed & ~inside  # not Ashley's, in the column: light over a shadow is not shadowed
        check(mask.sum() > 300, f"shadow: the drop shadow darkens {int(mask.sum())} pixels at baked {BAKED[0]} (> 300)")
        if mask.sum() > 300:
            share = {b: float(luma[b][1][mask].mean() / luma[b][3][mask].mean()) for b in BAKED}
            ratio = (1.0 - share[BAKED[1]]) / (1.0 - share[BAKED[0]])
            check(abs(ratio / SHADOW_MAIN - 1.0) <= SHADOW_BAND,
                  f"shadow: the floor under them keeps {share[BAKED[0]]:.3f} of its light at baked {BAKED[0]}, {share[BAKED[1]]:.3f} at "
                  f"{BAKED[1]} (the share taken {ratio:.3f} times as much; main's {SHADOW_MAIN}, within {SHADOW_BAND:.0%})")
        walked = {}
        for b in BAKED:
            for mode in (1, 3):
                g.rewind()
                g.call("room_settings", baked_lighting=b)
                g.call("graphics", drop_shadows=mode)
                g.call("input", vsyncs=18, left_stick=[0.0, 0.5])
                g.run(40)
                walked[b, mode] = frames(g, out / f"overlap_b{b}_m{mode}", FRAMES).mean(0) @ np.float32([0.299, 0.587, 0.114])
        g.call("graphics", drop_shadows=0)
        overlap = ndimage.binary_opening(walked[BAKED[0], 1] < walked[BAKED[0], 3] * 0.96, iterations=1) \
            & (walked[BAKED[0], 3] > 8) & inside
        check(overlap.sum() > 300 and mask.sum() > 300,
              f"overlap: Ashley's drop shadow darkens {int(overlap.sum())} pixels under the column at baked {BAKED[0]} (> 300)")
        if overlap.sum() > 300 and mask.sum() > 300:
            def taken(frames_of, m):
                return {b: float((frames_of[b, 3][m] - frames_of[b, 1][m]).mean()) for b in BAKED}
            t_in = taken(walked, overlap)
            t_out = taken({(b, k): luma[b][k] for b in BAKED for k in (1, 3)}, mask)
            r_in, r_out = t_in[BAKED[1]] / t_in[BAKED[0]], t_out[BAKED[1]] / t_out[BAKED[0]]
            r_own = float(walked[BAKED[1], 3][overlap].mean() / walked[BAKED[0], 3][overlap].mean())
            check(r_out * (1 - OVERLAP_SLACK) <= r_in <= r_own * (1 + OVERLAP_SLACK),
                  f"overlap: the shadow under the column takes off {t_in[BAKED[0]]:.1f} at baked {BAKED[0]}, {t_in[BAKED[1]]:.1f} at "
                  f"{BAKED[1]} ({r_in:.3f}); between the knight's {r_out:.3f} and the pixels' own {r_own:.3f} ({OVERLAP_SLACK:.0%} slack)")
        top = shadow[BAKED[0]][3].max(-1)
        saturated = (top >= 250) & inside
        check(saturated.sum() > 100, f"saturated: {int(saturated.sum())} of the column's pixels at the top at baked {BAKED[0]} (> 100)")
        if saturated.sum() > 100:
            value = {b: float(shadow[b][3].max(-1)[saturated].mean()) for b in BAKED}
            keep = value[BAKED[1]] / value[BAKED[0]]
            check(SATURATED_KEEP <= keep <= 1.0 + 1e-3,
                  f"saturated: those pixels {value[BAKED[0]]:.1f} at baked {BAKED[0]}, {value[BAKED[1]]:.1f} at {BAKED[1]} "
                  f"({keep:.3f}; at least {SATURATED_KEEP}, at most 1)")
        g.rewind()
        g.call("room_settings", baked_lighting=BAKED[1])
        g.run(20)
        g.pause(True)
        scale = scale_was = g.call("graphics")["scale"]
        shots = {}
        for name, to in (("before", scale), ("after", 2 if scale != 2 else 3)):
            g.call("graphics", scale=to)
            g.wait_presents(4)
            path = out / f"resolution_{name}.png"
            g.present_screenshot(path)
            shots[name] = np.asarray(Image.open(path).convert("RGB"), np.float32)
        g.call("graphics", scale=scale)
        blue = {k: float(v[column, 2].mean() - v[ring, 2].mean()) for k, v in shots.items()}
        ratio = blue["after"] / blue["before"]
        check(abs(ratio - 1.0) <= RESOLUTION_KEEP,
              f"resolution: the column adds {blue['before']:.1f} blue at scale {scale}, {blue['after']:.1f} after the change "
              f"({ratio:.3f}; within {RESOLUTION_KEEP:.0%} of 1)")
        dx, dy, dw, dh = g.call("ui_upscale")["display"]
        # two plain stretches of lit floor (in the marked state's view)
        quad_at, floor_at, size = (dx + dw * 9 // 16, dy + dh * 9 // 16), (dx + dw * 10 // 16, dy + dh * 11 // 16), (24, 12)
        shots = {}
        for b in BAKED:
            for quad in (0, 1):
                g.rewind()
                g.call("room_settings", baked_lighting=b)
                g.run(20)
                g.pause(True)
                g.wait_presents(3)
                items = [{"kind": "mode", "mode": 0x20}]  # draw mode: B + F
                if quad:
                    x0, y0, x1, y1 = quad_at[0], quad_at[1], quad_at[0] + size[0], quad_at[1] + size[1]
                    items.append({"kind": "poly", "xy": [x0, y0, x1, y0, x0, y1, x1, y1], "rgb": [48, 48, 48], "semi": True})
                items.append({"kind": "copy", "xy": [*quad_at, *floor_at], "size": list(size)})  # copy a rectangle
                g.call("item_draw", area_x=dx, area_y=dy, area_w=dw, area_h=dh, offset_x=0, offset_y=0, items=items)
                g.wait_presents(4)
                path = out / f"copy_b{b}_q{quad}.png"
                g.present_screenshot(path)
                shots[b, quad] = np.asarray(Image.open(path).convert("RGB"), np.float32)
        h, w = shots[BAKED[0], 0].shape[:2]

        def inner(at):
            x0, y0 = (at[0] - dx) * w // dw, (at[1] - dy) * h // dh
            x1, y1 = (at[0] + size[0] - dx) * w // dw, (at[1] + size[1] - dy) * h // dh
            return slice(y0 + (y1 - y0) // 4, y1 - (y1 - y0) // 4), slice(x0 + (x1 - x0) // 4, x1 - (x1 - x0) // 4)
        source, copy = inner(quad_at), inner(floor_at)
        low = BAKED[1]
        light = float(shots[low, 1][source].mean() - shots[low, 0][source].mean())
        check(light > 20, f"copy: the adding quad lights its place by {light:.1f} at baked {low} (> 20)")
        apart = float(np.abs(shots[low, 1][copy].mean((0, 1)) - shots[low, 1][source].mean((0, 1))).mean())
        check(apart <= COPY_DIFF, f"copy: the copy {shots[low, 1][copy].mean():.1f} against its source {shots[low, 1][source].mean():.1f} "
                                  f"at baked {low} ({apart:.1f} apart; at most {COPY_DIFF})")
        g.call("graphics", emissive=0, drop_shadows=1)
        for scale in (4, 8):
            same = {}
            for b in (1.0, 0.999):
                g.rewind()
                g.call("graphics", scale=scale)
                g.call("room_settings", baked_lighting=b)
                g.call("input", vsyncs=18, left_stick=[0.0, 0.5])
                g.run(40)
                same[b] = frames(g, out / f"identity_s{scale}_b{b}", 2).mean(0)
            d = np.abs(same[1.0] - same[0.999]).max(-1)
            d[ndimage.binary_dilation(np.maximum(same[1.0], same[0.999]).max(-1) >= 0.8 * 255, iterations=2)] = 0
            check(int((d > 2).sum()) <= IDENTITY_PIXELS,
                  f"identity: at internal scale {scale}, baked 0.999 against 1.0: {int((d > 2).sum())} pixels differ by more than 2 "
                  f"(largest {d.max():.0f}; at most {IDENTITY_PIXELS})")
        g.call("graphics", emissive=1, drop_shadows=0, scale=scale_was)
        g.call("room_settings", baked_lighting="default")
    finally:
        g.close()
    if failures:
        print(f"FAIL effects_lighting_smoke: {len(failures)} check(s)")
        return 1
    print("PASS effects_lighting_smoke")
    return 0


if __name__ == "__main__":
    sys.exit(main())
