#!/usr/bin/env python3
"""Files edited outside the game reload while they are watched, and only then (setting watch_files; files_due.h, pc/README.md).

    python3 pc/tests/watch_files_smoke.py [--card pc/build/test-saves] [--out DIR]

One game each in the save room, with a scratch plugin, a scratch emissive layer of the player's and (Vulkan) a copy of the shader sources:

- off (ROOD_WATCH_FILES=0): the three edited, nothing reloads while the settings file is looked at 6 times more (it is always watched: the looks at the
  others would have come), and the plugins' files are not looked at once; the layer's own Reload reads it; F1 opened, all three are found; F1 closed, a
  further edit waits again;
- setting (ROOD_WATCH_FILES empty): the platform's default is 0 on Windows and 1 elsewhere; with watch_files 0 an edited plugin does not reload, and
  settings.cfg edited to watch_files 1 brings it;
- tools (ROOD_WATCH_FILES=0, no theme file): what must work with nothing watched. A theme file that is missing (here) or bad (off) is looked for once;
  lighting_packs changed by a settings line reaches the room; an edited model alias and an added master wait, and a materials Reload brings both,
  the alias to the game's side (a pick names the entry) and the renderer's (Ashley's polygons carry its material); the editor opened, F1 closed, brings
  an edited plugin, and reads no material file again (the Reload took the masters' folder as it is); closed, a further edit waits;
- on (ROOD_WATCH_FILES=1): the same edits reload with F1 never opened.

SKIP (77) without the pinned test saves."""
import argparse
import json
import os
import pathlib
import shutil
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402

LOOKS = 6  # looks at settings.cfg (twice a second) an edit is given: 3 s, where a watcher finds one within a second
PLUGIN, ENTRY = "test.watch", "U970"
failures = []


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)


class Files:
    """The scratch files of one game, each holding a number the game can be asked for."""

    def __init__(self, out, settings):
        shutil.rmtree(out, ignore_errors=True)
        self.out, self.plugin = out, out / "plugins" / PLUGIN
        self.plugin.mkdir(parents=True)
        (out / "lights").mkdir()
        self.settings, self.layer = out / "settings.cfg", out / "emissive.json"
        self.settings.write_text(settings)
        (self.plugin / "plugin.lua").write_text(
            f'return {{ id = "{PLUGIN}", name = "Watch fixture", version = "1.0.0", api_version = 1 }}\n')
        self.vulkan = os.environ.get("ROOD_RENDERER") == "vulkan"
        self.shaders = out / "shaders"
        if self.vulkan:
            shutil.copytree(ROOT / "pc/shaders/vulkan", self.shaders)
            self.stage = (self.shaders / "scaled.frag").read_text()
        curated = json.loads((ROOT / "pc/assets/emissive/catalog.json").read_text())
        self.match = next(e["match"] for e in curated["entries"] if e.get("match"))
        self.edit(1, stage=False)

    def edit(self, n, stage=True):
        self.edit_plugin(n)
        self.edit_layer(n)
        if stage and self.vulkan:  # (a mark that changes what the stage compiles to, not what it draws)
            text = self.stage.replace("void main() {\n", f"void main() {{\n    if (gl_FragCoord.x < -{n}.0) {{ color = vec4({n}.0); return; }}\n", 1)
            assert text != self.stage, "scaled.frag's main() not found"
            (self.shaders / "scaled.frag").write_text(text)

    def edit_plugin(self, n):  # (each edit another length: a file system's times may be whole seconds)
        (self.plugin / "main.lua").write_text(
            f'rood.registry.register("{PLUGIN}", "{PLUGIN}/entry", {{ version = {n} }})\n' + "-- edited\n" * n)

    def edit_layer(self, n):
        self.layer.write_text(json.dumps({"format": 1, "entries": [
            {"id": ENTRY, "name": "watched" + " again" * n, "match": self.match, "mask": {}, "color": [1, 1, 1], "strength": n, "light": 0}]}))

    def launch(self, card, watch, **more):
        env = {"ROOD_WATCH_FILES": watch, "ROOD_PLUGINS": str(self.out / "plugins"), "ROOD_PLUGIN_DATA": str(self.out / "plugin_data"),
               "ROOD_LIGHTS": str(self.out / "lights"), "ROOD_EMISSIVE_USER": str(self.layer), "ROOD_SETTINGS": str(self.settings), **more}
        if self.vulkan:
            env["ROOD_SHADERS"] = str(self.shaders)
        return launch_at("save_room", card=card, fast=True, log=self.out / "game.log", extra_env=env)

    def plugin_seen(self, game):
        entries = game.call("lua", action="registry", kind=PLUGIN)["entries"]
        return entries[0]["data"]["version"] if entries else None

    def seen(self, game):
        """What the game has of each file: (the plugin's number, the layer's, the applied shader jobs)."""
        layer = next((e["strength"] for e in game.call("emissive")["entries"] if e["id"] == ENTRY), None)
        shaders = game.call("shaders") if self.vulkan else None
        return self.plugin_seen(game), layer, shaders["generation"] if shaders and not shaders["pending"] else -1 if shaders else 0


