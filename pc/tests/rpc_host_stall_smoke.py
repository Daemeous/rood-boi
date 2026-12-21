#!/usr/bin/env python3
"""RPC requests that need no game state are answered on the RPC thread and do not delay the game (T1 W3,
pc/docs/plans/2026-12-20-t1-host-off-the-game-thread.md). dev_rpc.c's table rpc_methods marks every method `cut` (served at the
field boundary, on the game's thread) or `host` (answered on the RPC thread as soon as it is read).

    python3 pc/tests/rpc_host_stall_smoke.py [--seconds 6] [--stall 80]

First, without a game: the table and the boundary's handlers agree (every `cut` name has a handler in handle_method's chain, the
chain handles no name the table lacks or marks `host`). Then two runs on a private Xvfb, paced at 59.94 Hz (not --fast): while the
game runs `seconds` of fields from the title, a second connection asks for `symbols` (a host method) again and again and reads each
reply. ROOD_TEST_RPC_STALL=ms makes every host method sleep ms before it answers, as a slow one would. A control run without the
stall comes first. Either run fails when a field started over 40 ms late (RPC present_stats field_start_late_ms), the stalled run
also when it took longer than the control: answered at the boundary, each stall was the game's (every one made fields late).
It also fails when the host method did not stall during the run or stalled on the game's thread (the log's "[test] rpc host stall"
lines), when `methods` does not give the table, when a connection's replies come out of the order it asked (cut and host requests
sent together), or when the game stops answering afterwards."""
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
HOST_METHOD = "symbols"


def table():
    """dev_rpc.c's rpc_methods ({name: "cut" | "host"}) and the names handle_method's chain handles."""
    text = (ROOT / "pc/src/dev_rpc.c").read_text()
    start = text.index("rpc_methods[] = {")
    body = text[start:text.index("};", start)]
    marks = {name: "cut" for name in re.findall(r'\bCUT\("([a-z0-9_]+)"\)', body)}
    marks.update({name: "host" for name in re.findall(r'\bHOST\("([a-z0-9_]+)",', body)})
    chain_start = text.index("static void handle_method(int peer, const char* request)")
    chain = text[chain_start:text.index("\n}\n", chain_start)]
    return marks, set(re.findall(r'strcmp\(method, "([a-z0-9_]+)"\)', chain))


def check_table():
    marks, chain = table()
    failures = []
    cut = {m for m, w in marks.items() if w == "cut"}
    host = {m for m, w in marks.items() if w == "host"}
    if cut - chain:
        failures.append(f"marked cut but the boundary has no handler: {sorted(cut - chain)}")
    if chain - cut:
        failures.append(f"handled at the boundary but not marked cut: {sorted(chain - cut)}")
    if HOST_METHOD not in host:
        failures.append(f"{HOST_METHOD} is not a host method")
    print(f"the table: {len(marks)} methods, {len(cut)} cut, {len(host)} host ({', '.join(sorted(host))})")
    return marks, failures


def request(n, method, **params):
    r = {"jsonrpc": "2.0", "id": n, "method": method}
    if params:
        r["params"] = params
    return (json.dumps(r) + "\n").encode()


class Asker(threading.Thread):
    """A client that asks for a host method and reads its reply, again and again, until stopped."""

    def __init__(self, path):
        super().__init__(daemon=True)
        self.sock = connect(path)
        self.file = self.sock.makefile("rb")
        self.replies = 0
        self.errors = []
        self.stop = threading.Event()

    def run(self):
        n = 0
        while not self.stop.is_set():
            n += 1
            self.sock.sendall(request(n, HOST_METHOD, prefix="vs_main_"))
            line = self.file.readline()
            if not line:
                return
            reply = json.loads(line)
            if "error" in reply or not reply["result"]["symbols"]:
                self.errors.append(line.decode(errors="replace").strip())
            self.replies += 1

    def finish(self):
        self.stop.set()
        self.join(timeout=10)
        self.sock.close()


def in_order(path):
    """Cut and host requests sent together on one connection: their replies' ids, in the order they came."""
    sock = connect(path)
    try:
        sequence = ["status", HOST_METHOD, "status", "methods", "status", HOST_METHOD]
        sock.sendall(b"".join(request(n, m, **({"prefix": "vs_main_"} if m == HOST_METHOD else {}))
                              for n, m in enumerate(sequence, 1)))
        file = sock.makefile("rb")
        return [json.loads(file.readline())["id"] for _ in sequence]
    finally:
        sock.close()


