#!/usr/bin/env python3
"""Material layers for actors (characters and enemies), shipped as repo data: pc/docs/plans/2026-12-04-actor-materials.md.

    actor_materials.py stats PICK              the model's texture in rood-studio: each layer's rule, its texels and share of the model's texels (no maps written)
    actor_materials.py build PICK [--work DIR] make the picks' stack (a layer per rule of pc/assets/materials/actor-materials.json), bake it, stage the maps
    actor_materials.py ship [PICK ...]         copy the staged maps and entries of the built picks into pc/assets/materials (catalog.json, the key folders)

PICK is a name of actor-materials.json ("picks"), or `all`. A pick names an enemy (the studio's id), a palette to show (`material`: the ZUD's own when
absent) and layers; a layer is a rule over the texture's colours, as the studio draws them (hue in degrees, saturation and value 0..1, optionally boxes
of the texture page), a preset of paint-presets.json and a binding of material-detail.json. The rules are the ones the numbers of
pc/docs/plans/2026-12-04-actor-materials.md came from: no mask is painted by hand and none is read off a picture of the game.

What ships is a flat bake (every layer one value of roughness and metal, metal at or below the agent's cap of 0.4) plus the detail planes: no colour, no
texture and no glow ships, and the game's palette is never touched."""
import argparse
import colorsys
import json
import os
import pathlib
import shutil
import sys
import tempfile

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
TOOLS = ROOT / "pc/tools"
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(ROOT / "pc/tests"))
SHIPPED = ROOT / "pc/assets/materials"
SPEC = SHIPPED / "actor-materials.json"
WHERE = "actor_materials"
STACKS = ROOT / "pc/build/actor-materials-stacks"  # build: the stack of each pick, <pick>/ (the folder the studio keeps stacks in)
WORK = pathlib.Path(os.environ.get("ROOD_ACTOR_WORK", "/tmp/actor-materials"))
MAPS = ("metal", "roughness", "height", "detail", "detail_cover")


def load_spec():
    return json.loads(SPEC.read_text())


def hsv_of(rgba):
    """Hue (degrees), saturation, value of an (h, w, 4) page, vectorised."""
    rgb = rgba[..., :3].astype(float) / 255.0
    mx, mn = rgb.max(axis=2), rgb.min(axis=2)
    d = mx - mn
    h = np.zeros_like(mx)
    nz = d > 1e-9
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
    h = np.where(nz & (mx == r), ((g - b) / np.where(nz, d, 1)) % 6, h)
    h = np.where(nz & (mx == g), (b - r) / np.where(nz, d, 1) + 2, h)
    h = np.where(nz & (mx == b), (r - g) / np.where(nz, d, 1) + 4, h)
    return h * 60.0, np.where(mx > 0, d / np.where(mx > 0, mx, 1), 0), mx


def rule_mask(rule, hsv, shape):
    h, s, v = hsv
    ok = np.ones(shape, bool)
    for name, plane in (("sat", s), ("val", v)):
        if name in rule:
            lo, hi = rule[name]
            ok &= (plane >= lo) & (plane <= hi)
    if "hue" in rule:
        lo, hi = rule["hue"]
        ok &= ((h - lo) % 360 <= (hi - lo) % 360) if lo > hi else ((h >= lo) & (h <= hi))
    if "boxes" in rule:
        box = np.zeros(shape, bool)
        for x, y, w, hh in rule["boxes"]:
            box[y:y + hh, x:x + w] = True
        ok &= box
    return ok


def summon(s, pick):
    item = {"kind": "enemy", "id": pick["enemy"]}
    if pick.get("material") is not None:
        s.call(action="look", set="model.default_material", value=int(pick["material"]))
    s.call(action="summon", kind="enemy", id=pick["enemy"])
    import time
    for _ in range(300):
        st = s.call()
        if st.get("item") and st["item"]["id"] == pick["enemy"] and st.get("framed") and st.get("models"):
            break
        time.sleep(0.2)
    else:
        raise SystemExit("the enemy did not summon")
    last = ""
    for _ in range(100):
        try:
            return s.layers("open")["layers"], item
        except Exception as e:  # noqa: BLE001 (the stack opens when the model is built)
            last = str(e)
            time.sleep(0.2)
    raise SystemExit("the stack did not open: " + last)


