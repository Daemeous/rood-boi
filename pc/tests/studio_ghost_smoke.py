#!/usr/bin/env python3
"""The studio's shadow of a moving model leaves no trail (rt_temporal.comp: the visibility's history is held to this frame's neighbourhood,
data `shadow_motion_clip`):

    python3 pc/tests/studio_ghost_smoke.py [--out DIR]

rood-studio (temp trees for everything; the real pc/user is never touched) shows the Arbalest (a weapon, found by name) under the neutral look's key
light and turns it with the turntable: fixed_dt 1/60 s and 180 degrees a second, so each presented image is the model turned three degrees more than
the one before (the same model, the same camera, so the picture of a given angle is known). Pictures are the window's, as presented.
  - references: the picture at each of those angles with the turntable paused, which the progressive render takes to its full samples (no history, no
    denoiser: what the picture should be);
  - a burst of consecutive presented images while the model turns, from a model that stood still and whose shadow had converged. Each image is matched
    to its angle (the angle that fits the whole of it best: the model itself is exact in every image, whatever the shadow does);
  - the trail: pixels that the true picture of that angle shows as plain lit floor, farther than 30 pixels from any of its shadow, and that the image
    shows darker by more than 4 levels. Before the clip a penumbra's far side, which the rays of one frame rarely reach (so the moving-blocker bit that
    shortens the history is not set there), kept 48 frames of the shadow that was there: some 3000 such pixels, fading over 100 frames.
Checked: with `shadow_motion_clip 0` (the settings, applied live) the trail is there (the measurement sees it); with the default it is gone; and a
shadow that does not move keeps its picture (the clip changes a still, history-fed picture by less than a level, and is no farther from the reference).
Pictures are written to the output folder (PNG). Skips without the disc image."""
import argparse
import os
import pathlib
import shutil
import sys
import tempfile
import time

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from rood_rpc import Game  # noqa: E402
from photo_foundation_smoke import ppm  # noqa: E402

WINDOW = (1600, 900)
STEP = 3.0  # degrees a presented image: 180 degrees a second at fixed_dt 1/60
SPEED = 180.0
DT = 1.0 / 60.0
REFS = 24  # angles 0, 3 .. 69
FRAMES = 12
FLOOR = 215  # a lit floor's level and above (the neutral look's floor is about 222)


def disc_present():
    if os.environ.get("ROOD_DISC") and pathlib.Path(os.environ["ROOD_DISC"]).exists():
        return True
    return (ROOT / "disks/SLUS-01040.bin").exists()


def box_any(mask, radius):
    """True where any pixel of `mask` is within `radius` (a square) of it."""
    pad = np.pad(mask.astype(np.int32), radius, mode="constant")
    c = pad.cumsum(axis=0).cumsum(axis=1)
    c = np.pad(c, ((1, 0), (1, 0)))
    w = 2 * radius + 1
    h, wd = mask.shape
    s = c[w:w + h, w:w + wd] - c[0:h, w:w + wd] - c[w:w + h, 0:wd] + c[0:h, 0:wd]
    return s > 0


