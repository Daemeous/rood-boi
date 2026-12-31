#!/usr/bin/env python3
"""Where the game reads the disc's files from (pc/src/asset_catalog.c source(), pc/src/data_root.cpp).

    python3 pc/tests/asset_source_smoke.py

A tree the game unpacked itself (`--setup unpack`, marked data/.unpacked) is played from with nothing set and no disc image. A tree without
the marker, or with another build's, is not: the game stops and names the image it wants. ROOD_ASSETS decides when it is set, and so does an
image ROOD_DISC names that is there. The tree is next to the game, or in the user's folder when the game's cannot be written."""
import json
import os
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
os.environ.setdefault("ROOD_ARCH", "64")
import checkpoints  # noqa: E402
from rood_rpc import BINARY, OUT, Game, RpcError  # noqa: E402

IMAGE = pathlib.Path(os.environ.get("ROOD_DISC") or ROOT / "disks/SLUS-01040.bin").absolute()
failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)


def setup(*words, exe=BINARY, cwd=ROOT, env=None):
    clean = {k: v for k, v in os.environ.items() if k not in ("ROOD_ASSETS", "ROOD_DISC", "ROOD_DATA_ROOT")}
    run = subprocess.run([str(exe), "--setup", *map(str, words)], cwd=cwd, capture_output=True, text=True, env={**clean, **(env or {})}, timeout=300)
    return json.loads(run.stdout.splitlines()[-1])


def main():
    if not IMAGE.exists():
        print("SKIP: no disc image")
        return 77
    for name in ("ROOD_ASSETS", "ROOD_DISC", "ROOD_DATA_ROOT"):
        os.environ.pop(name, None)
    out = OUT / "asset_source"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    root, missing = out / "game é", out / "no-image.bin"
    data = root / "data"

    def title(name, **env):
        """The game started with `env`: ("title", its log) or ("stopped", its log)."""
        log = out / f"{name}.log"
        game = None
        try:
            game = Game.launch(fast=True, log=log, extra_env={"ROOD_WINDOW": "640x480", "ROOD_DATA_ROOT": str(root), **env})
            checkpoints.title(game)
            reached = "title"
        except (RpcError, OSError) as e:
            print(f"      {name}: {str(e).splitlines()[0][:150]}")
            reached = "stopped"
        finally:
            if game:
                game.close()
        return reached, log.read_text(errors="replace")

    try:
        check(setup("unpack", IMAGE, root)["result"] == "OK", "unpacked")
        marker = data / ".unpacked"
        marked = marker.read_text()
        reached, log = title("tree", ROOD_DISC=str(missing))
        check(reached == "title" and "read from the image" not in log, "nothing set, no image: the title, from the unpacked files")

        marker.unlink()
        reached, log = title("unmarked", ROOD_DISC=str(missing))
        check(reached == "stopped" and "executable unavailable" in log and "--setup unpack" in log, "no marker: the tree is not used, and the log says what to do")
        reached, log = title("files", ROOD_DISC=str(missing), ROOD_ASSETS="files")
        check(reached == "title", "ROOD_ASSETS=files reads the same tree without a marker, as before")
        marker.write_text(marked.replace("catalog=", "catalog=0"))
        check(not setup("where", env={"ROOD_DATA_ROOT": str(root)})["unpacked"], "another build's marker does not count")
        marker.write_text(marked)

        # ---- which source (no game started) ----
        def reads(**env):
            return setup("where", env={"ROOD_DATA_ROOT": str(root), **env})["reads"]

        check(reads() == "extracted files", "a whole tree is the default, with an image at the usual place too")
        check(reads(ROOD_DISC=str(IMAGE)) == "image", "an image named by ROOD_DISC is what is read")
        check(reads(ROOD_DISC=str(missing)) == "extracted files", "unless it is not there")
        check(reads(ROOD_ASSETS="disc") == "image", "ROOD_ASSETS says the image")
        check(reads(ROOD_ASSETS="check") == "image, checked against the files", "ROOD_ASSETS=check compares the two")

        reached, log = title("check", ROOD_DISC=str(IMAGE), ROOD_ASSETS="check")
        check(reached == "title", "ROOD_ASSETS=check: the tree and the image agree up to the title")
        victim = data / "SLUS_010.40"
        good = victim.read_bytes()
        victim.write_bytes(good[:100] + bytes([good[100] ^ 1]) + good[101:])
        reached, log = title("check-differs", ROOD_DISC=str(IMAGE), ROOD_ASSETS="check")
        check(reached == "stopped" and "differs from data/SLUS_010.40" in log, "and it stops at a byte that differs")
        victim.write_bytes(good)

        # ---- where the tree is ----
        portable, user = out / "portable", out / "user"
        portable.mkdir()
        user.mkdir()
        exe = portable / "rood"
        try:
            os.link(BINARY, exe)
        except OSError:
            shutil.copy2(BINARY, exe)
        where = lambda: setup("where", exe=exe, cwd=out, env={"XDG_DATA_HOME": str(user)})  # noqa: E731
        got = where()
        check(pathlib.Path(got["root"]) == portable and not got["unpacked"], f"a folder that can be written: the game's own ({got['root']})")
        portable.chmod(0o555)
        got = where()
        check(pathlib.Path(got["root"]) == user / "rood-boi" and not got["unpacked"], "one that cannot: the user's")
        check(not list(user.iterdir()) and [p.name for p in portable.iterdir()] == ["rood"], "asking makes no folder and leaves no file")
        shutil.copytree(data, user / "rood-boi/data", copy_function=os.link)
        got = where()
        check(pathlib.Path(got["root"]) == user / "rood-boi" and got["unpacked"] and got["reads"] == "extracted files", "and a tree there is read")
        portable.chmod(0o755)
        got = where()
        check(pathlib.Path(got["root"]) == user / "rood-boi" and got["unpacked"], "also once the game's folder can be written again")
    finally:
        if (out / "portable").exists():
            (out / "portable").chmod(0o755)
        for folder in ("game é", "user", "portable"):
            shutil.rmtree(out / folder, ignore_errors=True)
    print("FAIL: " + "; ".join(failures) if failures else "PASS: the unpacked tree is the default source, and what is set comes first")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
