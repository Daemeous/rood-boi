#!/usr/bin/env python3
"""Occlusion's two looks (settings `occlusion_style`, `occlusion_dither_*`, `occlusion_silhouette_brightness`;
Native_Rendering.md "Occlusion in play", "Two looks"): the dither leaves a share of the pixels out, the soft look
blends with real alpha.

    python3 pc/tests/occlusion_soft_smoke.py [--card pc/build/test-card1.mcd] [--shots DIR]

Deterministic (RPC-exact stepping), 960 x 720 at internal scale 3 (one internal pixel a window pixel), no lights or
path tracing, Vulkan (the soft look is Vulkan's; on OpenGL it skips). Zone 51 room 1, Ashley behind the beam at the
save point (occlusion_smoke's spot), the camera at yaw 0x400:

1. Defaults (RPC occlusion and graphics): the dither look, cell 1, density 1, not animated, brightness 1.
2. Silhouettes in pure magenta at strength 0.6 (rim 0): in the dither look his hidden pixels are a screen door, magenta
   or the black beam pixel by pixel (high checker energy: the mean difference between neighbours inside him
   silhouette against its mean); in the soft look the same pixels are a smooth wash (checker energy under a quarter
   of the dither's) of about the same mean (the same share on average), with many levels between none and full.
3. Fades smoothly: the soft silhouette with softness 1 and a small ellipse dims toward the ellipse's rim (its level
   falls with the distance from the middle), in many levels; the soft fade shows his real colours through the beam
   (his pixels there differ from the beam), smoothly too.
4. The dither's controls change the pattern: a cell of 4 cuts the one-pixel checker energy below half (whole 4 x 4
   blocks), density 0.5 about halves the share tinted, animated the pattern changes between game frames (not at all
   while fixed).
No crash, shader error or validation message. --shots saves pictures (game imagery: keep them local)."""
import argparse
import os
import pathlib
import shutil
import struct
import sys
import tempfile

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
import golden_frames as gf  # noqa: E402
import occlusion_smoke as oc  # noqa: E402

failures = []
MAGENTA = [1, 0, 1]


def check(ok, message):
    print(("ok   " if ok else "FAIL ") + message, flush=True)
    if not ok:
        failures.append(message)


def diff(image, base):
    return np.abs(image.astype(np.int16) - base.astype(np.int16)).max(axis=2).astype(np.float64)


def checker(d, mask):
    """The mean difference between horizontal and vertical neighbours inside `mask`, against the mean level there:
    about 1 for a pixel-by-pixel screen door, near 0 for a smooth wash."""
    h = mask[:, 1:] & mask[:, :-1]
    v = mask[1:, :] & mask[:-1, :]
    e = np.concatenate([np.abs(d[:, 1:] - d[:, :-1])[h], np.abs(d[1:, :] - d[:-1, :])[v]])
    level = float(d[mask].mean()) if mask.any() else 0.0
    return float(e.mean()) / max(level, 1e-6) if e.size else 0.0


def middle(d, mask, top):
    """The share of the pixels in `mask` between a fifth and four fifths of `top` (a screen door: few)."""
    v = d[mask] / max(top, 1.0)
    return float(((v > 0.2) & (v < 0.8)).mean()) if v.size else 0.0


