"""Subdivision preview for a model export: how the game's low-poly characters would look subdivided with hard edges and corners kept.

    blender -b -P pc/tools/blender/subdivide_preview.py -- EXPORT_DIR_OR_GLTF [--out DIR] [--crease 40] [--levels 1,2]
                                                            [--creases 30,40,60] [--merge 0.0001] [--cell 520] [--yaw 35] [--no-render]

EXPORT_DIR_OR_GLTF: what `python3 pc/tools/model_blender.py export --model ID` wrote (its paint.gltf: one mesh, one primitive of triangle
soup, the body part of each triangle in `extras.triangles[].group`; Blender's glTF importer drops those, so the file is read here).
The geometry is welded (coincident corners joined: the seams of the UV split close), then built three ways:
  original      the triangle soup as drawn
  per_part      welded inside each body part only; the parts stay separate shells (a joint is two surfaces)
  welded_whole  welded across parts too: one skin (a joint is shared geometry, its edges are judged by angle like any other)
and the last two get the geometry-nodes group `SubdPreview`: Merge by Distance, then Subdivision Surface where every edge whose angle is
over Crease Angle is creased fully (edge crease 1; three creased edges at a vertex make a corner), UV smooth keeps boundaries, boundary
keeps corners, limit surface on; the result is shaded smooth except across the creased edges. Inputs: Crease Angle (degrees), Level, Merge
Distance. OUT (default pc/build/subdivide_preview) gets subdivide_preview.blend (the three objects with the modifier, open it and tweak
the modifier's inputs) and, unless --no-render, sheets (Workbench, neutral studio light, one grey): sheet_modes.png (original, per part,
welded, at --crease and the last --levels), sheet_crease.png (per part and welded at each of --creases), sheet_levels.png (each of --levels).
Per-part ids are also written to the meshes as the face attribute `part`."""
import argparse
import json
import math
import pathlib
import struct
import sys

import bpy
import numpy as np
from mathutils import Matrix

ROOT = pathlib.Path(__file__).resolve().parents[3]
GROUP = "SubdPreview"


# ----------------------------------------------------------------------------------------------- read the export

def read_export(path):
    """(positions (k, 3, 3) in Blender's z-up space, part ids (k,)) from the export's glTF, its first primitive's triangles."""
    path = pathlib.Path(path)
    if path.is_dir():
        path = path / "paint.gltf"
    gltf = json.loads(path.read_text())
    blobs = {i: (path.parent / b["uri"]).read_bytes() for i, b in enumerate(gltf["buffers"])}
    pos, ids = [], []
    for mesh in gltf["meshes"]:
        for prim in mesh["primitives"]:
            acc = gltf["accessors"][prim["attributes"]["POSITION"]]
            view = gltf["bufferViews"][acc["bufferView"]]
            off = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
            data = np.frombuffer(blobs[view["buffer"]], np.float32, acc["count"] * 3, off).reshape(-1, 3)
            if "indices" in prim:
                ia = gltf["accessors"][prim["indices"]]
                iv = gltf["bufferViews"][ia["bufferView"]]
                dt = {5121: np.uint8, 5123: np.uint16, 5125: np.uint32}[ia["componentType"]]
                data = data[np.frombuffer(blobs[iv["buffer"]], dt, ia["count"], iv.get("byteOffset", 0) + ia.get("byteOffset", 0))]
            tris = data.reshape(-1, 3, 3)
            groups = [t["group"] for t in prim.get("extras", {}).get("triangles", [])]
            if len(groups) != len(tris):
                print(f"subdivide_preview: no part ids on this primitive ({len(groups)} for {len(tris)} triangles): one part", file=sys.stderr)
                groups = [0] * len(tris)
            pos.append(tris)
            ids += groups
    tris = np.concatenate(pos).astype(np.float64)
    tris = tris[:, :, [0, 2, 1]] * [1, -1, 1]  # glTF y up, z towards the viewer -> Blender z up, y away
    tris = tris[:, ::-1]  # the swap mirrors: keep the winding
    return np.ascontiguousarray(tris), np.array(ids)


