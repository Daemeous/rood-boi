#!/usr/bin/env python3
"""The shipped weapon materials: every weapon blade and shield in every game material it comes in, laid out by Codex through
pc/tools/material_agent.py and shipped as catalog entries and derived metal and roughness maps (pc/docs/Material_Agent.md, "Shipped").

    weapon_materials.py table                     derive pc/assets/materials/weapon_materials.json from the disc: the materials each weapon exists in
    weapon_materials.py plan WORK                 list the weapons (rood-studio) and write WORK/plan.json: one pair for each weapon and the materials the table gives it
    weapon_materials.py run WORK [--only TEXT]    inputs, ask (Codex, in parallel), apply --flat --no-glow --fill, sheet for every pair not done; stops and resumes
    weapon_materials.py regame DIR/work           adds the entries and maps the game's own bake of the shipped stacks (shipped_stacks_test.py --all) has and the shipped pair lacks
    weapon_materials.py contact WORK [--per N]    contact sheets (before / after, N weapons each) into WORK/contact/
    weapon_materials.py keys WORK                 the palette key the GAME gives each pair (one game, its studio; ingame_keys.json): the standalone studio's differ
    weapon_materials.py ship WORK                 writes the baked entries and maps of the done pairs into pc/assets/materials (catalog.json and the
                                                  <texture key>/@m<model key>-c<palette key>/{metal,roughness}.png folders) and the layer stack of each pair
                                                  (stacks/<model key>-c<palette key>/, pc/src/material_stack_io.cpp's format: the studio opens it), replacing the previous ones

What ships is a flat bake: every layer's metal and roughness are one value (the preset's, capped at max_metal, or a hint's), so a map holds a layer's mask
times a value and never the texture's brightness (a preset's `vary` would; `apply --flat` takes it away). No colour, no texture and no glow ships.
The pairs are the ones the game can draw, from pc/assets/materials/weapon_materials.json (pc/docs/Material_Agent.md, "Which pairs exist"): the game has no
table of the materials an item comes in, so `table` derives it from what the game's data can put in a player's hands.
"""
import argparse
import concurrent.futures as cf
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
TOOLS = ROOT / "pc/tools"
TOOL = TOOLS / "material_agent.py"
MATERIALS = ["Wood", "Leather", "Bronze", "Iron", "Hagane", "Silver", "Damascus"]
SHIPPED = ROOT / "pc/assets/materials"
STACKS = SHIPPED / "stacks"  # the editable layer stacks the maps were baked from: <model key>-c<palette key>/ (stack.json and its planes), the studio's own file format
WHERE = "weapon_materials"  # the `where` of every shipped entry: how ship finds its own again
CORES = os.environ.get("ROOD_AGENT_CORES", "10-13")
TABLE = SHIPPED / "weapon_materials.json"


def load_table():
    """{weapon id: {"file", "group", "materials": [...]}}: the pairs that exist (the studio's weapon id is the WEP file's number)."""
    return {int(k): v for k, v in json.loads(TABLE.read_text())["weapons"].items()}


def materials_of(table, weapon_id):
    if weapon_id not in table:
        raise SystemExit(f"weapon {weapon_id} is not in {TABLE.relative_to(ROOT)}: run `weapon_materials.py table`")
    return list(table[weapon_id]["materials"])


def slug_of(name, weapon_id, material):
    return re.sub(r"[^a-z0-9]+", "_", f"{name}_{weapon_id}_{material}".lower()).strip("_")


def environment():
    return dict(os.environ, ROOD_ARCH="64", ROOD_AGENT_HINTS_USER=os.environ.get("ROOD_AGENT_HINTS_USER", "/nonexistent"),
                ROOD_AGENT_SETTLE=os.environ.get("ROOD_AGENT_SETTLE", "0.4"))


