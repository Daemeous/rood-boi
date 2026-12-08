#!/usr/bin/env python3
"""Replay a player's bug report (the zip "Record bug report.bat" / record-bug-report.sh made).

    python3 pc/tools/replay_report.py report-2026-12-08_14-00-00.zip --exe rood-boi-win/rood-callo.exe
    python3 pc/tools/replay_report.py REPORT --exe EXE [--root PLAYFOLDER] [--rpc tcp:47350] [--clean] [-- GAME ARGS]

The report holds recording.rec (the pad per vblank), start/ (the saves as they were when the
recording began: card<N>.mcd with its .container/.bigbag files, saves/slot<N>/ for the native
saves), settings.cfg, rood.log and info.txt (exe, its SHA-256, the game's arguments, save mode).
This unpacks it into a fresh folder (in ROOT/pc/build/bug-replays), gives the game copies of the start saves and settings
there (ROOD_SAVE_DIR / ROOD_SAVE_IMPORTn or ROOD_CARDn, ROOD_SETTINGS, as the recording had them)
and runs EXE in --root (default: the exe's folder, which needs the disc and the data files) with
ROOD_REPLAY, ROOD_PERF=1 and ROOD_AUDIO=none (--audio to hear it). The ROOD_* variables the
player had set are applied too. The keyboard/gamepad take over when the recording ends; hold `
(or L3 + R3) to fast-forward. The replay's log goes to replay.log in that folder.

Replays are frame-exact only on the same build: a different exe is warned about. Even then they
drift after a minute or so (state the recording doesn't hold).
"""
import argparse
import hashlib
import os
import pathlib
import shutil
import subprocess
import sys
import tarfile
import time
import zipfile

# Recorded variables the replay sets itself, or that belong to the player's machine
NOT_REPLAYED = {"ROOD_RPC", "ROOD_RPC_TOKEN_FILE", "ROOD_RECORD", "ROOD_REPLAY", "ROOD_SETTINGS", "ROOD_SAVE_DIR",
                "ROOD_SAVE_IMPORT1", "ROOD_SAVE_IMPORT2", "ROOD_CARD1", "ROOD_CARD2", "ROOD_AUDIO", "ROOD_PERF",
                "ROOD_PLUGINS_SHIPPED"}


def unpack(report, dest):
    """Zip (also one with \\ between folders, as Windows PowerShell's Compress-Archive writes) or tar.gz."""
    dest = dest.resolve()
    if zipfile.is_zipfile(report):
        with zipfile.ZipFile(report) as z:
            for item in z.infolist():
                name = item.filename.replace("\\", "/")
                target = (dest / name).resolve()
                if dest not in target.parents and target != dest:
                    raise SystemExit(f"{report}: {item.filename} points outside the folder")
                if name.endswith("/"):
                    target.mkdir(parents=True, exist_ok=True)
                    continue
                target.parent.mkdir(parents=True, exist_ok=True)
                with z.open(item) as src, open(target, "wb") as out:
                    shutil.copyfileobj(src, out)
    elif tarfile.is_tarfile(report):
        with tarfile.open(report) as t:
            for member in t.getmembers():
                target = (dest / member.name).resolve()
                if (dest not in target.parents and target != dest) or not (member.isfile() or member.isdir()):
                    raise SystemExit(f"{report}: {member.name} is not a plain file in the folder")
            if hasattr(tarfile, "data_filter"):
                t.extractall(dest, filter="data")
            else:
                t.extractall(dest)
    else:
        raise SystemExit(f"{report} is neither a zip nor a tar.gz")
    # (a zip made from a folder rather than its contents: step into it)
    entries = list(dest.iterdir())
    if len(entries) == 1 and entries[0].is_dir() and (entries[0] / "info.txt").exists():
        return entries[0]
    return dest


