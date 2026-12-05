#!/usr/bin/env python3
"""Live preview of a material layer stack before any Save (pc/src/studio_layers.cpp "live preview", materials::set_live_entry).

    python3 pc/tests/studio_layers_live_test.py [--out DIR]

rood-studio (temp trees for the stacks, the maps and the user catalog; the real pc/user is never touched) summons a weapon (the Arbalest, a model with
no catalog entry of its own in the temp user catalog), opens its stack, then:
  - a layer filled over the whole model with a polished-metal preset (metal 1, roughness 0.1) changes the model's pixels at once: no Save, and no file
    under the temp stacks' materials, the maps or the catalog;
  - the layer hidden, and then shown and undone, gives the original picture back (within a small tolerance);
  - Save (bake) keeps the look the preview had.
Skips without the disc image."""
import argparse
import json
import pathlib
import shutil
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from rood_rpc import Game  # noqa: E402
from material_stack_io_test import disc_present  # noqa: E402
from photo_foundation_smoke import ppm  # noqa: E402

import numpy as np  # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(tempfile.mkdtemp(prefix="studio_layers_live_")))
    parser.add_argument("--weapon", default="arbalest")
    args = parser.parse_args()
    if not disc_present():
        print("skipped: no disc image")
        return 0
    binary = rood_rpc.BUILD / "rood-studio"
    if not binary.exists():
        raise SystemExit("pc/build/boot64/rood-studio is the studio's own executable (build_boot.py makes it): build first")
    work = args.out / "work"
    shutil.rmtree(work, ignore_errors=True)
    stacks, maps = work / "stacks", work / "maps"
    for d in (stacks, maps, work / "lights"):
        d.mkdir(parents=True)
    cat = work / "catalog_user.json"
    (work / "settings.cfg").write_text("aspect 4:3\nui_menus 0\nlight_animation 0\ndust 0\naa off\nskip_intro 1\n")
    env = {"ROOD_WINDOW": "960x720", "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_GI": "0", "ROOD_STUDIO": str(work / "studio.json"),
           "ROOD_CARD1": str(work / "no-card.mcd"), "ROOD_PAINT_STACKS": str(stacks), "ROOD_SHIPPED_STACKS": str(stacks.parent / "no-shipped-stacks"), "ROOD_MATERIALS": str(maps),
           "ROOD_MATERIAL_CATALOG_USER": str(cat), "ROOD_LIGHTS": str(work / "lights"),
           "ROOD_PAINT_PRESETS_USER": str(work / "no-user-presets.json"), "ROOD_MODEL_ALIASES": str(work / "no-aliases.json")}
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    def files():
        """Every material file the temp trees hold (the maps, the catalog); the stack's own autosave under stacks/ is the layers, not a look."""
        return sorted(str(p.relative_to(work)) for p in maps.rglob("*") if p.is_file()) + ([cat.name] if cat.exists() else [])

    old_binary = rood_rpc.BINARY
    rood_rpc.BINARY = binary
    g = Game.launch(fast=True, log=args.out / "app.log", extra_env=env)
    try:
        g.wait_presents(10)
        g.call("studio", action="animation", play=False)
        listed = g.call("studio", action="list", kind="weapon", filter=args.weapon)
        items = listed.get("items") or listed.get("list") or listed.get("results") or []
        if not check(bool(items), f"list: a weapon named {args.weapon} ({str(listed)[:200]})"):
            return 1
        first = items[0]
        g.call("studio", action="summon", kind="weapon", id=first["id"] if isinstance(first, dict) else first)
        reply, last = None, ""
        for _ in range(150):
            st = g.call("studio")
            if st.get("item") and st["framed"] and st.get("models"):
                try:
                    reply = g.call("studio", action="layers", op="open")
                    break
                except Exception as e:
                    last = str(e)
            time.sleep(0.2)
        if not check(reply is not None, f"open: the weapon's stack opens ({last})"):
            return 1
        pages = reply["layers"]["pages"]

        def call(op, **kw):
            return g.call("studio", action="layers", op=op, **kw)

        def shot(name):
            time.sleep(1.5)
            p = args.out / f"{name}.ppm"
            p.unlink(missing_ok=True)
            g.call("present_dump", path=str(p))
            rood_rpc.wait_for_file(p, 30)
            w, h, data = ppm(p)
            pic = np.frombuffer(data, np.uint8).reshape(h, w, 3).astype(np.int16)
            return pic[:, int(w * 0.17):int(w * 0.64)]  # (the model's viewport: the panels left and right change with the layer list)

        def moved(a, b):
            """(the largest and the mean change of a pixel over the pixels that changed at all)."""
            d = np.abs(a - b).max(axis=2)
            return int(d.max()), float((d > 8).sum())

        check(not files(), "start: no map, no catalog entry, no stack file but the stack's own")
        base = shot("base")
        base2 = shot("base_again")
        noise = moved(base, base2)[1]
        # ---- a polished-metal layer, no Save
        call("add", name="polished")
        for pi in range(len(pages)):
            call("fill", layer=0, target="mask", page=pi)
        call("set", layer=0, attr="metal", flat=1.0)
        call("set", layer=0, attr="roughness", flat=0.1)
        live = shot("live")
        peak, count = moved(base, live)
        check(count > noise + 200 and peak > 24, f"live: polished steel changes the picture before any Save (largest change {peak}, {int(count)} pixels, noise {int(noise)})")
        check(not files(), f"live: nothing is written before Save ({files()[:4]})")
        # ---- hidden, and back
        call("set", layer=0, visible=False)
        hidden = shot("hidden")
        check(moved(base, hidden)[1] <= noise + 30, f"hidden layer: the original picture is back ({int(moved(base, hidden)[1])} pixels differ)")
        call("set", layer=0, visible=True)
        again = shot("shown")
        check(moved(live, again)[1] <= noise + 30, "shown again: the polished look is back")
        # ---- undo to the empty stack
        for _ in range(6):
            try:
                if not call("get")["layers"]["layers"]:
                    break
                call("undo")
            except Exception:
                break
        undone = shot("undone")
        check(not call("get")["layers"]["layers"] and moved(base, undone)[1] <= noise + 30,
              f"undo to an empty stack: the original picture is back ({int(moved(base, undone)[1])} pixels differ)")
        check(not files(), "undo: still nothing written")
        # ---- Save keeps the look
        while True:
            try:
                call("redo")
            except Exception:
                break
        redone = shot("redone")
        check(moved(live, redone)[1] <= noise + 30, "redo: the polished look is back")
        r = call("bake")
        saved = shot("saved")
        check(bool(r["baked"]["maps"]) and any("/@" in f for f in files()), "Save: maps and a catalog entry are written now")
        check(moved(live, saved)[1] <= noise + 300, f"Save: the baked look matches the preview ({int(moved(live, saved)[1])} pixels differ)")
        check(moved(base, saved)[1] > noise + 200, "Save: the look is still polished steel, not the original")
    finally:
        g.close()
        rood_rpc.BINARY = old_binary
    print("ok" if not failures else f"{len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
