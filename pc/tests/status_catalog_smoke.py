#!/usr/bin/env python3
"""Exercise the real startup loader with isolated base and override catalogs."""
import json
import os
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
        base = work / "base" / FILENAME
        layer = work / "layer" / FILENAME
        layer.parent.mkdir()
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
            "ROOD_CATALOGS": str(base.parent),
            "ROOD_CATALOG_OVERRIDES": "",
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
        generated = json.loads(base.read_text(encoding="utf-8"))
        assert stock == generated["timings"], stock
        schema = json.loads((ROOT / "pc/assets/schemas/catalogs/battle/status-timings.schema.json").read_text())
        definitions = schema["$defs"]["timings"]["properties"]
        assert stock.keys() == definitions.keys(), stock
        assert all(spec["minimum"] <= stock[key] <= spec["maximum"] for key, spec in definitions.items())

        stamp = base.stat().st_mtime_ns
        env["ROOD_CATALOG_OVERRIDES"] = str(layer.parent)
        changed = stock[POISON] % 255 + 1
        override = {"schema_version": 1, "table": "status-timings", "timings": {POISON: changed, ATTRIBUTE: 0}}
        layer.write_text(json.dumps(override), encoding="utf-8")
        assert query() == dict(stock, **override["timings"])
        assert base.stat().st_mtime_ns == stamp

        def rejects(file, field, reason):
            proc = subprocess.run(
                [str(rood_rpc.BINARY), "--window", "--skip-movies", "--fast"],
                cwd=ROOT, env=dict(os.environ, **env), capture_output=True, text=True, timeout=30,
            )
            assert proc.returncode == 1 and f"{file}: {field}: {reason}" in proc.stderr, proc.stderr

        for invalid in (0, True, 256, 1.5, "3"):
            override["timings"][POISON] = invalid
            layer.write_text(json.dumps(override), encoding="utf-8")
            rejects(layer, f"timings.{POISON}", "expected an integer")
        layer.write_text('{"schema_version":1,"table":"status-timings","timings":{"bogus":1}}', encoding="utf-8")
        rejects(layer, "timings.bogus", "unknown timing")
        layer.write_text('{"schema_version":1,"table":"status-timings","timings":{"timing.poison-pulse":1,'
                         '"timing.poison-pulse":2}}', encoding="utf-8")
        rejects(layer, f"timings.{POISON}", "duplicate field")
        layer.write_text('{"schema_version":1,"table":"status-timings","timings":{},}', encoding="utf-8")
        rejects(layer, "$", "line")
        env["ROOD_CATALOG_OVERRIDES"] = ""
        rules_base = base.with_name("status-rules.json")
        rules_layer = layer.with_name(rules_base.name)
        rules = json.loads(rules_base.read_text(encoding="utf-8"))
        mutation = "status.31.subject-mask"
        assert query("status_rules", mutation) == rules["rules"]
        assert len(rules["rules"]) == 104
        env["ROOD_CATALOG_OVERRIDES"] = str(layer.parent)
        layer.unlink()
        edits = {"schema_version": 1, "table": "status-rules", "rules": {mutation: 4294967295}}
        rules_layer.write_text(json.dumps(edits), encoding="utf-8")
        assert query("status_rules", mutation) == dict(rules["rules"], **edits["rules"])
        for field, invalid in [(mutation, 4294967296), (mutation, -1), ("limb.0.injury-status", 32)]:
            edits["rules"] = {field: invalid}
            rules_layer.write_text(json.dumps(edits), encoding="utf-8")
            rejects(rules_layer, f"rules.{field}", "expected an integer")
        env["ROOD_CATALOG_OVERRIDES"] = ""
        del rules["rules"][mutation]
        rules_base.write_text(json.dumps(rules), encoding="utf-8")
        rejects(rules_base, f"rules.{mutation}", "required field")
        rules_base.unlink()
        del generated["timings"][POISON]
        base.write_text(json.dumps(generated), encoding="utf-8")
        rejects(base, f"timings.{POISON}", "required field")
        print("PASS: generated catalog, Lua query, field overrides, required fields, range/type diagnostics and strict JSON")


if __name__ == "__main__":
    main()
