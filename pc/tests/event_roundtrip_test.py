#!/usr/bin/env python3
"""Every event script of the disc imported into a temp content tree (rood_host --events-import): each document
compiles back to the disc's bytes (the game publishes only those), the documents are the ones the disc has (counted
here by the same rules: every EVT with a script, every room entry script and door script of every zone, the
developers' test rooms included, and BATTLE.PRG's subroutine), each validates against
pc/assets/schemas/events/event-script.schema.json, and a stale manifest entry is imported again when the game starts.

    python3 pc/tests/event_roundtrip_test.py"""
import json
import os
import pathlib
import re
import struct
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
import fixture_lib as F  # noqa: E402
import rood_rpc  # noqa: E402

SCHEMA = ROOT / "pc/assets/schemas/events/event-script.schema.json"
LINE = re.compile(r"rood: events: (\d+) published, (\d+) unchanged, (\d+) failed")


def expected():
    """The document ids the disc has, by the importer's rules (pc/src/event_import.cpp)."""
    disc = F.Disc()
    ids = set()
    for name in disc.directory("EVENT"):
        if name.endswith(".EVT") and any(disc.read("EVENT/" + name)[16:64]):
            ids.add(f"evt-{int(name[:-4]):04d}")
    for zone in disc.zones():
        _, rooms, _ = F.zone_rooms(disc, zone)
        for room, name in enumerate(rooms):
            if not name:
                continue
            mpd = disc.read("MAP/" + name)
            if struct.unpack_from("<H", mpd, 20)[0]:
                ids.add(f"room-{zone:03d}-{room:02d}")
            doors, length = struct.unpack_from("<I", mpd, 24)[0], struct.unpack_from("<H", mpd, 28)[0]
            for index in range(16 if length >= 32 else 0):
                offset = struct.unpack_from("<h", mpd, doors + 2 * index)[0]
                if 0 < offset < length:
                    ids.add(f"door-{zone:03d}-{room:02d}-{index}")
    ids.add("subroutine")
    return ids


def validate(value, schema, root, where="$"):
    """The schema keywords the documents use: $ref (local), type, enum, pattern, required, properties,
    patternProperties, additionalProperties, items, minItems/maxItems, minimum/maximum."""
    if "$ref" in schema:
        node = root
        for part in schema["$ref"].removeprefix("#/").split("/"):
            node = node[part]
        return validate(value, node, root, where)
    kinds = schema.get("type")
    if kinds:
        kinds = [kinds] if isinstance(kinds, str) else kinds
        python = {"string": str, "object": dict, "array": list, "boolean": bool, "null": type(None)}
        ok = any((k == "integer" and isinstance(value, int) and not isinstance(value, bool)) or
                 (k == "number" and isinstance(value, (int, float)) and not isinstance(value, bool)) or
                 (k in python and isinstance(value, python[k])) for k in kinds)
        assert ok, f"{where}: {value!r} is not {kinds}"
    if "enum" in schema:
        assert value in schema["enum"], f"{where}: {value!r} not in {schema['enum']}"
    if isinstance(value, str) and "pattern" in schema:
        assert re.search(schema["pattern"], value), f"{where}: {value!r} does not match {schema['pattern']}"
    if isinstance(value, (int, float)) and not isinstance(value, bool):
        assert value >= schema.get("minimum", value) and value <= schema.get("maximum", value), f"{where}: {value} out of range"
    if isinstance(value, list):
        assert len(value) >= schema.get("minItems", 0) and len(value) <= schema.get("maxItems", len(value)), where
        if "items" in schema:
            for i, item in enumerate(value):
                validate(item, schema["items"], root, f"{where}[{i}]")
    if isinstance(value, dict):
        for key in schema.get("required", []):
            assert key in value, f"{where}: no {key}"
        properties, patterns = schema.get("properties", {}), schema.get("patternProperties", {})
        for key, item in value.items():
            if key in properties:
                validate(item, properties[key], root, f"{where}.{key}")
                continue
            matched = [p for p in patterns if re.search(p, key)]
            for p in matched:
                validate(item, patterns[p], root, f"{where}.{key}")
            extra = schema.get("additionalProperties", True)
            if not matched and extra is False:
                raise AssertionError(f"{where}: unexpected {key}")
            if not matched and isinstance(extra, dict):
                validate(item, extra, root, f"{where}.{key}")


