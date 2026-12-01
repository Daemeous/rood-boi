#!/usr/bin/env python3
"""The model studio's names as data (pc/docs/Model_Studio.md, "Names"): pc/assets/studio/names.json, the user's overlay (ROOD_STUDIO_NAMES), what the
player's disc gives where the data has no entry, the list's order and RPC `studio {action: names, op: reload}`.

    python3 pc/tests/studio_names_smoke.py [--out DIR]

rood-studio (a temp user tree: ROOD_STUDIO, ROOD_PAINT_STACKS, ROOD_MATERIALS, ROOD_LIGHTS, ROOD_MATERIAL_CATALOG_USER, ROOD_STUDIO_NAMES; the real pc/user is
never read or written):
  - Ashley is character 0 "Ashley" (Character); the save room's training dummy is character 94 (Prop);
  - `list` is sorted by category (Character, Enemy, Weapon, Prop, the rest alphabetically), then name in natural order ("Character 2" before "Character 10"),
    and carries category and hidden;
  - "Zombie" is listed once under Enemy (its ZUD); the character file with its model is hidden, listed with all=true under the enemy's name, and still
    summonable by kind and id; summoning by that model's content key lands on the enemy;
  - weapons are named by the blades whose model they are (derived from the disc, never typed): no weapon is left as "Weapon NN" for a model a blade names;
  - a user overlay renames character 1 and has malformed entries: the rename is there after `names reload`, the malformed ones are reported in `problems`
    and in the reply's message and the rest of the file is kept; a file that is not JSON is reported and the shipped names stay; fixing the file and
    reloading clears the report. A user entry's category puts the model under a new heading, sorted after Prop.
Skips without the disc image."""
import argparse
import json
import os
import pathlib
import re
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


def natural(text):
    return [int(p) if p.isdigit() else p.lower() for p in re.split(r"(\d+)", text)]


