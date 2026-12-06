#!/usr/bin/env python3
"""The studio's light setups (pc/assets/studio/studio.json looks `strips`, `three_point`, the pointer light; pc/docs/Model_Studio.md "Lights"):

    python3 pc/tests/studio_lights_smoke.py [--out DIR]

rood-studio (temp trees for the stacks, the maps, the user catalog and presets; the real pc/user is never touched) summons the Arbalest (a weapon, found by
name) and gives it a material through the layer stack (polished steel: metal 1, roughness 0.1; rough steel: metal 1, roughness 0.9), baked so the renderer has its
maps. What is checked, on pictures of the model's own pixels (the pixels that differ from the empty stage of the same look):
  - each new look loads (the Look is the one asked for, its lights are handed over) and the empty stage and the model draw with no black hole and nothing
    beyond the picture's range: the dark looks have a floor that is dark and lit, not black;
  - on `strips` polished steel is not rough steel: the two differ clearly over the model's pixels, more than on `neutral`, where a flat grey sky and one sun
    give a polished surface nothing to mirror (the measured difference is the reason the strips exist);
  - `three_point`: the same, and the key light's shadow is on the floor;
  - the lights go round with the turntable's light angle (the picture changes with it) and stay with `turntable: false`;
  - the pointer light: off it changes nothing; on, a light at one place of the picture lights the model near it, moved to the other side the lit pixels move
    with it, and off again the picture is the one before.
Pictures are written to the output folder (PNG). Skips without the disc image."""
import argparse
import json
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

WINDOW = (1280, 720)