def levels(d, mask, top):
    """How many of 16 bands between none and `top` the pixels in `mask` fall in (a binary pattern: 2 or 3)."""
    v = d[mask] / max(top, 1.0)
    bands = np.clip((v * 16).astype(int), 0, 15)
    counts = np.bincount(bands, minlength=16)
    return int((counts > max(3, 0.004 * v.size)).sum())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=os.environ.get("ROOD_TEST_CARD", str(ROOT / "pc/build/test-card1.mcd")))
    parser.add_argument("--shots", help="save pictures here (game imagery: keep local)")
    args = parser.parse_args()
    card = pathlib.Path(args.card)
    if not card.exists():
        print("SKIP: no pinned test card", card)
        return 77
    if os.environ.get("ROOD_RENDERER", "vulkan") != "vulkan":
        print("SKIP: the soft look is Vulkan's")
        return 77
    out = OUT / "occlusion_soft"
    out.mkdir(parents=True, exist_ok=True)
    shots = pathlib.Path(args.shots) if args.shots else None
    if shots:
        shots.mkdir(parents=True, exist_ok=True)

    def save(name, image):
        if shots:
            Image.fromarray(image).save(shots / f"{name}.png")

    work = pathlib.Path(tempfile.mkdtemp(prefix="occlusion-soft-", dir=out))
    (work / "lights").mkdir()
    shutil.copyfile(card, work / "card.mcd")
    game = oc.launch(work, out, "soft")
    log = game.log
    try:
        r = game.call("occlusion")
        g = game.call("graphics")
        check(r["occlusion_style"] == "dither" and r["occlusion_dither_scale"] == 1 and r["occlusion_dither_density"] == 1
              and r["occlusion_dither_animate"] == 0 and r["occlusion_silhouette_brightness"] == 1
              and g.get("occlusion_style") == "dither" and g.get("occlusion") == r["occlusion"],
              f"defaults: look {r['occlusion_style']}, cell {r['occlusion_dither_scale']}, density "
              f"{r['occlusion_dither_density']}, animated {r['occlusion_dither_animate']}, brightness "
              f"{r['occlusion_silhouette_brightness']} (graphics: {g.get('occlusion_style')})")
        if not oc.goto(game, 51, 1, False):
            check(False, "zone 51 room 1 through room_goto")
            return 1
        game.store_data("vs_actors_actorRecords[0]->instance.position", struct.pack("<3h", *oc.SPOT))
        game.run(60)
        check(oc.turn_to(game, 0x400), f"the camera at yaw 0x400 ({oc.yaw(game):#05x})")
        oc.occl(game, "off")
        game.run(30)
        off = gf.capture(game, out / "s")
        save("off", off)
        cx, cy, depth, k = oc.screen(game, (oc.SPOT[0], oc.SPOT[1] - 30, oc.SPOT[2]), off.shape)
        near = oc.box(off.shape, cx, cy, 40 * k / depth, 34 * k / depth)
        beam = near & (off.max(axis=2) < 16)  # the (black) beam in front of his knees and shins

        def shot(name, settle=30, **settings):
            oc.occl(game, settings.pop("occlusion", None), **settings)
            game.run(settle)
            image = gf.capture(game, out / "s")
            save(name, image)
            return image

        sil = dict(occlusion="silhouette", occlusion_silhouette_ashley=0.6, occlusion_silhouette_rim=0.0,
                   occlusion_tint_ashley=MAGENTA, occlusion_softness=0.45, occlusion_radius=96)
        soft = shot("silhouette-soft", occlusion_style="soft", **sil)
        ds = diff(soft, off)
        body = beam & (ds > 8)  # his silhouette behind the beam (the soft look tints every hidden pixel)
        dither = shot("silhouette-dither", occlusion_style="dither", **sil)
        dd = diff(dither, off)
        e_soft, e_dither = checker(ds, body), checker(dd, body)
        check(body.sum() > 300, f"his hidden pixels behind the beam: {int(body.sum())}")
        check(e_dither > 0.5 and e_soft < 0.25 * e_dither,
              f"silhouette: the dither is a screen door (checker energy {e_dither:.2f}), the soft look a smooth wash "
              f"({e_soft:.2f})")
        m_soft, m_dither = float(ds[body].mean()), float(dd[body].mean())
        check(0.6 < m_soft / max(m_dither, 1e-6) < 1.6,
              f"the same share on average (mean level soft {m_soft:.0f}, dither {m_dither:.0f})")
        top = float(np.percentile(dd[body], 99))
        mid_soft, mid_dither = middle(ds, body, top), middle(dd, body, top)
        check(mid_dither < 0.25 and mid_soft > 0.6,
              f"between none and full: {mid_soft * 100:.0f}% of the soft silhouette's pixels, {mid_dither * 100:.0f}% "
              "of the dither's (none or full)")
        check(float(diff(soft, off)[~oc.box(off.shape, cx, cy, 140 * k / depth, 140 * k / depth)].mean()) < 1.0,
              "the soft look changes nothing away from him")

        # Fades smoothly: a small ellipse, a long falloff: the soft silhouette dims toward the rim.
        s = oc.subjects(game)
        rim = shot("silhouette-soft-rim", occlusion_style="soft", **dict(sil, occlusion_softness=1.0, occlusion_radius=48))
        s = oc.subjects(game)
        dr = diff(rim, off)
        if s:
            x, y, dz, kk = oc.screen(game, s[0]["center"], off.shape)
            ys, xs = np.mgrid[0:off.shape[0], 0:off.shape[1]]
            # (the distance on screen from the subject's middle: the ellipse's own scale is the shader's)
            radius = np.hypot(xs - x, ys - y)
            # (where it still shows: past the rim, his shins, nothing)
            lit = body & (dr > 2)
            rho = np.corrcoef(radius[lit], dr[lit])[0, 1] if lit.sum() > 50 and dr[lit].std() > 0 else 0.0
            n = levels(dr, lit, top)
            near_half = lit & (radius <= np.median(radius[lit])) if lit.any() else lit
            far_half = lit & ~near_half
            ratio = float(dr[near_half].mean() / max(dr[far_half].mean(), 1e-6)) if far_half.any() else 0.0
            check(rho < -0.4 and ratio > 1.5 and n >= 6,
                  f"soft, softness 1: his silhouette dims toward the ellipse's rim (correlation with the distance "
                  f"{rho:.2f}, the nearer half {ratio:.1f}x the farther, {n} levels)")
        else:
            check(False, "the subject is reported")

        # The soft fade: his real colours through the beam, smoothly.
        fade = shot("fade-soft", occlusion="fade", occlusion_style="soft", occlusion_visibility=0.35,
                    occlusion_softness=0.45, occlusion_radius=96)
        s = oc.subjects(game)
        df = diff(fade, off)
        through = beam & (df > 8)
        check(bool(s) and s[0]["fade"] > 0.99 and through.sum() > 0.5 * body.sum() and checker(df, through) < 0.5,
              f"soft fade: his colours show through the beam ({int(through.sum())} pixels, checker energy "
              f"{checker(df, through):.2f}), the beam elsewhere unchanged: "
              f"{float(df[beam & ~oc.box(off.shape, cx, cy, 140 * k / depth, 140 * k / depth)].mean()) if (beam & ~oc.box(off.shape, cx, cy, 140 * k / depth, 140 * k / depth)).any() else 0:.2f}")

        # The dither's controls.
        cell4 = shot("silhouette-dither-cell4", occlusion_style="dither", occlusion_dither_scale=4, **sil)
        d4 = diff(cell4, off)
        tinted1, tinted4 = float((dd[body] > 8).mean()), float((d4[body] > 8).mean())
        e4 = checker(d4, body)
        check(e4 < 0.5 * e_dither and abs(tinted4 - tinted1) < 0.2,
              f"dither cell 4: one-pixel checker energy {e4:.2f} (cell 1: {e_dither:.2f}), share tinted "
              f"{tinted4 * 100:.0f}% (cell 1: {tinted1 * 100:.0f}%)")
        half = shot("silhouette-dither-density05", occlusion_style="dither", occlusion_dither_scale=1,
                    occlusion_dither_density=0.5, **sil)
        th = float((diff(half, off)[body] > 8).mean())
        check(0.3 * tinted1 < th < 0.7 * tinted1, f"dither density 0.5: {th * 100:.0f}% tinted (1: {tinted1 * 100:.0f}%)")
        game.call("occlusion", occlusion_dither_density=1.0)
        game.run(10)

        def flips(n=6):
            masks = []
            for _ in range(n):
                game.run(2)
                masks.append(diff(gf.capture(game, out / "s"), off)[body] > 8)
            return max(float((masks[0] ^ m).mean()) for m in masks[1:])
        still = flips()
        game.call("occlusion", occlusion_dither_animate=1)
        moving = flips()
        check(moving > 0.3 and moving > 5 * still,
              f"animated: {moving * 100:.0f}% of his silhouette's pixels change between frames (fixed: {still * 100:.1f}%, his idle stance alone)")
        bright = shot("silhouette-dither-bright", occlusion_dither_animate=0, occlusion_silhouette_brightness=0.5)
        mb = float(diff(bright, off)[body & (dd > 8)].mean())
        check(0.3 * m_dither / max(tinted1, 1e-6) < mb < 0.75 * m_dither / max(tinted1, 1e-6),
              f"brightness 0.5: the tinted pixels at {mb:.0f} (1: {m_dither / max(tinted1, 1e-6):.0f})")
        g = game.call("graphics", occlusion_style="soft", occlusion_silhouette_brightness=1.0)
        check(g.get("occlusion_style") == "soft" and game.call("occlusion")["occlusion_style"] == "soft",
              "RPC graphics sets the look")
    finally:
        game.close()
    text = pathlib.Path(log).read_text(errors="replace")
    bad = [line for line in text.splitlines() if "validation:" in line or "[crash]" in line
           or ("shader" in line and "error" in line.lower())]
    check(not bad, "no crash, shader error or validation message" + (f": {bad[:3]}" if bad else ""))
    shutil.rmtree(work, ignore_errors=True)
    if failures:
        print(f"FAIL: {len(failures)} checks failed")
        return 1
    print("PASS: the dither is a screen door its controls change, the soft look a smooth wash that dims to the rim")
    return 0


if __name__ == "__main__":
    sys.exit(main())