def looks(game, count=LOOKS):
    """Run the game until settings.cfg has been looked at `count` times more (real time: the watchers' own clock)."""
    start = game.polls()["files"]
    game.until(lambda: game.polls()["files"] >= start + count, what="the settings file's looks")


def found(game, files, want):
    """What the game has of the files once it is `want`, or after 20 s."""
    game.until(lambda: files.seen(game) == want, guard=20)
    return files.seen(game)


def key_f1(game):
    for down in (True, False):
        game.call("system", key="f1", down=down)
        game.wait_presents(4)


def ready(game, files):
    if files.vulkan:  # (the service's first poll: what is edited after it is a change)
        game.until(lambda: game.call("shaders")["scanned"], what="the shader sources read")
    looks(game, 2)


def off(out, card):
    files = Files(out / "off", "shader_reload_poll_ms 100\n")
    one = 1 if files.vulkan else 0
    theme = files.out / "theme.json"
    theme.write_text("not a theme")
    game = files.launch(card, "0", ROOD_UI_THEME=str(theme))
    try:
        ready(game, files)
        check(files.seen(game) == (1, 1, 0), f"off: the files are read as the game starts ({files.seen(game)})")
        before = game.polls()["plugins"]
        files.edit(2)
        looks(game)
        check(files.seen(game) == (1, 1, 0), f"off: edited files do not reload ({files.seen(game)}, the edit 2)")
        check(game.polls()["theme"] == 1, f"off: a bad theme file is looked at once ({game.polls()['theme']})")
        check(game.polls()["plugins"] == before, f"off: the plugins' files are not looked at ({game.polls()['plugins'] - before} looks)")
        game.call("emissive", action="reload")
        game.run(4)
        check(files.seen(game) == (1, 2, 0), f"off: the emissive layer's own Reload reads it ({files.seen(game)})")
        files.edit_layer(3)
        key_f1(game)
        check(game.call("editor_ui")["visible"], "off: F1 opens the developer overlay")
        have = found(game, files, (2, 3, one))
        check(have == (2, 3, one), f"off: opening F1 finds what was edited before ({have})")
        key_f1(game)
        check(not game.call("editor_ui")["visible"], "off: F1 closes it")
        looks(game, 2)
        files.edit(4)
        looks(game)
        check(files.seen(game) == (2, 3, one), f"off: with F1 closed again edits wait ({files.seen(game)}, the edit 4)")
    finally:
        game.close()


def pick_ashley(game):
    """RPC material pick on Ashley, up his body from the feet (y is down); {} when he is not found."""
    p = game.state()["player"]
    for up in (40, 80, 120, 160, 200, 260):
        x, y = game.call("editor_select", action="project", point=[p["x"], p["y"] - up, p["z"]])["pixel"]
        pick = game.call("material", action="pick", x=x, y=y)
        if pick.get("kind") == "model":
            return pick
    return {}


