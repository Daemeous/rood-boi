#!/usr/bin/env python3
"""The shipped weapon materials (pc/tools/weapon_materials.py; catalog entries `where: "weapon_materials"`) apply to the weapon and the shield Ashley holds.

    python3 pc/tests/weapon_held_smoke.py [--card pc/build/test-saves] [--out DIR]

An entry names a weapon by its content key (model_key.h) and the palette by the key of the colours its textures use (emissive.cpp object_palette_key),
and the studio gives both the same way the game draws them in play. In a copy of the card's game, with the shipped catalog and no user materials:

- the card's own weapon and shield (a Scimitar in Bronze, a Buckler in Wood) drawn in battle mode in zone 9 room 4: the polygons carry variants
  (RPC material `variants`: the entries of both, 39 of them);
- a Short Sword and a Tower Shield in Hagane (the weapon slots' swap, as weapon_slots_smoke): the drawn models are the ones the entries name
  (the shield sits in the game's odd weapon slot, whose texture column the key leaves out), and the variants grow by the entries of both;
- the shipped maps of those two (`<texture>/@m<model>-c<palette>/`) are what the pixels read: in the material view, a user copy of each of their maps
  turned over in value changes the frame's pixels (the pause holds everything else still);
- the same pair in the model studio (a weapon shown alone): the palette key the studio reports for each is the `clut` of the shipped entries of its model.
Skips (77) without a card."""
import argparse
import json
import os
import pathlib
import shutil
import sys
import tempfile

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
os.environ.setdefault("ROOD_ARCH", "64")
os.environ.setdefault("ROOD_RENDERER", "vulkan")
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from checkpoints import launch_at  # noqa: E402
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from material_instances_smoke import frame, settle  # noqa: E402

ROOM = (9, 4)
SWORD = {"id": 13, "name": "Short Sword", "wep": 13, "material": 5}  # a blade's wepId is its weapon file number (OBJ/0D.WEP); materials: Wood 1 ... Hagane 5
SHIELD = {"id": 101, "name": "Tower Shield", "wep": 101, "material": 5}