def expected_order(items):
    first = ["Character", "Enemy", "Weapon", "Prop"]

    def key(i):
        c = i["category"]
        return (first.index(c) if c in first else 4, natural(c) if c not in first else [], natural(i["name"]), i["file"])

    return sorted(items, key=key)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(os.environ["ROOD_OUT"]) if os.environ.get("ROOD_OUT") else pathlib.Path(tempfile.mkdtemp(prefix="studio_names_")))
    args = parser.parse_args()
    if not disc_present():
        print("skipped: no disc image")
        return 0
    binary = rood_rpc.BUILD / "rood-studio"
    if not binary.exists():
        raise SystemExit("pc/build/boot64/rood-studio is the studio's own executable (build_boot.py makes it): build first")
    work = args.out / "work"
    shutil.rmtree(work, ignore_errors=True)
    for d in ("stacks", "materials", "lights"):
        (work / d).mkdir(parents=True)
    (work / "settings.cfg").write_text("aspect 4:3\nui_menus 0\nlight_animation 0\ndust 0\naa off\nskip_intro 1\n")
    names_user = work / "names.json"
    names_user.write_text(json.dumps({"names": [
        {"id": "OBJ/01.SHP", "name": "Renamed One", "category": "Character"},
        {"id": "OBJ/02.SHP", "name": 7},  # malformed: the name is a number
        {"name": "No id"},  # malformed: no id
        {"id": "OBJ/03.SHP"},  # malformed: nothing to say
        {"id": "OBJ/04.SHP", "name": "Odd one", "category": "Zeta"},
    ]}))
    env = {"ROOD_WINDOW": "960x720", "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_GI": "0", "ROOD_LIGHTS": str(work / "lights"),
           "ROOD_STUDIO": str(work / "studio.json"), "ROOD_CARD1": str(work / "no-card.mcd"), "ROOD_PAINT_STACKS": str(work / "stacks"),
           "ROOD_MATERIALS": str(work / "materials"), "ROOD_MATERIAL_CATALOG_USER": str(work / "material_catalog_user.json"),
           "ROOD_PAINT_PRESETS_USER": str(work / "no-user-presets.json"), "ROOD_STUDIO_NAMES": str(names_user)}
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
        g.wait_presents(10)

        def listing(**kw):
            return g.call("studio", action="list", **kw)

        def by_file(items):
            return {i["file"]: i for i in items}

        shown = listing()
        everything = listing(all=True)
        files = by_file(everything["items"])
        a = files.get("OBJ/00.SHP", {})
        check(a.get("name") == "Ashley" and a.get("category") == "Character" and a.get("id") == 0 and a.get("kind") == "character", f"Ashley is character 0: {a}")
        d = files.get("OBJ/5E.SHP", {})
        check(d.get("category") == "Prop" and d.get("id") == 94, f"character 94 is a Prop: {d}")
        check(files["OBJ/01.SHP"]["name"] == "Renamed One", "the user's overlay renames character 1 at launch")
        check(files["OBJ/04.SHP"]["category"] == "Zeta", "a user entry's category puts the model under a new heading")
        check(files["OBJ/02.SHP"]["name"].startswith("Character") and files["OBJ/03.SHP"]["name"].startswith("Character"), "the malformed entries leave their models named as the disc names them")
        problems = shown["problems"]
        check(len(problems) == 3 and any("OBJ/02.SHP" in p for p in problems) and any("entry 3" in p for p in problems) and any("OBJ/03.SHP" in p for p in problems),
              f"the three malformed entries are reported: {problems}")

        # order
        items = shown["items"]
        check(items == expected_order(items), "list is sorted by category (Character, Enemy, Weapon, Prop, the rest), then name in natural order")
        cats = []
        for i in items:
            if not cats or cats[-1] != i["category"]:
                cats.append(i["category"])
        check(cats == ["Character", "Enemy", "Weapon", "Prop", "Zeta"], f"category order: {cats}")
        check(all(not i["hidden"] for i in items) and any(i["hidden"] for i in everything["items"]), "hidden items are left out unless all=true")
        check(everything["count"] > shown["count"] and len(everything["items"]) == everything["count"], f"count: {shown['count']} shown, {everything['count']} with all")
        chars = [i["name"] for i in items if i["category"] == "Character"]
        generic = [n for n in chars if re.fullmatch(r"Character [0-9A-F]{2}", n)]
        check(len(generic) > 20, f"characters nobody has named keep \"Character NN\" ({len(generic)})")
        by_name, by_id = listing(filter="ashley"), listing(filter="OBJ/5E.SHP")
        check(any(i["file"] == "OBJ/00.SHP" for i in by_name["items"]) and all("ashley" in i["name"].lower() for i in by_name["items"])
              and [i["file"] for i in by_id["items"]] == ["OBJ/5E.SHP"], f"the filter matches name or file: {by_name['items']} {by_id['items']}")
        check(listing(kind="enemy")["count"] == sum(1 for i in items if i["kind"] == "enemy"), "kind filter")

        from collections import Counter
        print("counts (user overlay in place):", dict(Counter(i["category"] for i in everything["items"])), "hidden:", sum(i["hidden"] for i in everything["items"]))

        # an enemy and its character file
        zombies = [i for i in items if i["name"] == "Zombie"]
        check(len(zombies) == 1 and zombies[0]["category"] == "Enemy" and zombies[0]["kind"] == "enemy", f"Zombie is listed once, under Enemy: {zombies}")
        twins = [i for i in everything["items"] if i["name"] == "Zombie" and i["kind"] == "character"]
        check(len(twins) == 1 and twins[0]["hidden"] and twins[0]["category"] == "Enemy", f"its character file is hidden, in all=true, under Enemy: {twins}")
        shared = [i for i in everything["items"] if i["kind"] == "character" and i["hidden"]]
        check(len(shared) >= 10 and all(i["category"] == "Enemy" for i in shared), f"{len(shared)} character files share an enemy's model")
        if zombies and twins:
            g.call("studio", action="summon", kind="character", id=twins[0]["id"])
            st = g.call("studio")
            check(st.get("item", {}).get("kind") == "character" and st["item"]["id"] == twins[0]["id"], "the hidden character file is still summonable by kind and id")
            key = None
            for _ in range(100):
                st = g.call("studio")
                key = (st.get("item") or {}).get("key") or None
                if key:
                    break
                time.sleep(0.2)
            check(bool(key), "the summoned item has a content key")
            if key:
                g.call("studio", action="summon", key=key)
                st = g.call("studio")
                it = st.get("item") or {}
                check(it.get("kind") == "enemy" and it.get("id") == zombies[0]["id"], f"summoning that model's key lands on the enemy entry, not the character file: {it}")

        # weapons named by their blades
        weapons = [i for i in everything["items"] if i["kind"] == "weapon"]
        named = [i for i in weapons if not re.fullmatch(r"Weapon [0-9A-F]{2}", i["name"])]
        check(len(named) >= 80 and all(i["category"] == "Weapon" for i in weapons), f"{len(named)} of {len(weapons)} weapon files are named by a blade or shield of the disc")
        sample = by_file(weapons)
        print("sample:", [(f, sample[f]["name"]) for f in ("OBJ/01.WEP", "OBJ/02.WEP", "OBJ/03.WEP", "OBJ/60.WEP") if f in sample])

        # reload
        names_user.write_text(json.dumps({"names": [{"id": "OBJ/01.SHP", "name": "Renamed Two"}, {"id": "OBJ/00.SHP", "hidden": True}]}))
        before = listing()["items"]
        check(by_file(listing(all=True)["items"])["OBJ/01.SHP"]["name"] == "Renamed One", "an edit of the file is not seen before the reload")
        r = g.call("studio", action="names", op="reload")
        check(r["names"]["problems"] == [] and r["message"] == "", f"reload of a good file: no problems: {r['names']}")
        files = by_file(listing(all=True)["items"])
        check(files["OBJ/01.SHP"]["name"] == "Renamed Two", "the rename is applied after names reload")
        check(files["OBJ/04.SHP"]["category"] == "Character", "an entry that is gone from the file is gone (back to the disc's naming)")
        check(files["OBJ/00.SHP"]["hidden"] and files["OBJ/00.SHP"]["name"] == "Ashley" and "OBJ/00.SHP" not in by_file(listing()["items"]), "hidden:true in the data hides Ashley, keeping the shipped name")
        names_user.write_text("{ this is not json")
        r = g.call("studio", action="names", op="reload")
        check(len(r["names"]["problems"]) == 1 and r["message"] != "", f"a file that is not JSON is reported in problems and message: {r['names']['problems']} / {r['message']!r}")
        files = by_file(listing(all=True)["items"])
        check(files["OBJ/00.SHP"]["name"] == "Ashley" and files["OBJ/5E.SHP"]["category"] == "Prop", "the shipped names stay when the overlay is broken")
        names_user.write_text(json.dumps({"names": [{"id": "OBJ/01.SHP", "name": "Renamed Three"}]}))
        r = g.call("studio", action="names", op="reload")
        check(r["names"]["problems"] == [] and by_file(listing()["items"])["OBJ/01.SHP"]["name"] == "Renamed Three", "fixing the file and reloading clears the report")
        check(before != listing()["items"], "the list changed with the data")
        # the studio still works with the items after a reload
        g.call("studio", action="summon", kind="character", id=0)
        check(g.call("studio").get("item", {}).get("id") == 0, "summon works after a reload")
    finally:
        g.close()
        rood_rpc.BINARY = old_binary
    print("ok" if not failures else f"{len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