def weld(tris, ids, per_part, tol=1e-5):
    """(vertices, faces, face part ids): the soup's corners joined when within `tol` (per part: a corner joins only its own part's)."""
    flat = tris.reshape(-1, 3)
    key = np.round(flat / tol).astype(np.int64)
    if per_part:
        key = np.concatenate([np.repeat(ids, 3)[:, None], key], axis=1)
    _, first, inverse = np.unique(key, axis=0, return_index=True, return_inverse=True)
    inverse = inverse.reshape(-1)
    faces = inverse.reshape(-1, 3)
    keep = (faces[:, 0] != faces[:, 1]) & (faces[:, 1] != faces[:, 2]) & (faces[:, 0] != faces[:, 2])
    return flat[first], faces[keep], ids[keep]


def mesh_object(name, tris, ids, mode):
    if mode == "original":
        verts, faces, part = tris.reshape(-1, 3), np.arange(len(tris) * 3).reshape(-1, 3), ids
    else:
        verts, faces, part = weld(tris, ids, mode == "per_part")
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts.tolist(), [], faces.tolist())
    me.update()
    attr = me.attributes.new("part", "INT", "FACE")
    attr.data.foreach_set("value", part.astype(np.int32))
    for p in me.polygons:
        p.use_smooth = False
    return bpy.data.objects.new(name, me)


# ----------------------------------------------------------------------------------------------- the node group

def build_group():
    """SubdPreview: Geometry; Crease Angle (degrees), Level, Merge Distance -> Geometry."""
    if GROUP in bpy.data.node_groups:
        return bpy.data.node_groups[GROUP]
    g = bpy.data.node_groups.new(GROUP, "GeometryNodeTree")
    it = g.interface
    it.new_socket("Geometry", in_out="INPUT", socket_type="NodeSocketGeometry")
    angle = it.new_socket("Crease Angle", in_out="INPUT", socket_type="NodeSocketFloat")
    angle.default_value, angle.min_value, angle.max_value = 40.0, 0.0, 180.0
    angle.description = "Edges sharper than this (degrees between the two faces' normals) stay hard"
    level = it.new_socket("Level", in_out="INPUT", socket_type="NodeSocketInt")
    level.default_value, level.min_value, level.max_value = 2, 0, 6
    merge = it.new_socket("Merge Distance", in_out="INPUT", socket_type="NodeSocketFloat")
    merge.default_value, merge.min_value = 0.0001, 0.0
    merge.description = "Corners closer than this are joined first (0 joins only the exactly coincident)"
    it.new_socket("Geometry", in_out="OUTPUT", socket_type="NodeSocketGeometry")
    n, l = g.nodes, g.links
    def node(kind, x, y, **props):
        nd = n.new(kind)
        nd.location = (x, y)
        for k, v in props.items():
            setattr(nd, k, v)
        return nd
    gin, gout = node("NodeGroupInput", -900, 0), node("NodeGroupOutput", 700, 0)
    mbd = node("GeometryNodeMergeByDistance", -650, 100)
    ang = node("GeometryNodeInputMeshEdgeAngle", -650, -200)
    rad = node("ShaderNodeMath", -650, -330, operation="RADIANS")
    over = node("FunctionNodeCompare", -400, -200, data_type="FLOAT", operation="GREATER_THAN")
    under = node("FunctionNodeCompare", 150, -300, data_type="FLOAT", operation="LESS_THAN")
    sub = node("GeometryNodeSubdivisionSurface", -150, 100)
    ang2 = node("GeometryNodeInputMeshEdgeAngle", -100, -300)
    smooth_f = node("GeometryNodeSetShadeSmooth", 250, 100, domain="FACE")
    smooth_e = node("GeometryNodeSetShadeSmooth", 480, 100, domain="EDGE")
    sub.inputs["Limit Surface"].default_value = True
    sub.inputs["UV Smooth"].default_value = "Keep Boundaries"
    sub.inputs["Boundary Smooth"].default_value = "Keep Corners"
    l.new(gin.outputs["Geometry"], mbd.inputs["Geometry"])
    l.new(gin.outputs["Merge Distance"], mbd.inputs["Distance"])
    l.new(gin.outputs["Crease Angle"], rad.inputs[0])
    l.new(ang.outputs["Unsigned Angle"], over.inputs["A"])
    l.new(rad.outputs[0], over.inputs["B"])
    l.new(mbd.outputs["Geometry"], sub.inputs["Mesh"])
    l.new(gin.outputs["Level"], sub.inputs["Level"])
    l.new(over.outputs["Result"], sub.inputs["Edge Crease"])
    l.new(sub.outputs["Mesh"], smooth_f.inputs["Geometry"])
    l.new(smooth_f.outputs["Geometry"], smooth_e.inputs["Geometry"])
    l.new(ang2.outputs["Unsigned Angle"], under.inputs["A"])
    l.new(rad.outputs[0], under.inputs["B"])
    l.new(under.outputs["Result"], smooth_e.inputs["Shade Smooth"])
    l.new(smooth_e.outputs["Geometry"], gout.inputs["Geometry"])
    return g


