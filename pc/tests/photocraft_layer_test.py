#!/usr/bin/env python3
"""External editors work on one material layer at a time (pc/tools/paint_layer.py; plan Task 10), without PhotoCraft, Aseprite or the game:
a fake studio holds a stack (planes per layer and page) and answers the layers RPC the way studio_layers.cpp does (list, open, get_plane,
paint with set / erase), the fake PhotoCraft control server is photocraft_fixture.py's.

  - the per-channel export of a model that has a stack is refused with the message (export_package on a fake game), a model without one is not;
  - `layer` export of a mask (Aseprite and PhotoCraft files, one layer / one group) and of an attribute; a simulated stroke through the Aseprite
    live bridge (apply) and through the PhotoCraft link changes exactly the texels painted, in the stack, and nothing else; a texel lowered or
    erased is sent too; a second push of the same picture sends nothing;
  - the PhotoCraft link over ten polls issues no document.inspect past the open documents (with the Window menu's count, and with no menu:
    one probe past the documents, once), and a document opened later is found.

    python3 pc/tests/photocraft_layer_test.py"""
import base64
import pathlib
import sys
import tempfile

import numpy as np

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from photocraft_fixture import FakeServer, TOKEN  # noqa: E402
import aseprite_io as ase  # noqa: E402
import paint_layer as pl  # noqa: E402
import paint_roundtrip as pr  # noqa: E402
import photocraft_ctl as ctl  # noqa: E402
import psd_io  # noqa: E402,F401
import rood_rpc  # noqa: E402

failures = 0


def check(ok, message):
    global failures
    print(("ok:   " if ok else "FAIL: ") + message)
    failures += not ok


W, H = 16, 12
KEY = "1234567890"


class FakeStudio:
    """The layers RPC over one stack of two layers and two pages, planes in memory; `edits` has one entry per paint call."""

    def __init__(self):
        rng = np.random.default_rng(3)
        self.pages = [{"label": f"m{KEY}_p{n}_c0000", "texture_key": "k" * 10, "w": W, "h": H, "slices": [{"key": "t" * 10, "box": [2, 1, 5, 3]}]} for n in (16, 17)]
        self.colour = np.dstack([np.full((3, 4), 90, np.uint8), np.full((3, 4), 120, np.uint8), np.full((3, 4), 150, np.uint8), np.full((3, 4), 255, np.uint8)])
        self.mask = [[rng.integers(0, 256, (H, W), dtype=np.uint8) for _ in self.pages] for _ in range(2)]
        self.value = {(l, a): [rng.integers(0, 256, (H, W), dtype=np.uint8) for _ in self.pages] for l in range(2) for a in ("roughness", "metal", "height", "emissive")}
        self.touched = {k: [(rng.integers(0, 3, (H, W)) == 0).astype(np.uint8) * 255 for _ in self.pages] for k in self.value}
        self.edits, self.calls = [], []
        self.stacks = [KEY]

    def summary(self):
        return {"model_key": KEY, "pages": self.pages, "layers": [{"name": "steel"}, {"name": "scuffs"}]}

    def call(self, method, **p):
        if method == "material" and p.get("action") == "texture":
            return {"w": 4, "h": 3, "rgba": base64.b64encode(self.colour.tobytes()).decode()}
        if method == "studio" and p.get("action") == "layers":
            return self.layers(p)
        raise rood_rpc.RpcError(f"unknown {method}")

    def layers(self, p):
        op = p["op"]
        self.calls.append(op)
        if op == "list":
            return {"stacks": [{"model_key": k, "placed": True} for k in self.stacks]}
        if op == "open":
            return {"layers": self.summary()}
        l, pi, target = p.get("layer"), p.get("page"), p.get("target")
        if op == "get_plane":
            plane = (self.mask[l][pi] if target == "mask" else (self.touched if p.get("touched") else self.value)[(l, target)][pi])
            x, y, w, h = p["rect"]
            return {"plane": {"w": w, "h": h, "x": x, "y": y, "data": base64.b64encode(plane[y:y + h, x:x + w].tobytes()).decode()}}
        if op == "paint":
            self.edits.append(p)
            for x, y, v in p["texels"]:
                if target == "mask":
                    self.mask[l][pi][y, x] = 0 if p.get("erase") else v
                elif p.get("erase"):
                    self.touched[(l, target)][pi][y, x] = 0
                else:
                    self.touched[(l, target)][pi][y, x], self.value[(l, target)][pi][y, x] = 255, v
            return {"layers": self.summary()}
        raise rood_rpc.RpcError(f"layers op {op}")


def layers_rpc(studio):
    return lambda **p: studio.call("studio", action="layers", **p)