def tools(out, card):
    files = Files(out / "tools", "lighting_packs one\n")
    here = files.out
    for pack in ("one", "two"):
        shutil.copytree(ROOT / "lighting/default", here / "packs" / pack)
    masters, aliases = here / "masters", here / "aliases.json"
    shutil.copytree(ROOT / "pc/assets/materials/masters", masters)
    legacy, entry, added = "0badcafe", "watched alias", "watched_master"  # (a model id no model has)
    aliases.write_text("{}")
    (here / "catalog.json").write_text(json.dumps({"format": 2, "presets": {}, "entries": [
        {"id": entry, "object": {"models": [legacy]}, "roughness": 0.1, "specular": 1.0, "metal": 1.0}]}))
    game = files.launch(card, "0", ROOD_UI_THEME=str(here / "no-theme.json"), ROOD_LIGHTING=str(here / "packs"), ROOD_MATERIAL_MASTERS=str(masters),
                        ROOD_MODEL_ALIASES=str(aliases), ROOD_MATERIAL_CATALOG_USER=str(here / "catalog.json"))

    def layers():
        return [layer["label"] for layer in game.call("lighting", action="layers")["layers"]]

    def materials():
        """(the entry a pick on Ashley names: the game's side; whether polygons carry it: the renderer's; whether the added master is there)"""
        names = [m["name"] for m in game.call("material_instance", action="masters")["masters"]]
        return pick_ashley(game).get("object_entry"), game.call("material", action="list")["variants"]["count"] > 0, added in names

    try:
        ready(game, files)
        looks(game)
        check(game.polls()["theme"] == 1, f"tools: a missing theme file is looked for once ({game.polls()['theme']})")

        before = layers()
        game.call("settings", apply="lighting_packs one,two")
        looks(game, 2)
        check(any("one" in x for x in before) and not any("two" in x for x in before) and any("two" in x for x in layers()),
              f"tools: lighting_packs changed in the settings reaches the room ({before}, then {layers()})")

        models = (pick_ashley(game).get("object") or {}).get("models", [])
        check(len(models) == 1 and len(models[0]) == 10, f"tools: a pick names Ashley's model ({models})")
        check(materials() == ("", False, False), f"tools: no alias, so the entry is on nothing ({materials()})")
        aliases.write_text(json.dumps({legacy: models[0]}))
        master = json.loads((masters / "standard_surface.json").read_text())
        (masters / f"{added}.json").write_text(json.dumps({**master, "name": added}))
        looks(game)
        check(materials() == ("", False, False), f"tools: the edited alias and the added master wait ({materials()})")
        game.call("material", action="reload")
        want = (entry, True, True)
        game.until(lambda: materials() == want, guard=10)
        check(materials() == want, f"tools: a materials Reload brings them, the alias on both threads ({materials()})")

        reads = game.call("material_instance", action="status")["file_reads"]
        files.edit_plugin(2)
        looks(game)
        check(files.plugin_seen(game) == 1, f"tools: an edited plugin waits ({files.plugin_seen(game)})")
        p = game.state()["player"]
        camera = game.call("editor_camera", x=p["x"], y=p["y"] - 400, z=p["z"], yaw=0, pitch=0)
        game.until(lambda: files.plugin_seen(game) == 2, guard=10)
        check(files.plugin_seen(game) == 2 and camera["active"] and not game.call("editor_ui")["visible"],
              f"tools: opening the editor, F1 closed, finds it ({files.plugin_seen(game)})")
        looks(game)
        now = game.call("material_instance", action="status")["file_reads"]
        check(now == reads, f"tools: ...and the materials' files, taken by the Reload, are not read again ({reads}, {now})")
        check(not game.call("editor_camera", off=1)["active"], "tools: the editor closes")
        looks(game, 2)
        files.edit_plugin(3)
        looks(game)
        check(files.plugin_seen(game) == 2, f"tools: with it closed edits wait again ({files.plugin_seen(game)})")
    finally:
        game.close()


def setting(out, card):
    files = Files(out / "setting", "")
    game = files.launch(card, "")
    try:
        line, windows = game.call("settings", get="watch_files"), game.status()["platform"] == "windows"
        check(f"watch_files {0 if windows else 1}" in json.dumps(line), f"setting: the default is {'0 on Windows' if windows else '1'} ({line})")
        game.call("settings", apply="watch_files 0")
        ready(game, files)
        files.edit_plugin(2)
        looks(game)
        check(files.plugin_seen(game) == 1, f"setting: with watch_files 0 an edited plugin does not reload ({files.plugin_seen(game)})")
        files.settings.write_text("watch_files 1\n")
        game.until(lambda: files.plugin_seen(game) == 2, guard=20)
        check(files.plugin_seen(game) == 2, f"setting: settings.cfg edited to watch_files 1 brings it ({files.plugin_seen(game)})")
    finally:
        game.close()


def on(out, card):
    files = Files(out / "on", "shader_reload_poll_ms 100\nwatch_files 0\n")
    want = (2, 2, 1 if files.vulkan else 0)
    game = files.launch(card, "1")
    try:
        ready(game, files)
        check(files.seen(game) == (1, 1, 0), f"on: the files are read as the game starts ({files.seen(game)})")
        files.edit(2)
        have = found(game, files, want)
        check(have == want and not game.call("editor_ui")["visible"], f"on: edited files reload with F1 closed ({have})")
    finally:
        game.close()


PARTS = {"off": off, "tools": tools, "setting": setting, "on": on}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--only", choices=PARTS, help="one of the games")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no saves", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "watch_files").resolve()
    out.mkdir(parents=True, exist_ok=True)
    card = out / "saves"
    save_copy(args.card, card)
    for name in [args.only] if args.only else PARTS:
        PARTS[name](out, card)
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