def add_modifier(obj, group, crease, level, merge):
    mod = obj.modifiers.new(GROUP, "NODES")
    mod.node_group = group
    inputs = mod.properties.inputs
    inputs["Crease Angle"], inputs["Level"], inputs["Merge Distance"] = float(crease), int(level), float(merge)
    return mod


# ----------------------------------------------------------------------------------------------- sheets

def setup_render():
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.render.film_transparent = False
    sh = scene.display.shading
    sh.light, sh.color_type, sh.single_color = "STUDIO", "SINGLE", (0.72, 0.72, 0.74)
    sh.studio_light = "Default" if "Default" in [s.name for s in bpy.context.preferences.studio_lights] else sh.studio_light
    sh.show_cavity = sh.show_shadows = False
    sh.show_object_outline = True
    scene.view_settings.view_transform = "Standard"
    scene.world = bpy.data.worlds.new("w") if not scene.world else scene.world
    scene.world.color = (0.18, 0.18, 0.2)
    scene.display.render_aa = "8"


def render_sheet(path, tris, ids, cols, rows, cell, yaw, specs):
    """specs: (row, col, mode, crease, level, label). One object per cell, a text label under each; orthographic, one render."""
    group = build_group()
    flat = tris.reshape(-1, 3)
    lo, hi = flat.min(axis=0), flat.max(axis=0)
    centre = (lo + hi) / 2
    height = float(hi[2] - lo[2])
    px, pz = float(max(hi[0] - lo[0], hi[1] - lo[1])) * 1.5, height * 1.2  # a cell's width and height in scene units
    scene = bpy.context.scene
    for row, col, mode, crease, level, label in specs:
        obj = mesh_object(f"cell_{row}_{col}", tris, ids, mode)
        obj.data.transform(Matrix.Translation(-centre))
        obj.location = (col * px, 0, -row * pz)
        obj.rotation_euler = (0, 0, math.radians(yaw))
        scene.collection.objects.link(obj)
        if mode != "original":
            add_modifier(obj, group, crease, level, 0.0001)
        txt = bpy.data.curves.new("label", "FONT")
        txt.body, txt.size, txt.align_x = label, height * 0.05, "CENTER"
        to = bpy.data.objects.new("label", txt)
        to.location = (col * px, -height, -row * pz - height * 0.56)
        to.rotation_euler = (math.pi / 2, 0, 0)
        scene.collection.objects.link(to)
    cam = bpy.data.objects.new("cam", bpy.data.cameras.new("cam"))
    cam.data.type, cam.data.sensor_fit = "ORTHO", "HORIZONTAL"
    cam.data.ortho_scale = cols * px
    cam.location = ((cols - 1) * px / 2, -height * 4, -(rows - 1) * pz / 2)
    cam.rotation_euler = (math.pi / 2, 0, 0)
    scene.collection.objects.link(cam)
    scene.camera = cam
    scene.render.resolution_x = int(cell * cols * px / pz)
    scene.render.resolution_y = cell * rows
    scene.render.filepath = str(path)
    bpy.ops.render.render(write_still=True)
    for o in list(bpy.data.objects):
        bpy.data.objects.remove(o)