def trail(frame, ref, view):
    """Pixels of `frame` that are darker than the plain lit floor of `ref` by more than 4 levels, away from any of its shadow."""
    f, r = frame[view].astype(np.float32).mean(axis=2), ref[view].astype(np.float32).mean(axis=2)
    near = box_any(r < 190, 30)
    return int((((r - f) > 4) & (r > FLOOR) & ~near).sum())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(os.environ["ROOD_OUT"]) if os.environ.get("ROOD_OUT") else pathlib.Path(tempfile.mkdtemp(prefix="studio_ghost_")))
    args = parser.parse_args()
    if not disc_present():
        print("SKIP: no disc image")
        return 77
    if os.environ.get("ROOD_RENDERER") == "null":
        print("SKIP: pictures need a renderer")
        return 77
    binary = rood_rpc.BUILD / "rood-studio"
    if not binary.exists():
        raise SystemExit("pc/build/boot64/rood-studio is the studio's own executable (build_boot.py makes it): build first")
    work = args.out / "work"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    (work / "settings.cfg").write_text("aspect 4:3\nui_menus 0\ndust 0\naa smaa\nskip_intro 1\n")
    env = {"ROOD_WINDOW": f"{WINDOW[0]}x{WINDOW[1]}", "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_GI": "1", "ROOD_LIGHTS": str(work / "lights"),
           "ROOD_STUDIO": str(work / "studio.json"), "ROOD_CARD1": str(work / "no-card.mcd"), "ROOD_PAINT_STACKS": str(work / "stacks"),
           "ROOD_MATERIALS": str(work / "materials"), "ROOD_MATERIAL_CATALOG_USER": str(work / "catalog.json"),
           "ROOD_PAINT_PRESETS_USER": str(work / "presets.json")}
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    old_binary = rood_rpc.BINARY
    rood_rpc.BINARY = binary
    g = Game.launch(fast=False, log=args.out / "app.log", extra_env=env)
    try:
        studio = lambda **kw: g.call("studio", **kw)

        def load(path):
            rood_rpc.wait_for_file(path, 30)
            w, h, data = ppm(path)
            a = np.frombuffer(data, np.uint8).reshape(h, w, 3).copy()
            path.unlink()
            return a

        def shot():
            p = work / "shot.ppm"
            p.unlink(missing_ok=True)
            g.call("present_dump", path=str(p))
            return load(p)

        def settle():
            for _ in range(900):
                s = studio()
                if s["settled"] and s["progress"]["samples"] >= s["progress"]["target"]:
                    break
                time.sleep(0.1)
            g.wait_presents(3)

        def turn(angle):
            studio(action="turntable", model=False, light=False, paused=True, model_angle=angle)

        def burst(name, clip):
            """FRAMES consecutive presented images while the model turns from angle 0, after a converged picture of it standing still."""
            g.call("settings", apply=f"shadow_motion_clip {clip}")
            turn(0)
            settle()
            studio(action="turntable", model=True, paused=False, model_speed=SPEED, fixed_dt=DT)
            base = work / name
            g.call("present_dump", path=str(base), count=FRAMES)
            paths = [pathlib.Path(f"{base}.{k:04d}.ppm") for k in range(FRAMES)]
            if not all(rood_rpc.wait_for_file(p, 30) for p in paths):  # (complete once it exists: written beside its name, then renamed)
                raise RuntimeError(f"{name}: the burst's {FRAMES} images were not presented")
            studio(action="turntable", model=False, paused=True)
            frames = [load(p) for p in paths]
            for k in (3, FRAMES - 1):
                Image.fromarray(frames[k]).save(args.out / f"{name}_{k}.png")
            return frames

        g.wait_presents(10)
        line = g.call("settings", get="shadow_motion_clip").get("line", "")
        default_clip = float(line.split()[-1]) if line.split() else 0.0
        check(default_clip > 0, f"the clip is on by default ({line.strip() or 'no line'})")
        studio(action="look", set="render.samples", value=64)
        found = studio(action="list", kind="weapon", filter="arbalest")
        check(found["count"] >= 1, f"the Arbalest is in the catalog ({found['count']})")
        studio(action="summon", kind="weapon", id=found["items"][0]["id"])
        for _ in range(150):
            s = studio()
            if s.get("item") and s["framed"] and s.get("models"):
                break
            time.sleep(0.2)
        studio(action="camera", frame=True)
        time.sleep(1.0)
        studio(action="camera", elevation=50, zoom=1.3)
        studio(action="turntable", model=False, light=False, paused=True)
        studio(action="animation", play=False, time=30)
        settle()
        left, right = int(s["app"]["left"]["px"]), WINDOW[0] - int(s["app"]["right"]["px"])
        view = (slice(0, WINDOW[1]), slice(left + 8, right - 8))

        refs = []
        for k in range(REFS):
            turn(k * STEP)
            settle()
            refs.append(shot())
        Image.fromarray(refs[0]).save(args.out / "ref_0.png")

        def match(frames):
            """The angle index of each image: the first image's by the whole of it, the others a step on (each presented image turns the model one step)."""
            best = min(range(REFS - FRAMES), key=lambda j: sum(float(np.abs(frames[k][view].astype(np.float32) - refs[j + k][view].astype(np.float32)).mean()) for k in (0, 1, 2)))
            return best

        results = {}
        for name, clip in (("off", 0), ("on", default_clip)):
            frames = burst(name, clip)
            j0 = match(frames)
            counts = [trail(frames[k], refs[j0 + k], view) for k in range(2, FRAMES)]
            results[name] = counts
            print(f"      clip {name}: angle of the first image {j0 * STEP:.0f}, trail pixels per image {counts}", flush=True)
        off, on = float(np.mean(results["off"])), float(np.mean(results["on"]))
        check(off > 600, f"without the clip the shadow leaves a trail the measurement sees ({off:.0f} pixels an image)")
        check(on < 300 and on < off / 10, f"with the clip the trail is gone ({on:.0f} pixels an image; {off:.0f} without)")

        # a shadow that does not move: the clip leaves a history-fed picture alone
        studio(action="look", set="render.progressive", value=False)
        turn(0)
        still = {}
        for name, clip in (("off", 0), ("on", default_clip)):
            g.call("settings", apply=f"shadow_motion_clip {clip}")
            studio(action="camera", yaw=21)  # (a change of the view starts the history over)
            time.sleep(0.3)
            studio(action="camera", yaw=20)
            g.wait_presents(150)
            still[name] = shot()
        d = np.abs(still["on"][view].astype(np.float32) - still["off"][view].astype(np.float32)).mean()
        eon = np.abs(still["on"][view].astype(np.float32) - refs[0][view].astype(np.float32)).mean()
        eoff = np.abs(still["off"][view].astype(np.float32) - refs[0][view].astype(np.float32)).mean()
        check(d < 1.0, f"a still shadow: the clip changes the picture by {d:.2f} levels")
        check(eon <= eoff * 1.15 + 0.1, f"a still shadow: no farther from the reference with the clip ({eon:.2f} vs {eoff:.2f})")
    finally:
        g.close()
        rood_rpc.BINARY = old_binary
    if failures:
        print(f"{len(failures)} FAILED")
        return 1
    print("ok: studio ghost")
    return 0


if __name__ == "__main__":
    sys.exit(main())