def clean_base(work):
    """The shipped materials without the weapons' (their `@m` folders and `weapon_materials` entries), in WORK/_base: the environment the studio takes as the game's
    own materials while a pair is baked. A bake writes only what differs from that base, so baking over the shipped weapon maps would leave out every map that
    already equals them, and `ship` (which replaces the shipped weapons with what is baked) would lose it."""
    base = pathlib.Path(work) / "_base"
    shutil.rmtree(base, ignore_errors=True)
    shutil.copytree(SHIPPED, base, ignore=shutil.ignore_patterns("@m*"))
    catalog = json.loads((base / "catalog.json").read_text())
    catalog["entries"] = [e for e in catalog["entries"] if e.get("where") != WHERE]
    (base / "catalog.json").write_text(json.dumps(catalog))
    return {"ROOD_MATERIALS_SHIPPED": str(base), "ROOD_MATERIAL_CATALOG": str(base / "catalog.json")}


# ---------------------------------------------------------------------------------------------------------------- table

# What the game's data can put in a player's hands, from the disc (pc/docs/Material_Agent.md, "Which pairs exist"). A material is the number the item menu
# counts: 1 Wood ... 7 Damascus (MATERIALS); 0 is "none", and draws as the Iron palette (_weaponMaterialPaletteMap[0] is 0).
SOURCE = ("Derived by `weapon_materials.py table` from the disc. The game has no table of the materials a weapon comes in: an item's material is data of the item. "
          "A blade or shield exists in a material when the game can put that pair in the player's hands: it is a seed (carried by an enemy in a zone's enemy table "
          "(MAP/ZONE*.ZND) or lying in a chest (the loot section of MAP/*.MPD)), or it is the result of _combineBlades / _combineShields (MENU/BLADE.SYD, "
          "MENU/SHIELD.SYD: the result id from the two ids, the result material from the two materials) on pairs that exist. No seed is a Wood or Leather blade, "
          "_combineBlades indexes materials 3 to 7 only and never gives another, and no seed is a Leather shield and _combineShields never gives one; "
          "the Wood and Leather palettes of a blade file are copies of another palette in about half the files.")
ZND_STRIDE = 0x464  # vs_battle_charInitData, after the zone's count and the 8 bytes of each ZUD file entry (_loadZndEnemies)
ZND_BLADE = 0x34    # its weapon (vs_battle_weaponIntermediate): the blade's id (u16) at +0, its wepId at +3; the weapon's material at +0xF0
ZND_SHIELD = 0x140  # its shield (vs_battle_shieldIntermediate): id u16 at +0, subId at +2, wepId at +3; the shield's material at +0xC0
LOOT_BLADES = (4, 0xB0)  # vs_battle_loot (544 bytes): the weapon's blade and the loose blade: id at +0, wepId at +2, material (u16) at +0x28
LOOT_SHIELD = 0xF4       # its shield (vs_main_inventoryArmor): id at +0, subId at +1, wepId at +2, material (u16) at +0x24