def main():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    ap = argparse.ArgumentParser(prog="subdivide_preview.py")
    ap.add_argument("source", help="the export's folder or its paint.gltf")
    ap.add_argument("--out", default=str(ROOT / "pc/build/subdivide_preview"))
    ap.add_argument("--crease", type=float, default=40.0, help="the crease angle of the .blend and of the modes and levels sheets (degrees)")
    ap.add_argument("--creases", default="30,40,60", help="the crease angles of the crease sheet")
    ap.add_argument("--levels", default="1,2", help="the subdivision levels of the levels sheet (the last is the .blend's and the modes sheet's)")
    ap.add_argument("--merge", type=float, default=0.0001, help="Merge Distance of the group")
    ap.add_argument("--cell", type=int, default=520, help="pixels of a cell's height in a sheet")
    ap.add_argument("--yaw", type=float, default=35.0, help="the figure's turn from the front, degrees")
    ap.add_argument("--no-render", action="store_true")
    a = ap.parse_args(argv)
    out = pathlib.Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    creases = [float(c) for c in a.creases.split(",")]
    levels = [int(v) for v in a.levels.split(",")]
    tris, ids = read_export(a.source)
    print(f"subdivide_preview: {len(tris)} triangles, {len(set(ids.tolist()))} parts")

    bpy.ops.wm.read_factory_settings(use_empty=True)
    group = build_group()
    scene = bpy.context.scene
    lo, hi = tris.reshape(-1, 3).min(axis=0), tris.reshape(-1, 3).max(axis=0)
    centre = (lo + hi) / 2
    pitch = float(max(hi - lo)) * 1.2
    for i, mode in enumerate(("original", "per_part", "welded_whole")):
        obj = mesh_object(mode, tris, ids, mode)
        obj.data.transform(Matrix.Translation(-centre))
        obj.location = (i * pitch, 0, 0)
        scene.collection.objects.link(obj)
        if mode != "original":
            add_modifier(obj, group, a.crease, levels[-1], a.merge)
    setup_render()
    bpy.ops.wm.save_as_mainfile(filepath=str(out / "subdivide_preview.blend"))
    print("subdivide_preview: wrote", out / "subdivide_preview.blend")
    if a.no_render:
        return
    # sheets are rendered from a scene without the three objects
    for o in list(bpy.data.objects):
        bpy.data.objects.remove(o)
    modes = ("per_part", "welded_whole")
    name = {"per_part": "per part", "welded_whole": "welded"}
    L = levels[-1]
    sheets = {
        "sheet_modes.png": (3, 1, [(0, 0, "original", 0, 0, "original"),
                                   (0, 1, "per_part", a.crease, L, f"per part, {a.crease:g} deg, L{L}"),
                                   (0, 2, "welded_whole", a.crease, L, f"welded, {a.crease:g} deg, L{L}")]),
        "sheet_crease.png": (len(creases), 2, [(r, c, m, cr, L, f"{name[m]}, {cr:g} deg, L{L}")
                                               for r, m in enumerate(modes) for c, cr in enumerate(creases)]),
        "sheet_levels.png": (len(levels), 2, [(r, c, m, a.crease, lv, f"{name[m]}, {a.crease:g} deg, L{lv}")
                                              for r, m in enumerate(modes) for c, lv in enumerate(levels)]),
    }
    for fname, (cols, rows, specs) in sheets.items():
        setup_render()
        render_sheet(out / fname, tris, ids, cols, rows, a.cell, a.yaw, specs)
        print("subdivide_preview: wrote", out / fname)


main()
