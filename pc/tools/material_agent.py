#!/usr/bin/env python3
"""AI-assisted material layers for weapons in rood-studio (a trial: pc/docs/Material_Agent.md).

    material_agent.py inputs WEAPON MATERIAL OUT/        pictures and facts of one weapon in one game material
    material_agent.py ask OUT/ [--model M]               codex exec reads them and writes OUT/plan.json
    material_agent.py apply OUT/ STAGING/ [--max-metal M] [--flat] builds the plan's layers in a staging tree and bakes them (Codex layers capped at max_metal)
    material_agent.py sheet STAGING/ OUT.png [OUT/...]   before / after contact sheet, each layer's reasons under it
    material_agent.py hints [WEAPON [MATERIAL]]          dry run: the merged hints (no studio, no Codex) for a weapon file id (OBJ/61.WEP) or name, in a material

Hints (pc/assets/materials/agent-hints.json, the user's pc/user/materials/agent-hints.json over it, `--hints FILE` in place of both) say what the
model cannot read from 16-colour art: notes for the prompt, explicit layers (a mask by the studio's own selection, a preset, channel values) applied on
top of Codex's, and locks. See pc/docs/Material_Agent.md.

WEAPON is a catalog id or a name ("Arbalest", "90"), MATERIAL a game material ("Bronze", "Iron", "Hagane", or its number). Every run launches
rood-studio headless with temporary trees (the stacks, the maps, the user catalog, the lights, the studio overlay): the real pc/user is never read
or written. The model is Codex's (`codex exec`, read-only sandbox: it runs nothing and edits nothing), nothing else is called.

The mask maths is plain Python (no studio, no Codex) so tests can reach it: `covered` (the texels the model's triangles cover), `islands` (connected
triangles), `layer_mask` (union of the colours, inside the islands asked for, minus the islands excluded)."""
import argparse
import base64
import colorsys
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import time

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
TOOLS = ROOT / "pc/tools"
SCHEMA = TOOLS / "material_agent_schema.json"
PROMPT = TOOLS / "material_agent_prompt.md"
PRESETS = ROOT / "pc/assets/materials/paint-presets.json"
HINTS = ROOT / "pc/assets/materials/agent-hints.json"
# The model the trial asked for (gpt-6.2-sol) is not in this account's Codex catalog ("not supported when using Codex with a ChatGPT account"): the closest
# model it lists. --model names another.
DEFAULT_MODEL = "gpt-6.1-sol"
EFFORT = "medium"
SIZE = 512  # the side of a picture sent to Codex
SETTLE = float(os.environ.get("ROOD_AGENT_SETTLE", "1.2"))  # seconds the studio's picture settles before a shot (the camera moves wait half as long again)
CAMERA_WAIT = SETTLE * 0.4
# The game's material names by number (the weapon file's palette table, pc/src/rood_studio.c material_palette).
MATERIALS = ["Wood", "Leather", "Bronze", "Iron", "Hagane", "Silver", "Damascus"]
# (name, camera yaw, elevation): the studio's yaw 90 is where the camera first looks from.
VIEWS = [("front", 90, 12), ("back", 270, 12), ("left", 0, 12), ("right", 180, 12), ("three_quarter", 135, 28)]


# ---------------------------------------------------------------------------------------------------------------- mask maths (pure)

SAMPLES = ((0.5, 0.5), (0.2, 0.2), (0.8, 0.2), (0.2, 0.8), (0.8, 0.8))


def covered(tris, width, height):
    """A boolean page (height x width): the texels a triangle (u0, v0, u1, v1, u2, v2 in texels) touches (any of five sample points of the texel inside it,
    so a sliver or a half-covered texel on an edge counts: the game samples nearest and a triangle's border texels show)."""
    page = np.zeros((height, width), bool)
    for t in tris:
        xs, ys = t[0::2], t[1::2]
        x0, x1 = max(int(np.floor(min(xs))) - 1, 0), min(int(np.ceil(max(xs))) + 1, width)
        y0, y1 = max(int(np.floor(min(ys))) - 1, 0), min(int(np.ceil(max(ys))) + 1, height)
        if x0 >= x1 or y0 >= y1:
            continue
        d = (ys[1] - ys[2]) * (xs[0] - xs[2]) + (xs[2] - xs[1]) * (ys[0] - ys[2])
        if abs(d) < 1e-9:  # no area
            continue
        hit = np.zeros((y1 - y0, x1 - x0), bool)
        for ox, oy in SAMPLES:
            gx, gy = np.meshgrid(np.arange(x0, x1) + ox, np.arange(y0, y1) + oy)
            a = ((ys[1] - ys[2]) * (gx - xs[2]) + (xs[2] - xs[1]) * (gy - ys[2])) / d
            b = ((ys[2] - ys[0]) * (gx - xs[2]) + (xs[0] - xs[2]) * (gy - ys[2])) / d
            hit |= (a >= -1e-6) & (b >= -1e-6) & (1 - a - b >= -1e-6)
        page[y0:y1, x0:x1] |= hit
    return page


