#!/usr/bin/env python3
"""Open in Studio (pc/src/editor_inspect.cpp, studio.cpp; pc/docs/Model_Studio.md):

    python3 pc/tests/open_in_studio_smoke.py [--card ...] [--out DIR] [--shots DIR]

The game in the card's save room with the editor open. Every model the room draws is picked through RPC editor_inspect pick (a grid of
pixels, the way a click picks), selected, and the registered command studio.open_selected run through RPC editor_command (the command the
Details button runs): the studio is entered and holds exactly that model, framed and drawn, its content key the picked one. The room's
training dummy is Character 94 and Ashley Character 00 (the key maps to the kind and id: every model a
zone file holds is one of the catalog's, checked over the disc's 455 ZUDs); an enemy and a weapon, which the room does not draw, come back from their keys too. Also: RPC studio summon {key} and its refusal of a key no model has, the commands' enabled state, rood-studio
started as a detached child (studio launch_app) and asked for its state, and `rood-studio --model KEY` (its executable run on its own: the
model loaded from the disc has that key)."""
import argparse
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from rood_rpc import OUT, Deadline, RpcError  # noqa: E402
import editor_selection_smoke as es  # noqa: E402
from photo_foundation_smoke import ppm  # noqa: E402


def run(args):
    private = pathlib.Path(tempfile.mkdtemp(prefix="open-in-studio-"))  # the game's socket and the child's, beside each other
    os.environ["ROOD_RPC"] = str(private / "rpc-live.sock")
    work = pathlib.Path(args.out) if args.out else OUT / "open_in_studio"
    env = {"ROOD_STUDIO": str(private / "studio.json"), "ROOD_PAUSED_REDRAW_HZ": "60", "ROOD_GI": "1"}
    s = es.start(args, "open_in_studio", extra_env=env)
    if s is None:
        return 77
    g = s.game
    check = s.check
    shots = pathlib.Path(args.shots or os.environ.get("OPEN_IN_STUDIO_SHOTS") or "") if (args.shots or os.environ.get("OPEN_IN_STUDIO_SHOTS")) else None
    if shots:
        shots.mkdir(parents=True, exist_ok=True)
    child = None
    try:
        def inspect(**p):
            return g.call("editor_inspect", **p)

        def studio(**p):
            return g.call("studio", **p)

        def settled(what, timeout=60):
            deadline = Deadline(timeout)
            while True:
                st = studio()
                if st["entered"] and st["settled"] and st["framed"] and g.call("photo")["phase"] == "held":
                    g.wait_presents(3)
                    return st
                if deadline.passed():
                    check(False, f"{what}: the studio did not settle ({st})")
                    raise SystemExit(1)
                time.sleep(0.02)

        def shot(name):
            path = pathlib.Path(s.out) / f"{name}.ppm"
            path.unlink(missing_ok=True)
            g.call("present_dump", path=str(path))
            if not rood_rpc.wait_for_file(path, 30):
                raise RpcError("no frame presented")
            w, h, data = ppm(path)
            img = np.frombuffer(data, np.uint8).reshape(h, w, 3)
            path.unlink()
            Image.fromarray(img).save(pathlib.Path(s.out) / f"{name}.png")
            if shots:
                Image.fromarray(img).save(shots / f"{name}.png")
            return img

        cmds = {c["id"]: c for c in g.call("editor_command", action="list")["commands"]}
        check("studio.open_selected" in cmds and cmds["studio.open_selected"]["title"] == "Open in Studio"
              and "studio.open_selected_app" in cmds, "Open in Studio is a registered command (the palette, menus, RPC and Lua have it)")
        check(not cmds["studio.open_selected"]["enabled"], "nothing selected: the command is off")
        try:
            g.call("editor_command", action="run", id="studio.open_selected")
        except RpcError:
            pass
        check(not studio()["entered"], "running it with nothing selected does nothing")

        # ---- pick every model the room draws, as a click does ----
        found = {}
        steps = [i / 24 for i in range(1, 24)]
        for v in steps:
            for u in steps:
                r = inspect(action="pick", u=u, v=v, select=False)
                if r.get("valid") and r["kind"] == "model" and r["id"] not in found:
                    found[r["id"]] = r
        check(len(found) >= 2, f"the room's models picked through the view: {sorted((r['label'], r['content_key']) for r in found.values())}")
        check(all(r["content_key"] and len(r["content_key"]) == 10 for r in found.values()), "each has its content key")
        for ident, r in sorted(found.items()):
            key = r["content_key"]
            # select it as a click does, then the command
            g.call("editor_select", action="set", ids=[ident])
            check(g.call("editor_command", action="list", query="Open in Studio")["commands"][0]["enabled"] is True,
                  f"{r['label']}: the command is on with a model selected")
            run_cmd = g.call("editor_command", action="run", id="studio.open_selected")
            check(run_cmd["ran"], f"{r['label']} ({key}): Open in Studio ran")
            st = settled(r["label"])
            item = st["item"]
            check(item is not None and item["key"] == key and st["models"] == [key],
                  f"{r['label']}: the studio holds exactly that model ({item and item['kind']} {item and item['id']} {item and item['name']}; "
                  f"key {item and item['key']}, drawn {st['models']}, picked {key})")
            check(st["slot"] >= 1 and st["message"] == "" and "box" in st, f"{r['label']}: built on the stage, framed and drawn (slot {st['slot']}, {st['info']})")
            img = shot(f"{r['label'].replace(' ', '_')}_{key}")
            share = float((np.abs(img.astype(int) - img[5:6, 5:6].astype(int)).max(axis=2) > 12).mean())
            check(share > 0.01, f"{r['label']}: the model is in the picture ({share * 100:.1f}% of it is not backdrop)")
            studio(action="leave")
            deadline = Deadline(60)
            while studio()["entered"] or studio()["leaving"] or g.call("photo")["owners"]:
                if deadline.passed():
                    check(False, "leaving the studio")
                    break
                time.sleep(0.02)
        # ---- RPC: summon by key, refused for a key no model has ----
        key = next(iter(found.values()))["content_key"]
        studio(action="enter")
        st = studio(action="summon", key=key)
        check(st["item"] is not None and st["item"]["key"] == key, f"RPC studio summon {{key}} (the studio is entered by the command or `enter`; item {st['item']})")
        for bad in ("0000000001", "zzz"):
            try:
                studio(action="summon", key=bad)
                check(False, f"summon of the key {bad} no model has is refused")
            except RpcError as e:
                check("no model" in str(e), f"summon of the key {bad} no model has is refused ({e})")

        # ---- the models the room does not draw: a Bestiary enemy and a weapon, each found by its key (kind and id come back) ----
        keys = {}
        for kind, ident in (("enemy", 14), ("weapon", 1), ("character", 3)):
            k = studio(action="summon", kind=kind, id=ident)["item"]["key"]
            back = studio(action="summon", key=k)["item"]
            keys[kind] = k
            # (a model two files share, an enemy that is a character's model, is found as the first: the same model, the same key)
            check(k and back["key"] == k and ((back["kind"], back["id"]) == (kind, ident) or kind == "enemy"),
                  f"{kind} {ident}: its key {k} finds {back['kind']} {back['id']} ({back['name']}), the same model")
        st = studio(action="open", key=keys["enemy"])
        st = settled("enemy")
        check(st["models"][0] == keys["enemy"] and st["slot"] >= 1,
              f"open {{key}} (what the command runs) holds the enemy on the stage ({st['item']['name']}, drawn {st['models']})")
        shot(f"enemy_{keys['enemy']}")
        index = studio()["key_index"]
        check(index["models"] > 400, f"the key index covers the catalog ({index['models']} models, built in {index['seconds']:.2f} s)")
        studio(action="leave")

        # ---- rood-studio on the model, a detached child ----
        key = keys["enemy"]
        r = studio(action="launch_app", key=key)
        pid = r["app"]["pid"]
        child = pid
        exe = os.readlink(f"/proc/{pid}/exe") if os.path.exists(f"/proc/{pid}/exe") else ""
        check(exe.endswith("/rood-studio") and str(ROOT) in os.path.realpath(exe) or os.path.realpath(exe).endswith("/boot64/rood-studio"),
              f"launch_app started rood-studio as a child process ({exe})")
        sock = private / "rpc-studio.sock"
        deadline = Deadline(120)
        while not rood_rpc.listening(str(sock)):
            if deadline.passed() or not os.path.exists(f"/proc/{pid}"):
                break
            time.sleep(0.2)
        if check(rood_rpc.listening(str(sock)), "the child listens on rpc-studio.sock beside the game's socket"):
            app = rood_rpc.Game(str(sock))
            deadline = Deadline(120)
            while True:
                st = app.call("studio")
                if st["item"] and st["models"]:
                    break
                if deadline.passed():
                    break
                time.sleep(0.2)
            check(st["item"] is not None and st["item"]["key"] == key and key in st["models"],
                  f"rood-studio holds the model and draws it (key {key}: {st['item']}, drawn {st['models']})")
            # painting: the live link's model key is what the studio draws, in either studio
            check(key in st["models"], "the paint link's key (studio state models) is the picked model's: paint_roundtrip --model studio finds it")
            if shots:
                path = shots / f"rood-studio_{key}.ppm"
                path.unlink(missing_ok=True)
                app.call("present_dump", path=str(path))
                if rood_rpc.wait_for_file(path, 30):
                    w, h, data = ppm(path)
                    Image.fromarray(np.frombuffer(data, np.uint8).reshape(h, w, 3)).save(shots / f"rood-studio_{key}.png")
                path.unlink(missing_ok=True)
        # ---- rood-studio --model KEY, on its own ----
        binary = rood_rpc.BUILD / "rood-studio"
        e = {**os.environ, "ROOD_GI": "0", "ROOD_ARCH": "64", "ROOD_RPC": str(private / "rpc-flag.sock"), "ROOD_STUDIO": str(private / "studio-flag.json")}
        e.pop("DISPLAY", None), e.pop("WAYLAND_DISPLAY", None)
        e["SDL_VIDEO_DRIVER"] = "offscreen"
        for tag, k in (("enemy", key), ("a key no model has", "0000000001")):
            p = subprocess.run([str(binary), "--window", "--skip-movies", "--fast", "--model", k, "--frames", "2", "--dump", str(private / "flag.ppm")],
                               cwd=ROOT, env=e, capture_output=True, text=True, timeout=240)
            log = "\n".join(line for line in p.stderr.splitlines() if "[rood-studio]" in line)
            if tag == "enemy":
                check(p.returncode == 0 and f"key {k}" in log, f"rood-studio --model {k}: loaded, its key {k}\n{log}")
            else:
                check(p.returncode != 0 and "no model of the disc" in log, f"rood-studio --model with {tag} refuses it\n{log}")
    finally:
        if child:
            try:
                if os.path.realpath(f"/proc/{child}/exe").endswith("/rood-studio"):
                    os.kill(child, 15)
            except OSError:
                pass
        status = es.finish(s, "Open in Studio: every picked model on the stage")
        shutil.rmtree(private, ignore_errors=True)
    return status


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(es.pinned_card()))
    parser.add_argument("--out", help="logs and pictures")
    parser.add_argument("--shots", help="also write the pictures here")
    return run(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
