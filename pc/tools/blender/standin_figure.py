"""An original low-poly stand-in figure in the export's glTF format (a test subject for subdivide_preview.py; not a game asset).

    python3 pc/tools/blender/standin_figure.py OUT_DIR

Writes OUT_DIR/paint.gltf and paint.bin the way pc/tools/room_blender.py write_gltf does for a model: one mesh with one primitive,
triangle soup (3 vertices per triangle, nothing shared, UVs and COLOR_0 per corner), the part of each triangle in
`extras.triangles[].group`. The figure is a blocky humanoid: a boxy breastplate, hips, a head, round limbs, square boots with a toe. The limb joints (thigh and shin, upper arm and forearm
and hand) are open rings with the same vertices, so welding the whole figure joins them where welding by part does not.
Plain python and numpy; no Blender."""
import json
import math
import pathlib
import sys

import numpy as np

SIDES_ROUND = 8


def lathe(rings, n, centre, cap_top=True, cap_bottom=True):
    """Rings [(y, half width x, half width z)] bottom to top around `centre`, n sides (4: a box's corners); triangles (k, 3, 3)."""
    c = np.array(centre, float)
    pts = []
    for y, rx, rz in rings:
        ring = []
        for i in range(n):
            a = 2 * math.pi * (i + (0.5 if n == 4 else 0)) / n
            if n == 4:
                ring.append(c + [math.copysign(rx, math.cos(a)), y, math.copysign(rz, math.sin(a))])
            else:
                ring.append(c + [rx * math.cos(a), y, rz * math.sin(a)])
        pts.append(ring)
    tris = []
    for r in range(len(pts) - 1):
        for i in range(n):
            a, b = pts[r][i], pts[r][(i + 1) % n]
            d, e = pts[r + 1][i], pts[r + 1][(i + 1) % n]
            tris += [(a, b, e), (a, e, d)]
    for ring, top in ((pts[0], False), (pts[-1], True)):
        if (top and not cap_top) or (not top and not cap_bottom):
            continue
        mid = np.mean(ring, axis=0)
        for i in range(n):
            a, b = ring[i], ring[(i + 1) % n]
            tris.append((a, b, mid) if not top else (b, a, mid))
    return np.array(tris, float)


def outward(tris):
    """The triangles wound so the part's signed volume is positive (faces out)."""
    t = tris - tris.reshape(-1, 3).mean(axis=0)  # about the middle: an open part (no cap at a joint) still has a sign
    volume = np.einsum("ij,ij->i", t[:, 0], np.cross(t[:, 1], t[:, 2])).sum()
    return tris if volume > 0 else tris[:, ::-1]


def mirror(tris):
    m = tris * [-1, 1, 1]
    return m[:, ::-1]


def build():
    parts = []  # (name, triangles)
    def add(name, tris, mirrored=False):
        parts.append((name, outward(tris)))
        if mirrored:
            parts.append((name + "_l", outward(mirror(parts[-1][1]))))
    add("boots", lathe([(0.0, .10, .20), (.04, .095, .18), (.20, .085, .10), (.30, .085, .10)], 4, (-.17, 0, .05)), True)
    add("shins", lathe([(.30, .085, .085), (.55, .075, .075), (.75, .09, .09)], SIDES_ROUND, (-.17, 0, 0), cap_top=False), True)
    add("thighs", lathe([(.75, .09, .09), (.95, .115, .115), (1.15, .105, .105)], SIDES_ROUND, (-.17, 0, 0), cap_bottom=False), True)
    add("hips", lathe([(1.12, .30, .17), (1.25, .30, .17), (1.32, .27, .16)], 4, (0, 0, 0)))
    add("breastplate", lathe([(1.32, .24, .15), (1.55, .33, .20), (1.78, .38, .20), (1.86, .30, .16)], 4, (0, 0, 0)))
    add("neck", lathe([(1.86, .06, .06), (1.95, .06, .06)], SIDES_ROUND, (0, 0, 0)))
    add("head", lathe([(1.93, .02, .02), (1.99, .10, .11), (2.08, .13, .14), (2.20, .12, .13), (2.28, .06, .06), (2.30, .01, .01)],
                      SIDES_ROUND, (0, 0, .01)))
    add("shoulders", lathe([(1.70, .12, .12), (1.80, .13, .14), (1.88, .10, .12)], 4, (-.47, 0, 0)), True)
    add("upper_arms", lathe([(1.40, .066, .066), (1.60, .075, .075), (1.72, .08, .08)], SIDES_ROUND, (-.47, 0, 0), cap_bottom=False), True)
    add("forearms", lathe([(1.12, .05, .05), (1.28, .065, .065), (1.40, .066, .066)], SIDES_ROUND, (-.47, 0, 0), cap_top=False, cap_bottom=False), True)
    add("hands", lathe([(.98, .04, .04), (1.05, .055, .05), (1.12, .05, .05)], SIDES_ROUND, (-.47, 0, 0), cap_top=False), True)
    return parts


def write(out):
    out = pathlib.Path(out)
    out.mkdir(parents=True, exist_ok=True)
    parts = build()
    tris, ids = [], []
    for gid, (name, t) in enumerate(parts):
        tris.append(t)
        ids += [gid] * len(t)
    pos = np.concatenate(tris).astype(np.float32)  # (k, 3, 3)
    k = len(pos)
    flat = pos.reshape(-1, 3)
    uv = (flat[:, [0, 1]] * 0.25 + 0.5).astype(np.float32)
    rng = np.random.default_rng(7)
    colours = np.repeat(rng.uniform(.35, .9, (len(parts), 3)).astype(np.float32)[ids], 3, axis=0)
    buffer = bytearray()
    views, accessors = [], []
    def add(data, kind, count, mins=None, maxs=None):
        views.append({"buffer": 0, "byteOffset": len(buffer), "byteLength": len(data), "target": 34962})
        buffer.extend(data)
        a = {"bufferView": len(views) - 1, "componentType": 5126, "count": count, "type": kind}
        if mins is not None:
            a["min"], a["max"] = mins, maxs
        accessors.append(a)
        return len(accessors) - 1
    attrs = {"POSITION": add(flat.tobytes(), "VEC3", len(flat), flat.min(axis=0).tolist(), flat.max(axis=0).tolist()),
             "TEXCOORD_0": add(uv.tobytes(), "VEC2", len(uv)), "COLOR_0": add(colours.tobytes(), "VEC3", len(colours))}
    prim = {"attributes": attrs, "material": 0, "mode": 4,
            "extras": {"key": "standin", "triangles": [{"group": g, "flags": 0, "tpage": 0, "clut": 0} for g in ids]}}
    gltf = {"asset": {"version": "2.0", "generator": "rood-boi standin_figure.py"}, "scene": 0, "scenes": [{"nodes": [0]}],
            "nodes": [{"mesh": 0, "name": "paint"}], "meshes": [{"name": "paint", "primitives": [prim]}],
            "materials": [{"name": "standin", "pbrMetallicRoughness": {"metallicFactor": 0.0, "roughnessFactor": 0.8}}],
            "accessors": accessors, "bufferViews": views, "buffers": [{"uri": "paint.bin", "byteLength": len(buffer)}]}
    (out / "paint.bin").write_bytes(bytes(buffer))
    (out / "paint.gltf").write_text(json.dumps(gltf))
    return k, len(parts)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    n, p = write(sys.argv[1])
    print(f"standin_figure: {n} triangles, {p} parts")