def disc_present():
    if os.environ.get("ROOD_DISC") and pathlib.Path(os.environ["ROOD_DISC"]).exists():
        return True
    return (ROOT / "disks/SLUS-01040.bin").exists()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(os.environ["ROOD_OUT"]) if os.environ.get("ROOD_OUT") else pathlib.Path(tempfile.mkdtemp(prefix="studio_lights_")))
    parser.add_argument("--save-pictures", type=pathlib.Path, help="also write the comparison pictures here (by name)")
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
    for d in ("stacks", "materials", "lights"):
        (work / d).mkdir(parents=True)
    (work / "settings.cfg").write_text("aspect 4:3\nui_menus 0\nlight_animation 0\ndust 0\naa off\nskip_intro 1\n")
    (work / "presets.json").write_text(json.dumps({"presets": [
        {"id": "t_polished", "name": "polished", "colour": "#112233", "metal": 1.0, "roughness": 0.1},
        {"id": "t_rough", "name": "rough", "colour": "#112235", "metal": 1.0, "roughness": 0.9}]}))
    env = {"ROOD_WINDOW": f"{WINDOW[0]}x{WINDOW[1]}", "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_GI": "1", "ROOD_LIGHTS": str(work / "lights"),
           "ROOD_STUDIO": str(work / "studio.json"), "ROOD_CARD1": str(work / "no-card.mcd"), "ROOD_PAINT_STACKS": str(work / "stacks"), "ROOD_SHIPPED_STACKS": str(work / "no-shipped-stacks"),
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
    g = Game.launch(fast=True, log=args.out / "app.log", extra_env=env)
    try:
        studio = lambda **kw: g.call("studio", **kw)
        layers = lambda op, **kw: g.call("studio", action="layers", op=op, **kw)

        def shot(name):
            p = work / f"{name}.ppm"
            p.unlink(missing_ok=True)
            g.call("present_dump", path=str(p))
            rood_rpc.wait_for_file(p, 30)
            w, h, data = ppm(p)
            a = np.frombuffer(data, np.uint8).reshape(h, w, 3)
            Image.fromarray(a).save(work / f"{name}.png")
            if args.save_pictures:
                args.save_pictures.mkdir(parents=True, exist_ok=True)
                Image.fromarray(a).save(args.save_pictures / f"{name}.png")
            p.unlink()
            return a

        def settle(progress=True):
            for _ in range(600):
                s = studio()
                if s["settled"] and (not progress or s["progress"]["samples"] >= s["progress"]["target"]):
                    break
                time.sleep(0.2)
            g.wait_presents(3)
            return s

        def nudge():
            """The materials, the camera and the lights change the picture; a change of the view is what makes the progressive trace start over."""
            cam = studio()["camera"]
            studio(action="camera", yaw=cam["yaw"] + 1)
            time.sleep(0.3)
            studio(action="camera", yaw=cam["yaw"])
            time.sleep(0.3)
            return settle()

        g.wait_presents(10)
        studio(action="look", set="render.samples", value=48)
        found = studio(action="list", kind="weapon", filter="arbalest")
        check(found["count"] >= 1, f"the Arbalest is in the catalog ({found['count']})")
        weapon = found["items"][0]["id"]
        looks = {"neutral", "strips", "three_point"}
        data = json.loads((ROOT / "pc/assets/studio/studio.json").read_text())  # (RPC get answers one value, not a tree)
        check(looks <= set(data["looks"]), f"the looks are in the data: {sorted(data['looks'])}")
        for look in sorted(looks - {"neutral"}):
            lights = data["looks"][look]["lights"]
            check(len(lights) >= 3 and all(l.get("about") and l.get("type") in ("point", "spot", "rect") for l in lights), f"{look}: lights as data, each with its about ({len(lights)})")
            check(bool(data["looks"][look].get("about")), f"{look}: has its about")
        check(data["pointer_light"].get("key") and data["pointer_light"].get("about"), "the pointer light is data (key, about)")

        # ---- the empty stage of each look, then the model ----
        empty = {}
        for look in sorted(looks):
            studio(action="look", name=look)
            nudge()
            empty[look] = shot(f"empty_{look}")
            s = studio()
            check(s["look"] == look and (s["lights"] == 0) == (look == "neutral"), f"{look}: the look is on, with {s['lights']} lights")
            img = empty[look].astype(int)
            area = img[:, 220:940]
            check(float((area.max(axis=2) == 0).mean()) < 0.005, f"{look}: the empty stage has no black hole ({float((area.max(axis=2) == 0).mean()) * 100:.2f}% pure black)")
            check(0 < area.mean() < 250, f"{look}: the empty stage is lit ({area.mean():.1f})")

        studio(action="summon", kind="weapon", id=weapon)
        for _ in range(150):
            s = studio()
            if s.get("item") and s["framed"] and s.get("models"):
                break
            time.sleep(0.2)
        layers("open")
        layers("add", name="steel")
        layers("fill", layer=0, target="mask", page=0)
        left, right = int(s["app"]["left"]["px"]), WINDOW[0] - int(s["app"]["right"]["px"])

        silhouette = []

        def model_mask(look, pics):
            """The model's own pixels: where the neutral look's picture of it differs from its empty stage (the same camera in every look, so the silhouette is the
            same; a look's own light on the floor and its shadow are not the model's)."""
            if not silhouette:
                diff = np.zeros(pics[0].shape[:2], bool)
                for p in pics:
                    diff |= np.abs(p.astype(int) - empty[look].astype(int)).max(axis=2) > 25
                diff[:, :left + 4] = False
                diff[:, right - 4:] = False
                silhouette.append(diff)
            return silhouette[0]

        results = {}
        for look in sorted(looks):
            studio(action="look", name=look)
            pics = {}
            for preset in ("t_polished", "t_rough"):
                layers("preset", layer=0, id=preset)
                layers("bake")
                nudge()
                pics[preset] = shot(f"arbalest_{look}_{preset}")
            mask = model_mask(look, list(pics.values()))
            p, r = pics["t_polished"].astype(float), pics["t_rough"].astype(float)
            d = np.abs(p - r).max(axis=2)[mask]
            lp, lr = p.mean(axis=2)[mask], r.mean(axis=2)[mask]
            # the light's shape, apart from how bright the whole is: each normalised by its own mean (polished steel under a flat sky is brighter, under dark
            # strips darker, than rough steel; what shows polish is streaks and black where the surround is mirrored)
            shape = np.abs(lp / max(lp.mean(), 1e-3) - lr / max(lr.mean(), 1e-3))
            results[look] = (float(d.mean()), float(shape.mean()), int(mask.sum()))
            area = pics["t_polished"].astype(int)[:, left:right]
            check(mask.sum() > 2000, f"{look}: the model is in the picture ({int(mask.sum())} pixels)")
            check(float((area.max(axis=2) == 0).mean()) < 0.01, f"{look}: no black hole beside the model's shadow side ({float((area.max(axis=2) == 0).mean()) * 100:.2f}%)")
            print(f"      {look}: polished vs rough steel over the model: mean {results[look][0]:.1f} levels, light shape differs by {results[look][1]:.2f} of the mean", flush=True)
        check(results["strips"][0] > 15 and results["strips"][1] > 0.3, "strips: polished steel differs clearly from rough steel over the model")
        check(results["strips"][1] > results["neutral"][1] * 1.5, f"strips: the polish shows more than on neutral ({results['strips'][1]:.2f} vs {results['neutral'][1]:.2f} of the mean)")
        check(results["three_point"][0] > 5 and results["three_point"][1] > 0.1, "three_point: polished steel differs from rough steel over the model")

        # the key light's shadow on the floor in three_point (the strips and neutral cast none under their lights/sun-less sky): the floor beside the model is darker than far from it
        studio(action="look", name="three_point")
        layers("preset", layer=0, id="t_polished")
        layers("bake")
        nudge()
        tp = shot("arbalest_three_point_floor")
        tp_empty = empty["three_point"].astype(int)
        shadow = np.abs(tp.astype(int) - tp_empty).max(axis=2)
        shadow[:, :left + 4] = 0
        shadow[:, right - 4:] = 0
        check(int((shadow > 12).sum()) > int(model_mask("three_point", [tp]).sum()) * 1.3, "three_point: the model throws a shadow (more of the picture changes than the model's own pixels)")

        # ---- the lights go round with the turntable's light angle ----
        studio(action="look", name="strips")
        studio(action="turntable", model=False, light=False, paused=False, reset=True)
        still_a = None
        nudge()
        still_a = shot("strips_angle0")
        studio(action="turntable", light_angle=90)
        nudge()
        turned = shot("strips_angle90")
        d = np.abs(still_a.astype(int) - turned.astype(int)).max(axis=2)[:, left:right]
        check(float((d > 20).mean()) > 0.003, f"strips: the lights go round with the light angle ({float((d > 20).mean()) * 100:.2f}% of the picture changes at 90 degrees)")
        studio(action="turntable", light_angle=0)
        nudge()

        # ---- the pointer light (any look): neutral, a rough model, so the only change is the light ----
        studio(action="look", name="neutral")
        nudge()
        base = shot("pointer_off")
        s = studio()
        check(s["pointer_light"]["on"] is False and s["pointer_light"]["active"] is False, "the pointer light is off")
        cx = (left + right) // 2
        places = {}
        for name, x in (("left", cx - 170), ("right", cx + 170)):
            studio(action="pointer_light", on=True, x=x, y=330)
            nudge()
            s = studio()
            check(s["pointer_light"]["active"] and s["lights"] == 1, f"pointer light {name}: lit, one light handed over")
            places[name] = shot(f"pointer_{name}")
        for name, x in (("left", cx - 170), ("right", cx + 170)):
            gain = (places[name].astype(int) - base.astype(int)).max(axis=2)
            gain[:, :left + 4] = 0
            gain[:, right - 4:] = 0
            check(int((gain > 12).sum()) > 400, f"pointer light {name}: lights the picture ({int((gain > 12).sum())} pixels brighter by more than 12)")
            places[name + "_gain"] = np.clip(gain, 0, None).astype(float)
        gl, gr = places["left_gain"], places["right_gain"]
        centre_l = (gl.sum(axis=0) * np.arange(gl.shape[1])).sum() / max(gl.sum(), 1)
        centre_r = (gr.sum(axis=0) * np.arange(gr.shape[1])).sum() / max(gr.sum(), 1)
        check(centre_r > centre_l + 100, f"pointer light: the lit pixels move with the pointer (their centre x {centre_l:.0f} -> {centre_r:.0f})")
        studio(action="pointer_light", on=False)
        nudge()
        off = shot("pointer_off_again")
        s = studio()
        check(s["lights"] == 0 and s["pointer_light"]["active"] is False, "the pointer light off again: no light handed over")
        d = np.abs(off.astype(int) - base.astype(int)).max(axis=2)
        check(float((d > 20).mean()) < 0.002, f"the pointer light off again: the picture is the one before ({float((d > 20).mean()) * 100:.3f}% differ)")
    finally:
        g.close()
        rood_rpc.BINARY = old_binary
    print(f"{'FAILED' if failures else 'passed'}: {len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
