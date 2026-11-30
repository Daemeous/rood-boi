#!/usr/bin/env python3
"""One material layer at a time in an external painter (paint_roundtrip.py `layer`; pc/docs/plans/2026-11-29-material-layers-design.md section 7).

A model with a material stack (the studio's layers panel, RPC studio {action: layers}) is in stack mode: the per-channel export of that model is
refused (`stack_mode_error`), so a bake and a per-channel save can never overwrite each other. What an external painter edits instead is one
layer's mask, or one of its painted attributes (Roughness, Metal, Height, Emissive), a page at a time:

    paint_roundtrip.py layer --game SOCKET --model studio --layer N --target mask|roughness|metal|emissive|height --painter aseprite|photocraft

writes <out>/layer.json (the model, the layer, the target, the pages), one file per page with the page's game colour as a locked reference layer at the bottom and the layer's own layer (Aseprite: aseprite/<page>.aseprite with one
layer; PhotoCraft: photocraft/<page>.psd with one group) and starts the painter's live link. The link writes the texels the painter changed since
the last push into the layer (RPC layers paint with `set`: exactly the value painted, so a stroke can lower a mask too), one studio undo entry per
call; the studio draws them at once. A mask texel is the gray times the alpha; an attribute texel is painted where the pixel is not transparent (a
transparent pixel is untouched: the layer leaves the attribute to the layers below). Saving the painter's file keeps nothing the studio does not
have already: the stack autosaves with every edit."""
import argparse
import base64
import json
import pathlib
import shutil
import sys

import numpy as np
from PIL import Image

import paint_channels as pch
import paint_roundtrip as pr
import paint_live
import paint_photocraft as pp
import psd_io

STACK_MODE_MESSAGE = "this model has a material stack: edit a layer (paint_roundtrip.py layer ...)"
MASK_GROUP = "Mask"
TARGETS = ("mask", "roughness", "metal", "emissive", "height")
SPEC = "layer.json"
CHUNK = 12000  # texels in one `layers paint` call (the RPC line is 256 KB; a texel is about 14 bytes)
PLANE_TEXELS = 30000  # what one get_plane reply holds


def group_name(target):
    """The layer (Aseprite) or group (PhotoCraft) name a target is painted in."""
    return MASK_GROUP if target == "mask" else pch.BY_CHANNEL[target]["layer"]


def stack_call(game, **params):
    return game.call("studio", action="layers", **params)


def has_stack(game, model_key):
    """Whether the model has a material stack (a stack folder or the open one). A game without the studio's layers RPC has none."""
    try:
        listed = stack_call(game, op="list").get("stacks") or []
    except Exception:  # (rood_rpc.RpcError: no studio, no layers RPC; OSError: no game)
        return False
    return any(s.get("model_key") == model_key for s in listed)


def stack_mode_error(game, model_key):
    """The refusal text when the model has a stack, else None."""
    return STACK_MODE_MESSAGE if model_key and has_stack(game, model_key) else None


# ------------------------------------------------------------------------------------------------------------ planes and canvases

