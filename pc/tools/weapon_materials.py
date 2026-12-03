#!/usr/bin/env python3
"""The shipped weapon materials: every weapon blade and shield in every game material it comes in, laid out by Codex through
pc/tools/material_agent.py and shipped as catalog entries and derived metal and roughness maps (pc/docs/Material_Agent.md, "Shipped").

    weapon_materials.py plan WORK                 list the weapons (rood-studio) and write WORK/plan.json: one pair for each weapon and game material
    weapon_materials.py run WORK [--only TEXT]    inputs, ask (Codex, in parallel), apply --flat --no-glow --fill, sheet for every pair not done; stops and resumes
    weapon_materials.py contact WORK [--per N]    contact sheets (before / after, N weapons each) into WORK/contact/
    weapon_materials.py keys WORK                 the palette key the GAME gives each pair (one game, its studio; ingame_keys.json): the standalone studio's differ
    weapon_materials.py ship WORK                 writes the baked entries and maps of the done pairs into pc/assets/materials (catalog.json and the
                                                  <texture key>/@m<model key>-c<palette key>/{metal,roughness}.png folders), replacing the previous ones

What ships is a flat bake: every layer's metal and roughness are one value (the preset's, capped at max_metal, or a hint's), so a map holds a layer's mask
times a value and never the texture's brightness (a preset's `vary` would; `apply --flat` takes it away). No colour, no texture and no glow ships.
Pairs are by weapon kind (bladed weapons metal only; hafted weapons, staves, polearms and bows Wood too; shields all seven): the repo holds no table of
which material an item comes in.
"""
import argparse
import concurrent.futures as cf
import json
import os
import pathlib
import re
import subprocess
import sys
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
TOOLS = ROOT / "pc/tools"
TOOL = TOOLS / "material_agent.py"
MATERIALS = ["Wood", "Leather", "Bronze", "Iron", "Hagane", "Silver", "Damascus"]
SHIPPED = ROOT / "pc/assets/materials"
WHERE = "weapon_materials"  # the `where` of every shipped entry: how ship finds its own again
CORES = os.environ.get("ROOD_AGENT_CORES", "10-13")
# Blades of these weapons are wood-handled kinds (maces and clubs, staves, polearms, bows and crossbows): Wood is one of their materials.
HAFTED = {"Footman's Mace", "Ball Mace", "Goblin Club", "Spiked Club", "Morning Star", "War Hammer", "War Maul", "Mjolnir", "Sabre Mace", "Langdebeve",
          "Bec de Corbin", "Hand of Light", "Balbriggan", "Double Blade", "Bishop's Crosier", "Clergy Rod", "Shamanic Staff", "Summoner Baton",
          "Wizard Staff", "Sage's Cane", "Awl Pike", "Boar Spear", "Bardysh", "Brandestoc", "Corcesca", "Fauchard", "Glaive", "Guisarme", "Halberd",
          "Pole Axe", "Sabre Halberd", "Spear", "Trident", "Voulge", "Scorpion", "Arbalest", "Cranequin", "Gastraph Bow", "Light Crossbow",
          "Lug Crossbow", "Siege Bow", "Target Bow", "Windlass"}


def materials_of(name, group):
    if group == "shield":
        return list(MATERIALS)
    return (["Wood"] if name in HAFTED else []) + ["Bronze", "Iron", "Hagane", "Silver", "Damascus"]


def slug_of(name, weapon_id, material):
    return re.sub(r"[^a-z0-9]+", "_", f"{name}_{weapon_id}_{material}".lower()).strip("_")


def environment():
    return dict(os.environ, ROOD_ARCH="64", ROOD_AGENT_HINTS_USER=os.environ.get("ROOD_AGENT_HINTS_USER", "/nonexistent"),
                ROOD_AGENT_SETTLE=os.environ.get("ROOD_AGENT_SETTLE", "0.4"))


# ---------------------------------------------------------------------------------------------------------------- plan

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
    pairs = []
    for it in sorted(items, key=lambda i: (i["group"] != "shield", i["name"], i["id"])):
        for m in materials_of(it["name"], it["group"]):
            slug = slug_of(it["name"], it["id"], m)
            pairs.append(known.get(slug) or {"slug": slug, "weapon": it["name"], "weapon_id": it["id"], "file": it["file"], "group": it["group"],
                                             "material": m, "reuse": None, "state": "todo"})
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
    env = environment()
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
    import shutil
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
    shutil.copyfile(ROOT / "pc/build/test-card1.mcd", card)
    env = {"ROOD_MATERIALS": str(tmp / "m"), "ROOD_MATERIAL_CATALOG_USER": str(tmp / "uc.json"), "ROOD_LIGHTS": str(tmp / "l"), "ROOD_STUDIO": str(tmp / "st.json"),
           "ROOD_SETTINGS": str(tmp / "s.cfg"), "ROOD_WINDOW": "640x480", "ROOD_GI": "0", "ROOD_PAINT_STACKS": str(tmp / "stacks")}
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


PRIORITY = ["Bronze", "Iron", "Hagane", "Silver", "Damascus", "Wood", "Leather"]  # two materials of a weapon with one palette: the metal's look is kept


def cmd_ship(args):
    work = pathlib.Path(args.work)
    plan = json.loads((work / "plan.json").read_text())
    keys = json.loads((work / "ingame_keys.json").read_text())
    entries, maps, seen, skipped, unkeyed = [], {}, {}, [], []
    for pr in sorted(plan["pairs"], key=lambda p: (p["weapon_id"], PRIORITY.index(p["material"]))):
        if pr["state"] != "done":
            continue
        game = keys.get(pr["slug"])
        stg = work / "stg" / pr["slug"]
        cat = json.loads((stg / "catalog.json").read_text())["entries"]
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
    print(f"{len(entries)} entries, {len(maps)} maps ({size} bytes; {removed} old maps replaced), {len(skipped)} entries of a shared palette left to the first pair, {len(unkeyed)} pairs without a game key {unkeyed[:5]}")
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
