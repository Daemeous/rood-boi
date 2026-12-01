#!/usr/bin/env python3
"""The model's orientation in rood-studio (pc/src/studio.cpp, rood_studio.c; pc/docs/Model_Studio.md, Orientation).

    python3 pc/tests/studio_orient_smoke.py [--out DIR]

rood-studio with a temp user overlay (ROOD_STUDIO in a temp folder; the real pc/user is never read or written) summons shields (weapon files named by
SHIELD.SYD) and checks:
  - `list` and the state's item carry the group (shield, blade);
  - a shield summons with the group default (state orient source "group") and its picture is not the unturned one (an entry [0, 0, 0] of its own);
  - RPC `orient` changes the picture, the state says source "file", the temp overlay has model.orient["OBJ/60.WEP"], another model summoned and this one
    again keeps it; `reset` removes the entry (the group's default again, the first picture again);
  - the turned model stays framed (its pixels, on a black backdrop, are inside the picture between the side columns) and its lowest point is where the
    unturned one's was (not below the stage floor);
  - the facing (the turntable's) still turns it about the vertical: a turn so small as to change nothing leaves the box where the unturned model's is;
  - `pick` on the turned shield returns a texel of its texture (the item's model key);
  - the orientation is not set for a dagger (a blade has no default);
  - a weapon shown alone takes the game material's palette (model.weapon_material): a Broad Sword in Wood and in Hagane differ.
Skips without the disc image."""
import argparse
import json
import os
import pathlib
import sys
import tempfile
import time

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from rood_rpc import Game  # noqa: E402
from photo_foundation_smoke import ppm  # noqa: E402

BUCKLER, KITE, DAGGER, BROAD_SWORD = 96, 107, 1, 28


