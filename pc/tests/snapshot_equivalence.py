#!/usr/bin/env python3
"""Save states are exact: booting to a checkpoint and resuming its snapshot
give the same game.

    python3 pc/tests/snapshot_equivalence.py [--card pc/build/test-saves] [checkpoint...]

For each test checkpoint (pc/tests/checkpoints.py), with frame interpolation off
in both processes: boot and play the checkpoint's input, save a snapshot
WARMUP vsyncs before the checkpoint, play on WARMUP + FRAMES vsyncs
recording each vsync's hashes (RPC snapshot hash: the heap, the native game
statics' regions, the overlay statics and VRAM) and presented frame; then
resume the snapshot in a new process and record the same. Passes when every
recorded hash is equal, the presented frames are identical from within the
warm-up on, and the two end states (snapshots) are byte-identical in every
named region pc/src/snapshot.c saves (statics, heap, overlay statics, texture
memory and SPU; pc/tests/snapshot_diff.py). The intro movie checkpoint also rewinds and compares each recorded
frame and state hash.

Under run.py this is the first job: it (re)makes the cache's snapshots
($ROOD_TEST_SNAPSHOT_DIR); the tests resume only the ones that pass here.
The checkpoints are validated in parallel, as many as the graphics card has
memory for (save_room first: most suites
wait for it), and each suite waits only for its own checkpoint. A
checkpoint already validated for this build (the cache directory is keyed
by the game binary and the disc data) by the same harness
(checkpoints.harness_key) is not validated again; --again does.

The last line counts the checkpoints by how their states resume (the file
header's kind, "field" or "effects"): at the phase loop, with the heap, port
arena and stack where the system places them. No state resumes on its saved
game stack (C9): a save outside the field wait is refused. The end states'
differences are named by region and symbol (snapshot_diff.py: a file holds no
address).
"""
import argparse
import fcntl
import os
import pathlib
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tests"))
import checkpoints  # noqa: E402
import snapshot_diff  # noqa: E402
import rood_rpc  # noqa: E402
from test_saves import default_save  # noqa: E402
from rood_rpc import OUT  # noqa: E402


GAME_GPU_MB = 3300    # one game's graphics memory at its most, while it starts (measured: 3147 MiB)
SPARE_GPU_MB = 4096   # left for the other lanes' games


def games_at_once(count):
    """How many checkpoints to validate at once: all, or as many as the graphics card has memory for now (the card is shared: a game
    that runs out of it draws without what it could not allocate, and its frames differ). All where nvidia-smi does not answer."""
    try:
        out = subprocess.run(["nvidia-smi", "--query-gpu=memory.free", "--format=csv,noheader,nounits"],
                             capture_output=True, text=True, timeout=10, check=True).stdout
        free = max(int(line) for line in out.split())
    except (OSError, ValueError, subprocess.SubprocessError):
        return max(1, count)
    fit = max(1, min(count, (free - SPARE_GPU_MB) // GAME_GPU_MB))
    if fit < count:
        print(f"{free} MiB of graphics memory free: {fit} checkpoints at once, not {count}")
    return fit


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("names", nargs="*", help=f"checkpoints (default: all of {', '.join(checkpoints.CHECKPOINTS)})")
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--again", action="store_true", help="validate checkpoints already validated for this build")
    args = parser.parse_args()
    if not os.environ.get("ROOD_TEST_SNAPSHOT_DIR"):
        os.environ["ROOD_TEST_SNAPSHOT_DIR"] = tempfile.mkdtemp(prefix="snapshots-", dir=OUT)
    # Every checkpoint's boot and resume with the space check on: a draw or a fill without pixels that reaches texture space (outside every
    # frame in use) stops the game (pc/src/gpu_hw.c space_check).
    os.environ.setdefault("ROOD_SPACE_CHECK", "1")
    card = args.card if pathlib.Path(args.card).exists() else None
    # save_room first: most suites start from it
    names = sorted(args.names or list(checkpoints.CHECKPOINTS), key=lambda name: name != "save_room")
    failures, skipped, kinds = [], [], {}

    def check(name):
        needs_card = checkpoints.CHECKPOINTS[name][0]
        directory, snap, ok, bad = checkpoints._paths(name, card if needs_card else None)
        directory.mkdir(parents=True, exist_ok=True)
        with open(directory / f"{snap.stem}.lock", "w") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            known = checkpoints.verdict(name, card if needs_card else None)
            if snap.exists():
                kinds[name] = snapshot_diff.resume_kind(snap)
            if known and not args.again:
                print(f"{'ok:  ' if known == 'ok' else 'FAIL:'} {name}: validated for this build already "
                      f"({(ok if known == 'ok' else bad).name}; --again validates it again)")
                return name, known == "ok"
            gpu = len(rood_rpc._gpu_memory_failures)  # (a game of this check that ran out of graphics memory: no verdict)
            try:
                made, report = checkpoints.validate(name, card if needs_card else None, kinds=kinds)
            except Exception as e:
                if len(rood_rpc._gpu_memory_failures) == gpu:
                    bad.write_text(f"harness {checkpoints.harness_key()}\n{name}: {e}\n")
                made, report = None, [f"{name}: {e}"]
                print(report[0])
        print(("ok:   " if made else "FAIL: ") + f"{name} resumes exactly" + ("" if made else " (its tests boot)"))
        return name, bool(made)

    todo = []
    for name in names:
        if checkpoints.CHECKPOINTS[name][0] and not card:
            skipped.append(name)
            print(f"skip: {name} needs a memory card ({args.card})")
        else:
            todo.append(name)
    with ThreadPoolExecutor(games_at_once(len(todo))) as pool:  # each checkpoint its own games
        for name, made in pool.map(check, todo):
            if not made:
                failures.append(name)
    counted = {kind: sorted(n for n, k in kinds.items() if k == kind) for kind in sorted(set(kinds.values()))}
    print("resume kinds: " + (", ".join(f"{kind} {len(n)}" for kind, n in counted.items()) or "none recorded"))
    print("FAIL" if failures else "PASS", f"({', '.join(failures)} not exact)" if failures else
          f"({len(names) - len(skipped)} checkpoints exact)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
