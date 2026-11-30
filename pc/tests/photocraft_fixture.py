"""A tiny paint package for the PhotoCraft tests: one 8 x 6 texture on two room groups (pc/tests/aseprite_test.py's), with a game metal and
roughness map under group 0x100 and nothing under group 0x200."""
import hashlib
import hmac
import json
import pathlib
import socketserver
import sys
import threading

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
import paint_roundtrip as pr  # noqa: E402
import room_blender as rb  # noqa: E402


def make_package(d, name="pkg", photocraft=True):
    d = pathlib.Path(d)
    positions = np.array([[[0, 0, 0], [512, 0, 0], [0, 0, 512]], [[512, 0, 0], [512, 0, 512], [0, 0, 512]]], np.float32)
    colours = np.full((2, 3, 3), 0.5, np.float32)
    tris = [{"tpage": 17, "clut": 1, "group": 0, "flags": 0, "uv": [[0, 0], [7, 0], [0, 5]], "polygon": 0x108},
            {"tpage": 17, "clut": 1, "group": 1, "flags": 0, "uv": [[7, 0], [7, 5], [0, 5]], "polygon": 0x208}]
    uses = [{"key": "aaaaaaaaaa", "tpage": 17, "clut": 1, "box": [0, 0, 7, 5]}]
    found = rb.assign(tris, uses)
    groups = [{"offset": 0x100, "first": 0x108, "end": 0x128}, {"offset": 0x200, "first": 0x208, "end": 0x228}]
    textures = {"aaaaaaaaaa": {"w": 8, "h": 6, "box": [0, 0, 7, 5], "tpage": 17, "clut": 1}}
    labels, split = rb.split_shared(tris, found, groups, textures, always=True)
    base = np.zeros((6, 8, 4), np.uint8)
    base[..., :3] = (139, 98, 65)
    base[..., 3] = 255
    bake = d / "bake"
    (bake / "aaaaaaaaaa" / "@g100").mkdir(parents=True, exist_ok=True)
    Image.fromarray(np.full((6, 8), 120, np.uint8), "L").save(bake / "aaaaaaaaaa" / "@g100" / "roughness.png")
    Image.fromarray(np.tile(np.arange(8, dtype=np.uint8) * 20, (6, 1)), "L").save(bake / "aaaaaaaaaa" / "@g100" / "metal.png")
    pkg = d / name
    pkg.mkdir()
    pr.write_package(pkg, positions, colours, tris, found, split, labels, {"aaaaaaaaaa": base}, {"target": "room", "zone": 9, "room": 17},
                     pr.seed_layers([bake]), photocraft=photocraft)
    return pkg


TOKEN = "ab" * 32


class FakeServer(socketserver.ThreadingTCPServer):
    """A PhotoCraft's control port: the challenge handshake (holding TOKEN) and a few commands over fake documents:
    self.docs = [{"path", "revision", "layers": [{"id", "name", "visible"}...]}], self.active = index; self.menu False: no ui.menu.list;
    self.inspected: every document.inspect asked as (index, by index, documents open)."""
    allow_reuse_address = True
    daemon_threads = True

    def __init__(self, token=TOKEN):
        class Handler(socketserver.StreamRequestHandler):
            def handle(h):
                authed, cnonce, snonce = False, None, None
                for line in h.rfile:
                    req = json.loads(line)
                    m, p, i = req["method"], req.get("params") or {}, req["id"]
                    self.log.append(m if m != "engine.execute" else p["command"])

                    def reply(result=None, error=None):
                        h.wfile.write((json.dumps({"id": i, "ok": error is None, **({"result": result} if error is None else {"error": error})}) + "\n").encode())
                    if m == "auth.challenge":
                        cnonce, snonce = p["clientNonce"], "cd" * 32
                        reply({"serverNonce": snonce, "serverProof": hmac.new(self.token.encode(), f"photocraft-control-v1 server\n{cnonce}\n{snonce}".encode(), hashlib.sha256).hexdigest()})
                    elif m == "auth":
                        want = hmac.new(self.token.encode(), f"photocraft-control-v1 client\n{cnonce}\n{snonce}".encode(), hashlib.sha256).hexdigest()
                        authed = hmac.compare_digest(p.get("proof", ""), want)
                        reply({"authenticated": True}) if authed else reply(error="authentication required")
                    elif not authed:
                        reply(error="authentication required")
                        return
                    else:
                        self.handle_request(m, p, reply)
        self.token, self.log, self.docs, self.active, self.menu, self.inspected = token, [], [], 0, True, []
        super().__init__(("127.0.0.1", 0), Handler)
        threading.Thread(target=self.serve_forever, daemon=True).start()

    def handle_request(self, method, p, reply):
        if method == "app.save":
            reply({"path": p.get("path"), "warnings": []})
            return
        if method == "ui.menu.list":  # (the Window menu ends with the open documents, window.document.<index>: the count without an error)
            if not self.menu:
                return reply(error="unknown method ui.menu.list")
            return reply({"menu": [{"id": "window.arrange"}, *({"id": f"window.document.{i}", "checked": i == self.active} for i in range(len(self.docs)))]})
        if "command" not in p:
            return reply(error=f"unknown method {method}")
        c, q = p["command"], p.get("params") or {}
        if c == "document.inspect":
            i = q.get("document", self.active)
            self.inspected.append((i, q.get("document") is not None, len(self.docs)))  # (the index asked, whether by index, the documents open)
            if not self.docs:
                return reply(error="command `document.inspect` is not available right now: no document open")
            if i >= len(self.docs):
                return reply(error=f"no document at index {i}")
            doc = self.docs[i]
            return reply({"path": doc["path"], "revision": doc["revision"], "layers": doc["layers"], "history": doc.get("history", ["Open"]),
                          "canUndo": len(doc.get("history", ["Open"])) > 1, "canRedo": False,
                          "hasSelection": doc.get("sel", False), "selectionBounds": doc.get("sel_bounds"), "quickMask": False})
        reply(error=f"unknown command {c}")