def shipped():
    """{model key: {palette key, ...}} of the shipped weapon entries."""
    entries = json.loads((ROOT / "pc/assets/materials/catalog.json").read_text())["entries"]
    out = {}
    for e in entries:
        if e.get("where") == "weapon_materials":
            out.setdefault(e["object"]["models"][0], set()).add(e["match"]["clut"])
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", default=str(OUT / "weapon_held_smoke"))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no card")
        return 77
    out = pathlib.Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    catalog = shipped()
    tmp = pathlib.Path(tempfile.mkdtemp(prefix="weapon-held-", dir=out))
    for d in ("m", "l"):
        (tmp / d).mkdir()
    (tmp / "uc.json").write_text('{"format":2,"entries":[]}')
    (tmp / "s.cfg").write_text("aspect 4:3\nui_menus 0\n")
    card = tmp / "c.mcd"
    save_copy(args.card, card)
    env = {"ROOD_MATERIALS": str(tmp / "m"), "ROOD_MATERIAL_CATALOG_USER": str(tmp / "uc.json"), "ROOD_LIGHTS": str(tmp / "l"),
           "ROOD_STUDIO": str(tmp / "st.json"), "ROOD_SETTINGS": str(tmp / "s.cfg"), "ROOD_WINDOW": "640x480", "ROOD_GI": "0",
           "ROOD_PAINT_STACKS": str(tmp / "stacks")}
    g = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=env)
    try:
        def models():
            return [m["content"] for m in g.call("material", action="model_ids")["models"]]

        def variants():
            return g.call("material")["variants"]["count"]

        def wait_field(limit=60):
            for _ in range(limit):
                g.run(20)
                if g.call("room_goto", action="status")["phase"] in (0, 4):
                    break
            g.run(120)

        def draw_weapon():
            g.pause()
            g.press("circle", vsyncs=3, settle=120)  # battle mode: the weapon and the shield are drawn
            g.run(60)

        g.call("weapon_slots", enabled=True)
        g.run(60)
        g.call("room_goto", zone=ROOM[0], room=ROOM[1], scripts=False, enemies=False)
        wait_field()
        draw_weapon()
        card_models = models()
        before = variants()
        check(len(card_models) >= 3 and before > 0, f"the card's weapon and shield in battle mode: their polygons carry variants ({before}; models {card_models})")

        # The second weapon slot: a Short Sword in Hagane, with a Tower Shield in Hagane for it.
        g.pause(False)
        g.call("input", buttons=["r2"], vsyncs=20)
        g.run(5)
        g.call("input", buttons=["select"], vsyncs=3)  # R2 + Select: the equipped weapon takes slot 1
        g.run(30)
        category = g.field("vs_main_inventory.blades[0].category").value
        g.store("vs_main_inventory.blades[1].wepId", SWORD["wep"])
        g.store("vs_main_inventory.blades[1].material", SWORD["material"])
        g.store("vs_main_inventory.blades[1].category", category)
        g.store("vs_main_inventory.weapons[1].gems[3]", 2)
        g.store("vs_main_inventory.shields[1].base.wepId", SHIELD["wep"])
        g.store("vs_main_inventory.shields[1].base.material", SHIELD["material"])
        g.store("vs_main_inventory.shields[1].gems[3]", 2)
        g.call("input", buttons=["l2", "r2"], vsyncs=90)
        g.run(25)
        g.call("input", buttons=["triangle"], vsyncs=3)
        g.run(6)
        for _ in range(80):
            w = g.call("weapon_slots")
            if not w["loading"] and w["field_mode"] == 1 and w["swaps"] >= 1:
                break
            g.run(6)
        g.run(60)
        draw_weapon()
        held = models()
        drawn = [k for k in held if k in catalog and k not in card_models]  # (the order models_ids lists them in is not fixed)
        sword_key, shield_keys = (drawn[0] if drawn else None), drawn[1:]
        check(sword_key is not None and shield_keys, f"the swap drew models the shipped entries name (models {held})")
        after = variants()
        check(after > before, f"the Short Sword and Tower Shield in Hagane add variants ({before} -> {after})")
        held_variants = after
        (out / "held.json").write_text(json.dumps({"models": held, "variants": held_variants}))

        # The shipped maps are read: a user copy of each (the user's layer wins by map file) with every value turned over changes the frame.
        g.call("editor_ui", visible=False)
        g.call("graphics", interpolate=False, specular=1, view_mode=6)  # (the material view: the G-buffer's material target)
        settle(g)
        base = frame(g, out / "maps-base.png")
        quiet = np.abs(base - frame(g, out / "maps-base2.png")).max(2) == 0
        turned = 0
        for key in [sword_key] + shield_keys:
            for folder in (ROOT / "pc/assets/materials").glob(f"*/@m{key}-c*"):
                for name in ("metal", "roughness"):
                    src = folder / f"{name}.png"
                    if not src.exists():
                        continue
                    dst = tmp / "m" / folder.relative_to(ROOT / "pc/assets/materials") / f"{name}.png"
                    dst.parent.mkdir(parents=True, exist_ok=True)
                    Image.fromarray(255 - np.asarray(Image.open(src).convert("L"))).save(dst)
                    turned += 1
        settle(g)
        g.run(130)  # (the maps are looked at every 60 frames)
        settle(g)
        moved = int(((np.abs(base - frame(g, out / "maps-turned.png")).max(2) > 0) & quiet).sum())
        check(turned > 0 and moved > 50, f"the shipped maps of the sword and the shield are read: {turned} turned over, {moved} pixels of the frame change")
        g.call("graphics", view_mode=0)
        g.call("editor_ui", visible=True)

        # The studio's key for each (a weapon shown alone) is one the entries of its model name.
        g.call("studio", action="enter")
        g.wait_presents(10)
        studio_keys = []
        for item in (SWORD, SHIELD):
            g.call("studio", action="look", set="model.weapon_material", value=item["material"])
            g.call("studio", action="summon", kind="weapon", id=item["id"])
            palette = None
            for _ in range(100):
                s = g.call("studio")
                if s.get("item") and s["item"]["id"] == item["id"] and s.get("framed") and s.get("models"):
                    try:
                        palette = g.call("studio", action="layers", op="open")["layers"]["scope"].get("picture_palette_key")
                    except Exception:  # noqa: BLE001 (the stack opens when the model is built)
                        palette = None
                    if palette:
                        break
                g.run(6)
            shown = g.call("studio")["item"]["key"]
            check(shown in drawn and shown not in studio_keys and palette in catalog.get(shown, ()),
                  f"studio, {item['name']}: its key {shown} is one drawn in play ({drawn}) and its palette {palette} is a shipped entry's clut")
            studio_keys.append(shown)
    finally:
        g.close()
        shutil.rmtree(tmp, ignore_errors=True)
    print("FAIL" if failures else "OK")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
