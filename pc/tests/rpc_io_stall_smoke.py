#!/usr/bin/env python3
"""The RPC's socket work does not delay the game (T1 W2, pc/docs/plans/2026-12-20-t1-host-off-the-game-thread.md): accepting,
reading, cutting lines and writing replies run on the RPC thread, and the game only takes the requests and queues its replies at the
field boundary. A slow socket, a client that stops reading its replies, or one that sends half a line holds its own connection only.

    python3 pc/tests/rpc_io_stall_smoke.py [--seconds 6] [--stall 80:3] [--deaf 4000]

Private Xvfb, paced at 59.94 Hz (not --fast). While the game runs `seconds` of fields from the title, three more connections are open:
one sends `status` requests and reads each reply (so the RPC thread has socket work all through the run), one sends --deaf requests
(0: no such client) and never reads a reply (megabytes the game owes it: a blocking write on the game's thread would stop the game for good), one sends half
a line. ROOD_TEST_RPC_IO_STALL=ms:every sleeps the RPC thread ms every that many reads that got bytes. RPC present_stats
field_start_late_ms says how late the game reached its paced fields. A control run without the stall (the same clients) comes first:
either run fails when a field started over 40 ms late, and the stalled run when it took longer to run than the control (with the
socket work on the game's thread each stall was the game's: 127 stalls of 80 ms made the run 5.2 s longer, and the client that never
reads stopped the game for good in its first write). It also fails when the transport
did not stall during the run (the log's "[test] rpc transport stall" lines: the injection must be live for the result to mean
anything), when the reading client got no replies during the run, or when the game stops answering afterwards."""
import argparse
import json
import pathlib
import re
import sys
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from rood_rpc import OUT, Game, connect  # noqa: E402

LATE_LIMIT_MS = 40
TIME_SLACK = 1.15  # the stalled run's time against the control's (and half a second)


def request(n, method):
    return (json.dumps({"jsonrpc": "2.0", "id": n, "method": method}) + "\n").encode()


class Reader(threading.Thread):
    """A client that sends `status` and reads its reply, again and again, until stopped."""

    def __init__(self, path):
        super().__init__(daemon=True)
        self.sock = connect(path)
        self.file = self.sock.makefile("rb")
        self.replies = 0
        self.stop = threading.Event()

    def run(self):
        n = 0
        while not self.stop.is_set():
            n += 1
            self.sock.sendall(request(n, "status"))
            if not self.file.readline():
                return
            self.replies += 1

    def finish(self):
        self.stop.set()
        self.join(timeout=10)
        self.sock.close()


def stalls(log):
    return len(re.findall(r"\[test\] rpc transport stall", pathlib.Path(log).read_text(errors="replace")))


def run(label, stall, seconds, deaf_requests):
    log = OUT / f"rpc-io-stall-{label}.log"
    OUT.mkdir(parents=True, exist_ok=True)
    settings = OUT / f"rpc-io-stall-{label}.cfg"
    settings.write_text("lighting_preset original\naa off\n")  # the host's timing, not the GPU's: a shared GPU's load stays out
    env = {"ROOD_SETTINGS": str(settings)}
    if stall:
        env["ROOD_TEST_RPC_IO_STALL"] = stall
    game = Game.launch(headless="xvfb", log=str(log), extra_env=env, fast=False)
    deaf = half = reader = None
    try:
        game.wait_title()
        game.run(30)
        if deaf_requests:
            deaf = connect(game.path)  # asks for megabytes of replies and never reads one
            deaf.sendall(b"".join(request(n, "status") for n in range(1, deaf_requests + 1)))
        half = connect(game.path)  # half a line, never finished
        half.sendall(b'{"jsonrpc": "2.0", "id": 1, "meth')
        reader = Reader(game.path)
        reader.start()
        before = stalls(log)
        game.call("present_stats", reset=True)
        replies = reader.replies
        start = time.monotonic()
        game.run(int(seconds * 59.94))
        took = time.monotonic() - start
        replies = reader.replies - replies
        stats = game.call("present_stats")
        during = stalls(log) - before
        reader.finish()
        answering = "vsync" in game.status()
    finally:
        for s in (deaf, half):
            if s:
                s.close()
        if reader and reader.is_alive():
            reader.finish()
        game.close()
    late = stats["field_start_late_ms"]
    print(f"{label}: {late['paced']} paced fields, latest {late['max']:.2f} ms late, over 4/20/40 ms: "
          f"{late['over_4']}/{late['over_20']}/{late['over_40']}; transport stalls during the run: {during}; "
          f"the reading client's replies during the run: {replies}; the run took {took:.2f} s")
    return late, during, replies, answering, took


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--seconds", type=float, default=6)
    parser.add_argument("--stall", default="80:3", help="ms:every reads")
    parser.add_argument("--deaf", type=int, default=4000, help="requests of the client that never reads its replies")
    args = parser.parse_args()
    control, _, _, _, control_took = run("control", "", args.seconds, args.deaf)
    late, during, replies, answering, took = run("stalled", args.stall, args.seconds, args.deaf)
    failures = []
    if during < 5:
        failures.append(f"the RPC transport stalled {during} times during the run (ROOD_TEST_RPC_IO_STALL not live?)")
    if late["paced"] < control["paced"] * 0.9:
        failures.append(f"only {late['paced']} paced fields (the control: {control['paced']})")
    if control["over_40"]:
        failures.append(f"the control run (no stall) had {control['over_40']} fields start more than {LATE_LIMIT_MS} ms late "
                        f"(latest {control['max']:.1f} ms): the game misses its deadlines with no stall at all")
    if late["over_40"]:
        failures.append(f"{late['over_40']} fields started more than {LATE_LIMIT_MS} ms late (the control: {control['over_40']}; "
                        f"latest {late['max']:.1f} ms): the RPC's socket work delays the game")
    if took > control_took * TIME_SLACK + 0.5:
        failures.append(f"the run took {took:.2f} s (the control: {control_took:.2f} s): the RPC's socket work delays the game")
    if not replies:
        failures.append("the reading client got no reply during the run")
    if not answering:
        failures.append("the game did not answer after the run")
    for f in failures:
        print("FAIL:", f)
    if failures:
        return 1
    print("PASS: the RPC's socket work stalling, a client that did not read its replies and another that sent half a line "
          "did not delay the game")
    return 0


if __name__ == "__main__":
    sys.exit(main())