def layer_masks(spec_layers, rgba, model_cover):
    hsv = hsv_of(rgba)
    taken = np.zeros(model_cover.shape, bool)
    out = []
    for layer in spec_layers:  # earlier layers win a texel two rules both reach
        m = rule_mask(layer["rule"], hsv, model_cover.shape) & model_cover & ~taken
        taken |= m
        out.append(m)
    return out


def session(work):
    import material_agent as ma
    shutil.rmtree(work, ignore_errors=True)
    return ma.Studio(work / "studio", stacks=work / "stacks", maps=work / "materials", catalog=work / "catalog.json")


def cmd_stats(args):
    import material_agent as ma
    spec = load_spec()
    for name in names(spec, args.pick):
        pick = spec["picks"][name]
        with session(WORK / "stats" / name) as s:
            info, _ = summon(s, pick)
            for p in range(len(info["pages"])):
                w, h = info["pages"][p]["w"], info["pages"][p]["h"]
                rgba = s.plane(p)
                tris, _poly = s.uv(p)
                cover = ma.covered(tris, w, h)
                masks = layer_masks(pick["layers"], rgba, cover)
                print(f"{name}: page {p} {w}x{h}, {int(cover.sum())} model texels")
                for layer, m in zip(pick["layers"], masks):
                    print(f"  {layer['name']:<14} {int(m.sum()):>6} texels  {100.0 * m.sum() / max(cover.sum(), 1):5.1f}%  preset {layer['preset']}, binding {layer['detail']}")
    return 0


def names(spec, which):
    if which == "all":
        return [k for k, v in spec["picks"].items() if not v.get("regression")]  # (a regression pick is for the smoke, not shipped)
    if which not in spec["picks"]:
        raise SystemExit(f"no pick {which!r}: {', '.join(spec['picks'])}")
    return [which]


def stack_up(s, pick, info, presets):
    """The pick's layers in the open studio session: a mask by rule for each, its preset (flat) and its binding."""
    import material_agent as ma
    masks_all = []
    for p in range(len(info["pages"])):
        w, h = info["pages"][p]["w"], info["pages"][p]["h"]
        rgba = s.plane(p)
        tris, _poly = s.uv(p)
        masks_all.append(layer_masks(pick["layers"], rgba, ma.covered(tris, w, h)))
    ids = ma.id_colours(len(pick["layers"]))
    for k, layer in enumerate(pick["layers"]):
        s.layers("add", name=layer["name"][:40])
        s.layers("set", layer=k, id_colour="#%02x%02x%02x" % ids[k])
        for p, masks in enumerate(masks_all):
            ys, xs = np.nonzero(masks[k])
            texels = [[int(x), int(y), 255] for x, y in zip(xs, ys)]
            for at in range(0, len(texels), 1500):  # (a reply carries the layers' summary: one line holds so much)
                s.layers("paint", layer=k, page=p, target="mask", texels=texels[at:at + 1500])
        ma.apply_values(s, k, layer["preset"], layer.get("values"), presets, [], layer["name"], flat=True)
        s.layers("set", layer=k, detail=layer["detail"])