def derive_table(disc):
    import struct
    u32 = lambda b, o: struct.unpack_from("<I", b, o)[0]  # noqa: E731
    u16 = lambda b, o: struct.unpack_from("<H", b, o)[0]  # noqa: E731
    names = disc.directory("MAP")
    enemies, loots = [], []
    for n in sorted(names):
        if n.endswith(".ZND"):
            b = disc.read("MAP/" + n)
            eo = u32(b, 8)
            count = u32(b, eo)
            assert u32(b, 12) == 4 + count * (8 + ZND_STRIDE), n
            enemies += [b[eo + 4 + count * 8 + k * ZND_STRIDE:eo + 4 + count * 8 + (k + 1) * ZND_STRIDE] for k in range(count)]
        elif n.endswith(".MPD"):
            b = disc.read("MAP/" + n)
            offset, size = u32(b, 40), u32(b, 44)  # the header's loot section
            if size:
                assert size == 544, n
                loots.append(b[offset:offset + size])
    blade_syd, shield_syd = disc.read("MENU/BLADE.SYD"), disc.read("MENU/SHIELD.SYD")

    # ---- blades: id -> (wepId, category) of BLADE.SYD's init records (16 bytes: subId, wepId, category), result ids 96 x 96, material results 5 x 10 x 5 x 10
    combos, materials, init = u32(blade_syd, 0), u32(blade_syd, 4), u32(blade_syd, 8)
    info = {k: (blade_syd[init + k * 16 + 1], blade_syd[init + k * 16 + 2]) for k in range(1, 96) if blade_syd[init + k * 16 + 1]}
    have = set()
    for e in enemies:
        if u16(e, ZND_BLADE) in info:
            have.add((u16(e, ZND_BLADE), e[ZND_BLADE + 0xF0]))
    for loot in loots:
        for at in LOOT_BLADES:
            if loot[at] in info:
                have.add((loot[at], u16(loot, at + 0x28)))
    seeds = {pair for pair in have if pair[1] != 0}  # (a material 0 draws as Iron's palette: checked against the table below)
    assert all(1 <= m <= 7 for _, m in seeds)
    blade_seeds = set(seeds)
    have = {(i, m) for i, m in seeds if 3 <= m <= 7}  # an input of _combineBlades indexes its material - 3: a Wood or Leather blade is no input
    changed = True
    while changed:
        changed = False
        for a, ma in list(have):
            for b, mb in list(have):
                result = blade_syd[combos + a * 96 + b]
                m = blade_syd[materials + (ma - 3) * 500 + info[a][1] * 50 + (mb - 3) * 10 + info[b][1]]
                if result in info and 3 <= m <= 7 and (result, m) not in have:
                    have.add((result, m))
                    changed = True
    assert not {(i, m) for i, m in blade_seeds if m < 3}, "a Wood or Leather blade exists in the data"
    blades = {}
    for i, m in have:
        blades.setdefault(info[i][0], set()).add(m)
    # ---- shields: subId -> wepId (SHIELD.SYD's 8-byte init records from its third word: subId, wepId), results 17 x 17, material results 8 x 8
    combos, materials, init = u32(shield_syd, 0), u32(shield_syd, 4), u32(shield_syd, 8)
    wep_of = {k: shield_syd[init + k * 8 + 1] for k in range(1, 17)}
    have = set()
    for e in enemies:
        if e[ZND_SHIELD + 2] in wep_of and e[ZND_SHIELD + 3] == wep_of[e[ZND_SHIELD + 2]]:
            have.add((e[ZND_SHIELD + 2], e[ZND_SHIELD + 0xC0]))
    for loot in loots:
        if loot[LOOT_SHIELD + 1] in wep_of:
            have.add((loot[LOOT_SHIELD + 1], u16(loot, LOOT_SHIELD + 0x24)))
    have = {(s, m) for s, m in have if m}
    changed = True
    while changed:
        changed = False
        for a, ma in list(have):
            for b, mb in list(have):
                result, m = shield_syd[combos + a * 17 + b], shield_syd[materials + ma * 8 + mb]
                if result in wep_of and m and (result, m) not in have:
                    have.add((result, m))
                    changed = True
    shields = {}
    for s, m in have:
        shields.setdefault(wep_of[s], set()).add(m)
    # ---- a weapon drawn with material 0 (an enemy's own limb or claw) is drawn in Iron's palette: Iron must be there
    for e in enemies:
        if u16(e, ZND_BLADE) in info and e[ZND_BLADE + 0xF0] == 0:
            assert 4 in blades[info[u16(e, ZND_BLADE)][0]], info[u16(e, ZND_BLADE)]
    out = {}
    for group, found in (("blade", blades), ("shield", shields)):
        for wep, mats in sorted(found.items()):
            out[str(wep)] = {"file": f"OBJ/{wep:02X}.WEP", "group": group, "materials": [MATERIALS[m - 1] for m in sorted(mats)]}
    return {"source": SOURCE, "weapons": out}


def cmd_table(args):
    sys.path.insert(0, str(TOOLS))
    import fixture_lib
    table = derive_table(fixture_lib.Disc())
    TABLE.write_text(json.dumps({"source": table["source"], "weapons": "@@"}, indent=1).replace('"@@"', "{\n" + ",\n".join(
        f'    "{k}": {json.dumps(v)}' for k, v in sorted(table["weapons"].items(), key=lambda kv: int(kv[0]))) + "\n  }") + "\n")
    json.loads(TABLE.read_text())
    pairs = sum(len(v["materials"]) for v in table["weapons"].values())
    print(f"{len(table['weapons'])} weapons, {pairs} pairs -> {TABLE.relative_to(ROOT)}")
    return 0


# ---------------------------------------------------------------------------------------------------------------- plan

