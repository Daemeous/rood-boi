#!/usr/bin/env python3
"""The data layer engine in the running game (pc/src/data_layers.cpp): RPC data and rood.data.

A temp content root holds test/sample.json = {"a": 1}; a temp user layer patches it with {"b": 2}. RPC data get gives
the merged document and its layers; rood.data.patch from a plugin adds a dynamic patch, and reloading the plugins drops
it."""
import json
from pathlib import Path
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
import rood_rpc  # noqa: E402

PATH = "test/sample.json"
PLUGIN = "rood.dev_example"


def call_fails(game, **params):
    try:
        game.call("data", **params)
    except rood_rpc.RpcError as error:
        return str(error)
    raise AssertionError(f"data {params} did not fail")


def main():
    rood_rpc.OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="data-layer-", dir=rood_rpc.OUT) as directory:
        work = Path(directory)
        env = {
            "ROOD_CONTENT": str(work / "content"),
            "ROOD_USER_DATA": str(work / "user"),
            "ROOD_SETTINGS": str(work / "settings.cfg"),
            "ROOD_PLUGINS": str(work / "plugins"),
            "ROOD_PLUGIN_DATA": str(work / "plugin-data"),
            "ROOD_IMGUI_INI": str(work / "imgui.ini"),
        }
        log = work / "game.log"
        game = rood_rpc.Game.launch(extra_env=env, fast=True, log=log)
        try:
            game.wait_title()
            tree = Path(game.call("data", action="layers", path=PATH)["layers"][0]["dir"])
            assert tree.is_relative_to(work / "content"), tree  # never the per-user folder
            (tree / PATH).parent.mkdir(parents=True, exist_ok=True)
            (tree / PATH).write_text(json.dumps({"a": 1}))
            user = work / "user" / PATH
            user.parent.mkdir(parents=True, exist_ok=True)
            user.write_text(json.dumps({"b": 2}))

            got = game.call("data", action="get", path=PATH)
            assert got["doc"] == {"a": 1, "b": 2}, got
            assert game.call("data", action="base", path=PATH)["doc"] == {"a": 1}
            layers = {entry["layer"]: entry for entry in game.call("data", action="layers", path=PATH)["layers"]}
            assert layers["base"]["state"] == "applied" and layers["user"]["state"] == "applied", layers
            assert layers["shipped"]["state"] == "absent", layers
            assert PATH in game.call("data", action="list", path="test/")["paths"]
            assert "test/none.json" in call_fails(game, action="get", path="test/none.json")
            assert "action" in call_fails(game, action="bogus", path=PATH)
            # Paths stay inside the layer folders: absolute, "..", a drive, a backslash are refused everywhere.
            outside = work / "outside.json"
            outside.write_text(json.dumps({"secret": 1}))
            for bad in (str(outside), "../outside.json", "test/../../outside.json", "C:outside.json", "test\\sample.json"):
                for action in ("get", "base", "layers"):
                    assert "path" in call_fails(game, action=action, path=bad), (action, bad)
            for bad in ("../", "/", "C:", "test/../"):
                assert "path" in call_fails(game, action="list", path=bad), bad

            game.call("lua", action="enable", plugin=PLUGIN, enabled=True)
            response = game.lua(f'rood.data.patch("{PATH}", {{c = 3}}); local d = rood.data.get("{PATH}"); '
                                f'assert(not pcall(function() d.a = 9 end)); return d.c', plugin=PLUGIN)
            assert response["ok"] and response["results"] == [3], response
            assert game.call("data", action="get", path=PATH)["doc"] == {"a": 1, "b": 2, "c": 3}
            # A plugin without a data/ folder still has its place in the order: its code patch sits below the user layer.
            assert not (ROOT / "pc/plugins" / PLUGIN / "data").exists()
            response = game.lua(f'return rood.data.patch("{PATH}", {{b = 5}})', plugin=PLUGIN)
            assert response["ok"], response
            assert game.call("data", action="get", path=PATH)["doc"] == {"a": 1, "b": 2, "c": 3}
            order = [e["layer"] for e in game.call("data", action="layers", path=PATH)["layers"]]
            assert order.index("dynamic:" + PLUGIN) < order.index("user"), order
            response = game.lua(f'local l = rood.data.layers("{PATH}"); local out = {{}} '
                                f'for _, e in ipairs(l) do out[e.layer] = e.state end return out', plugin=PLUGIN)
            assert response["ok"] and response["results"][0]["dynamic:" + PLUGIN] == "applied", response
            for bad in ("../outside.json", str(outside), "C:outside.json"):
                for fn in ("get", "base", "layers"):
                    response = game.lua(f'return rood.data.{fn}({json.dumps(bad)})', plugin=PLUGIN)
                    assert response["ok"] and response["results"][0] is None and "path" in response["results"][1], response
                response = game.lua(f'return rood.data.patch({json.dumps(bad)}, {{x = 1}})', plugin=PLUGIN)
                assert not response["ok"] and "path" in response["error"], response
            # Numbers keep their kind: whole numbers in range are integers, others (1e300, 0.5) floats.
            (tree / "test/numbers.json").write_text('{"big": 1e300, "half": 0.5, "whole": 7, "low": -9007199254740992}')
            response = game.lua('local d = rood.data.get("test/numbers.json") '
                                'return math.type(d.big), d.big == 1e300, math.type(d.half), math.type(d.whole), '
                                'math.type(d.low)', plugin=PLUGIN)
            assert response["ok"] and response["results"] == ["float", True, "float", "integer", "integer"], response
            response = game.lua('return rood.data.get("test/none.json")', plugin=PLUGIN)
            assert response["ok"] and response["results"][0] is None and "test/none.json" in response["results"][1], response

            game.call("lua", action="reload")
            assert game.call("data", action="get", path=PATH)["doc"] == {"a": 1, "b": 2}
        except Exception:
            print(log.read_text(errors="replace")[-4000:], file=sys.stderr)
            raise
        finally:
            game.close()
        print("PASS: RPC data get/base/layers/list, rood.data get/patch/layers, dynamic patches dropped on reload")


if __name__ == "__main__":
    main()