def stall_lines(log):
    return re.findall(r"\[test\] rpc host stall \d+ \(\d+ ms, on the (\w+) thread\)",
                      pathlib.Path(log).read_text(errors="replace"))


def run(label, stall, seconds):
    log = OUT / f"rpc-host-stall-{label}.log"
    OUT.mkdir(parents=True, exist_ok=True)
    settings = OUT / f"rpc-host-stall-{label}.cfg"
    settings.write_text("lighting_preset original\naa off\n")  # the host's timing, not the GPU's: a shared GPU's load stays out
    env = {"ROOD_SETTINGS": str(settings)}
    if stall:
        env["ROOD_TEST_RPC_STALL"] = str(stall)
    game = Game.launch(headless="xvfb", log=str(log), extra_env=env, fast=False)
    asker = None
    try:
        game.wait_title()
        game.run(30)
        methods = game.call("methods")["methods"]
        order = in_order(game.path)
        asker = Asker(game.path)
        asker.start()
        before = len(stall_lines(log))
        game.call("present_stats", reset=True)
        replies = asker.replies
        start = time.monotonic()
        game.run(int(seconds * 59.94))
        took = time.monotonic() - start
        replies = asker.replies - replies
        stats = game.call("present_stats")
        threads = stall_lines(log)[before:]
        asker.finish()
        answering = "vsync" in game.status()
    finally:
        if asker and asker.is_alive():
            asker.finish()
        game.close()
    late = stats["field_start_late_ms"]
    on_game = sum(1 for t in threads if t != "RPC")
    print(f"{label}: {late['paced']} paced fields, latest {late['max']:.2f} ms late, over 4/20/40 ms: "
          f"{late['over_4']}/{late['over_20']}/{late['over_40']}; host stalls during the run: {len(threads)} "
          f"({on_game} on the game's thread); {HOST_METHOD} replies during the run: {replies}; the run took {took:.2f} s")
    return dict(late=late, stalls=len(threads), on_game=on_game, replies=replies, errors=asker.errors, took=took,
                answering=answering, methods=methods, order=order)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--seconds", type=float, default=6)
    parser.add_argument("--stall", type=int, default=80, help="ms each host method sleeps")
    args = parser.parse_args()
    marks, failures = check_table()
    for f in failures:
        print("FAIL:", f)
    if failures:
        return 1
    control = run("control", 0, args.seconds)
    stalled = run("stalled", args.stall, args.seconds)
    for r in (control, stalled):
        if r["methods"] != marks:
            failures.append(f"RPC methods does not give dev_rpc.c's table: {sorted(set(r['methods'].items()) ^ set(marks.items()))}")
        if r["order"] != list(range(1, len(r["order"]) + 1)):
            failures.append(f"cut and host requests sent together were answered out of order: ids {r['order']}")
        if r["errors"]:
            failures.append(f"{HOST_METHOD} failed: {r['errors'][0]}")
        if not r["replies"]:
            failures.append(f"no {HOST_METHOD} reply during the run")
        if not r["answering"]:
            failures.append("the game did not answer after the run")
    c, s = control["late"], stalled["late"]
    if stalled["stalls"] < 10:
        failures.append(f"the host method stalled {stalled['stalls']} times during the run (ROOD_TEST_RPC_STALL not live?)")
    if stalled["on_game"]:
        failures.append(f"{stalled['on_game']} host stalls were on the game's thread: {HOST_METHOD} was served at the boundary")
    if s["paced"] < c["paced"] * 0.9:
        failures.append(f"only {s['paced']} paced fields (the control: {c['paced']})")
    if c["over_40"]:
        failures.append(f"the control run (no stall) had {c['over_40']} fields start more than {LATE_LIMIT_MS} ms late "
                        f"(latest {c['max']:.1f} ms): the game misses its deadlines with no stall at all")
    if s["over_40"]:
        failures.append(f"{s['over_40']} fields started more than {LATE_LIMIT_MS} ms late (the control: {c['over_40']}; "
                        f"latest {s['max']:.1f} ms): a slow host request delays the game")
    if stalled["took"] > control["took"] * TIME_SLACK + 0.5:
        failures.append(f"the run took {stalled['took']:.2f} s (the control: {control['took']:.2f} s): a slow host request "
                        "delays the game")
    for f in failures:
        print("FAIL:", f)
    if failures:
        return 1
    print(f"PASS: {HOST_METHOD} answered on the RPC thread, each answer held {args.stall} ms, did not delay the game; "
          "replies stayed in each connection's order")
    return 0


if __name__ == "__main__":
    sys.exit(main())
