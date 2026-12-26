#!/usr/bin/env python3
"""The game boots and plays when the default addresses of its heap and port arena are taken (T12 C2).

    python3 pc/tests/address_taken_smoke.py [--card pc/build/test-saves]

A preloaded library (built here) maps a page at the heap's default address (psx_types.h ROOD_HEAP_DEFAULT) and one at the
port arena's (ROOD_PORT_DEFAULT) before the game's main runs, as another library or the system could. The game:
  - says so in its log and puts each mapping where the system chooses (rood_heap_base, rood_port_base elsewhere);
  - boots from cold to the save room (no checkpoint state: a cold boot uses only the fallback);
  - plays there: frames run, a room change loads, and an in-process mark and rewind come back to the marked state.
Linux only (Windows takes the same fallback in boot_runtime.c map_game_range; it is built, not run, here)."""
import argparse
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402

HEAP_DEFAULT = 0x100000000          # psx_types.h ROOD_HEAP_DEFAULT
PORT_DEFAULT = HEAP_DEFAULT + 0x10000000  # ROOD_PORT_DEFAULT: after the heap's 256 MB reservation
STATE_KEYS = ("heap", "state", "overlays", "vsync")

TAKER = r"""
#define _GNU_SOURCE
#include <stdlib.h>
#include <sys/mman.h>
/* Map one page at each address of ROOD_TEST_TAKE (hex, comma separated) before the program's main. */
__attribute__((constructor)) static void take(void)
{
    const char* list = getenv("ROOD_TEST_TAKE");
    while (list && *list) {
        char* end;
        unsigned long long address = strtoull(list, &end, 16);
        mmap((void*)(unsigned long)address, 0x1000, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        list = *end ? end + 1 : end;
    }
}
"""

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    if not sys.platform.startswith("linux") or os.environ.get("ROOD_ARCH", "64") != "64":
        print("SKIP: Linux and the 64-bit build only")
        return 77
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"  # a cold boot: no checkpoint state (set before checkpoints reads it)
    from checkpoints import launch_at  # noqa: E402
    out = pathlib.Path(tempfile.mkdtemp(prefix="address-taken-"))
    from rood_rpc import save_copy  # noqa: E402
    save_copy(args.card, out / "card1.mcd")
    (out / "taker.c").write_text(TAKER)
    subprocess.run(["gcc", "-shared", "-fPIC", "-O1", "-o", str(out / "taker.so"), str(out / "taker.c")], check=True)
    log = out / "game.log"
    game = launch_at("save_room", card=out / "card1.mcd", fast=True, log=log,
                     extra_env={"ROOD_WINDOW": "640x480", "ROOD_GI": "0", "ROOD_AUDIO": "none",
                                "LD_PRELOAD": str(out / "taker.so"),
                                "ROOD_TEST_TAKE": f"{HEAP_DEFAULT:x},{PORT_DEFAULT:x}"})
    try:
        text = log.read_text(errors="replace")
        check(f"[memory] game heap: {HEAP_DEFAULT:#x} is taken" in text, "the log says the heap's default address is taken")
        check(f"[memory] port arena: {PORT_DEFAULT:#x} is taken" in text, "the log says the port arena's default address is taken")
        heap, port = game.value("rood_heap_base"), game.value("rood_port_base")
        check(heap != HEAP_DEFAULT and port != PORT_DEFAULT,
              f"the heap ({heap:#x}) and the port arena ({port:#x}) are where the system put them")
        ranges = {r["name"]: r for r in game.call("snapshot", action="ranges")["ranges"]}
        check(ranges["heap"]["start"] == heap and ranges["port"]["start"] == port, "the save state's ranges are those mappings")

        state = game.state()
        check(state.get("zone") is not None, f"booted to the save room: zone {state.get('zone')} room {state.get('room')}")
        game.run(120)
        game.mark()
        marked = {k: v for k, v in game.call("snapshot", action="hash").items() if k in STATE_KEYS}
        game.call("room_goto", zone=9, room=11, enemies=False, scripts=False)
        for _ in range(80):
            game.run(20)
            if game.call("room_goto", action="status")["phase"] in (0, 4):
                break
        state = game.state()
        check((state["zone"], state["room"]) == (9, 11), f"a room change loads: zone {state['zone']} room {state['room']}")
        game.run(120)
        game.rewind()
        back = {k: v for k, v in game.call("snapshot", action="hash").items() if k in STATE_KEYS}
        check(back == marked, f"a rewind comes back to the marked state: {back} == {marked}")
        game.run(60)
        check(game.status()["vsync"] > marked["vsync"], "the game runs on after the rewind")
    finally:
        game.close()
    print("PASS" if not failures else f"FAIL ({len(failures)})")
    if not failures:
        shutil.rmtree(out, ignore_errors=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