def environment(work):
    return {"ROOD_RENDERER": "null", "ROOD_HEADLESS": "null", "ROOD_SETTINGS": str(work / "settings.cfg"),
            "ROOD_LIGHTS": str(work / "lights"), "ROOD_PREFABS": str(work / "prefabs"),
            "ROOD_MATERIALS_BAKED": str(work / "materials"), "ROOD_IMGUI_INI": str(work / "imgui.ini"),
            "ROOD_PLUGINS": str(work / "plugins"), "ROOD_PLUGIN_DATA": str(work / "plugin-data"),
            "ROOD_OUT": str(work), "ROOD_CARD1": str(work / "absent1.mcd"), "ROOD_CARD2": str(work / "absent2.mcd"),
            "ROOD_CONTENT": str(work / "content"), "ROOD_USER_DATA": str(work / "user-absent")}


def main():
    rood_rpc.OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="event-roundtrip-", dir=rood_rpc.OUT) as directory:
        work = pathlib.Path(directory)
        env = environment(work)
        run = subprocess.run([str(rood_rpc.BINARY), "--events-import"], cwd=ROOT, capture_output=True, text=True,
                             env={**os.environ, **env}, timeout=600)
        log = run.stdout + run.stderr
        counts = LINE.search(log)
        assert counts, f"no events line (exit {run.returncode}):\n{log[-3000:]}"
        published, unchanged, failed = map(int, counts.groups())
        assert run.returncode == 0 and failed == 0, f"exit {run.returncode}, {failed} failed:\n{log[-3000:]}"

        trees = list((work / "content").glob("*/v1"))
        assert len(trees) == 1, trees
        tree = trees[0]
        documents = {p.stem: p for p in (tree / "events").glob("*.json")}
        want = expected()
        assert set(documents) == want, (f"missing {sorted(want - set(documents))[:8]}, "
                                        f"extra {sorted(set(documents) - want)[:8]}")
        assert published == len(want) and unchanged == 0, (published, unchanged, len(want))
        kinds = {k: sum(1 for d in want if d.startswith(k)) for k in ("evt-", "room-", "door-", "subroutine")}
        assert kinds["evt-"] >= 93 and kinds["room-"] >= 386 and kinds["door-"] >= 250 and kinds["subroutine"] == 1, kinds
        print(f"{published} documents: {kinds}")

        schema = json.loads(SCHEMA.read_text())
        manifest = json.loads((tree / "manifest.json").read_text())
        for doc_id, path in sorted(documents.items()):
            doc = json.loads(path.read_text(encoding="utf-8"))
            validate(doc, schema, schema, doc_id)
            assert doc["id"] == doc_id, doc_id
            lines = {line["id"] for line in doc.get("script", {}).get("text", [])}
            for ins in doc["script"]["instructions"]:
                if ins["op"] == "show_dialog_text":
                    assert ins["text"] in lines, f"{doc_id}.{ins['id']}: {ins['text']!r} names no line"
            entry = manifest["entries"][f"events/{doc_id}.json"]
            assert entry["source_sha256"] == doc["source_sha256"] and re.match(r"rood-event-codec \d+; catalog [0-9a-f]{12}; names [0-9a-f]{12}$", entry["codec"]), entry

        test_stale_manifest_reimports(work, tree, env)


def test_stale_manifest_reimports(work, tree, env):
    """A manifest entry that no longer matches (as after a disc or codec change) is imported again at startup."""
    path = tree / "manifest.json"
    manifest = json.loads(path.read_text())
    key = "events/evt-0041.json"
    manifest["entries"][key]["source_sha256"] = "0" * 64
    path.write_text(json.dumps(manifest, indent=2))
    log = work / "game.log"
    game = rood_rpc.Game.launch(extra_env=env, fast=True, log=log)
    game.close()
    text = log.read_text(errors="replace")
    counts = LINE.search(text)
    assert counts and counts.group(1) == "1" and counts.group(3) == "0", text[-2000:]
    manifest = json.loads(path.read_text())
    doc = json.loads((tree / "events/evt-0041.json").read_text(encoding="utf-8"))
    assert manifest["entries"][key]["source_sha256"] == doc["source_sha256"], manifest["entries"][key]
    print("stale manifest entry imported again")


if __name__ == "__main__":
    main()
