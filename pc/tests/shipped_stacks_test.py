#!/usr/bin/env python3
"""The layer stacks that ship with the weapon materials (pc/assets/materials/stacks, pc/tools/weapon_materials.py ship), in the game's own studio.

    python3 pc/tests/shipped_stacks_test.py [--out DIR]

One game (temp trees for the user's stacks, the maps and the user catalog; the real pc/user is never touched) in its studio, one weapon of each of the
game materials that ship (Wood, Bronze, Iron, Hagane, Silver, Damascus) (a different weapon each):
  - the stack opens from the shipped folder with no user stack anywhere (layers op=open: scope.origin "shipped", the stack's layers listed); opening
    and baking write nothing into the user's stacks folder;
  - re-baking the shipped stack writes the shipped maps: every metal and roughness map of the model's palette under the temp maps tree has the pixels of
    the shipped file (no file shipped: the default), no baked map is missing from the shipped ones, and the shipped maps the bake does not make are exactly
    the ones listed in shipped_stacks_unbaked.json (textures rood-studio cuts in a box the game's studio never draws);
  - load order (the first sample): an edit makes the user's copy (origin yours_over_shipped) whose layers are the edited ones, the shipped files are
    byte for byte what they were, and `revert_shipped` removes the user's copy and opens the shipped stack again (its first layer count).
Skips without the disc image."""
import argparse
import hashlib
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
from test_saves import default_save  # noqa: E402
os.environ.update(ROOD_ARCH="64", ROOD_RENDERER=os.environ.get("ROOD_RENDERER", "vulkan"))
import checkpoints  # noqa: E402
from material_stack_io_test import disc_present  # noqa: E402

MATERIALS = ["Wood", "Leather", "Bronze", "Iron", "Hagane", "Silver", "Damascus"]  # model.weapon_material 1..7
SHIPPED = ROOT / "pc/assets/materials"
UNBAKED = ROOT / "pc/tests/shipped_stacks_unbaked.json"  # {sample: the shipped maps the game's bake of its stack does not make}


def tree_hash(root):
    h = hashlib.sha256()
    for p in sorted(pathlib.Path(root).rglob("*")):
        if p.is_file():
            h.update(str(p.relative_to(root)).encode())
            h.update(p.read_bytes())
    return h.hexdigest()


def pixels(path):
    return np.array(Image.open(path).convert("L"))


def samples(every=False):
    """One (weapon id, material) for each game material: the first weapon in weapon_materials.json that comes in it, one not yet taken when there is one."""
    table = json.loads((SHIPPED / "weapon_materials.json").read_text())["weapons"]
    if every:
        return [(w, m) for m in MATERIALS for w in sorted(table, key=int) if m in table[w]["materials"]]
    out = []
    for m in MATERIALS:
        fits = [w for w in sorted(table, key=int) if m in table[w]["materials"]]
        fresh = [w for w in fits if w not in [s[0] for s in out]]
        if fits:  # (no weapon ships in Leather now)
            out.append(((fresh or fits)[0], m))
    return out