def plan_pairs(items, table, known):
    """The pairs of the studio's weapons: each in the materials the table gives it; a pair already planned keeps its state."""
    pairs = []
    for it in sorted(items, key=lambda i: (i["group"] != "shield", i["name"], i["id"])):
        for m in materials_of(table, it["id"]):
            slug = slug_of(it["name"], it["id"], m)
            pairs.append(known.get(slug) or {"slug": slug, "weapon": it["name"], "weapon_id": it["id"], "file": it["file"], "group": it["group"],
                                             "material": m, "reuse": None, "state": "todo"})
    return pairs


def cmd_plan(args):
    sys.path.insert(0, str(TOOLS))
    import material_agent as ma
    work = pathlib.Path(args.work)
    work.mkdir(parents=True, exist_ok=True)
    os.environ.setdefault("ROOD_AGENT_HINTS_USER", "/nonexistent")
    with ma.Studio(work / "_list") as s:
        items = [i for i in s.weapons() if i.get("group") in ("blade", "shield")]
    old = json.loads((work / "plan.json").read_text())["pairs"] if (work / "plan.json").exists() else []
    known = {p["slug"]: p for p in old}
    pairs = plan_pairs(items, load_table(), known)
    (work / "plan.json").write_text(json.dumps({"about": "weapon x game material pairs; state: todo, asked, applied, done, skipped, failed", "pairs": pairs}, indent=1))
    print(f"{len(pairs)} pairs ({sum(p['group'] == 'shield' for p in pairs)} shield, {sum(p['group'] == 'blade' for p in pairs)} blade) -> {work / 'plan.json'}")
    return 0


# ---------------------------------------------------------------------------------------------------------------- run

def cmd_run(args):
    work = pathlib.Path(args.work)
    plan_path = work / "plan.json"
    plan = json.loads(plan_path.read_text())
    lock = threading.Lock()
    local, remote = threading.Semaphore(args.studios), threading.Semaphore(args.codex)
    env = {**environment(), **clean_base(work)}
    local_cmd = ["taskset", "-c", CORES, "nice", "-n", "19", "python3", str(TOOL)]
    remote_cmd = ["python3", str(TOOL)]

    def save():
        with lock:
            tmp = plan_path.with_suffix(".tmp")
            tmp.write_text(json.dumps(plan, indent=1))
            os.replace(tmp, plan_path)

    def log(msg):
        with lock, open(work / "run.log", "a") as f:
            f.write(time.strftime("%H:%M:%S ") + msg + "\n")

    def run(cmd, logfile, sem):
        with sem:
            p = subprocess.run(cmd, cwd=ROOT, env=env, capture_output=True, text=True)
        with open(logfile, "a") as f:
            f.write(f"$ {' '.join(cmd[-4:])}\nexit {p.returncode}\n{p.stdout}\n{p.stderr[-3000:]}\n")
        return p

    def process(pr):
        slug = pr["slug"]
        out = pathlib.Path(pr["reuse"]) if pr.get("reuse") else work / "work" / slug
        stg = work / "stg" / slug
        logfile = work / "logs" / f"{slug}.log"
        logfile.parent.mkdir(exist_ok=True, parents=True)
        try:
            if not (out / "facts.json").exists():
                p = run(local_cmd + ["inputs", str(pr["weapon_id"]), pr["material"], str(out)], logfile, local)
                if p.returncode:
                    pr["state"] = "skipped" if "texture pages" in p.stderr else "failed"
                    pr["note"] = (p.stderr.strip().splitlines() or ["inputs failed"])[-1][:300]
                    save(), log(f"{slug} inputs {pr['state']}: {pr['note']}")
                    return
            if not (out / "plan.json").exists():
                for attempt in range(4):
                    if run(remote_cmd + ["ask", str(out)], logfile, remote).returncode == 0:
                        break
                    log(f"{slug} ask attempt {attempt + 1} failed")
                    time.sleep(30 * (attempt + 1))
                else:
                    pr["state"], pr["note"] = "failed", "ask failed"
                    save()
                    return
            pr["state"] = "asked"
            save()
            p = run(local_cmd + ["apply", str(out), str(stg), "--flat", "--no-glow", "--fill"], logfile, local)
            if p.returncode or not (stg / "applied.json").exists():
                pr["state"], pr["note"] = "failed", (p.stderr.strip().splitlines() or ["apply failed"])[-1][:300]
                save(), log(f"{slug} apply failed")
                return
            a = json.loads((stg / "applied.json").read_text())
            pr["checks"] = {"layers": [(l["name"], l.get("preset"), l["texels"], l.get("confidence"), l.get("source")) for l in a["layers"]],
                            "assigned": a["assigned_texels"], "model_texels": a["model_texels"], "unassigned_colours": a["colours_not_in_any_layer"],
                            "warnings": a["warnings"], "unclear": a["plan"].get("unclear", []), "maps": len(a["baked"]["maps"]), "entries": len(a["baked"]["entries"])}
            pr["state"] = "applied"
            save()
            (work / "sheets_pair").mkdir(exist_ok=True)
            p = run(local_cmd + ["sheet", str(stg), str(work / "sheets_pair" / f"{slug}.png")], logfile, local)
            pr["state"] = "done" if p.returncode == 0 else "applied"
            save(), log(f"{slug} {pr['state']}")
        except Exception as e:  # noqa: BLE001 (a pair that raises stays where it was; the next run takes it again)
            log(f"{slug} exception {e!r}")

    todo = [p for p in plan["pairs"] if p["state"] not in ("done", "skipped") and (not args.only or args.only in p["slug"])]
    if args.limit:
        todo = todo[:args.limit]
    log(f"start: {len(todo)} pairs")
    with cf.ThreadPoolExecutor(args.threads) as ex:
        list(ex.map(process, todo))
    log("finished")
    return 0