def islands(tris, places=2):
    """The model's triangles joined by a shared edge (two corners with the same u, v, to `places` decimals): a list of lists of triangle indices, the
    largest island first (so island 1 is the biggest)."""
    parent = list(range(len(tris)))

    def find(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    seen = {}
    for i, t in enumerate(tris):
        pts = [(round(t[0], places), round(t[1], places)), (round(t[2], places), round(t[3], places)), (round(t[4], places), round(t[5], places))]
        for a, b in ((0, 1), (1, 2), (2, 0)):
            edge = tuple(sorted((pts[a], pts[b])))
            if edge[0] == edge[1]:
                continue
            if edge in seen:
                parent[find(i)] = find(seen[edge])
            else:
                seen[edge] = i
    groups = {}
    for i in range(len(tris)):
        groups.setdefault(find(i), []).append(i)
    return sorted(groups.values(), key=lambda g: (-len(g), g[0]))


def island_masks(tris, groups, width, height):
    """One boolean page per island (in `groups` order; islands that overlap on the page both hold the shared texels)."""
    return [covered([tris[i] for i in group], width, height) for group in groups]


def colour_map(rgba, cover):
    """(a page of colour numbers 1.. (0: not an opaque covered texel), the colours as (r, g, b) in number order: the most used colour is 1)."""
    opaque = (rgba[..., 3] == 255) & cover
    flat = rgba[..., :3].astype(np.int64)
    key = (flat[..., 0] << 16) | (flat[..., 1] << 8) | flat[..., 2]
    values, counts = np.unique(key[opaque], return_counts=True)
    order = np.argsort(-counts, kind="stable")
    numbers = np.zeros(key.shape, np.int32)
    colours = []
    for n, k in enumerate(order, 1):
        v = int(values[k])
        numbers[opaque & (key == v)] = n
        colours.append((v >> 16, (v >> 8) & 255, v & 255))
    return numbers, colours


def layer_mask(layer, numbers, masks):
    """A layer's mask (boolean page): the texels of its colours (numbers 1..), inside the islands of only_islands when given (numbers 1..: an index
    into `masks`), outside those of minus_islands. Numbers that name nothing are ignored."""
    mask = np.isin(numbers, [int(c) for c in layer.get("colours") or []]) & (numbers > 0)

    def union(which):
        out = np.zeros(numbers.shape, bool)
        for n in which or []:
            if 1 <= int(n) <= len(masks):
                out |= masks[int(n) - 1]
        return out

    if layer.get("only_islands"):
        mask &= union(layer["only_islands"])
    if layer.get("minus_islands"):
        mask &= ~union(layer["minus_islands"])
    return mask


def id_colours(count):
    """`count` flat colours that tell apart (hues spread by the golden ratio, value and saturation alternating), never grey."""
    out = []
    for i in range(count):
        h = (i * 0.61803398875) % 1.0
        s = (0.95, 0.65, 0.85)[i % 3]
        v = (1.0, 0.85, 0.7)[(i // 3) % 3]
        r, g, b = colorsys.hsv_to_rgb(h, s, v)
        out.append((int(r * 255), int(g * 255), int(b * 255)))
    return out


# ---------------------------------------------------------------------------------------------------------------- the studio

sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(ROOT / "pc/tests"))


def ppm_array(path):
    data = pathlib.Path(path).read_bytes()
    parts, at = [], 0
    while len(parts) < 4:
        while data[at:at + 1].isspace():
            at += 1
        end = at
        while not data[end:end + 1].isspace():
            end += 1
        parts.append(data[at:end])
        at = end
    w, h = int(parts[1]), int(parts[2])
    return np.frombuffer(data[at + 1:], np.uint8)[:w * h * 3].reshape(h, w, 3)


class Studio:
    """rood-studio headless with temporary trees under `work` (never the real pc/user): the stacks, the maps, the user catalog, the lights, the studio's
    overlay. `stacks`, `maps` and `catalog` may name trees of the caller's (the staging)."""

    def __init__(self, work, stacks=None, maps=None, catalog=None, binary=None):
        os.environ.setdefault("ROOD_ARCH", "64")
        import rood_rpc
        self.rpc = rood_rpc
        self.work = pathlib.Path(work)
        self.work.mkdir(parents=True, exist_ok=True)
        self.stacks = pathlib.Path(stacks or self.work / "stacks")
        self.maps = pathlib.Path(maps or self.work / "materials")
        self.catalog = pathlib.Path(catalog or self.work / "catalog.json")
        for d in (self.stacks, self.maps, self.work / "lights"):
            d.mkdir(parents=True, exist_ok=True)
        (self.work / "settings.cfg").write_text("aspect 4:3\nui_menus 0\nlight_animation 0\ndust 0\naa off\nskip_intro 1\n")
        self.binary = pathlib.Path(binary or os.environ.get("ROOD_STUDIO_BINARY") or rood_rpc.BUILD / "rood-studio")
        self.game = None

    def start(self):
        w = self.work
        env = {"ROOD_WINDOW": "1280x720", "ROOD_SETTINGS": str(w / "settings.cfg"), "ROOD_GI": "0", "ROOD_STUDIO": str(w / "studio.json"),
               "ROOD_CARD1": str(w / "no-card.mcd"), "ROOD_PAINT_STACKS": str(self.stacks), "ROOD_SHIPPED_STACKS": str(w / "no-shipped-stacks"), "ROOD_MATERIALS": str(self.maps),
               "ROOD_MATERIAL_CATALOG_USER": str(self.catalog), "ROOD_LIGHTS": str(w / "lights"),
               "ROOD_PAINT_PRESETS_USER": str(w / "no-user-presets.json"), "ROOD_MODEL_ALIASES": str(w / "no-aliases.json"),
               "ROOD_STUDIO_NAMES": str(w / "no-names.json")}
        self.rpc.BINARY = self.binary
        self.game = self.rpc.Game.launch(fast=True, log=w / "app.log", extra_env=env)
        self.game.wait_presents(10)
        self.call(action="animation", play=False)
        return self

    def close(self):
        if self.game:
            self.game.close()
            self.game = None

    def __enter__(self):
        return self.start()

    def __exit__(self, *exc):
        self.close()

    def call(self, **kw):
        return self.game.call("studio", **kw)

    def layers(self, op, **kw):
        return self.call(action="layers", op=op, **kw)

    def weapons(self):
        return self.call(action="list", kind="weapon")["items"]

    def find_weapon(self, which):
        items = self.weapons()
        for it in items:
            if str(it["id"]) == str(which):
                return it
        for it in items:
            if it["name"].lower() == str(which).lower():
                return it
        raise SystemExit(f"no weapon {which!r} in the catalog")

    def summon(self, item, material, open_stack=True):
        """The weapon in a game material (0..15, the file's palette it takes), framed, its stack open (open_stack); returns the open reply's layers summary."""
        self.call(action="look", set="model.weapon_material", value=int(material))
        self.call(action="summon", kind="weapon", id=item["id"])
        for _ in range(200):
            st = self.call()
            if st.get("item") and st["item"]["id"] == item["id"] and st["framed"] and st.get("models"):
                break
            time.sleep(0.2)
        else:
            raise SystemExit("the weapon did not summon")
        if not open_stack:
            return None
        last = ""
        for _ in range(100):
            try:
                return self.layers("open")["layers"]
            except Exception as e:  # noqa: BLE001 (the stack opens when the model is built)
                last = str(e)
                time.sleep(0.2)
        raise SystemExit("the stack did not open: " + last)

    def plane(self, page, target="texture", **kw):
        """A whole page's plane as an array: texture is (h, w, 4) r, g, b, a; a mask or attribute plane is (h, w)."""
        info = self.layers("get")["layers"]["pages"][page]
        w, h = info["w"], info["h"]
        block = 64
        out = None
        for y in range(0, h, block):
            for x in range(0, w, block):
                bw, bh = min(block, w - x), min(block, h - y)
                p = self.layers("get_plane", target=target, page=page, rect=[x, y, bw, bh], **kw)["plane"]
                a = np.frombuffer(base64.b64decode(p["data"]), np.uint8)
                a = a.reshape(p["h"], p["w"], -1) if a.size == p["h"] * p["w"] * 4 else a.reshape(p["h"], p["w"])
                if out is None:
                    out = np.zeros((h, w) + a.shape[2:], np.uint8)
                out[y:y + p["h"], x:x + p["w"]] = a
        return out

    def uv(self, page):
        """(the model's triangles on a page as [u0, v0, u1, v1, u2, v2] in texels, each one's polygon id)."""
        r = self.layers("uv_tris", page=page)
        flat = [float(v) for v in r["tris"]]
        return [flat[i:i + 6] for i in range(0, len(flat) - 5, 6)], list(r.get("polygons") or [])

    def shot(self, name=None):
        """The model's picture between the side columns, as an array (the picture settles first)."""
        time.sleep(SETTLE)
        p = self.work / "shot.ppm"
        p.unlink(missing_ok=True)
        self.game.call("present_dump", path=str(p))
        self.rpc.wait_for_file(p, 30)
        a = ppm_array(p)
        p.unlink()
        cols = self.call()["app"]
        h, w = a.shape[:2]
        return a[:, int(cols["left"]["px"]) + 4:int(w - cols["right"]["px"]) - 4].copy()


# ---------------------------------------------------------------------------------------------------------------- pictures

def font(size):
    from PIL import ImageFont
    try:
        return ImageFont.load_default(size=size)
    except TypeError:
        return ImageFont.load_default()


def parse_material(text):
    """(the studio's material number, its name): a game material by name or by its number 1..7 (the game's: material - 1 is the letter's place)."""
    text = str(text).strip()
    names = {n.lower(): i + 1 for i, n in enumerate(MATERIALS)}
    if text.lower() in names:
        number = names[text.lower()]
    else:
        number = int(text)
    return number, MATERIALS[number - 1] if 1 <= number <= len(MATERIALS) else f"material {number}"


def page_box(rgba, margin=2):
    """(x0, y0, x1, y1) of the texels of the page's textures (opaque or clear), with a margin: a page is mostly empty."""
    used = rgba[..., 3] > 0
    ys, xs = np.nonzero(used.any(axis=1))[0], np.nonzero(used.any(axis=0))[0]
    if not len(ys):
        return 0, 0, rgba.shape[1], rgba.shape[0]
    h, w = rgba.shape[:2]
    return max(int(xs.min()) - margin, 0), max(int(ys.min()) - margin, 0), min(int(xs.max()) + 1 + margin, w), min(int(ys.max()) + 1 + margin, h)


def page_scale(box, width=1024):
    return max(1, min(16, width // max(box[2] - box[0], 1)))


def texture_picture(rgba, cover, numbers, colours, counts, box):
    
    """The page enlarged with nearest filtering (clear texels a checker, texels no triangle uses dimmed), and a legend: swatch, number, RGB, texel count."""
    from PIL import Image, ImageDraw
    scale = page_scale(box)
    x0, y0, x1, y1 = box
    rgba, cover = rgba[y0:y1, x0:x1], cover[y0:y1, x0:x1]
    h, w = rgba.shape[:2]
    img = np.zeros((h, w, 3), np.uint8)
    img[...] = (30, 30, 36)
    opaque = rgba[..., 3] == 255
    clear = rgba[..., 3] == 1
    img[opaque] = rgba[..., :3][opaque]
    img[opaque & ~cover] = (img[opaque & ~cover] * 0.35).astype(np.uint8)
    big = np.kron(img, np.ones((scale, scale, 1), np.uint8))
    yy, xx = np.mgrid[0:h * scale, 0:w * scale]
    checker = ((yy // (2 * scale) + xx // (2 * scale)) % 2 == 0)
    cl = np.kron(clear, np.ones((scale, scale), bool))
    big[cl & checker] = (122, 122, 126)
    big[cl & ~checker] = (84, 84, 88)
    row, legend_w = 22, 360
    height = max(h * scale, row * (len(colours) + 2))
    out = Image.new("RGB", (w * scale + legend_w, height), (20, 20, 24))
    out.paste(Image.fromarray(big), (0, 0))
    d = ImageDraw.Draw(out)
    f = font(15)
    x0 = w * scale + 10
    d.text((x0, 2), "colour   RGB            texels", fill=(220, 220, 220), font=f)
    for n, (c, k) in enumerate(zip(colours, counts), 1):
        y = row * n + 4
        d.rectangle([x0, y, x0 + 28, y + 16], fill=tuple(c), outline=(200, 200, 200))
        d.text((x0 + 36, y), f"{n:>2}", fill=(255, 255, 255), font=f)
        d.text((x0 + 70, y), f"{c[0]:3d},{c[1]:3d},{c[2]:3d}", fill=(210, 210, 210), font=f)
        d.text((x0 + 220, y), f"{k}", fill=(210, 210, 210), font=f)
    return out


def islands_picture(rgba, cover, tris, groups, masks, palette, box):
    """The page enlarged, each island's border drawn in its colour and its number at the middle of its texels."""
    from PIL import Image, ImageDraw
    scale = page_scale(box)
    x0, y0, x1, y1 = box
    rgba = rgba[y0:y1, x0:x1]
    h, w = rgba.shape[:2]
    img = np.zeros((h, w, 3), np.uint8)
    img[...] = (30, 30, 36)
    opaque = rgba[..., 3] == 255
    img[opaque] = (rgba[..., :3][opaque] * 0.45).astype(np.uint8)
    out = Image.fromarray(np.kron(img, np.ones((scale, scale, 1), np.uint8)))
    d = ImageDraw.Draw(out)
    f = font(22)
    for n, group in enumerate(groups, 1):
        colour = palette[n - 1]
        edges = {}
        for i in group:
            t = tris[i]
            pts = [(round(t[0], 2), round(t[1], 2)), (round(t[2], 2), round(t[3], 2)), (round(t[4], 2), round(t[5], 2))]
            for a, b in ((0, 1), (1, 2), (2, 0)):
                e = tuple(sorted((pts[a], pts[b])))
                edges[e] = edges.get(e, 0) + 1
        for (p, q), count in edges.items():
            if count == 1:
                d.line([(p[0] - x0) * scale, (p[1] - y0) * scale, (q[0] - x0) * scale, (q[1] - y0) * scale], fill=colour, width=2)
    for n, mask in enumerate(masks, 1):
        ys, xs = np.nonzero(mask[y0:y1, x0:x1])
        if len(xs):
            d.text((float(np.median(xs)) * scale, float(np.median(ys)) * scale), str(n), fill=(255, 255, 255), font=f, anchor="mm", stroke_width=3, stroke_fill=(0, 0, 0))
    return out


def legend_strip(entries, width, columns):
    """A strip of cells (ID swatch, optional true-colour swatch, number) under a picture: entries are (number, id_rgb, true_rgb or None)."""
    from PIL import Image, ImageDraw
    row = 22
    rows = (len(entries) + columns - 1) // columns
    out = Image.new("RGB", (width, row * rows + 6), (20, 20, 24))
    d = ImageDraw.Draw(out)
    f = font(15)
    cell = width // columns
    for k, (n, idc, true) in enumerate(entries):
        x, y = (k % columns) * cell + 4, (k // columns) * row + 4
        d.rectangle([x, y, x + 15, y + 15], fill=tuple(idc), outline=(230, 230, 230))
        if true is not None:
            d.rectangle([x + 18, y, x + 33, y + 15], fill=tuple(true), outline=(120, 120, 120))
        d.text((x + (38 if true is not None else 21), y), str(n), fill=(255, 255, 255), font=f)
    return out


def crop_to(a, box, size=SIZE):
    from PIL import Image
    x0, y0, x1, y1 = box
    return Image.fromarray(a[y0:y1, x0:x1]).resize((size, size), Image.LANCZOS if (x1 - x0) > size else Image.NEAREST)


def model_box(a, grow=1.18):
    """(the square (x0, y0, x1, y1) around the model's pixels (not the black backdrop) of a picture, the model's bounding box); None without a model."""
    d = a.max(axis=2) > 14
    d[:, :24] = False  # (the columns' edge buttons over the picture's sides)
    d[:, -24:] = False
    ys, xs = np.nonzero(d.any(axis=1))[0], np.nonzero(d.any(axis=0))[0]
    if not len(ys) or not len(xs):
        return None, None
    bbox = (int(xs.min()), int(ys.min()), int(xs.max()) + 1, int(ys.max()) + 1)
    cx, cy = (bbox[0] + bbox[2]) / 2, (bbox[1] + bbox[3]) / 2
    side = max(bbox[2] - bbox[0], bbox[3] - bbox[1], 40) * grow
    h, w = a.shape[:2]
    side = min(side, w, h)
    x0 = int(min(max(cx - side / 2, 0), w - side))
    y0 = int(min(max(cy - side / 2, 0), h - side))
    return (x0, y0, x0 + int(side), y0 + int(side)), bbox


def preset_list():
    return json.loads(PRESETS.read_text())["presets"]


# ---------------------------------------------------------------------------------------------------------------- hints

def hints_paths(override=None):
    """(the hint files in merge order): the shipped one and the user's (pc/user/materials/agent-hints.json, $ROOD_AGENT_HINTS_USER), or `override` alone."""
    if override:
        return [pathlib.Path(override)]
    return [HINTS, pathlib.Path(os.environ.get("ROOD_AGENT_HINTS_USER") or ROOT / "pc/user/materials/agent-hints.json")]


def hint_setting(paths, name, default=None):
    """A top-level setting of the hint files (as max_metal): the last file that sets it wins, else `default`."""
    value = default
    for path in paths:
        path = pathlib.Path(path)
        if path.exists():
            data = json.loads(path.read_text())
            if data.get(name) is not None:
                value = data[name]
    return value


def cap_metal(layer, presets, cap):
    """A Codex layer's values with its metal lowered to `cap` (its own value, else its preset's); (values, True when lowered). None: no cap."""
    values = dict(layer.get("values") or {})
    if cap is None:
        return values, False
    metal = values.get("metal")
    if metal is None:
        metal = (presets.get(layer.get("preset")) or {}).get("metal")
    if metal is None or float(metal) <= float(cap):
        return values, False
    values["metal"] = float(cap)
    return values, True


def merge_entry(base, over):
    """One weapon's entry with the later file's over the earlier's: `name` and `notes` replaced when given, `lock` joined, `layers` by name (the same name
    replaces, a layer with "disabled": true is dropped, a new name is added after); an entry with "disabled": true is dropped by the caller."""
    out = dict(base)
    for k in ("name", "notes", "disabled"):
        if k in over:
            out[k] = over[k]
    out["lock"] = list(dict.fromkeys(list(base.get("lock") or []) + list(over.get("lock") or [])))
    layers = [dict(l) for l in base.get("layers") or []]
    for l in over.get("layers") or []:
        for i, old in enumerate(layers):
            if old.get("name") == l.get("name"):
                layers[i] = dict(l)
                break
        else:
            layers.append(dict(l))
    out["layers"] = [l for l in layers if not l.get("disabled")]
    return out


def load_hints(paths):
    """{file id: entry} from the files in order, merged per entry (a missing file is none)."""
    entries = {}
    for path in paths:
        path = pathlib.Path(path)
        if not path.exists():
            continue
        data = json.loads(path.read_text())
        for e in data.get("weapons") or []:
            key = e["id"]
            entries[key] = merge_entry(entries[key], e) if key in entries else merge_entry({}, e)
    return {k: v for k, v in entries.items() if not v.get("disabled")}


def find_hint(entries, which):
    """The entry for a file id ("OBJ/61.WEP", case-insensitive) or, failing that, its display name; None when there is none."""
    w = str(which).strip().lower()
    for k, e in entries.items():
        if k.lower() == w:
            return k, e
    for k, e in entries.items():
        if str(e.get("name", "")).lower() == w:
            return k, e
    return None, None


def material_key(text):
    """A game material's studio number from a name or a number (the same names the command line takes)."""
    return parse_material(str(text))[0]


def resolve_hints(entry, number):
    """The entry as it applies to one game material: the layers whose `materials` (names or numbers; none means every one) name it, each with `values`
    overlaid by `by_material[material]`. Returns {name, notes, lock, layers} or None for no entry."""
    if not entry:
        return None
    layers = []
    for l in entry.get("layers") or []:
        if l.get("materials") and number not in {material_key(m) for m in l["materials"]}:
            continue
        values = dict(l.get("values") or {})
        r = {k: v for k, v in l.items() if k not in ("by_material", "materials", "disabled")}
        for k, v in (l.get("by_material") or {}).items():
            if material_key(k) == number:  # a preset id and/or value overrides for this game material
                v = dict(v)
                if "preset" in v:
                    r["preset"] = v.pop("preset")
                values.update(v)
        r["values"] = values or None
        layers.append(r)
    return {"name": entry.get("name"), "notes": entry.get("notes") or "", "lock": list(entry.get("lock") or []), "layers": layers}


def hints_prompt(resolved, masks_info=None):
    """The prompt's hint section for a weapon: the notes, the layers already decided (by name, material, texels and the colour numbers they hold: so the model
    does not make them again) and what it must not override; an empty string when there is nothing."""
    if not resolved or not (resolved["notes"] or resolved["layers"] or resolved["lock"] or resolved.get("steer")):
        return ""
    lines = ["", "Hints from the people who maintain this tool, who know this weapon (they are right where they contradict the pictures):"]
    steer = resolved.get("steer") or {}
    if steer:
        lines.append("Game material steer (main parts): " + ", ".join(steer.get("main_presets") or []))
        lines.append(steer.get("material_notes") or "")
        lines.append("Optional part finishes: " + ", ".join(steer.get("part_presets") or []))
        lines.append(steer.get("notes") or "")
    if resolved["notes"]:
        lines.append(resolved["notes"].strip())
    if resolved["layers"]:
        lines.append("These layers are already decided and will be applied after yours, on top of them; do not make layers for the same parts (leave the colours they use out of "
                     "your layers, or list the rest): ")
        for l in resolved["layers"]:
            info = (masks_info or {}).get(l["name"]) or {}
            what = f"{l['name']}: preset {l.get('preset') or 'none'}"
            if l.get("values"):
                what += ", values " + json.dumps(l["values"], separators=(",", ":"))
            if info.get("colours"):
                what += f", on colour numbers {info['colours']} ({info.get('texels', 0)} texels, the colours' shares of the weapon's texels in the page: {info.get('share', '')})"
            elif info.get("texels") is not None:
                what += f", {info['texels']} texels"
            if l.get("about"):
                what += f" - {l['about']}"
            lines.append("- " + what)
    if resolved["lock"]:
        lines.append("Do not override or re-describe: " + "; ".join(resolved["lock"]) + ".")
    return "\n".join(lines) + "\n"


def steered_hints(entry, number, paths):
    """Weapon decisions plus global notes/per-material steering, including weapons with no entry.

    Later files replace each material's steer independently (names and numbers are equivalent).
    No masks or value overrides are generated by a steer.
    """
    steer = {}
    for path in paths:
        path = pathlib.Path(path)
        if not path.exists():
            continue
        data = json.loads(path.read_text())
        for key in ("notes", "part_presets"):
            if key in data:
                steer[key] = data[key]
        for material, value in (data.get("by_material") or {}).items():
            if material_key(material) == number:
                steer["main_presets"] = list(value.get("main_presets") or [])
                steer["material_notes"] = value.get("notes") or ""
    resolved = resolve_hints(entry, number)
    if steer:
        resolved = resolved or {"name": None, "notes": "", "lock": [], "layers": []}
        resolved["steer"] = steer
    return resolved


def drop_locked(layers, lock):
    """(the plan's layers whose name holds none of the lock words (case-insensitive), the names dropped)."""
    words = [w.lower() for w in lock if w.strip()]
    kept, dropped = [], []
    for l in layers:
        (dropped if any(w in l["name"].lower() for w in words) else kept).append(l)
    return kept, [l["name"] for l in dropped]


def stack_order(plan_layers, hint_layers):
    """Every layer in the order they are made, bottom first: Codex's, then the hints' (on top, so they win where they paint)."""
    return [("codex", l) for l in plan_layers] + [("hint", l) for l in hint_layers]


def selection_list(layer):
    """A hint layer's `select` (or `subtract`) as plain selections: `colours` [[r, g, b], ...] expands to a colour selection each."""
    out = []
    for sel in layer:
        if "colours" in sel:
            base = {k: v for k, v in sel.items() if k != "colours"}
            out += [{**base, "by": "colour", "colour": c} for c in sel["colours"]]
        else:
            out.append(sel)
    return out


def seed_texel(rgba, cover, colour):
    """(x, y) of the first model texel of the page (reading order) with exactly this opaque colour, or None."""
    m = cover & (rgba[..., 3] == 255) & np.all(rgba[..., :3] == np.array(colour, np.uint8), axis=2)
    ys, xs = np.nonzero(m)
    return (int(xs[0]), int(ys[0])) if len(xs) else None


def select_mask(s, scratch, selections, rgba, cover, warnings, name):
    """The union of the selections (dicts; anything else is skipped) as a boolean page mask, by the studio's own methods: each is a fill into the scratch layer (the studio holds the
    mask maths: colour with its tolerance and Contiguous, island, polygon, region, rectangle, the whole page) and the mask is read back once."""
    painted = 0
    for sel in selection_list(selections):
        by = sel.get("by", "colour")
        kw = dict(layer=scratch, page=0, target="mask")
        if by == "all":
            pass
        elif by == "rect":
            kw["rect"] = [int(v) for v in sel["rect"]]
        else:
            at = sel.get("at")
            if by == "colour" and sel.get("colour") is not None:
                at = seed_texel(rgba, cover, sel["colour"])
                if at is None:
                    warnings.append(f"hint layer {name!r}: no texel of colour {sel['colour']} on the model (in the palette the colours are read in)")
                    continue
            if at is None:
                warnings.append(f"hint layer {name!r}: a {by} selection needs `at`" + (" or `colour`" if by == "colour" else ""))
                continue
            kw.update(by=by, at=[int(at[0]), int(at[1])])
            if by == "colour":
                kw["colour_tolerance"] = int(sel.get("colour_tolerance", 0))
                kw["contiguous"] = bool(sel.get("contiguous", False))
            elif by == "region":
                kw["tolerance"] = int(sel.get("tolerance", 0))
        s.layers("fill", **kw)
        painted += 1
    return (s.plane(0, target="mask", layer=scratch) > 0) if painted else np.zeros(rgba.shape[:2], bool)


def hint_masks(s, item, number, layers, warnings):
    """(the masks of the resolved hint layers in the studio's page, in order, and the page's texture in the target palette): each layer's selections are made in
    the palette named by its `select_material` (a weapon's palettes share their texels' places and differ in colour: a colour is read where it is told, the
    result is painted in every palette), `subtract` taken off. The studio ends on `number` with the stack as it began (empty)."""
    masks, minus = {}, {}
    by_ref = {}
    for i, l in enumerate(layers):
        by_ref.setdefault(material_key(l["select_material"]) if l.get("select_material") is not None else number, []).append(i)
    for ref, idx in sorted(by_ref.items(), key=lambda kv: kv[0] == number):  # the target palette last: the studio stays on it
        s.summon(item, ref)
        rgba = s.plane(0)
        tris, _ = s.uv(0)
        cover = covered(tris, rgba.shape[1], rgba.shape[0])
        for i in idx:
            l = layers[i]
            start = len(s.layers("get")["layers"]["layers"])
            s.layers("add", name="hint selection")
            s.layers("add", name="hint subtract")
            try:
                masks[i] = select_mask(s, start, l.get("select") or [], rgba, cover, warnings, l["name"]) & cover & (rgba[..., 3] == 255)
                minus[i] = select_mask(s, start + 1, [x for x in l.get("subtract") or [] if isinstance(x, dict)], rgba, cover, warnings, l["name"])
            finally:
                s.layers("delete", layer=start + 1)
                s.layers("delete", layer=start)
    names = {l["name"]: i for i, l in enumerate(layers)}
    out = []
    for i, l in enumerate(layers):  # a `subtract` entry that is a string names another hint layer: that layer's selection comes off this one
        m = masks[i] & ~minus[i]
        for x in l.get("subtract") or []:
            if isinstance(x, str) and x in names:
                m = m & ~masks[names[x]]
        out.append(m)
    return out


def mask_info(layers, masks, numbers, counts):
    """{layer name: {texels, colours (numbers holding most of the layer's texels), share}} for the prompt, from the numbered colours of the page."""
    info = {}
    for l, m in zip(layers, masks):
        total = int(m.sum())
        hold = [(n, int(((numbers == n) & m).sum())) for n in range(1, len(counts) + 1)]
        hold = [(n, c) for n, c in hold if c and c * 2 >= counts[n - 1]]  # the colours mostly inside the layer
        info[l["name"]] = {"texels": total, "colours": [n for n, _ in hold], "share": ", ".join(f"{n}: {c}/{counts[n - 1]}" for n, c in hold)}
    return info


def apply_values(s, k, preset, values, presets, warnings, name, flat=False):
    """A layer's preset then its value overrides, as a plan's layer takes them. A preset's metal and roughness vary by the texture (a range on the layer);
    a value the plan or the hints give is meant as that value, so it takes the attribute's range away: explicit values stay flat, a preset alone varies."""
    if preset and preset not in presets:
        warnings.append(f"layer {name!r}: no preset {preset!r}")
        preset = None
    if preset:
        s.layers("preset", layer=k, id=preset)
    values = values or {}
    if flat and preset:  # the shipped form: no variation by the texture's brightness, so no map carries the art's luminance
        for attr in ("metal", "roughness"):
            base = presets[preset].get(attr)
            if values.get(attr) is None and base is not None:
                s.layers("set", layer=k, attr=attr, flat=float(base), range=None)
        s.layers("set", layer=k, vary=0, noise=0)
    for attr in ("metal", "roughness", "emissive"):
        if values.get(attr) is not None:
            s.layers("set", layer=k, attr=attr, flat=float(values[attr]), range=None)
    if values.get("emissive_rgb") is not None:
        s.layers("set", layer=k, emissive_rgb=[float(c) for c in values["emissive_rgb"]])
    return preset


def cmd_hints(args):
    """Dry run: the merged hints, as they would apply (no studio, no Codex). WEAPON is a file id or a hint entry's name; none lists every entry."""
    paths = hints_paths(args.hints)
    entries = load_hints(paths)
    if not args.weapon:
        for k, e in entries.items():
            print(f"{k}  {e.get('name', '')}: {len(e.get('layers') or [])} layers, {len(e.get('lock') or [])} locks" + (", notes" if e.get("notes") else ""))
        return 0
    key, entry = find_hint(entries, args.weapon)
    if not entry and not args.material:
        print(f"no hints for {args.weapon!r} (files: {', '.join(str(p) for p in hints_paths(args.hints))})")
        return 0
    if args.material:
        number, mname = parse_material(args.material)
        resolved = steered_hints(entry, number, paths)
        print(f"{key or args.weapon} / {mname}")
        print(json.dumps(resolved, indent=1))
        print("--- prompt section")
        print(hints_prompt(resolved))
    else:
        print(key)
        print(json.dumps(entry, indent=1))
    return 0


# ---------------------------------------------------------------------------------------------------------------- inputs

def cmd_inputs(args):
    from PIL import Image
    number, mname = parse_material(args.material)
    out = pathlib.Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    work = out / "_studio"
    with Studio(work, binary=args.binary) as s:
        item = s.find_weapon(args.weapon)
        info = s.summon(item, number)
        pages = info["pages"]
        if len(pages) != 1:
            raise SystemExit(f"{item['name']} has {len(pages)} texture pages: this trial handles one")
        w, h = pages[0]["w"], pages[0]["h"]
        rgba = s.plane(0)
        tris, polys = s.uv(0)
        cover = covered(tris, w, h)
        model_texels = cover & (rgba[..., 3] == 255)
        numbers, colours = colour_map(rgba, cover)
        groups = islands(tris)
        masks = island_masks(tris, groups, w, h)
        counts = [int((numbers == n).sum()) for n in range(1, len(colours) + 1)]
        # ---- the hints for this weapon: their masks by the studio's own selections (the studio ends on this palette, its stack empty)
        _, entry = find_hint(load_hints(hints_paths(args.hints)), item.get("file") or "")
        resolved = steered_hints(entry, number, hints_paths(args.hints))
        hint_warnings = []
        hmasks = []
        if resolved and resolved["layers"]:
            hmasks = hint_masks(s, item, number, resolved["layers"], hint_warnings)
            for wmsg in hint_warnings:
                print("warning: " + wmsg, file=sys.stderr)
            info_by_name = mask_info(resolved["layers"], hmasks, numbers, counts)
            for l in resolved["layers"]:
                l["texels"] = info_by_name[l["name"]]["texels"]
            resolved["prompt"] = hints_prompt(resolved, info_by_name)
            resolved["warnings"] = hint_warnings
        elif resolved:
            resolved["prompt"] = hints_prompt(resolved)
        (out / "hints.json").write_text(json.dumps(resolved, indent=1))
        colour_ids = id_colours(len(colours))
        island_ids = id_colours(len(groups))
        np.savez_compressed(out / "data.npz", rgba=rgba, tris=np.array(tris, np.float32), polys=np.array(polys, np.int32), numbers=numbers,
                            island_masks=np.array(masks, bool), colours=np.array(colours, np.uint8),
                            hint_masks=np.array(hmasks, bool).reshape((len(hmasks), h, w)))
        # ---- the page
        used = page_box(rgba)
        texture_picture(rgba, cover, numbers, colours, counts, used).save(out / "texture.png")
        islands_picture(rgba, cover, tris, groups, masks, island_ids, used).save(out / "islands.png")
        # ---- the model, lit, from five sides
        s.call(action="look", name="strips")
        s.call(action="backdrop", mode="solid", preset="black")
        s.layers("view", view="model", show="lit")
        frames = {}
        for name, yaw, elevation in VIEWS:
            s.call(action="camera", frame=True)  # (the fit first: it also puts the yaw back to the default)
            s.call(action="camera", yaw=yaw, elevation=elevation, zoom=1)
            time.sleep(CAMERA_WAIT)
            a0 = s.shot()
            box, bbox = model_box(a0)
            if box is None:
                raise SystemExit(f"the {name} picture of the weapon is empty")
            va = a0.shape
            # zoom so the model fills ~80% of the picture's smaller side, kept inside the picture
            side = max(bbox[2] - bbox[0], bbox[3] - bbox[1])
            zoom = 0.8 * min(va[0], va[1]) / side
            cx, cy = (bbox[0] + bbox[2]) / 2 - va[1] / 2, (bbox[1] + bbox[3]) / 2 - va[0] / 2
            half = max(bbox[2] - bbox[0], bbox[3] - bbox[1]) / 2
            fit = min(((va[1] / 2 - 30) / (abs(cx) + (bbox[2] - bbox[0]) / 2)), ((va[0] / 2 - 10) / (abs(cy) + (bbox[3] - bbox[1]) / 2)))
            zoom = max(1.0, min(zoom, fit, 6.0))
            for _ in range(6):  # (a long weapon can leave the picture at the fitted zoom: back off until it is in)
                s.call(action="camera", zoom=zoom)
                time.sleep(CAMERA_WAIT)
                a = s.shot()
                box, _ = model_box(a)
                if box is not None:
                    break
                zoom = max(zoom * 0.75, 0.2)
            else:
                raise SystemExit(f"the {name} picture of the weapon is empty at every zoom")
            frames[name] = (yaw, elevation, zoom, box)
            crop_to(a, box).save(out / f"lit_{name}.png")
        # ---- the flat ID colours: a layer for each colour (its texels), then for each island
        def id_views(prefix, masks_ids, entries):
            for k, (mask, idc) in enumerate(masks_ids):
                s.layers("add", name=f"{prefix}{k + 1}")
                s.layers("set", layer=k, id_colour="#%02x%02x%02x" % tuple(idc))
                ys, xs = np.nonzero(mask)
                s.layers("paint", layer=k, page=0, target="mask", texels=[[int(x), int(y), 255] for x, y in zip(xs, ys)])
            s.layers("view", view="model", show="id")
            for name, (yaw, elevation, zoom, box) in frames.items():
                s.call(action="camera", yaw=yaw, elevation=elevation, zoom=zoom)
                time.sleep(CAMERA_WAIT)
                pic = crop_to(s.shot(), box)
                strip = legend_strip(entries, SIZE, 6 if entries[0][2] is not None else 8)
                sheet = Image.new("RGB", (SIZE, SIZE + strip.height))
                sheet.paste(pic, (0, 0))
                sheet.paste(strip, (0, SIZE))
                sheet.save(out / f"{prefix}_{name}.png")
            s.layers("view", show="lit")
            for k in range(len(masks_ids) - 1, -1, -1):
                s.layers("delete", layer=k)

        id_views("colours", [(numbers == n, colour_ids[n - 1]) for n in range(1, len(colours) + 1)],
                 [(n, colour_ids[n - 1], colours[n - 1]) for n in range(1, len(colours) + 1)])
        id_views("islands", [(m, island_ids[n]) for n, m in enumerate(masks)], [(n + 1, island_ids[n], None) for n in range(len(masks))])
    (out / "frames.json").write_text(json.dumps({k: {"yaw": v[0], "elevation": v[1], "zoom": v[2], "box": list(v[3])} for k, v in frames.items()}, indent=1))
    # ---- the facts
    facts = {
        "weapon": item["name"], "id": item["id"], "file": item.get("file"), "group": item.get("group"),
        "material": {"studio_number": number, "name": mname}, "texture_key": pages[0]["texture_key"], "page_label": pages[0]["label"], "page": {"width": w, "height": h, "used_box_x0_y0_x1_y1": list(used)},
        "model_texels": int(model_texels.sum()),
        "colours": [{"n": n, "rgb": list(map(int, c)), "hex": "#%02x%02x%02x" % tuple(c), "texels": counts[n - 1],
                     "islands": [i + 1 for i, m in enumerate(masks) if (m & (numbers == n)).any()]} for n, c in enumerate(colours, 1)],
        "islands": [{"n": n, "triangles": len(g), "texels": int(m.sum()),
                     "colours": [{"n": c, "texels": int((m & (numbers == c)).sum())} for c in range(1, len(colours) + 1) if (m & (numbers == c)).any()]}
                    for n, (g, m) in enumerate(zip(groups, masks), 1)],
        "presets": [{k: v for k, v in p.items() if k not in ("colour", "notes", "name") or k == "notes"} for p in preset_list()],
        "images": image_list(out),
    }
    (out / "facts.json").write_text(json.dumps(facts, indent=1))
    print(f"{item['name']} / {mname}: {len(colours)} colours, {len(groups)} islands, {len(facts['images'])} pictures -> {out}")
    return 0


def image_list(out):
    """(the pictures in the order Codex gets them, each with what it shows)."""
    pics = [("texture.png", "the texture page enlarged x4 (checker: clear texels, dimmed: texels no triangle of the model uses); legend at the right: swatch, colour number, RGB, texel count"),
            ("islands.png", "the same page with each UV island outlined in its own colour and numbered (islands are the model's connected triangles)")]
    for kind, text in (("lit", "lit on the product-photo look (dark surround, four softboxes)"),
                       ("colours", "flat ID colours: every numbered texture colour is one flat colour; the legend under the picture gives ID swatch, the true colour's swatch and its number"),
                       ("islands", "flat ID colours: every UV island is one flat colour; the legend under the picture gives ID swatch and island number")):
        for name, yaw, elevation in VIEWS:
            pics.append((f"{kind}_{name}.png", f"{name.replace('_', ' ')} view, {text}"))
    return [{"file": f, "shows": t} for f, t in pics if (out / f).exists()]


# ---------------------------------------------------------------------------------------------------------------- ask

def cmd_ask(args):
    out = pathlib.Path(args.out)
    facts = json.loads((out / "facts.json").read_text())
    images = facts["images"]
    listing = "\n".join(f"{i}. {im['file']}: {im['shows']}" for i, im in enumerate(images, 1))
    compact = {k: facts[k] for k in ("colours", "islands", "presets", "page")}
    hints = json.loads((out / "hints.json").read_text()) if (out / "hints.json").exists() else None
    prompt = PROMPT.read_text().format(weapon=facts["weapon"], group=facts.get("group") or "weapon", material=facts["material"]["name"], images=listing,
                                       facts=json.dumps(compact, separators=(",", ":")), hints=(hints or {}).get("prompt") or "")
    (out / "prompt.txt").write_text(prompt)
    raw = out / "plan_raw.json"
    raw.unlink(missing_ok=True)
    cmd = ["codex", "exec", "-", "-m", args.model, "-c", f"model_reasoning_effort={args.effort}", "-s", "read-only", "--skip-git-repo-check", "--ephemeral", "-C", str(out),
           "--output-schema", str(SCHEMA), "-o", str(raw)]
    for im in images:
        cmd += ["-i", str(out / im["file"])]
    started = time.time()
    proc = subprocess.run(cmd, input=prompt, capture_output=True, text=True, timeout=args.timeout)
    seconds = time.time() - started
    (out / "codex_log.txt").write_text(f"exit {proc.returncode}\n--- stdout\n{proc.stdout}\n--- stderr\n{proc.stderr}\n")
    if proc.returncode != 0 or not raw.exists():
        print(f"codex exec failed (exit {proc.returncode}) after {seconds:.0f} s; see {out / 'codex_log.txt'}\n{proc.stderr[-2000:]}", file=sys.stderr)
        return 1
    plan = json.loads(raw.read_text())
    (out / "plan.json").write_text(json.dumps(plan, indent=1))
    (out / "codex_seconds.txt").write_text(f"{seconds:.1f}\n")
    print(f"{facts['weapon']} / {facts['material']['name']}: {len(plan['layers'])} layers, {len(plan['unclear'])} unclear, codex {seconds:.0f} s")
    return 0


# ---------------------------------------------------------------------------------------------------------------- apply

def cmd_apply(args):
    out, staging = pathlib.Path(args.out), pathlib.Path(args.staging)
    facts = json.loads((out / "facts.json").read_text())
    plan = json.loads((out / "plan.json").read_text())
    data = np.load(out / "data.npz")
    rgba, numbers, masks = data["rgba"], data["numbers"], list(data["island_masks"])
    presets = {p["id"]: p for p in preset_list()}
    number = facts["material"]["studio_number"]
    warnings = []
    shutil_rmtree(staging)
    staging.mkdir(parents=True)
    with Studio(staging / "_studio", stacks=staging / "stacks", maps=staging / "materials", catalog=staging / "catalog.json", binary=args.binary) as s:
        item = s.find_weapon(facts["id"])
        s.summon(item, number)
        now = s.plane(0)
        if not np.array_equal(now, rgba):
            raise SystemExit("the page's texture is not the one the plan was made for (the pictures are of another build or material)")
        hints = json.loads((out / "hints.json").read_text()) if (out / "hints.json").exists() else None
        hint_layers = (hints or {}).get("layers") or []
        hmasks = list(data["hint_masks"]) if "hint_masks" in data else []
        if len(hmasks) != len(hint_layers):
            raise SystemExit("hints.json and data.npz disagree: run inputs again")
        plan_layers, dropped = drop_locked(plan["layers"], (hints or {}).get("lock") or [])
        warnings += [f"layer {n!r} of the plan dropped: it names a locked part" for n in dropped]
        warnings += (hints or {}).get("warnings") or []
        ordered = stack_order(plan_layers, hint_layers)
        ids = id_colours(max(len(ordered), 1))
        report = []
        hint_iter = iter(hmasks)
        cap = args.max_metal if args.max_metal is not None else hint_setting(hints_paths(args.hints), "max_metal")
        plan_masks = []
        fills = {}
        if args.fill:
            taken = {n for n in range(1, len(facts["colours"]) + 1) if hmasks and ((numbers == n) & np.any(hmasks, axis=0)).sum() * 2 >= (numbers == n).sum()}
            fills = fill_assignments(facts, plan_layers, taken)
            if fills:
                warnings.append(f"colours {sorted(fills)} were in no layer: each joined the layer of its nearest colour")
        for k, (source, layer) in enumerate(ordered):
            if source == "codex":
                mask = layer_mask(layer, numbers, masks)
                for n, at in fills.items():
                    if at == k:
                        mask = mask | (numbers == n)
                plan_masks.append(mask)
            else:
                mask = next(hint_iter)
            s.layers("add", name=layer["name"][:40] or f"layer {k + 1}")
            s.layers("set", layer=k, id_colour="#%02x%02x%02x" % ids[k])
            ys, xs = np.nonzero(mask)
            if len(xs):
                s.layers("paint", layer=k, page=0, target="mask", texels=[[int(x), int(y), 255] for x, y in zip(xs, ys)])
            else:
                warnings.append(f"layer {layer['name']!r}: an empty mask")
            values = layer.get("values") or {}
            capped = False
            if source == "codex":  # (hint layers set their own values: not capped)
                values, capped = cap_metal(layer, presets, cap)
                if args.no_glow and (values.get("emissive") or 0) > 0:  # a glow is a design decision: only the hints give one
                    warnings.append(f"layer {layer['name']!r}: Codex's glow (emissive {values['emissive']}) dropped")
                    values = {**values, "emissive": None, "emissive_rgb": None}
            preset = apply_values(s, k, layer.get("preset"), values, presets, warnings, layer["name"], flat=args.flat)
            report.append({"name": layer["name"], "source": source, "texels": int(mask.sum()), "preset": preset, "values": values or None, "metal_capped": cap if capped else None, "confidence": layer.get("confidence"),
                           "detail": layer if source == "codex" else {k: v for k, v in layer.items() if k != "texels"}})
        baked = s.layers("bake")["baked"]
        summary = s.layers("get")["layers"]
    assigned = np.zeros(numbers.shape, bool)
    for m in plan_masks + hmasks:
        assigned |= m
    model_texels = int((numbers > 0).sum())
    listed = sorted({int(c) for layer in plan_layers for c in layer.get("colours") or []} | set(fills)
                    | {n for n in range(1, len(facts["colours"]) + 1) if hmasks and ((numbers == n) & np.any(hmasks, axis=0)).sum() * 2 >= (numbers == n).sum()})
    missing = [n for n in range(1, len(facts["colours"]) + 1) if n not in listed]
    result = {"weapon": facts["weapon"], "id": facts["id"], "material": facts["material"], "source": str(out), "layers": report, "warnings": warnings,
              "model_texels": model_texels, "assigned_texels": int((assigned & (numbers > 0)).sum()), "colours_not_in_any_layer": missing,
              "baked": baked, "plan": plan}
    (staging / "applied.json").write_text(json.dumps(result, indent=1))
    print(f"{facts['weapon']} / {facts['material']['name']}: {len(report)} layers baked, {result['assigned_texels']} of {model_texels} model texels assigned"
          + (f", {len(warnings)} warnings" if warnings else "") + f" -> {staging}")
    return 0


def fill_assignments(facts, plan_layers, hint_taken):
    """{colour number: index of the plan layer it joins} for the colours no layer holds (Codex lists the dark and the odd shades under `unclear`): each joins
    the layer holding the nearest colour (RGB) among those it shares an island with, else among all. Colours a hint layer holds are not touched."""
    colours = facts["colours"]
    held = {}
    for i, l in enumerate(plan_layers):
        for c in l.get("colours") or []:
            held.setdefault(int(c), i)
    out = {}
    for c in colours:
        n = c["n"]
        if n in held or n in hint_taken:
            continue
        same = [o for o in colours if o["n"] in held and set(o["islands"]) & set(c["islands"])] or [o for o in colours if o["n"] in held]
        if not same:
            continue
        best = min(same, key=lambda o: sum((a - b) ** 2 for a, b in zip(o["rgb"], c["rgb"])))
        out[n] = held[best["n"]]
    return out


def shutil_rmtree(path):
    import shutil
    shutil.rmtree(path, ignore_errors=True)


# ---------------------------------------------------------------------------------------------------------------- sheet

SHEET_VIEWS = ("front", "three_quarter")


def render_views(staging, source, item, number, baked, binary):
    """The weapon lit on the strips look from the sheet's two angles, as the pictures `inputs` framed: without any stack or catalog entry (baked False) or with
    the staging's baked maps and catalog (and an empty stacks tree, so the look is the baked one alone)."""
    frames = json.loads((source / "frames.json").read_text())
    tag = "after" if baked else "before"
    work = staging / f"_sheet_{tag}"
    shutil_rmtree(work)
    pics = {}
    kw = dict(stacks=work / "no-stacks", maps=staging / "materials", catalog=staging / "catalog.json") if baked else dict(stacks=work / "stacks", maps=work / "materials", catalog=work / "catalog.json")
    with Studio(work, binary=binary, **kw) as s:
        s.summon(item, number, open_stack=False)
        s.call(action="look", name="strips")  # the look's own dark surround, not a black backdrop: polished metal needs something to mirror
        for name in SHEET_VIEWS:
            f = frames[name]
            s.call(action="camera", frame=True)
            s.call(action="camera", yaw=f["yaw"], elevation=f["elevation"], zoom=f["zoom"])
            time.sleep(CAMERA_WAIT)
            pics[name] = crop_to(s.shot(), tuple(f["box"]))
    return pics


def plain(text):
    """Text the sheet's font can draw: dashes and quotes as ASCII, anything else outside Latin-1 a question mark."""
    for a, b in (("\u2013", "-"), ("\u2014", "-"), ("\u2018", "'"), ("\u2019", "'"), ("\u201c", '"'), ("\u201d", '"'), ("\u2192", "->")):
        text = text.replace(a, b)
    return "".join(c if ord(c) < 256 else "?" for c in text)


def wrap(text, f, width, draw):
    text = plain(text)
    lines, line = [], ""
    for word in text.split():
        trial = (line + " " + word).strip()
        if draw.textlength(trial, font=f) > width and line:
            lines.append(line)
            line = word
        else:
            line = trial
    if line:
        lines.append(line)
    return lines


def sheet_block(staging, binary, width):
    """One weapon/material's block: before and after on two angles, then each layer and Codex's unclear notes."""
    from PIL import Image, ImageDraw
    applied = json.loads((staging / "applied.json").read_text())
    source = pathlib.Path(applied["source"])
    facts = json.loads((source / "facts.json").read_text())
    s_item = None
    with Studio(staging / "_sheet_find", binary=binary) as s:
        s_item = s.find_weapon(facts["id"])
    before = render_views(staging, source, s_item, facts["material"]["studio_number"], False, binary)
    after = render_views(staging, source, s_item, facts["material"]["studio_number"], True, binary)
    side = (width - 20) // 4
    seconds = (source / "codex_seconds.txt").read_text().strip() if (source / "codex_seconds.txt").exists() else "?"
    f_title, f, f_small = font(26), font(17), font(15)
    scratch = ImageDraw.Draw(Image.new("RGB", (10, 10)))
    plan = applied["plan"]
    rows = []
    for rep in applied["layers"]:
        layer, vals = rep["detail"], rep.get("values") or {}
        over = ", ".join(f"{k} {v}" for k, v in vals.items() if v is not None)
        if rep.get("source") == "hint":
            head = f"{plain(layer['name'])}   [hint]   preset: {rep.get('preset') or 'none'}" + (f"   values: {over}" if over else "")
            rows.append((head, wrap(f"{rep['texels']} texels. " + (layer.get("about") or ""), f_small, width - 40, scratch)))
            continue
        head = f"{plain(layer['name'])}   [{layer['confidence']}]   preset: {layer.get('preset') or 'none'}" + (f"   overrides: {over}" if over else "") \
            + (f"   (metal capped at {rep['metal_capped']})" if rep.get("metal_capped") is not None else "")
        detail = f"colours {layer.get('colours')}" + (f", only islands {layer['only_islands']}" if layer.get("only_islands") else "") + \
                 (f", minus islands {layer['minus_islands']}" if layer.get("minus_islands") else "") + f", {rep['texels']} texels"
        rows.append((head, wrap(detail, f_small, width - 40, scratch) + wrap(layer["reason"], f_small, width - 40, scratch)))
    notes = [("Unclear (Codex)", wrap("; ".join(plan["unclear"]) or "nothing", f_small, width - 40, scratch))]
    if plan.get("notes"):
        notes.append(("Notes (Codex)", wrap(plan["notes"], f_small, width - 40, scratch)))
    if applied["warnings"]:
        notes.append(("Warnings", wrap("; ".join(applied["warnings"]), f_small, width - 40, scratch)))
    if applied["colours_not_in_any_layer"]:
        notes.append(("Colours in no layer", [str(applied["colours_not_in_any_layer"])]))
    text_h = sum(28 + 19 * len(lines) for _, lines in rows + notes) + 20
    block = Image.new("RGB", (width, 44 + 26 + side + text_h), (24, 24, 28))
    d = ImageDraw.Draw(block)
    d.text((10, 6), f"{facts['weapon']} ({facts.get('group')}), {facts['material']['name']}   -   codex {seconds} s, {sum(r.get('source') != 'hint' for r in applied['layers'])} codex + "
           f"{sum(r.get('source') == 'hint' for r in applied['layers'])} hint layers, {applied['assigned_texels']} of {applied['model_texels']} texels in a layer", fill=(255, 255, 255), font=f_title)
    y = 44
    for k, name in enumerate(SHEET_VIEWS):
        for j, (label, pic) in enumerate((("before", before[name]), ("after", after[name]))):
            x = 10 + (k * 2 + j) * side
            d.text((x + 4, y), f"{label}: {name.replace('_', ' ')}", fill=(200, 200, 220), font=f_small)
            block.paste(pic.resize((side - 6, side - 6)), (x, y + 22))
    y += side + 28
    for head, lines in rows:
        d.text((10, y), head, fill=(255, 220, 120), font=f)
        y += 28
        for line in lines:
            d.text((20, y), line, fill=(215, 215, 215), font=f_small)
            y += 19
    for head, lines in notes:
        d.text((10, y), head, fill=(140, 220, 255), font=f)
        y += 28
        for line in lines:
            d.text((20, y), line, fill=(215, 215, 215), font=f_small)
            y += 19
    return block


def cmd_sheet(args):
    from PIL import Image
    *stagings, target = args.paths
    width = 2000
    blocks = [sheet_block(pathlib.Path(p), args.binary, width) for p in stagings]
    sheet = Image.new("RGB", (width, sum(b.height + 8 for b in blocks)), (10, 10, 12))
    y = 0
    for b in blocks:
        sheet.paste(b, (0, y))
        y += b.height + 8
    sheet.save(target)
    print(f"{target}: {len(blocks)} block(s), {sheet.width}x{sheet.height}")
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("inputs", help="pictures and facts of one weapon in one game material")
    p.add_argument("weapon")
    p.add_argument("material")
    p.add_argument("out")
    p.add_argument("--binary", help="rood-studio (default pc/build/boot64/rood-studio, or $ROOD_STUDIO_BINARY)")
    p.add_argument("--hints", help="a hints file in place of the shipped and the user's (see the hints command)")
    p.set_defaults(fn=cmd_inputs)
    p = sub.add_parser("hints", help="dry run: the merged hints of a weapon (a file id such as OBJ/61.WEP, or the entry's name), no studio, no Codex")
    p.add_argument("weapon", nargs="?")
    p.add_argument("material", nargs="?")
    p.add_argument("--hints", help="a hints file in place of the shipped and the user's")
    p.set_defaults(fn=cmd_hints)
    p = sub.add_parser("ask", help="codex exec proposes the layers: writes plan.json")
    p.add_argument("out")
    p.add_argument("--model", default=DEFAULT_MODEL)
    p.add_argument("--effort", default=EFFORT, help="reasoning effort (low, medium, high, ...)")
    p.add_argument("--timeout", type=int, default=1800)
    p.set_defaults(fn=cmd_ask)
    p = sub.add_parser("apply", help="builds the plan's layers in a staging tree and bakes them")
    p.add_argument("out")
    p.add_argument("staging")
    p.add_argument("--binary")
    p.add_argument("--max-metal", type=float, help="the most metal a Codex layer gets (default: the hint files' max_metal)")
    p.add_argument("--hints", help="a hints file in place of the shipped and the user's (for max_metal)")
    p.add_argument("--fill", action="store_true", help="the colours Codex left in no layer join the layer of their nearest colour (among those sharing an island)")
    p.add_argument("--no-glow", action="store_true", help="drop the glow (emissive) of Codex's layers: only hint layers may glow")
    p.add_argument("--flat", action="store_true", help="the shipped form: every layer's metal and roughness one flat value (the preset's, or the plan's), nothing varied by the texture's brightness")
    p.set_defaults(fn=cmd_apply)
    p = sub.add_parser("sheet", help="before / after contact sheet of one or more staging trees")
    p.add_argument("paths", nargs="+", help="STAGING... OUT.png")
    p.add_argument("--binary")
    p.set_defaults(fn=cmd_sheet)
    args = parser.parse_args(argv)
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())

