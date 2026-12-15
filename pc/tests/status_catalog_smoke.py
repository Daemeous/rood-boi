#!/usr/bin/env python3
"""Exercise the real startup loader: catalogs generated into a temp content tree (ROOD_CONTENT), patched by the user
layer (ROOD_USER_DATA/catalogs/) and by a plugin's data/catalogs/ through the data layer engine."""
import json
import os
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
import rood_rpc  # noqa: E402

FILENAME = "status-timings.json"
POISON = "timing.poison-pulse"
ATTRIBUTE = "timing.attribute-modifiers"


def main():
    rood_rpc.OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="status-catalog-", dir=rood_rpc.OUT) as directory:
        work = Path(directory)
        content = work / "content"
        layer = work / "user" / "catalogs" / FILENAME
        layer.parent.mkdir(parents=True)
        env = {
            "ROOD_RENDERER": "null",
            "ROOD_HEADLESS": "null",
            "ROOD_SETTINGS": str(work / "settings.cfg"),
            "ROOD_LIGHTS": str(work / "lights"),
            "ROOD_PREFABS": str(work / "prefabs"),
            "ROOD_MATERIALS_BAKED": str(work / "materials"),
            "ROOD_IMGUI_INI": str(work / "imgui.ini"),
            "ROOD_PLUGINS": str(work / "plugins"),
            "ROOD_PLUGIN_DATA": str(work / "plugin-data"),
            "ROOD_OUT": str(work),
            "ROOD_CARD1": str(work / "absent1.mcd"),
            "ROOD_CARD2": str(work / "absent2.mcd"),
            "ROOD_CONTENT": str(content),
            "ROOD_USER_DATA": str(work / "user-absent"),
        }

        def query(api="status_timings", key=POISON):
            log = work / "game.log"
            try:
                game = rood_rpc.Game.launch(extra_env=env, fast=True, log=log)
            except rood_rpc.RpcError as error:
                raise AssertionError(log.read_text(errors="replace")) from error
            try:
                response = game.lua(f"""
                    local timings = rood.game.{api}()
                    assert(not pcall(function() timings['{key}'] = 1 end))
                    local copy = {{}}
                    for id, count in pairs(timings) do copy[id] = count end
                    return copy
                """)
                assert response["ok"], response
                return response["results"][0]
            finally:
                game.close()

        stock = query()
        trees = list(content.glob("*/v1"))
        assert len(trees) == 1 and trees[0].parent.name.startswith("SLUS_010.40-"), trees
        base = trees[0] / "catalogs" / FILENAME
        manifest = json.loads((trees[0] / "manifest.json").read_text(encoding="utf-8"))
        assert manifest["schema"] == "rood.content-manifest" and manifest["format"] == "v1", manifest
        entry = manifest["entries"][f"catalogs/{FILENAME}"]
        assert entry["source"] == "SLUS_010.40" and len(entry["source_sha256"]) == 64, entry
        assert {f"catalogs/{name}.json" for name in ("status-rules", "items", "workshop-recipes")} <= manifest["entries"].keys()
        generated = json.loads(base.read_text(encoding="utf-8"))
        assert stock == generated["timings"], stock
        schema = json.loads((ROOT / "pc/assets/schemas/catalogs/battle/status-timings.schema.json").read_text())
        definitions = schema["$defs"]["timings"]["properties"]
        assert stock.keys() == definitions.keys(), stock
        assert all(spec["minimum"] <= stock[key] <= spec["maximum"] for key, spec in definitions.items())

        stamp = base.stat().st_mtime_ns
        env["ROOD_USER_DATA"] = str(work / "user")
        changed = stock[POISON] % 255 + 1
        override = {"schema_version": 1, "table": "status-timings", "timings": {POISON: changed, ATTRIBUTE: 0}}
        layer.write_text(json.dumps(override), encoding="utf-8")
        assert query() == dict(stock, **override["timings"])
        assert base.stat().st_mtime_ns == stamp

        # The same partial file in a plugin's data/catalogs/ applies too (the user layer above it is gone).
        layer.unlink()
        plugin = work / "plugins" / "test.catalogs"
        (plugin / "data" / "catalogs").mkdir(parents=True)
        (plugin / "plugin.lua").write_text('return { id = "test.catalogs", api_version = 1 }\n', encoding="utf-8")
        (plugin / "main.lua").write_text("", encoding="utf-8")
        (plugin / "data" / "catalogs" / FILENAME).write_text(json.dumps(override), encoding="utf-8")
        assert query() == dict(stock, **override["timings"])
        # The user layer applies above the plugin's.
        layer.write_text(json.dumps({"timings": {ATTRIBUTE: 7}}), encoding="utf-8")
        assert query() == {**stock, **override["timings"], ATTRIBUTE: 7}
        shutil.rmtree(plugin)
        layer.unlink()

        def skipped(text, why, file=layer, layer_name="user", catalog=FILENAME, api="status_timings", key=POISON,
                    expect=None):
            """A layer the engine or the catalog's checks refuse is skipped and named in the log; the game starts and
            runs on the values without it (a bad patch never stops the game)."""
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_text(text, encoding="utf-8")
            assert query(api, key) == (stock if expect is None else expect)
            log = (work / "game.log").read_text(errors="replace")
            assert f"catalogs/{catalog}: skipped {layer_name}: {file}: {why}" in log, log[-3000:]
            file.unlink()

        def rejects(file, field, reason):
            """The base fails the catalog's checks: the game stops, naming the base file."""
            proc = subprocess.run(
                [str(rood_rpc.BINARY), "--window", "--skip-movies", "--fast"],
                cwd=ROOT, env=dict(os.environ, **env), capture_output=True, text=True, timeout=30,
            )
            assert proc.returncode == 1 and f"{file}: {field}: {reason}" in proc.stderr, proc.stderr

        for invalid in (0, True, 256, 1.5, "3"):
            override["timings"][POISON] = invalid
            skipped(json.dumps(override), f"timings.{POISON}: expected an integer")
        skipped('{"schema_version":1,"table":"status-timings","timings":{"bogus":1}}', "timings.bogus: unknown timing")
        skipped(json.dumps({"timings": {POISON: None}}), f"timings.{POISON}: required field")  # null removes it
        skipped('{"schema_version":1,"table":"status-timings","timings":{"timing.poison-pulse":1,'
                '"timing.poison-pulse":2}}', "duplicate key timing.poison-pulse")
        skipped('{"schema_version":1,"table":"status-timings","timings":{},}', "line")
        # A plugin's broken items.json: the game starts, the plugin's layer is skipped and named.
        broken = work / "plugins" / "test.broken"
        broken.mkdir(parents=True)
        (broken / "plugin.lua").write_text('return { id = "test.broken", api_version = 1 }\n', encoding="utf-8")
        (broken / "main.lua").write_text("", encoding="utf-8")
        skipped(json.dumps({"fields": {"name.0": "zz"}}), "name.0: expected a 24-byte hex record",
                file=broken / "data" / "catalogs" / "items.json", layer_name="plugin:test.broken", catalog="items.json")
        shutil.rmtree(broken)

        rules_base = base.with_name("status-rules.json")
        rules_layer = layer.with_name(rules_base.name)
        rules = json.loads(rules_base.read_text(encoding="utf-8"))
        mutation = "status.31.subject-mask"
        assert query("status_rules", mutation) == rules["rules"]
        assert len(rules["rules"]) == 104
        edits = {"schema_version": 1, "table": "status-rules", "rules": {mutation: 4294967295}}
        rules_layer.write_text(json.dumps(edits), encoding="utf-8")
        assert query("status_rules", mutation) == dict(rules["rules"], **edits["rules"])
        for field, invalid in [(mutation, 4294967296), (mutation, -1), ("limb.0.injury-status", 32)]:
            edits["rules"] = {field: invalid}
            skipped(json.dumps(edits), f"rules.{field}: expected an integer", file=rules_layer,
                    catalog=rules_base.name, api="status_rules", key=mutation, expect=rules["rules"])
        del rules["rules"][mutation]
        rules_base.write_text(json.dumps(rules), encoding="utf-8")
        rejects(rules_base, f"rules.{mutation}", "required field")
        rules_base.unlink()

        # A base that does not parse is generated again, and so is one whose disc sources changed (manifest sha256).
        base.write_text("{ not json", encoding="utf-8")
        assert query() == stock
        assert json.loads(base.read_text(encoding="utf-8"))["timings"] == stock
        tree_manifest = trees[0] / "manifest.json"
        changed_base = dict(generated, timings=dict(stock, **{POISON: stock[POISON] % 255 + 1}))
        base.write_text(json.dumps(changed_base), encoding="utf-8")
        assert query() == changed_base["timings"]  # current: the base is used as it is
        edited = json.loads(tree_manifest.read_text(encoding="utf-8"))
        edited["entries"][f"catalogs/{FILENAME}"]["source_sha256"] = "0" * 64
        tree_manifest.write_text(json.dumps(edited), encoding="utf-8")
        assert query() == stock
        assert json.loads(tree_manifest.read_text(encoding="utf-8"))["entries"][f"catalogs/{FILENAME}"] == entry

        del generated["timings"][POISON]
        base.write_text(json.dumps(generated), encoding="utf-8")
        rejects(base, f"timings.{POISON}", "required field")
        print("PASS: catalogs generated into the content tree with manifest entries, Lua query, user and plugin data "
              "layers, bad layers (values, unknown fields, removed required fields, a plugin's broken items.json) skipped and "
              "named while the game starts, a bad base fatal, an unparsable or stale base generated again")


if __name__ == "__main__":
    main()