# ---------------------------------------------------------------------------------------------------------------- the game's palette keys

def cmd_keys(args):
    """The palette key of every pair as the game's own studio reports it (its picture palette: the game loads a weapon's palette itself, and the keys
    of rood-studio's native loader are other ones, so entries keyed by them would never match a weapon in the game): one game process, WORK/ingame_keys.json."""
    import tempfile
    sys.path.insert(0, str(TOOLS))
    sys.path.insert(0, str(ROOT / "pc/tests"))
    os.environ.update(ROOD_ARCH="64", ROOD_RENDERER=os.environ.get("ROOD_RENDERER", "vulkan"))
    import checkpoints
    work = pathlib.Path(args.work)
    plan = json.loads((work / "plan.json").read_text())["pairs"]
    out = work / "ingame_keys.json"
    keys = json.loads(out.read_text()) if out.exists() else {}
    tmp = pathlib.Path(tempfile.mkdtemp(prefix="keys-", dir=work))
    for d in ("m", "l"):
        (tmp / d).mkdir()
    (tmp / "uc.json").write_text('{"format":2,"entries":[]}')
    (tmp / "s.cfg").write_text("aspect 4:3\nui_menus 0\n")
    card = tmp / "c.mcd"
    from rood_rpc import save_copy  # noqa: E402
    save_copy(default_save(), card)
    env = {"ROOD_MATERIALS": str(tmp / "m"), "ROOD_MATERIAL_CATALOG_USER": str(tmp / "uc.json"), "ROOD_LIGHTS": str(tmp / "l"), "ROOD_STUDIO": str(tmp / "st.json"),
           "ROOD_SETTINGS": str(tmp / "s.cfg"), "ROOD_WINDOW": "640x480", "ROOD_GI": "0", "ROOD_PAINT_STACKS": str(tmp / "stacks"), "ROOD_SHIPPED_STACKS": str(tmp / "no-shipped-stacks")}
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=tmp / "game.log", extra_env=env)

    def studio(**kw):
        return game.call("studio", **kw)

    try:
        studio(action="enter")
        game.wait_presents(10)
        for pr in plan:
            if pr["slug"] in keys:
                continue
            studio(action="look", set="model.weapon_material", value=MATERIALS.index(pr["material"]) + 1)
            studio(action="summon", kind="weapon", id=pr["weapon_id"])
            found = None
            for _ in range(100):
                s = studio()
                if s.get("item") and s["item"]["id"] == pr["weapon_id"] and s.get("framed") and s.get("models"):
                    try:
                        scope = game.call("studio", action="layers", op="open")["layers"]["scope"]
                        found = {"model": s["item"]["key"], "palette": scope["picture_palette_key"]}
                        if found["palette"]:
                            break
                    except Exception:  # noqa: BLE001 (the stack opens when the model is built)
                        pass
                time.sleep(0.1)
            keys[pr["slug"]] = found
    finally:
        out.write_text(json.dumps(keys, indent=0))
        game.close()
        shutil.rmtree(tmp, ignore_errors=True)
    print(f"{len(keys)} pairs, {sum(1 for v in keys.values() if not v)} without a key -> {out}")
    return 0