def fetch_plane(call, layer, target, page, w, h, touched=False):
    """The layer's plane (mask, or an attribute's value; `touched`: where the layer painted that attribute) of a page as an (h, w) uint8 array."""
    out = np.zeros((h, w), np.uint8)
    rows = max(1, PLANE_TEXELS // w)
    for y in range(0, h, rows):
        n = min(rows, h - y)
        extra = {"touched": True} if touched else {}
        got = call(op="get_plane", layer=layer, target=target, page=page, rect=[0, y, w, n], **extra)["plane"]
        out[y:y + n] = np.frombuffer(base64.b64decode(got["data"]), np.uint8).reshape(n, w)
    return out


def page_colour(game, page):
    """The page's game colour as an RGBA array: each texture of the page (`material texture`) at its box; transparent where none lies or the game
    cannot say."""
    w, h = int(page["w"]), int(page["h"])
    out = np.zeros((h, w, 4), np.uint8)
    for sl in page.get("slices") or ():
        try:
            got = game.call("material", action="texture", key=sl["key"])
            tw, th = int(got["w"]), int(got["h"])
            rgba = np.frombuffer(base64.b64decode(got["rgba"]), np.uint8).reshape(th, tw, 4)
        except Exception:  # (a game that does not answer: that texture stays blank)
            continue
        u0, v0 = int(sl["box"][0]), int(sl["box"][1])
        part = rgba[:max(0, min(th, h - v0)), :max(0, min(tw, w - u0))]
        out[v0:v0 + part.shape[0], u0:u0 + part.shape[1]] = part
    return out


def canvas_of(target, value, touched=None):
    """What the painter is given: a mask as opaque gray; an attribute as gray where the layer painted it, transparent elsewhere."""
    out = np.empty(value.shape + (4,), np.uint8)
    out[..., :3] = value[..., None]
    out[..., 3] = 255 if target == "mask" else np.where(touched > 0, 255, 0)
    return out


def decode(target, canvas):
    """(value, touched) of a painter's canvas (RGBA): a mask's value is gray times alpha (touched None); an attribute's is the gray where the
    pixel is not transparent (touched a bool array), 0 elsewhere."""
    rgba = canvas.astype(np.float64)
    grey = (rgba[..., 0] * 299 + rgba[..., 1] * 587 + rgba[..., 2] * 114) / 1000.0
    if target == "mask":
        return np.rint(grey * rgba[..., 3] / 255.0).astype(np.uint8), None
    touched = canvas[..., 3] > 0
    return np.where(touched, np.rint(grey), 0).astype(np.uint8), touched


class LayerSink:
    """The painter's canvases into the layer: `push(label, canvas)` sends the texels that differ from what was last pushed (or exported)."""

    def __init__(self, call, spec, baseline):
        """`call(**params)`: the studio's layers RPC (raises on failure); `spec`: layer.json; `baseline`: {label: canvas} as exported."""
        self.call, self.spec, self.target = call, spec, spec["target"]
        self.last = {label: decode(self.target, canvas) for label, canvas in baseline.items()}
        self.page = {p["label"]: i for i, p in enumerate(spec["pages"])}

    def paint(self, label, texels, **flags):
        for i in range(0, len(texels), CHUNK):
            self.call(op="paint", layer=self.spec["layer"], target=self.target, page=self.page[label], texels=texels[i:i + CHUNK], **flags)

    def push(self, label, canvas):
        """Returns the number of texels sent (0: nothing differs). Raises what the RPC raises; what was not sent is sent on the next push."""
        value, touched = decode(self.target, canvas)
        was_value, was_touched = self.last[label]
        sent = 0
        if self.target == "mask":
            ys, xs = np.nonzero(value != was_value)
            texels = [[int(x), int(y), int(value[y, x])] for y, x in zip(ys, xs)]
            self.paint(label, texels, set=True)
            sent += len(texels)
        else:
            ys, xs = np.nonzero(touched & (~was_touched | (value != was_value)))
            texels = [[int(x), int(y), int(value[y, x])] for y, x in zip(ys, xs)]
            self.paint(label, texels, set=True)
            sent += len(texels)
            ys, xs = np.nonzero(~touched & was_touched)
            texels = [[int(x), int(y), 0] for y, x in zip(ys, xs)]
            self.paint(label, texels, erase=True)
            sent += len(texels)
        self.last[label] = (value, touched)
        return sent


# ------------------------------------------------------------------------------------------------------------ the export

def read_spec(folder):
    path = pathlib.Path(folder) / SPEC
    return json.loads(path.read_text()) if path.exists() else None


def export_layer(game, summary, layer, target, painter, out, socket=""):
    """Writes the package of one layer into `out` (layer.json, seed.json for the links, baseline/ PNGs, the painter's files); returns the spec."""
    out = pathlib.Path(out)
    for sub in ("aseprite", "photocraft", "baseline"):
        shutil.rmtree(out / sub, ignore_errors=True)
    out.mkdir(parents=True, exist_ok=True)
    attrs = target != "mask"
    spec = {"version": 1, "model": summary["model_key"], "layer": layer, "layer_name": summary["layers"][layer]["name"], "target": target,
            "painter": painter, "game": socket, "pages": []}
    labels = {}

    def call(**params):
        return stack_call(game, **params)
    for index, page in enumerate(summary["pages"]):
        w, h = int(page["w"]), int(page["h"])
        value = fetch_plane(call, layer, target, index, w, h)
        touched = fetch_plane(call, layer, target, index, w, h, touched=True) if attrs else None
        canvas = canvas_of(target, value, touched)
        stem = pr.safe(page["label"])
        pr.save_image(out / "baseline" / f"{stem}.png", canvas)
        name = group_name(target)
        colour = page_colour(game, page)
        if painter == "aseprite":
            import aseprite_io as ase
            (out / "aseprite").mkdir(parents=True, exist_ok=True)
            ase.write(out / "aseprite" / f"{stem}.aseprite", w, h,
                      [{"name": pch.REFERENCE, "pixels": colour, "locked": True}, {"name": name, "pixels": canvas}])
        else:
            (out / "photocraft").mkdir(parents=True, exist_ok=True)
            psd_io.write(out / "photocraft" / f"{stem}.psd", w, h,
                         [{"name": pch.REFERENCE, "pixels": colour, "locked": True},
                          {"group": name, "open": True, "layers": [{"name": f"{name} of {spec['layer_name']}", "pixels": canvas}]}])
        spec["pages"].append({"label": page["label"], "w": w, "h": h, "file": stem})
        labels[page["label"]] = {"key": page.get("texture_key", ""), "object": "", "w": w, "h": h}
    (out / SPEC).write_text(json.dumps(spec, indent=1))
    (out / "seed.json").write_text(json.dumps({"version": 1, "target": "layer", "model": summary["model_key"], "labels": labels}, indent=1))
    return spec


def load_baseline(folder, spec):
    return {p["label"]: np.asarray(Image.open(pathlib.Path(folder) / "baseline" / f"{p['file']}.png").convert("RGBA")) for p in spec["pages"]}


# ------------------------------------------------------------------------------------------------------------ the links

class LayerBridge(paint_live.Bridge):
    """The Aseprite live bridge for a layer package: the one layer the greeting names is the target's, and its cels go to the layer."""

    def __init__(self, folder, rpc=None, **kw):
        self.spec = read_spec(folder)
        super().__init__(folder, rpc=rpc or ([self.spec["game"]] if self.spec.get("game") else None), **kw)
        self.sink = LayerSink(self.call_studio, self.spec, load_baseline(folder, self.spec))

    def call_studio(self, **params):
        """The layers RPC on the first target that is up; a connection that fails is dropped (the next push connects again)."""
        if not self.connect():
            raise OSError("the studio is not running")
        try:
            return stack_call(self.game, **params)
        except Exception:
            self.conns[0] = None
            raise

    def greeting(self, note):
        return {"ok": True, "game": self.game is not None, "targets": self.targets(), "note": note, "package": str(self.folder.resolve()), "presets": [],
                "layers": [{"layer": group_name(self.spec["target"]), "channel": self.spec["target"]}], "preset_layer": ""}

    def apply(self, header, pixels):
        material = self.labels.get(header.get("material", ""))
        game = self.game is not None
        if not material or str(header.get("layer", "")).strip().lower() != group_name(self.spec["target"]).lower():
            return {"ok": False, "game": game, "note": f"{header.get('material')!r} / {header.get('layer')!r} is not a page or layer of this package "
                                                       f"(paint the {group_name(self.spec['target'])!r} layer)"}
        label, rec = material
        w, h = rec["w"], rec["h"]
        if tuple(header.get("canvas", ())) != (w, h):
            return {"ok": False, "game": game, "note": f"the canvas is {header.get('canvas')}, the page {w} x {h}: do not resize it"}
        cw, ch = int(header["w"]), int(header["h"])
        if len(pixels) != cw * ch * 4:
            return {"ok": False, "game": game, "note": "the pixels are not w x h RGBA"}
        import aseprite_io as ase
        canvas = ase.to_canvas(w, h, int(header["x"]), int(header["y"]), np.frombuffer(pixels, np.uint8).reshape(ch, cw, 4))
        with self.lock:
            try:
                sent = self.sink.push(label, canvas)
            except Exception as e:
                return {"ok": True, "game": False, "note": f"the studio did not take the strokes ({e}); they go with the next one"}
        return {"ok": True, "game": True, "note": f"{sent} texels" if sent else "unchanged"}


class PhotoCraftLayerLink(pp.PhotoCraftLink):
    """The PhotoCraft link for a layer package: the one group of the target is drawn and its texels go to the layer."""

    def __init__(self, package, bridge, conn, **kw):
        super().__init__(package, bridge, conn, **kw)
        target, name = bridge.spec["target"], group_name(bridge.spec["target"]).lower()
        self.target = target
        self.render_kw = {"kind_of": lambda node_name: target if str(node_name).strip().lower() == name else None}

    def render(self, label):
        rec = self.bridge.seed["labels"][label]
        pp.TIMING.clear()
        pics, others = pp.render_groups(self.conn, self.headless, (rec["h"], rec["w"]), self.render_folder, pr.safe(label), **self.render_kw)
        pic = pics.get(self.target)
        sent, alive = 0, True
        if pic is not None:
            canvas = self.group_canvas(pic)
            with self.bridge.lock:
                try:
                    sent = self.bridge.sink.push(label, canvas)
                except Exception as e:
                    alive = False
                    self.say(f"photocraft: the studio did not take the strokes ({e}); they go with the next edit")
        self.others[label] = others
        return (1 if sent else 0), alive, f"{self.target} {sent} texels" if sent else "", []

    def group_canvas(self, pic):
        """PhotoCraft's picture of the group alone (RGBA, straight alpha) as the canvas decode reads: a mask's gray is laid over black."""
        if self.target == "mask":
            value, _ = decode("mask", pic)
            return canvas_of("mask", value)
        out = pic.copy()
        out[..., 3] = np.where(pic[..., 3] > 0, 255, 0)  # (the group's own opacity or mask feather: a partly clear pixel is still painted)
        return out

    def save_seen(self, label, rec, active):
        return []  # (the stack keeps every stroke already)


# ------------------------------------------------------------------------------------------------------------ the command

def default_out(model, layer, target):
    return pr.ROOT / "pc/user/paint" / f"layer-{model}-{layer}-{target}"


def main(args, say=print):
    import rood_rpc
    game = rood_rpc.Game(args.game)
    try:
        if args.model != "studio":
            raise SystemExit("paint_roundtrip: layer needs --model studio (the model summoned in the game's model studio)")
        pr.studio_model(game)  # (refuses with a message when no model is summoned)
        summary = stack_call(game, op="open")["layers"]
        if not 0 <= args.layer < len(summary["layers"]):
            raise SystemExit(f"paint_roundtrip: --layer {args.layer}: the stack has {len(summary['layers'])} layer(s) (0..{len(summary['layers']) - 1}); add one in the studio first")
        out = pathlib.Path(args.out) if args.out else default_out(summary["model_key"], args.layer, args.target)
        spec = export_layer(game, summary, args.layer, args.target, args.painter, out, socket=str(pathlib.Path(args.game).resolve()))
    finally:
        game.close() if hasattr(game, "close") else None
    say(f"layer: layer {args.layer} ({spec['layer_name']}) of model {spec['model']}, {args.target}: {len(spec['pages'])} page(s) -> {out}")
    if args.painter == "photocraft":
        link = argparse.Namespace(dir=str(out), layer=None, catalog=None, rpc=[spec["game"]], port=getattr(args, "photocraft_port", None))
        return pp.run(link)
    started, opened, proc = pr.open_painter(out, "aseprite")
    say(f"layer: Aseprite opened {opened}" if started else f"layer: Aseprite is not on the PATH (or there are more than six files); open the files in {opened} by hand")
    live = argparse.Namespace(dir=str(out), layer=None, catalog=None, debounce=0.3, port=args.port, no_watch=True, rpc=[spec["game"]])
    return paint_live.live(live, proc=proc)
