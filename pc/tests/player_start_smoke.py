#!/usr/bin/env python3
"""The executable started by itself: no arguments, no launcher, from any folder (pc/src/player_start.cpp).

    python3 pc/tests/player_start_smoke.py [--windows]

A game folder as a player has it (the executable with pc/assets, lighting, the fonts and the plugins), started from another folder with nothing
in the environment: it finds its own files, opens its window, reaches the title and keeps its settings in pc/user/settings.cfg beside the
game. The next start reads them. With no game files at all it opens the setup screen, which unpacks the image; from then on it plays without it. A game folder that cannot be written: settings and saves go to the user's folder. ROOD_SETTINGS still says
where they are, and a start with arguments (a launcher, a test) keeps none. --windows: rood.exe under Wine, in a folder and with a disc image
whose names no single code page holds."""
import argparse
import contextlib
import os
import pathlib
import shutil
import socket
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
os.environ.setdefault("ROOD_ARCH", "64")
import checkpoints  # noqa: E402
import rood_rpc  # noqa: E402
import shared_cache  # noqa: E402
from rood_rpc import BINARY, OUT, Game  # noqa: E402

IMAGE = pathlib.Path(os.environ.get("ROOD_DISC") or ROOT / "disks/SLUS-01040.bin").resolve()
FILES = ["lighting", "pc/assets", "pc/third_party/fonts", "pc/plugins"]  # what windows_dist.py ships
failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)


def link(source, to):
    try:
        os.link(source, to)
    except OSError:
        shutil.copy2(source, to)


def writable(folder, on):
    for path, _, _ in os.walk(folder):
        os.chmod(path, 0o755 if on else 0o555)


