#!/usr/bin/env python3
"""The Windows build run under Wine: rood.exe (pc/build/win64) from its start to a room of the pinned saves, against
the Linux build given the same input.

    python3 pc/tools/build_boot.py --arch 64 --battle --target windows --nrd off      first
    python3 pc/tests/windows_smoke.py [--card SAVES] [--exe rood.exe]

1. rood.exe starts, reaches the title, loads the newest save, runs on in its room with the pad held, and quits with
   status 0. A crash, a hang or any other status fails.
2. At the title, in the room and after the walk, what the RPC reads (state, battle_state: Ashley's health, the zone and
   room, every actor's record) is what the Linux build reads at the same vsync.
3. A plugin that asks for the player gets him: rood.game.ashley(), rood.game.room() and rood.game.inventory(), from a
   plugin of the test's own in its tick, equal to the Linux build's.
   The game's memory read by name (RPC field, from the exe's own layout table) has him at the same place.
4. Save states: after a return to a mark in the same process, and in a new process that resumes a saved file, the next
   vsyncs read as they did the first time.
5. The presented picture of the title and of the room, through Wine's Vulkan (kept in the output directory), is not
   blank and is the Linux build's within a small difference.

Nothing reaches the desktop: SDL's offscreen driver, no display for Wine, no sound driver, no menu entries
(shared_cache.wine_env). Skipped (77) without Wine, without the Windows build, or when the sources changed after it.

What it cannot show, because Wine stands in for Windows: the Windows graphics driver, WASAPI, windows and focus,
gamepads, where Windows places memory, its file locking and its console.
"""
import argparse
import json
import os
import pathlib
import shutil
import socket
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
os.environ.setdefault("ROOD_ARCH", "64")
import checkpoints  # noqa: E402
import rood_rpc  # noqa: E402
import shared_cache  # noqa: E402
from test_saves import default_save  # noqa: E402

PLUGIN = "test.windows"
# Read in the plugin's tick, as a plugin of a player's does; the test then reads what the tick kept.
PLUGIN_MAIN = """
SEEN = { ticks = 0 }
rood.on("tick", function()
  SEEN.ticks = SEEN.ticks + 1
  SEEN.ashley, SEEN.room, SEEN.inventory = rood.game.ashley(), rood.game.room(), rood.game.inventory()
end)
"""
PLUGIN_READ = """
local a, r, i = SEEN.ashley, SEEN.room, SEEN.inventory
return SEEN.ticks, a and a.hp, a and a.max_hp, a and a.mp, a and a.position.x, a and a.position.z,
  r and r.zone, r and r.room, r and r.name, i and i.counts.weapons.count, i and i.counts.misc.count
"""
WALK = 300  # vsyncs in the room after the first reading
LATER = 60  # vsyncs after the save state
PICTURE_DIFFERENCE = 2.0  # mean of |difference| over a picture's channels, of 255


def skip(why):
    print(f"SKIP: {why}")
    sys.exit(77)


def newer_source(exe):
    """A file the Windows build was made from that changed after it, None when there is none (or the build kept no list)."""
    try:
        read = json.loads((exe.parent / "build-stamp.json").read_text())["deps"]
    except (OSError, ValueError, KeyError):
        read = []
    built = exe.stat().st_mtime
    own = (p for p in (ROOT / "pc/src").rglob("*") if p.suffix in (".c", ".cpp", ".h", ".zig"))
    for path in [pathlib.Path(p) for p in read] + list(own):
        try:
            if path.stat().st_mtime > built:
                return path
        except OSError:
            return path
    return None


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def picture(game, path):
    game.present_screenshot(path)
    return path


