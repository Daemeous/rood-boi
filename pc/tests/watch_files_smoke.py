#!/usr/bin/env python3
"""Files edited outside the game reload while they are watched, and only then (setting watch_files; files_due.h, pc/README.md).

    python3 pc/tests/watch_files_smoke.py [--card pc/build/test-saves] [--out DIR]

One game each in the save room, with a scratch plugin, a scratch emissive layer of the player's and (Vulkan) a copy of the shader sources:

- off (ROOD_WATCH_FILES=0): the three edited, nothing reloads while the settings file is looked at 6 times more (it is always watched: the looks at the
  others would have come), and the plugins' files are not looked at once; the layer's own Reload reads it; F1 opened, all three are found; F1 closed, a
  further edit waits again;
- setting (ROOD_WATCH_FILES empty): the platform's default is 0 on Windows and 1 elsewhere; with watch_files 0 an edited plugin does not reload, and
  settings.cfg edited to watch_files 1 brings it;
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

    def launch(self, card, watch):
        env = {"ROOD_WATCH_FILES": watch, "ROOD_PLUGINS": str(self.out / "plugins"), "ROOD_PLUGIN_DATA": str(self.out / "plugin_data"),
               "ROOD_LIGHTS": str(self.out / "lights"), "ROOD_EMISSIVE_USER": str(self.layer), "ROOD_SETTINGS": str(self.settings)}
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
    game = files.launch(card, "0")
    try:
        ready(game, files)
        check(files.seen(game) == (1, 1, 0), f"off: the files are read as the game starts ({files.seen(game)})")
        before = game.polls()["plugins"]
        files.edit(2)
        looks(game)
        check(files.seen(game) == (1, 1, 0), f"off: edited files do not reload ({files.seen(game)}, the edit 2)")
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


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="a directory for the runs")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no saves", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "watch_files").resolve()
    out.mkdir(parents=True, exist_ok=True)
    card = out / "saves"
    save_copy(args.card, card)
    for part in (off, setting, on):
        part(out, card)
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