def settings(path):
    """{key: value} of a settings file, {} when there is none."""
    if not path.exists():
        return {}
    return dict(line.split(" ", 1) for line in path.read_text().splitlines() if " " in line and line[0] != "#")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--windows", action="store_true")
    parser.add_argument("--exe", type=pathlib.Path)
    args = parser.parse_args()
    exe = args.exe or (ROOT / "pc/build/win64/rood.exe" if args.windows else BINARY)
    for missing, what in ((not IMAGE.exists(), "disc image"), (not exe.exists(), f"build ({exe.name})"),
                          (args.windows and not shutil.which("wine"), "Wine")):
        if missing:
            print(f"SKIP: no {what}")
            return 77
    out = OUT / ("player_start_windows" if args.windows else "player_start")
    if out.exists():
        writable(out, True)
        shutil.rmtree(out)
    folder, user, elsewhere = out / "Jeu été 遊ぶ", out / "user Ж", out / "elsewhere"
    for path in (folder, user, elsewhere):
        path.mkdir(parents=True)
    program = folder / exe.name
    link(exe, program)
    for name in FILES:
        shutil.copytree(ROOT / name, folder / name, copy_function=link)
    disc = out / "disque Ω 円盤.bin"
    disc.symlink_to(IMAGE)
    mine, theirs = folder / "pc/user/settings.cfg", user / "rood-boi/settings.cfg"

    with contextlib.ExitStack() as stack:
        if args.windows:
            _, base = stack.enter_context(shared_cache.wine_session())
        else:
            base = rood_rpc.headless_env("egl", dict(os.environ))
        base = {k: v for k, v in base.items() if not k.startswith("ROOD_")}
        windows_path = lambda p: "Z:" + str(p).replace("/", "\\") if args.windows else str(p)  # noqa: E731
        base.update({"SDL_VIDEO_DRIVER": "offscreen", "ROOD_AUDIO": "none", "ROOD_CONTROLLER": "none", "ROOD_GI": "0", "ROOD_WINDOW": "640x480",
                     "ROOD_LIGHTING_PRESET": "original", "ROOD_DISC": windows_path(disc)})
        base.update({"LOCALAPPDATA": windows_path(user)} if args.windows else {"XDG_DATA_HOME": str(user)})

        def start(name, words=(), **env):
            """The game, started from another folder."""
            if args.windows:
                with socket.socket() as s:
                    s.bind(("127.0.0.1", 0))
                    address = rood_rpc.with_token(f"tcp:{s.getsockname()[1]}")
            else:
                address = f"/tmp/rood-start-{os.getpid()}-{name}.sock"
            log = open(out / f"{name}.log", "w")
            process = subprocess.Popen([*(["wine"] if args.windows else []), str(program), *words], cwd=elsewhere, stdout=log, stderr=subprocess.STDOUT,
                                       env={**base, "ROOD_RPC": address, **env})
            deadline = rood_rpc.Deadline(180)
            while not rood_rpc.listening(address):
                if process.poll() is not None or deadline.passed():
                    process.kill()
                    print("\n".join((out / f"{name}.log").read_text(errors="replace").splitlines()[-15:]))
                    raise SystemExit(f"FAIL: {name}: the game did not start ({process.poll()})")
                rood_rpc.time.sleep(0.05)
            game = Game(address, [process])
            game.log = str(out / f"{name}.log")
            return game

        def change(game, *lines):
            game.call("settings", apply=list(lines))
            game.call("settings", action="save")
            game.close()

        try:
            change(start("first"), "skip_intro 1", "ui_scale 125")
            check(settings(mine).get("ui_scale") == "125", "a start with no arguments keeps its settings, in pc/user beside the game")
            game = start("second")
            checkpoints.title(game)
            line = game.call("settings", get="ui_scale")
            check("125" in str(line), f"the next start reads them ({line}), and reaches the title from another folder")
            game.close()
            check(not list(elsewhere.iterdir()), "nothing is written in the folder it was started from")

            named = out / "named.cfg"
            before = mine.read_text()
            change(start("named", ROOD_SETTINGS=windows_path(named)), "ui_scale 150")
            check(settings(named).get("ui_scale") == "150" and mine.read_text() == before, "ROOD_SETTINGS names the file")
            change(start("launcher", ["--window", "--skip-movies", "--fast"]), "ui_scale 150")
            check(mine.read_text() == before, "a start with arguments keeps nothing by itself")

            # no game files at all: the setup screen, then the title; from then on straight to it, without the image
            base.pop("ROOD_DISC")
            shutil.rmtree(folder / "pc/user")
            game = start("setup")

            def setup_until(ready, seconds=240):
                deadline = rood_rpc.Deadline(seconds)
                while not ready(state := game.call("setup", action="state")):
                    if deadline.passed():
                        raise SystemExit(f"FAIL: the setup screen stays at {state}")
                    rood_rpc.time.sleep(0.05)
                return state
            setup_until(lambda s: s["active"])
            game.call("setup", action="image", path=windows_path(disc))
            state = setup_until(lambda s: not s["running"])
            check(state["result"] == "OK", f"a player with no game files gets the setup screen, and the image is right ({state['result']})")
            game.call("setup", action="next")
            state = setup_until(lambda s: not s["running"])
            check(state["unpacked"], f"unpacked beside the game ({state['result']})")
            game.call("setup", action="next")
            game.call("setup", action="finish")
            game.wait_title()
            check(settings(mine).get("setup_image") == windows_path(disc), "the title; the image's path is kept as it is")
            game.close()
            game = start("played")
            game.wait_title()  # (its settings are a new player's: the intro plays first)
            check(not game.call("setup", action="state")["active"], "the next start goes to the title with no image named")
            game.close()

            if not args.windows:  # (Wine does not refuse a write by a folder's permissions as Windows does)
                shutil.rmtree(folder / "pc/user")
                writable(folder, False)
                change(start("installed"), "skip_intro 1", "ui_scale 125")
                check(settings(theirs).get("ui_scale") == "125", "a game folder that cannot be written: the user's folder has the settings")
                game = start("installed-again")
                checkpoints.title(game)
                check("125" in str(game.call("settings", get="ui_scale")), "and they are read there")
                game.close()
                log = (out / "installed-again.log").read_text(errors="replace")
                check("settings and saves are in" in log, "the log says where")
        finally:
            writable(folder, True)
            for path in (folder, user):
                shutil.rmtree(path, ignore_errors=True)
    print("FAIL: " + "; ".join(failures) if failures else "PASS: the executable alone finds its files, reaches the title and keeps its settings")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