# ---------------------------------------------------------------------------------------------------------------- ship

def map_bytes(path):
    """A map as a minimal single-channel PNG (the pixels only: no text chunks), or None when it is the default (no map: roughness 255, the rest 0)."""
    import io
    import numpy as np
    from PIL import Image
    a = np.array(Image.open(path).convert("L"))
    default = 255 if path.name == "roughness.png" else 0
    if (a == default).all():
        return None
    buf = io.BytesIO()
    Image.fromarray(a, "L").save(buf, "PNG", optimize=True, compress_level=9)
    return buf.getvalue()


def entry_line(e):
    """One catalog line for a baked entry: id, where, match, object and the fallback values (no name: the id says it)."""
    m = e["match"]
    out = {"id": e["id"], "where": WHERE, "match": {"key": m["key"], "size": m["size"], "clut": m["clut"]}, "object": e["object"]}
    for k in ("auto_height", "bump", "metal", "roughness", "specular"):
        if k in e:
            out[k] = e[k]
    return "    " + json.dumps(out, separators=(", ", ": "))


def stack_files(stacks_dir, palette):
    """The files of the one stack under `stacks_dir` as the game's studio will find it: keyed by the game's palette key `palette` (stack.json's palette_key; the
    standalone studio's differs), every plane a minimal PNG of the same pixels (the studio's own encoder stores them uncompressed: 30 files of 64 KB for a flat one)."""
    import io
    from PIL import Image
    folders = [d for d in stacks_dir.iterdir() if (d / "stack.json").exists()]
    assert len(folders) == 1, (stacks_dir, folders)
    out = {}
    for f in sorted(folders[0].iterdir()):
        if f.name == "stack.json":
            j = json.loads(f.read_text())
            j["palette_key"] = palette
            out[f.name] = (json.dumps(j, indent=1) + "\n").encode()
        elif f.suffix == ".png":
            im = Image.open(f)
            im.load()
            buf = io.BytesIO()
            Image.frombytes(im.mode, im.size, im.tobytes()).save(buf, "PNG", optimize=True, compress_level=9)
            out[f.name] = buf.getvalue()
        else:
            raise SystemExit(f"{f}: not a stack file")
    return out


PRIORITY = ["Bronze", "Iron", "Hagane", "Silver", "Damascus", "Wood", "Leather"]  # two materials of a weapon with one palette: the metal's look is kept