def cmd_build(args):
    import material_agent as ma
    spec = load_spec()
    presets = {p["id"]: p for p in ma.preset_list()}
    for name in names(spec, args.pick):
        pick = spec["picks"][name]
        work = pathlib.Path(args.work) / name if args.work else WORK / "build" / name
        with session(work) as s:
            info, _ = summon(s, pick)
            stack_up(s, pick, info, presets)
            try:
                s.layers("bake")
            except s.rpc.RpcError as e:  # (the bake is done when its reply, with every layer's summary, is too long for a line)
                if "too big" not in str(e):
                    raise
            summary = {}
            scope = {}
            baked = {"maps": sorted(str(q.relative_to(work / "materials")) for q in (work / "materials").rglob("*.png")), "entries": []}
        kept = STACKS / name  # the stack the build made (an editable one: the layers' rules painted, presets and bindings set), kept for the shipped stacks
        shutil.rmtree(kept, ignore_errors=True)
        if (work / "stacks").is_dir():
            shutil.copytree(work / "stacks", kept)
        stage = work / "result.json"
        stage.write_text(json.dumps({"pick": name, "enemy": pick["enemy"], "baked": baked, "scope": scope, "model_key": summary.get("model_key")}, indent=1))
        print(f"{name}: {len(baked['maps'])} maps, {len(baked['entries'])} entries -> {work}; stack in {kept}")
    return 0


def map_bytes(path, default):
    """A map as a minimal single-channel PNG, or None when it is its default (no map: roughness 255, the rest 0)."""
    import io
    from PIL import Image
    a = np.array(Image.open(path).convert("L"))
    if (a == default).all():
        return None
    buf = io.BytesIO()
    Image.fromarray(a, "L").save(buf, "PNG", optimize=True, compress_level=9)
    return buf.getvalue()


def entry_line(e):
    m = e["match"]
    out = {"id": e["id"], "where": WHERE, "match": {k: m[k] for k in ("key", "size", "clut") if k in m}, "object": e["object"]}
    for k in ("auto_height", "bump", "metal", "roughness", "specular"):
        if k in e:
            out[k] = e[k]
    return "    " + json.dumps(out, separators=(", ", ": "))


def cmd_ship(args):
    spec = load_spec()
    entries, maps = [], {}
    for name in names(spec, args.pick or "all"):
        work = pathlib.Path(args.work) / name if args.work else WORK / "build" / name
        if not (work / "result.json").exists():
            raise SystemExit(f"{name}: not built ({work})")
        cat = json.loads((work / "catalog.json").read_text())["entries"]
        for e in cat:
            folder = f"@m{e['object']['models'][0]}" + (f"-c{e['match']['clut']}" if e["match"].get("clut") else "")
            entries.append(e)
            for mname in MAPS:
                src = work / "materials" / e["match"]["key"] / folder / f"{mname}.png"
                if src.exists():
                    data = map_bytes(src, 255 if mname == "roughness" else 0)
                    if data is not None:
                        maps[SHIPPED / e["match"]["key"] / folder / f"{mname}.png"] = data
    # the previous actor entries (and their folders) are replaced, whole; the weapons' and the hand-made ones are kept
    catalog = SHIPPED / "catalog.json"
    text = catalog.read_text()
    lines = text.split("\n")
    kept = [ln for ln in lines if f'"where": "{WHERE}"' not in ln]
    cut = max(i for i, ln in enumerate(kept) if ln.strip().startswith("{")) + 1  # after the last entry
    for path, data in maps.items():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    body = ",\n".join(entry_line(e) for e in entries)
    last = kept[cut - 1].rstrip().rstrip(",")
    kept[cut - 1] = last + ","
    kept.insert(cut, body)
    catalog.write_text("\n".join(kept))
    json.loads(catalog.read_text())
    print(f"{len(entries)} entries, {len(maps)} maps ({sum(len(d) for d in maps.values())} bytes) into {SHIPPED}")
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for n, f in (("stats", cmd_stats), ("build", cmd_build)):
        p = sub.add_parser(n)
        p.add_argument("pick")
        p.add_argument("--work")
        p.set_defaults(fn=f)
    p = sub.add_parser("ship")
    p.add_argument("pick", nargs="?")
    p.add_argument("--work")
    p.set_defaults(fn=cmd_ship)
    args = ap.parse_args(argv)
    os.environ.setdefault("ROOD_ARCH", "64")
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