def main():
    import argparse
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(tempfile.mkdtemp(prefix="shipped_stacks_")))
    parser.add_argument("--all", action="store_true", help="every shipped pair (about 45 minutes; the load-order checks only on the first sample): what differs is in OUT/report.json, no checks of the maps; weapon_materials.py regame takes OUT/work")
    parser.add_argument("--record", action="store_true", help="write the shipped maps the bake does not make to shipped_stacks_unbaked.json (after a deliberate change of the shipped maps)")
    args = parser.parse_args()
    if not disc_present():
        print("skipped: no disc image")
        return 0
    failures, report, known = [], {}, {}
    unbaked = json.loads(UNBAKED.read_text()) if UNBAKED.exists() else {}

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    work = args.out / "work"
    shutil.rmtree(work, ignore_errors=True)
    for d in ("maps", "lights", "stacks"):
        (work / d).mkdir(parents=True)
    (work / "uc.json").write_text('{"format":2,"entries":[]}')
    (work / "s.cfg").write_text("aspect 4:3\nui_menus 0\n")
    card = work / "c.mcd"
    from rood_rpc import save_copy  # noqa: E402
    save_copy(default_save(), card)
    env = {"ROOD_MATERIALS": str(work / "maps"), "ROOD_MATERIAL_CATALOG_USER": str(work / "uc.json"), "ROOD_LIGHTS": str(work / "lights"), "ROOD_STUDIO": str(work / "st.json"),
           "ROOD_SETTINGS": str(work / "s.cfg"), "ROOD_WINDOW": "640x480", "ROOD_GI": "0", "ROOD_PAINT_STACKS": str(work / "stacks")}
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=args.out / "game.log", extra_env=env)

    def layers(op, **kw):
        return game.call("studio", action="layers", op=op, **kw)

    try:
        game.call("studio", action="enter")
        game.wait_presents(10)
        for n, (wid, material) in enumerate(samples(args.all)):
            game.call("studio", action="look", set="model.weapon_material", value=MATERIALS.index(material) + 1)
            game.call("studio", action="summon", kind="weapon", id=int(wid))
            opened, last = None, ""
            for _ in range(150):
                s = game.call("studio")
                if s.get("item") and s["item"]["id"] == int(wid) and s.get("framed") and s.get("models"):
                    try:
                        opened = layers("open")["layers"]
                        if opened["scope"]["picture_palette_key"]:
                            break
                    except Exception as e:  # noqa: BLE001 (the stack opens when the model is built)
                        last = str(e)
                time.sleep(0.1)
            tag = f"weapon {wid} in {material}"
            if not check(opened is not None, f"{tag}: the stack opens ({last})"):
                continue
            sid = opened["scope"]["id"]
            shipped = SHIPPED / "stacks" / sid
            check((shipped / "stack.json").exists(), f"{tag}: a shipped stack {sid} exists")
            check(opened["scope"]["origin"] == "shipped" and len(opened["layers"]) >= 1, f"{tag}: it opens as the shipped one, {len(opened['layers'])} layers")
            baked = layers("bake")
            check(not any(work.joinpath("stacks").iterdir()), f"{tag}: opening and baking wrote nothing into the user's stacks")
            model, palette = sid.split("-c")
            folder = f"@m{model}-c{palette}"
            want = {p.relative_to(SHIPPED).as_posix() for p in SHIPPED.glob(f"??????????/{folder}/*.png") if p.name in ("metal.png", "roughness.png")}
            got = {p.relative_to(work / "maps").as_posix() for p in (work / "maps").glob(f"??????????/{folder}/*.png") if p.name in ("metal.png", "roughness.png")}
            bad, only_shipped, only_baked = [], [], []
            for rel in sorted(want | got):
                default = 255 if rel.endswith("roughness.png") else 0
                if rel in want and rel in got:
                    a, b = pixels(SHIPPED / rel), pixels(work / "maps" / rel)
                    if a.shape != b.shape or (a != b).any():
                        bad.append(rel)
                elif rel in want:
                    only_shipped.append(rel)
                elif not (pixels(work / "maps" / rel) == default).all():
                    only_baked.append(rel)
            report[tag] = {"sid": sid, "only_shipped": only_shipped, "only_baked": only_baked, "bad": bad}
            if args.all:
                continue
            # The game's bake makes every map the shipped pair has with the same pixels, and none the pair lacks. The exception is a listed one: a shipped texture
            # that rood-studio cuts in a box (so a content key) the game's studio never draws (a 39x16 against the game's 41x15 of the same part of a page): its
            # entry cannot match in the game, and is kept because a bake only makes the boxes its process has seen drawn.
            known[tag] = only_shipped
            check(len(want & got) > 0 and not bad and not only_baked and only_shipped == unbaked.get(tag, []),
                  f"{tag}: the re-bake has the shipped maps' pixels ({len(want & got)} of {len(want)} shipped maps compared, "
                  f"not baked: {sorted(set(only_shipped) ^ set(unbaked.get(tag, [])))[:3]}, baked and not shipped: {only_baked[:3]}, differing: {bad[:3]})")
            if n == 0 and not args.all:
                count = len(opened["layers"])
                before = tree_hash(SHIPPED / "stacks" / sid)
                layers("add")
                after = layers("get")["layers"]
                check(after["scope"]["origin"] == "yours_over_shipped" and len(after["layers"]) == count + 1, f"{tag}: an edit makes the user's copy ({count} -> {len(after['layers'])} layers, origin {after['scope']['origin']})")
                check((work / "stacks" / sid / "stack.json").exists() and tree_hash(SHIPPED / "stacks" / sid) == before, f"{tag}: the copy is in the user's stacks; the shipped files are byte for byte what they were")
                back = layers("revert_shipped")["layers"]
                check(back["scope"]["origin"] == "shipped" and len(back["layers"]) == count and not (work / "stacks" / sid).exists(),
                      f"{tag}: revert removes the user's copy and opens the shipped stack again ({len(back['layers'])} layers)")
    finally:
        game.close()
        (args.out / "report.json").write_text(json.dumps(report, indent=1))
        if args.record and not args.all:
            UNBAKED.write_text(json.dumps(known, indent=1) + "\n")
    print(f"\n{len(failures)} failure(s)" if failures else "\nshipped stacks: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