def cmd_ship(args):
    work = pathlib.Path(args.work)
    plan = json.loads((work / "plan.json").read_text())
    keys = json.loads((work / "ingame_keys.json").read_text())
    entries, maps, seen, skipped, unkeyed = [], {}, {}, [], []
    stacks = {}  # stack id -> {file name: bytes}
    for pr in sorted(plan["pairs"], key=lambda p: (p["weapon_id"], PRIORITY.index(p["material"]))):
        if pr["state"] != "done":
            continue
        game = keys.get(pr["slug"])
        stg = work / "stg" / pr["slug"]
        cat = json.loads((stg / "catalog.json").read_text())["entries"] if (stg / "catalog.json").exists() else []
        if not game or not cat or game["model"] != cat[0]["object"]["models"][0]:
            unkeyed.append(pr["slug"])
            continue
        for e in cat:
            old_folder = f"@m{e['object']['models'][0]}-c{e['match']['clut']}"
            clut = game["palette"]  # the key the game gives this palette, not rood-studio's
            e = {**e, "match": {**e["match"], "clut": clut}, "id": f"PT-{e['match']['key']}-m{e['object']['models'][0]}-c{clut}"}
            if e["id"] in seen:  # two game materials sharing a palette: the first pair's look
                skipped.append((pr["slug"], e["id"], seen[e["id"]]))
                continue
            seen[e["id"]] = pr["slug"]
            sid = f"{e['object']['models'][0]}-c{clut}"
            if sid not in stacks:
                stacks[sid] = stack_files(stg / "stacks", clut)
            entries.append((pr["weapon_id"], MATERIALS.index(pr["material"]), e))
            folder = f"@m{e['object']['models'][0]}-c{clut}"
            for name in ("metal", "roughness"):
                src = stg / "materials" / e["match"]["key"] / old_folder / f"{name}.png"
                if src.exists():
                    data = map_bytes(src)
                    if data is not None:
                        maps[SHIPPED / e["match"]["key"] / folder / f"{name}.png"] = data
    entries.sort(key=lambda t: (t[0], t[1], t[2]["id"]))
    # the maps: replace every previous weapon folder (an object folder of a shipped texture key) with these
    removed = 0
    for old in SHIPPED.glob("??????????/@m*"):
        for f in old.iterdir():
            f.unlink()
            removed += 1
        old.rmdir()
    for path, data in maps.items():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    shutil.rmtree(STACKS, ignore_errors=True)
    for sid, files in stacks.items():
        (STACKS / sid).mkdir(parents=True)
        for name, data in files.items():
            (STACKS / sid / name).write_bytes(data)
    # the catalog: the hand-made entries as they are, then ours one a line
    catalog = SHIPPED / "catalog.json"
    text = catalog.read_text()
    cut = text.find('    {"id": "PT-')
    head = text[:cut] if cut >= 0 else text[:text.rindex("\n  ]\n}")] + "\n"
    head = head.rstrip("\n")
    head = head if head.endswith(",") else head + ","
    body = ",\n".join(entry_line(e) for _, _, e in entries)
    catalog.write_text(head + "\n" + body + "\n  ]\n}\n")
    json.loads(catalog.read_text())
    size = sum(len(d) for d in maps.values())
    stack_size = sum(len(d) for f in stacks.values() for d in f.values())
    print(f"{len(stacks)} layer stacks ({sum(len(f) for f in stacks.values())} files, {stack_size} bytes)")
    print(f"{len(entries)} entries, {len(maps)} maps ({size} bytes; {removed} old maps replaced), {len(skipped)} entries of a shared palette left to the first pair, {len(unkeyed)} pairs without a game key {unkeyed[:5]}")
    return 0


# ---------------------------------------------------------------------------------------------------------------- regame

def cmd_regame(args):
    """Adds the entries and maps the GAME's studio makes and the shipped ones lack. rood-studio and the game cut some small textures of a model in other boxes (another
    size, so another content key), and a bake makes the boxes its process has seen drawn; so a shipped pair can lack a texture the game draws. Bake every shipped stack in
    the game (`shipped_stacks_test.py --all --out DIR`), then `regame DIR/work`: every entry of the game's bake (DIR/work/uc.json) the pair has not gets its entry and its
    maps (DIR/work/maps), written as `ship` writes them (a map that is the default is no file). What was shipped stays, its pixels the same (the test says so)."""
    work = pathlib.Path(args.work)
    baked = json.loads((work / "uc.json").read_text())["entries"]
    catalog = SHIPPED / "catalog.json"
    text = catalog.read_text()
    cut = text.find('    {"id": "PT-')
    head = text[:cut].rstrip("\n")
    old = [json.loads(line.strip().rstrip(",")) for line in text[cut:].splitlines() if line.strip().startswith('{"id": "PT-')]
    by_pair = {}
    for e in old:
        by_pair.setdefault((e["object"]["models"][0], e["match"]["clut"]), []).append(e)
    have = {e["id"] for e in old}
    added, maps = 0, {}
    for e in baked:
        pair = (e["object"]["models"][0], e["match"]["clut"])
        if pair not in by_pair or not e["id"].startswith("PT-") or e["id"] in have:
            continue
        by_pair[pair].append({**e, "where": WHERE})
        added += 1
        for name in ("metal", "roughness"):
            src = work / "maps" / e["match"]["key"] / f"@m{pair[0]}-c{pair[1]}" / f"{name}.png"
            if src.exists() and (data := map_bytes(src)) is not None:
                maps[SHIPPED / e["match"]["key"] / f"@m{pair[0]}-c{pair[1]}" / f"{name}.png"] = data
    for path, data in maps.items():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    head = head if head.endswith(",") else head + ","
    entries = [e for es in by_pair.values() for e in sorted(es, key=lambda e: e["id"])]
    catalog.write_text(head + "\n" + ",\n".join(entry_line(e) for e in entries) + "\n  ]\n}\n")
    json.loads(catalog.read_text())
    print(f"{len(by_pair)} pairs: {added} entries added ({len(old)} -> {len(entries)}), {len(maps)} maps ({sum(len(d) for d in maps.values())} bytes)")
    return 0