def planes_of(studio, target, layer=1):
    return [(studio.mask[layer][i].copy() if target == "mask" else studio.value[(layer, target)][i].copy(),
             None if target == "mask" else studio.touched[(layer, target)][i].copy()) for i in range(2)]


def same_but(before, after, expected):
    """Whether `after` differs from `before` at exactly the texels `expected` {(page, x, y)} (values and touched)."""
    got = set()
    for i, ((bv, bt), (av, at)) in enumerate(zip(before, after)):
        diff = bv != av
        if bt is not None:
            diff |= bt != at
        got |= {(i, int(x), int(y)) for y, x in zip(*np.nonzero(diff))}
    return got == expected


with tempfile.TemporaryDirectory() as d:
    d = pathlib.Path(d)
    # ---------------------------------------------------------------- stack mode: the per-channel export is refused
    studio = FakeStudio()
    check(pl.stack_mode_error(studio, KEY) == pl.STACK_MODE_MESSAGE, "a model with a stack is in stack mode")
    check(pl.STACK_MODE_MESSAGE == "this model has a material stack: edit a layer (paint_roundtrip.py layer ...)", "...the message says to edit a layer")
    check(pl.stack_mode_error(studio, "abcdefabcd") is None, "a model without a stack is not")

    class NoStudio:
        def call(self, *a, **k):
            raise rood_rpc.RpcError("unknown method studio")
    check(pl.stack_mode_error(NoStudio(), KEY) is None, "a game without the layers RPC has no stacks")

    class ExportGame(FakeStudio):
        def status(self):
            return {"paused": True}

        def run(self, n):
            pass

        def pause(self, on):
            pass

        def call(self, method, **p):
            if method == "material":
                return {"models": [{"legacy": "4b8870d7", "content": KEY}]} if p["action"] == "model_ids" else {}
            return super().call(method, **p)
    real_game = rood_rpc.Game
    rood_rpc.Game = lambda path: ExportGame()
    try:
        import argparse
        said = None
        for command in ("export", "paint"):
            try:
                pr.export_package(argparse.Namespace(target="model", zone=None, room=None, model=KEY, model_at=None, bake=[], out=str(d / f"x-{command}"),
                                                     game="x.sock", card="", painter="aseprite"))
            except SystemExit as e:
                said = str(e)
            check(said is not None and pl.STACK_MODE_MESSAGE in said, f"{command} of a model with a stack is refused: {said}")
            said = None
    finally:
        rood_rpc.Game = real_game
    check(not list((d / "x-export").glob("*.gltf")), "...nothing was exported")

    # ---------------------------------------------------------------- a mask through Aseprite
    studio = FakeStudio()
    out = d / "mask-ase"
    spec = pl.export_layer(studio, studio.summary(), 1, "mask", "aseprite", out, socket="/nonexistent/x.sock")
    files = sorted(p.name for p in (out / "aseprite").glob("*.aseprite"))
    check(files == [f"{pr.safe(p['label'])}.aseprite" for p in studio.pages], f"one .aseprite per page: {files}")
    f = ase.read(out / "aseprite" / files[0])
    check([layer.name for layer in f.layers] == ["Game colour (reference)", "Mask"] and (f.width, f.height) == (W, H), "...the reference layer at the bottom, then Mask")
    ref = f.layers[0]
    check(ref.locked and not f.layers[1].locked and np.array_equal(ref.pixels[1:4, 2:6], studio.colour) and not ref.pixels[0].any(),
          "...the reference is locked and holds the page's game colour at the texture's box, transparent elsewhere")
    check(np.array_equal(f.layers[1].pixels[..., 0], studio.mask[1][0]) and (f.layers[1].pixels[..., 3] == 255).all(), "...the layer's mask as opaque gray")
    check(pr.safe(spec["pages"][0]["label"]) == pathlib.Path(files[0]).stem and spec["target"] == "mask" and spec["layer"] == 1, "layer.json names the model, layer, target and pages")
    bridge = pl.LayerBridge(out, rpc=["/nonexistent/x.sock"], layer=str(d / "l1"), catalog=str(d / "c1.json"))
    bridge.call_studio = bridge.sink.call = layers_rpc(studio)
    check(bridge.greeting("hi")["layers"] == [{"layer": "Mask", "channel": "mask"}], "the live bridge greets with the one layer")
    before = planes_of(studio, "mask")
    canvas = f.layers[1].pixels.copy()
    canvas[2:4, 3:5, :3] = 255
    canvas[5, 6, :3] = 0  # (a texel lowered: a stroke with the eraser)
    stem = pathlib.Path(files[0]).stem
    header = {"material": stem, "layer": "Mask", "x": 0, "y": 0, "w": W, "h": H, "canvas": [W, H]}
    undo_before = len(studio.edits)
    reply = bridge.apply(header, canvas.tobytes())
    expect = {(0, x, y) for y in (2, 3) for x in (3, 4) if before[0][0][y, x] != 255} | ({(0, 6, 5)} if before[0][0][5, 6] != 0 else set())
    check(reply["ok"] and same_but(before, planes_of(studio, "mask"), expect), f"a stroke changes exactly its texels of the stack's mask ({len(expect)} texels): {reply}")
    check(np.array_equal(studio.mask[1][0][2:4, 3:5], np.full((2, 2), 255, np.uint8)) and studio.mask[1][0][5, 6] == 0, "...up to 255 and down to 0")
    check(len(studio.edits) == undo_before + 1 and studio.edits[-1].get("set") is True, "...as one set-paint call (one studio undo entry)")
    edits = len(studio.edits)
    check(bridge.apply(header, canvas.tobytes())["note"] == "unchanged" and len(studio.edits) == edits, "the same picture again sends nothing")
    check(not bridge.apply({**header, "layer": "Metal"}, canvas.tobytes())["ok"], "a cel of another layer is refused")
    edits = len(studio.edits)
    check(not bridge.apply({**header, "layer": "Game colour (reference)"}, np.zeros((H, W, 4), np.uint8).tobytes())["ok"] and len(studio.edits) == edits,
          "a cel of the reference layer is refused and writes nothing back")

    # ---------------------------------------------------------------- an attribute through Aseprite
    studio = FakeStudio()
    out = d / "rough-ase"
    spec = pl.export_layer(studio, studio.summary(), 0, "roughness", "aseprite", out)
    f = ase.read(out / "aseprite" / f"{pr.safe(studio.pages[1]['label'])}.aseprite")
    px = f.layers[1].pixels
    check([layer.name for layer in f.layers] == ["Game colour (reference)", "Roughness"] and f.layers[0].locked and f.layers[1].name == "Roughness" and np.array_equal(px[..., 3] > 0, studio.touched[(0, "roughness")][1] > 0), "an attribute is exported as Roughness, transparent where the layer did not paint it")
    sink = pl.LayerSink(layers_rpc(studio), spec, pl.load_baseline(out, spec))
    before = planes_of(studio, "roughness", 0)
    canvas = px.copy()
    free = np.argwhere(canvas[..., 3] == 0)[0]  # a texel the layer left alone: painted now
    canvas[free[0], free[1]] = (200, 200, 200, 255)
    kept = np.argwhere(canvas[..., 3] > 0)[0]  # a painted texel: erased now
    canvas[kept[0], kept[1]] = (0, 0, 0, 0)
    sent = sink.push(spec["pages"][1]["label"], canvas)
    after = planes_of(studio, "roughness", 0)
    check(sent == 2 and same_but(before, after, {(1, int(free[1]), int(free[0])), (1, int(kept[1]), int(kept[0]))}), "painting an untouched texel and erasing a touched one changes exactly those two")
    check(after[1][0][free[0], free[1]] == 200 and after[1][1][free[0], free[1]] == 255 and after[1][1][kept[0], kept[1]] == 0, "...painted at its gray, the other untouched again")
    check(sink.push(spec["pages"][1]["label"], canvas) == 0, "...and the same picture sends nothing")
    big = FakeStudio()
    bs = pl.LayerSink(layers_rpc(big), spec, pl.load_baseline(out, spec))
    pl.CHUNK = 5
    ones = np.zeros((H, W, 4), np.uint8)
    ones[..., :3], ones[..., 3] = 7, 255
    bs.push(spec["pages"][0]["label"], ones)
    check(len(big.edits) >= 5 and all(len(e["texels"]) <= 5 for e in big.edits), "a big stroke goes in chunks of at most CHUNK texels")
    pl.CHUNK = 12000

    # ---------------------------------------------------------------- PhotoCraft: a mask, and the document listing
    studio = FakeStudio()
    out = d / "mask-pc"
    spec = pl.export_layer(studio, studio.summary(), 1, "mask", "photocraft", out, socket="/nonexistent/x.sock")
    psds = sorted((out / "photocraft").glob("*.psd"))
    raw = psds[0].read_bytes()
    check(len(psds) == 2 and raw[:4] == b"8BPS" and "Mask".encode("utf-16-be") in raw, "one .psd per page with a group named Mask")
    check(raw.index("Game colour (reference)".encode("utf-16-be")) < raw.index("Mask".encode("utf-16-be")) and b"lspf" in raw, "...the locked reference layer below it (the file lists layers bottom to top)")
    server = FakeServer()
    tokfile = d / "token"
    tokfile.write_text(TOKEN + "\n")
    server.docs = [{"path": str(p.resolve()), "revision": 1, "layers": [], "history": ["Open"]} for p in psds]
    bridge = pl.LayerBridge(out, rpc=["/nonexistent/x.sock"], layer=str(d / "l2"), catalog=str(d / "c2.json"))
    bridge.call_studio = bridge.sink.call = layers_rpc(studio)
    drawn = {"mask": None}
    renders = []

    def fake_render(conn_, headless_, size, folder, tag, kind_of=None):
        renders.append((tag, kind_of("Mask"), kind_of("Metal")))
        pic = pl.load_baseline(out, spec)[next(p["label"] for p in spec["pages"] if p["file"] == tag)].copy()  # (the group as exported, until painted in)
        if drawn["mask"] is not None:
            pic[2:4, 3:5] = (255, 255, 255, 255)
        return ({"mask": pic}, {})
    real_render = pl.pp.render_groups
    pl.pp.render_groups = fake_render
    clock, log = {"t": 0.0}, []
    link = pl.PhotoCraftLayerLink(out, bridge, ctl.Control(server.server_address[1], tokfile), say=log.append, now=lambda: clock["t"])

    def look(seconds=0.0):
        clock["t"] += seconds
        return link.step()
    try:
        before = planes_of(studio, "mask")
        look()
        look(pl.pp.SETTLE + 0.01)
        check(renders and renders[0][1:] == ("mask", None) and same_but(before, planes_of(studio, "mask"), set()), "the first look draws the group and pushes nothing: nothing painted")
        server.docs[0]["history"] = ["Open", "Brush Tool"]
        server.docs[0]["revision"] = 2
        drawn["mask"] = True
        look(1)
        look(pl.pp.SETTLE + 0.01)
        page = [i for i, p in enumerate(psds) if pathlib.Path(server.docs[0]["path"]) == p.resolve()][0]
        expect = {(page, x, y) for y in (2, 3) for x in (3, 4) if before[page][0][y, x] != 255}
        check(same_but(before, planes_of(studio, "mask"), expect) and any("mask" in line and "texels" in line for line in log),
              f"a stroke in the document changes exactly its texels in the stack's mask ({len(expect)}): {log[-1:]}")
        check(studio.edits[-1]["set"] is True and studio.edits[-1]["layer"] == 1 and studio.edits[-1]["target"] == "mask", "...by layers paint on the layer, set")
        before_polls = len(server.inspected)
        for _ in range(10):
            look(0.25)
        past = [i for i, _, n in server.inspected if i >= n]
        check(not past and len(server.inspected) > before_polls, f"ten polls issue no document.inspect past the open documents ({len(server.inspected) - before_polls} inspects, {len(past)} past)")
        check(not [1 for method in server.log if method == "ui.menu.list"][3:], "...and the Window menu is asked only for a change, not every poll: %d times" % server.log.count("ui.menu.list"))
        # a document opened later is found
        server.docs.append({"path": str(d / "other.psd"), "revision": 1, "layers": [], "history": ["Open"]})
        server.active = 2
        for _ in range(3):
            look(0.25)
        check(any(i == 2 and ok for i, ok, _ in server.inspected), "a document that was opened later is listed within a few polls")
        server.docs.pop()
        server.active = 0
        for _ in range(3):
            look(0.25)
        # without the menu: probed once past the documents, then remembered
        server.menu = False
        link.docs.rescan()
        server.inspected.clear()
        for _ in range(10):
            look(0.25)
        past = [i for i, _, n in server.inspected if i >= n]
        check(len(past) <= 1, f"with no menu to count by, ten polls probe past the documents at most once ({len(past)})")
    finally:
        pl.pp.render_groups = real_render
        link.headless.close()
        server.shutdown()

    # ---------------------------------------------------------------- the listing on its own: nothing open, then something
    server = FakeServer()
    conn = ctl.Control(server.server_address[1], tokfile)
    docs = pl.pp.Documents(conn)
    for _ in range(10):
        docs.listing()
        docs.active_path()
    check(not server.inspected and docs.listing() == [], f"with no document open nothing is inspected over ten polls ({len(server.inspected)} inspects)")
    server.docs = [{"path": str(d / "a.psd"), "revision": 1, "layers": [], "history": ["Open"]}]
    docs.rescan()
    check(len(docs.listing()) == 1 and not [1 for i, _, n in server.inspected if i >= n], "a document opened is listed after a rescan, without probing past it")
    server.shutdown()

print(f"{failures} failed" if failures else "all passed")
sys.exit(1 if failures else 0)