def play(name, binary, out, card, tcp, states=False):
    """One build's run: {point: what was read there} and the pictures' paths. states: also from a mark and a saved state."""
    work = out / name
    shutil.rmtree(work, ignore_errors=True)
    plugin = work / "plugins" / PLUGIN
    plugin.mkdir(parents=True)
    (plugin / "plugin.lua").write_text(f'return {{ id = "{PLUGIN}", version = "1.0.0", api_version = 1 }}\n')
    (plugin / "main.lua").write_text(PLUGIN_MAIN)
    env = {"ROOD_OUT": str(work), "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_LIGHTS": str(work / "lights"),
           "ROOD_PREFABS": str(work / "prefabs"), "ROOD_SAVE_DIR": str(work / "saves"),
           "ROOD_CONTENT": str(work / "content"), "ROOD_STATES_DIR": str(work / "states"),
           "ROOD_PLUGINS": str(work / "plugins"), "ROOD_PLUGIN_DATA": str(work / "plugin-data"),
           "ROOD_WINDOW": "960x720",
           # (a pipeline cache each: the two drivers' interfaces are not the same)
           "ROOD_VK_PIPELINE_CACHE": str(out / f"{name}-pipelines.bin")}
    rood_rpc.BINARY = binary
    start = time.monotonic()
    read, pictures = {}, {}

    def launch(log, **more):
        try:
            return rood_rpc.Game.launch(fast=True, card=card, headless="egl", log=work / log, extra_env=env,
                                        socket_path=f"tcp:{free_port()}" if tcp else None, **more)
        except rood_rpc.RpcError as e:
            print((work / log).read_text(errors="replace")[-3000:])
            sys.exit(f"FAIL: {name}: {e}")

    def look(point, plugin=True):
        read[point] = {"vsync": game.status()["vsync"], "state": game.state(), "battle_state": game.call("battle_state")}
        if not plugin:  # (its own count of ticks is no part of a save state)
            return
        eval_ = game.lua(PLUGIN_READ, plugin=PLUGIN)
        assert eval_["ok"], f"{name}, {point}: the plugin's read failed: {eval_}"
        read[point]["plugin"] = eval_["results"]
        if point != "title":  # (by name, from the layout table each build writes beside its executable)
            read[point]["by name"] = game.data("vs_actors_actorRecords[0]->instance.position", 6).hex()

    def finish(log, done):
        """The game's clean end: status 0 and no crash in its log."""
        process = game.processes[0]
        game.close()
        code, text = process.poll(), (work / log).read_text(errors="replace")
        end = f"{game.killed or f'status {code}'}; the end of its log:\n" + "\n".join(text.splitlines()[-25:])
        if not done:
            print(f"{name}: failed, {end}")
            return
        assert not game.killed and code == 0 and "[crash]" not in text, f"{name}: {end}"

    done = False
    game = launch("game.log")
    try:
        opened = time.monotonic() - start
        game.call("graphics", interpolate=False)
        checkpoints.title(game)
        look("title")
        pictures["title"] = picture(game, work / "title.png")
        titled = time.monotonic() - start
        checkpoints.CHECKPOINTS["save_room"][2](game, checkpoints.CHECKPOINTS["save_room"][1])
        look("room")
        pictures["room"] = picture(game, work / "room.png")
        game.hold("up", WALK // 3)
        game.hold("left", WALK // 3)
        game.run(WALK // 3)
        look("walk")
        state = work / "walk.snap"
        if states:
            game.call("snapshot", action="save", path=str(state))
            game.mark()
        game.run(LATER)
        look("later", plugin=False)
        if states:
            game.rewind()
            game.run(LATER)
            look("later, from the mark", plugin=False)
        done = True
    finally:
        finish("game.log", done)
    if states:
        done = False
        game = launch("resumed.log", snapshot=state)
        try:
            game.run(LATER)
            look("later, in a new process", plugin=False)
            done = True
        finally:
            finish("resumed.log", done)
    print(f"{name}: the RPC after {opened:.1f} s, the title after {titled:.1f} s, done after {time.monotonic() - start:.1f} s; status 0")
    return read, pictures


def differences(a, b, at=""):
    if isinstance(a, dict) and isinstance(b, dict) and a.keys() == b.keys():
        return [d for k in a for d in differences(a[k], b[k], f"{at}.{k}" if at else k)]
    if isinstance(a, list) and isinstance(b, list) and len(a) == len(b):
        return [d for i, (x, y) in enumerate(zip(a, b)) for d in differences(x, y, f"{at}[{i}]")]
    return [] if a == b else [f"{at}: Windows {a!r}, Linux {b!r}"]


def compare_pictures(point, windows, linux):
    from PIL import Image, ImageChops, ImageStat
    a, b = Image.open(windows).convert("RGB"), Image.open(linux).convert("RGB")
    assert a.size == b.size, f"{point}: the picture is {a.size} on Windows, {b.size} on Linux"
    spread = max(ImageStat.Stat(a).stddev)
    assert spread > 4, f"{point}: the Windows build's picture is blank (spread {spread:.1f}): {windows}"
    apart = sum(ImageStat.Stat(ImageChops.difference(a, b)).mean) / 3
    print(f"{point}: {windows}, {a.size[0]} x {a.size[1]}, {apart:.3f} of 255 from the Linux build's")
    assert apart <= PICTURE_DIFFERENCE, f"{point}: the picture is {apart:.2f} of 255 from the Linux build's: {windows} {linux}"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=None, help="the saves (default: the pinned ones)")
    parser.add_argument("--exe", type=pathlib.Path, default=ROOT / "pc/build/win64/rood.exe")
    args = parser.parse_args()
    card = pathlib.Path(args.card) if args.card else default_save()
    wine = shutil.which("wine")
    linux = rood_rpc.BINARY
    if not wine:
        skip("no Wine on this machine")
    if not args.exe.exists():
        skip("no Windows build (pc/tools/build_boot.py --arch 64 --battle --target windows --nrd off)")
    newer = newer_source(args.exe)
    if newer:
        skip(f"the Windows build is older than {newer}: build it again")
    if not linux.exists():
        skip("no Linux build to compare with")
    if not card or not pathlib.Path(card).exists():
        skip("no saves")
    out = rood_rpc.OUT / "windows"
    out.mkdir(parents=True, exist_ok=True)
    begin = time.monotonic()
    with shared_cache.wine_session() as (prefix, env):
        # Game.launch runs one program: a script that puts Wine's environment over the game's and becomes the game.
        names = ("WINEPREFIX", "WINEDEBUG", "WINEDLLOVERRIDES", "DISPLAY", "WAYLAND_DISPLAY")
        runner = out / "rood-under-wine.sh"
        runner.write_text("#!/bin/sh\nunset WAYLAND_SOCKET\n" + "".join(f"export {n}='{env[n]}'\n" for n in names)
                          + f"exec '{wine}' '{args.exe.resolve()}' \"$@\"\n")
        runner.chmod(0o755)
        version = subprocess.run([wine, "--version"], capture_output=True, text=True, env=env).stdout.strip()
        print(f"{version}: {args.exe}")
        windows, windows_pictures = play("win64", runner, out, card, tcp=True, states=True)
    print(f"the prefix's wineserver: {shared_cache.wine_server_pid(prefix) or 'ended'}")
    expected, linux_pictures = play("linux", linux, out, card, tcp=False)

    state = windows["room"]["state"]
    print(f"the room under Wine: zone {state['zone']} room {state['room']}, HP {state['hp']}/{state['max_hp']}, "
          f"MP {state['mp']}/{state['max_mp']}, {len(state['actors'])} actors; the plugin: {windows['room']['plugin']}")
    assert state["max_hp"] > 0 and state["player"], f"no Ashley in the room: {state}"
    assert windows["room"]["state"]["player"] != windows["walk"]["state"]["player"], "Ashley did not move with the pad held"
    for again in ("later, from the mark", "later, in a new process"):
        expected[again] = expected["later"]
    apart = differences(windows, expected)
    assert not apart, f"{len(apart)} readings differ:\n  " + "\n  ".join(apart[:20])
    for point in windows_pictures:
        compare_pictures(point, windows_pictures[point], linux_pictures[point])
    print(f"PASS: the Windows build under Wine reached a room and read as the Linux build, in {time.monotonic() - begin:.0f} s")


if __name__ == "__main__":
    main()