# ---------------------------------------------------------------------------------------------------------------- contact sheets

def cmd_contact(args):
    from PIL import Image, ImageDraw
    work = pathlib.Path(args.work)
    plan = json.loads((work / "plan.json").read_text())
    by_weapon = {}
    for pr in plan["pairs"]:
        if pr["state"] == "done":
            by_weapon.setdefault((pr["weapon_id"], pr["weapon"]), []).append(pr)
    out = work / "contact"
    out.mkdir(exist_ok=True)
    cell_w, cell_h = 500, 250
    weapons = sorted(by_weapon, key=lambda k: k[1])
    for n in range(0, len(weapons), args.per):
        group = weapons[n:n + args.per]
        rows = []
        for wid, name in group:
            prs = by_weapon[(wid, name)]
            cells = []
            for pr in prs:
                sheet = Image.open(work / "sheets_pair" / f"{pr['slug']}.png")
                # the sheet: a title, then four pictures of side (2000 - 20) / 4 (before / after front, before / after three quarter)
                side = (sheet.width - 20) // 4
                top = 44 + 22
                pic_front = sheet.crop((10 + side, top, 10 + 2 * side - 6, top + side - 6))
                pic_before = sheet.crop((10 + 2 * side, top, 10 + 3 * side - 6, top + side - 6))
                pic_after = sheet.crop((10 + 3 * side, top, 10 + 4 * side - 6, top + side - 6))
                cell = Image.new("RGB", (3 * 160, 160 + 20), (20, 20, 24))
                for k, pic in enumerate((pic_before, pic_after, pic_front)):
                    cell.paste(pic.resize((160, 160)), (k * 160, 20))
                ImageDraw.Draw(cell).text((4, 3), f"{name} / {pr['material']}   before | after | after front", fill=(255, 255, 255))
                cells.append(cell)
            rows.append(cells)
        width = max(len(r) for r in rows) * 480
        sheet = Image.new("RGB", (width, len(rows) * 180), (10, 10, 12))
        for y, cells in enumerate(rows):
            for x, c in enumerate(cells):
                sheet.paste(c, (x * 480, y * 180))
        target = out / f"contact_{n // args.per + 1:02d}.png"
        sheet.save(target)
        print(target, [g[1] for g in group])
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("table")
    p.set_defaults(fn=cmd_table)
    p = sub.add_parser("plan")
    p.add_argument("work")
    p.set_defaults(fn=cmd_plan)
    p = sub.add_parser("run")
    p.add_argument("work")
    p.add_argument("--only")
    p.add_argument("--limit", type=int)
    p.add_argument("--threads", type=int, default=12)
    p.add_argument("--studios", type=int, default=2, help="studio processes at once (the machine's, not Codex's, limit)")
    p.add_argument("--codex", type=int, default=8, help="codex exec calls at once")
    p.set_defaults(fn=cmd_run)
    p = sub.add_parser("keys")
    p.add_argument("work")
    p.set_defaults(fn=cmd_keys)
    p = sub.add_parser("regame")
    p.add_argument("work", help="DIR/work of a `shipped_stacks_test.py --all --out DIR` run")
    p.set_defaults(fn=cmd_regame)
    p = sub.add_parser("contact")
    p.add_argument("work")
    p.add_argument("--per", type=int, default=8)
    p.set_defaults(fn=cmd_contact)
    p = sub.add_parser("ship")
    p.add_argument("work")
    p.set_defaults(fn=cmd_ship)
    args = parser.parse_args()
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