def disc_present():
    if os.environ.get("ROOD_DISC") and pathlib.Path(os.environ["ROOD_DISC"]).exists():
        return True
    return (ROOT / "disks/SLUS-01040.bin").exists()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(os.environ["ROOD_OUT"]) if os.environ.get("ROOD_OUT") else pathlib.Path(tempfile.mkdtemp(prefix="studio_orient_")))
    args = parser.parse_args()
    if not disc_present():
        print("SKIP: no disc image")
        return 77
    if os.environ.get("ROOD_RENDERER") == "null":
        print("SKIP: pictures need a renderer")
        return 77
    args.out.mkdir(parents=True, exist_ok=True)
    work = args.out / "work"
    work.mkdir(exist_ok=True)
    binary = rood_rpc.BUILD / "rood-studio"
    if not binary.exists():
        print("SKIP: no rood-studio build", binary)
        return 77
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    env = {"ROOD_WINDOW": "960x720", "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_GI": "0", "ROOD_LIGHTS": str(work / "lights"),
           "ROOD_STUDIO": str(work / "studio.json"), "ROOD_STUDIO_NAMES": str(work / "no-names.json"), "ROOD_CARD1": str(work / "no-card.mcd"),
           "ROOD_PAINT_STACKS": str(work / "stacks"), "ROOD_MATERIALS": str(work / "materials"), "ROOD_MATERIAL_CATALOG_USER": str(work / "material_catalog_user.json"),
           "ROOD_PAINT_PRESETS_USER": str(work / "no-user-presets.json")}
    rood_rpc.BINARY = binary
    g = Game.launch(fast=True, log=args.out / "app.log", extra_env=env)
    try:
        g.wait_presents(10)
        studio = lambda **kw: g.call("studio", **kw)  # noqa: E731
        studio(action="look", set="render.dither", value=0)
        studio(action="look", name="flat")
        studio(action="animation", play=False)
        studio(action="backdrop", mode="solid", preset="black")

        def settle(ident):
            for _ in range(100):
                st = studio()
                if st.get("item") and st["item"]["id"] == ident and st["framed"] and st.get("box"):
                    break
                time.sleep(0.1)
            g.wait_presents(8)
            return studio()

        def shot(name):
            p = args.out / f"{name}.ppm"
            p.unlink(missing_ok=True)
            g.call("present_dump", path=str(p))
            rood_rpc.wait_for_file(p, 30)
            w, h, data = ppm(p)
            a = np.frombuffer(data, np.uint8).reshape(h, w, 3)
            from PIL import Image
            Image.fromarray(a).save(p.with_suffix(".png"))
            p.unlink()
            return a

        def between(a):  # the picture between the side columns (their widths are in the state)
            h, w = a.shape[:2]
            cols = studio()["app"]
            return a[:, int(cols["left"]["px"]) + 4:int(w - cols["right"]["px"]) - 4].astype(int)

        def inside(a):
            """The model's pixels (not the black backdrop) are a good share of the picture between the columns and touch none of its edges."""
            d = np.abs(between(a)).max(axis=2) > 12
            band = slice(d.shape[0] // 2 - 140, d.shape[0] // 2 - 70)
            d[band, :26], d[band, -26:] = False, False  # (the columns' edge buttons, drawn over the picture's sides a little above its middle)
            ys, xs = np.nonzero(d.any(axis=1))[0], np.nonzero(d.any(axis=0))[0]
            if not len(ys) or not len(xs):
                return False, 0
            edge = 4
            ok = ys.min() > edge and xs.min() > edge and ys.max() < d.shape[0] - 1 - edge and xs.max() < d.shape[1] - 1 - edge
            return bool(ok), float(d.mean())

        def same(a, b):
            d = np.abs(a.astype(int) - b.astype(int))
            return float(d.mean()) < 0.5 and float((d.max(axis=2) > 24).mean()) < 0.002

        def diff(a, b):
            return float(np.abs(a.astype(int) - b.astype(int)).mean())

        listed = studio(action="list", kind="weapon")["items"]
        groups = {i["id"]: i.get("group") for i in listed}
        check(groups.get(BUCKLER) == "shield" and groups.get(KITE) == "shield" and groups.get(DAGGER) == "blade", f"list: shields carry group shield, a dagger blade ({groups.get(BUCKLER)}, {groups.get(KITE)}, {groups.get(DAGGER)})")
        shipped = json.loads((ROOT / "pc/assets/studio/studio.json").read_text())["model"]["orient_defaults"]["shield"]

        # ---- the group default ----
        studio(action="summon", kind="weapon", id=BUCKLER)
        st = settle(BUCKLER)
        check(st["item"].get("group") == "shield" and st["item"]["file"] == "OBJ/60.WEP", f"the state's item: {st['item']}")
        o = st["orient"]
        check(o["source"] == "group" and [o["pitch"], o["yaw"], o["roll"]] == shipped, f"a shield summons with the group's default {shipped} ({o})")
        default_shot = shot("buckler_default")
        ok, share = inside(default_shot)
        check(ok and share > 0.02, f"the default's picture has the model inside the picture ({share * 100:.1f}% of it)")
        default_box = st["box"]
        check(default_box["hi"][1] <= 0.5, f"the model is not below the floor (lowest point y {default_box['hi'][1]:.1f}, the stage's floor is 0)")
        check(not (work / "studio.json").exists() or "OBJ/60.WEP" not in (json.loads((work / "studio.json").read_text()).get("model", {}).get("orient", {})),
              "the default writes nothing to the user's overlay")

        # ---- an entry of its own: [0, 0, 0] is the model as the file has it ----
        r = studio(action="orient", pitch=0, yaw=0, roll=0)
        st = settle(BUCKLER)
        flat_box = st["box"]
        check(r["orient"]["source"] == "file" and st["orient"]["source"] == "file", f"orient: the state says the model's own entry ({st['orient']})")
        asis = shot("buckler_as_file")
        check(diff(between(asis), between(default_shot)) > 3, f"the unturned picture is not the default's ({diff(between(asis), between(default_shot)):.1f})")
        check(abs(flat_box["hi"][1] - default_box["hi"][1]) < 0.5, f"the lowest point stays where it was when the model is turned ({flat_box['hi'][1]:.2f} unturned, {default_box['hi'][1]:.2f} default)")
        check(abs(flat_box["hi"][1] - default_box["hi"][1]) < 0.5 and (default_box["hi"][2] - default_box["lo"][2]) != (flat_box["hi"][2] - flat_box["lo"][2]), "the box is measured again after turning (its extent changed)")

        # ---- RPC orient: the picture changes, saved per file, back on a summon ----
        studio(action="orient", pitch=-90, yaw=30, roll=90)
        st = settle(BUCKLER)
        turned = shot("buckler_yaw30")
        check(st["orient"] == {"pitch": -90, "yaw": 30, "roll": 90, "source": "file"}, f"orient sets pitch, yaw and roll ({st['orient']})")
        check(diff(between(turned), between(default_shot)) > 3, f"a yaw of 30 changes the picture ({diff(between(turned), between(default_shot)):.1f})")
        ok, share = inside(turned)
        check(ok, "the turned model is framed: inside the picture between the columns")
        saved = json.loads((work / "studio.json").read_text())
        check(saved.get("model", {}).get("orient", {}).get("OBJ/60.WEP") == [-90, 30, 90], f"the overlay has model.orient for OBJ/60.WEP ({saved.get('model', {}).get('orient')})")
        studio(action="summon", kind="weapon", id=KITE)
        st = settle(KITE)
        check(st["orient"]["source"] == "group" and st["orient"]["yaw"] == 0, f"another shield has the group's default ({st['orient']})")
        studio(action="summon", kind="weapon", id=BUCKLER)
        st = settle(BUCKLER)
        check(st["orient"] == {"pitch": -90, "yaw": 30, "roll": 90, "source": "file"}, f"the entry comes back on summoning the shield again ({st['orient']})")
        check(same(between(shot("buckler_back")), between(turned)), "...and its picture is the same")

        # ---- the picking still works on a turned model ----
        h, w = turned.shape[:2]
        cols = studio()["app"]
        d = np.abs(turned.astype(int)).max(axis=2) > 12
        d[:, :int(cols["left"]["px"]) + 4] = False
        d[:, int(w - cols["right"]["px"]) - 4:] = False
        ys, xs = np.nonzero(d)
        cx, cy = int(np.median(xs)), int(np.median(ys))
        best = None
        for dx, dy in ((0, 0), (15, 0), (-15, 0), (0, 15), (0, -15), (30, 30), (-30, -30)):
            pk = studio(action="pick", x=cx + dx, y=cy + dy, tell=False).get("pick", {})
            if pk.get("hit"):
                best = pk
                break
        check(best is not None and 0 <= best["lx"] < 256 and 0 <= best["ly"] < 256 and best["model"] == st["item"]["key"],
              f"pick on the turned shield returns a texel of its texture ({best and (best['x'], best['y'], best['lx'], best['ly'], best['model'], st['item']['key'])})")

        # ---- the facing turns it about the vertical: a turn too small to see leaves the box where it is ----
        studio(action="orient", pitch=0.01, yaw=0, roll=0)
        a = settle(BUCKLER)["box"]
        studio(action="orient", pitch=0, yaw=0, roll=0)
        b = settle(BUCKLER)["box"]
        studio(action="look", set="model.facing", value=1024)
        studio(action="orient", pitch=0.01, yaw=0, roll=0)
        a2 = settle(BUCKLER)["box"]
        studio(action="orient", pitch=0, yaw=0, roll=0)
        b2 = settle(BUCKLER)["box"]
        e1 = max(abs(a["lo"][k] - b["lo"][k]) for k in range(3))
        e2 = max(max(abs(a2["lo"][k] - b2["lo"][k]), abs(a2["hi"][k] - b2["hi"][k])) for k in range(3))
        check(e1 < 0.5 and e2 < 0.5, f"a tiny turn leaves the box where the unturned model's is, at facing 0 and 1024 ({e1:.3f}, {e2:.3f})")
        studio(action="look", set="model.facing", value=0)

        # ---- reset: the group's default and its picture ----
        r = studio(action="orient", reset=True)
        st = settle(BUCKLER)
        check(st["orient"]["source"] == "group", f"reset goes back to the group's default ({st['orient']})")
        check(same(between(shot("buckler_reset")), between(default_shot)), "...and the first picture")
        saved = json.loads((work / "studio.json").read_text())
        check("OBJ/60.WEP" not in saved.get("model", {}).get("orient", {}), "...and the entry is gone from the overlay")

        # ---- a blade has no default ----
        studio(action="summon", kind="weapon", id=DAGGER)
        st = settle(DAGGER)
        check(st["orient"]["source"] == "none" and st["item"].get("group") == "blade", f"a blade has no orientation by default ({st['orient']}, group {st['item'].get('group')})")

        # ---- a weapon shown alone takes model.weapon_material's palette (Broad Sword: Wood 1, Hagane 5 differ) ----
        pics = {}
        for material in (1, 5, 1):
            studio(action="look", set="model.weapon_material", value=material)
            studio(action="summon", kind="weapon", id=DAGGER)
            settle(DAGGER)
            studio(action="summon", kind="weapon", id=BROAD_SWORD)
            settle(BROAD_SWORD)
            pics[material] = shot(f"broad_sword_material_{material}")
        check(diff(between(pics[1]), between(pics[5])) > 0.3, f"a weapon alone takes the game material's palette: Wood and Hagane differ ({diff(between(pics[1]), between(pics[5])):.2f})")
        check(same(between(pics[1]), between(shot("broad_sword_material_1_again"))), "...and a material shows the same picture again")
        studio(action="look", set="model.weapon_material", value=0)
    finally:
        g.stop() if hasattr(g, "stop") else g.close()
    print(f"{len(failures)} failures" if failures else "all ok")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