def read_info(path):
    info, env = {}, {}
    if not path.exists():
        return info, env
    for line in path.read_text(errors="replace").splitlines():
        key, sep, value = line.partition(": ")
        if not sep:
            continue
        if key.startswith("env "):
            env[key[4:]] = value
        else:
            info.setdefault(key, value)
    return info, env


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("report", type=pathlib.Path, help="the report zip (or tar.gz)")
    parser.add_argument("--exe", type=pathlib.Path, required=True, help="the game to replay it on")
    parser.add_argument("--root", type=pathlib.Path, help="the play folder to run in (default: the exe's folder)")
    parser.add_argument("--rpc", help="ROOD_RPC for the replay (e.g. tcp:47350), to watch it with rood_rpc.py")
    parser.add_argument("--audio", default="none", help="ROOD_AUDIO (default none: muted)")
    parser.add_argument("--work", type=pathlib.Path,
                        help="the folder to unpack and play in (default: ROOT/pc/build/bug-replays/<time>; must not exist)")
    parser.add_argument("--clean", action="store_true", help="remove that folder afterwards (default: kept, with the log)")
    parser.add_argument("--dry-run", action="store_true", help="unpack and print what it would run")
    parser.add_argument("game_args", nargs="*", help="after --: arguments for the game instead of the recorded ones")
    args = parser.parse_args()

    exe = args.exe.resolve()
    if not exe.exists():
        raise SystemExit(f"{exe} doesn't exist")
    root = (args.root or exe.parent).resolve()
    # In the play folder (pc/build/bug-replays/...): the save folder is given to the game relative to it, as the game
    # makes it one path piece at a time and on Windows can't get past "C:" (a full path on C: fails).
    work = (args.work or root / "pc/build/bug-replays" / f"{time.strftime('%Y%m%d-%H%M%S')}-{os.getpid()}").resolve()
    work.mkdir(parents=True)
    report = unpack(args.report, work / "report")
    rec = report / "recording.rec"
    if not rec.exists():
        raise SystemExit(f"{args.report} has no recording.rec")
    info, recorded_env = read_info(report / "info.txt")

    print(f"report: {args.report}")
    for key in ("exe", "build commit", "started", "recording vsyncs", "exit code", "windows", "linux", "game's gpu line"):
        if key in info:
            print(f"  {key}: {info[key]}")
    digest = sha256(exe)
    if info.get("exe sha256") and info["exe sha256"].lower() != digest:
        print(f"WARNING: {exe.name} is not the exe the report was recorded with "
              f"({info.get('exe')}, sha256 {info['exe sha256'][:16]}..., yours {digest[:16]}...): "
              "the replay will likely go its own way", file=sys.stderr)
    elif not info.get("exe sha256"):
        print("WARNING: the report doesn't say which exe recorded it", file=sys.stderr)

    # The game plays on copies; start/ stays as recorded
    play = work / "play"
    shutil.copytree(report / "start", play) if (report / "start").exists() else play.mkdir()
    env = dict(os.environ)
    for name in list(env):
        if name in ("ROOD_CARD1", "ROOD_CARD2", "ROOD_SAVE_DIR", "ROOD_SAVE_IMPORT1", "ROOD_SAVE_IMPORT2",
                    "ROOD_RECORD") or (name.startswith("ROOD_") and name in recorded_env):
            del env[name]
    for name, value in recorded_env.items():
        if name not in NOT_REPLAYED:
            env[name] = value
    native = info.get("saves", "native") != "card"
    for slot in (1, 2):
        card = str(play / f"card{slot}.mcd")
        if not native:
            env[f"ROOD_CARD{slot}"] = card
        elif info.get(f"import{slot}") == "yes":
            env[f"ROOD_SAVE_IMPORT{slot}"] = card
    if native:
        try:
            env["ROOD_SAVE_DIR"] = os.path.relpath(play / "saves", root).replace("\\", "/")
        except ValueError:  # (another drive)
            env["ROOD_SAVE_DIR"] = str(play / "saves")
        (play / "saves").mkdir(exist_ok=True)
    settings = play / "settings.cfg"
    if (report / "settings.cfg").exists():
        shutil.copy2(report / "settings.cfg", settings)
    env.update(ROOD_SETTINGS=str(settings), ROOD_REPLAY=str(rec), ROOD_PERF="1", ROOD_AUDIO=args.audio)
    env.setdefault("ROOD_RENDERER", "vulkan")
    env.setdefault("ROOD_GI", "1")
    if args.rpc:
        env["ROOD_RPC"] = args.rpc
    game_args = args.game_args or info.get("args", "--window --skip-movies").split()
    (root / "pc/build/boot").mkdir(parents=True, exist_ok=True)

    shown = {k: v for k, v in env.items() if k.startswith("ROOD_") and os.environ.get(k) != v}
    print(f"run in {root}:\n  {exe} {' '.join(game_args)}")
    for k in sorted(shown):
        print(f"  {k}={shown[k]}")
    print(f"files: {work}")
    if args.dry_run:
        return
    log = work / "replay.log"
    with open(log, "w") as out:
        code = subprocess.call([str(exe), *game_args], cwd=root, env=env, stdout=out, stderr=subprocess.STDOUT)
    print(f"exit code {code}; log: {log}")
    if args.clean:
        shutil.rmtree(work, ignore_errors=True)
        print("(folder removed)")


if __name__ == "__main__":
    main()
