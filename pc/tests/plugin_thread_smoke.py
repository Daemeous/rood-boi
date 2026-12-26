#!/usr/bin/env python3
"""Plugins' ticks on the plugin thread (T1 W4 step 3, pc/docs/plans/2026-12-20-t1-host-off-the-game-thread.md sections 4
and 11; pc/src/lua/lua_pipeline.cpp), with the fixture plugin test.slow (pc/tests/lua/thread_plugins), whose tick spins
for the milliseconds its settings say:

    python3 pc/tests/plugin_thread_smoke.py [--seconds 3] [--main ROOT]

- lateness (paced at 59.94 Hz on a private Xvfb, from the title, as field_lateness_smoke): a tick of 10 ms, under a field,
  while the game thread does 8 ms of its own each field (ROOD_TEST_STALL=8:1; together over a field), runs beside the
  game's next field and leaves the fields on time (RPC present_stats field_start_late_ms: nearly none over
  4 ms) and the game waited for it only after a hold, whose cut comes sooner than a field; a tick of 40 ms makes the game wait at nearly every cut, and the plugin is named
  as the cause: its waits and their total in RPC lua plugins (tick.waits, tick.wait_total_ms), and the log's warning.
  --main ROOT: the same tick and stall on another build (ROOT/pc/build/boot64), main's, where the tick runs on the game's
  thread: 18 ms a field, its fields late (reported, not checked);
- determinism (fast, the save room, the machine loaded with CPU burners): test.slow's trace (a digest of what its tick read
  each cut: the vsync, Ashley's place, its own queued write landed at the next cut, the events its game calls made) and
  the game's state hash are the same in every run, whether its ticks take no time or a random 0..30 ms (longer than the
  game's fields in fast mode, so the game waits for some and not others)."""
import argparse
import os
import pathlib
import shutil
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from rood_rpc import OUT, Game  # noqa: E402
from test_saves import default_save  # noqa: E402

FIXTURES = ROOT / "pc/tests/lua/thread_plugins"
PLUGIN = "test.slow"
PARTS = 6
HELD_S = 0.3
failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def env_for(out, label, stall=""):
    data = out / f"data-{label}"
    shutil.rmtree(data, ignore_errors=True)
    settings = out / f"{label}.cfg"
    # the host's timing, not the GPU's; a budget the slow tick fits in (the default is 4 ms a handler)
    settings.write_text("lighting_preset original\naa off\nplugin_budget_ms 200\n")
    env = {"ROOD_SETTINGS": str(settings), "ROOD_PLUGINS": str(FIXTURES), "ROOD_PLUGIN_DATA": str(data)}
    if stall:
        env["ROOD_TEST_STALL"] = stall  # the game thread's own work each field (boot_window.c)
    return env


def set_setting(game, name, value):
    r = game.lua(f"return rood.settings.set('plugin:{PLUGIN}/{name}', {value})", plugin=PLUGIN)
    if not r.get("ok"):
        raise RuntimeError(f"{PLUGIN}/{name}: {r}")


def tick_stats(game):
    return game.lua_plugins()[PLUGIN].get("tick", {})


def paced(out, label, ms, stall=""):
    """Fields stepped in parts with holds between them, test.slow ticking for `ms`: their lateness and its stats."""
    log = out / f"{label}.log"
    game = Game.launch(headless="xvfb", log=str(log), extra_env=env_for(out, label, stall), fast=False)
    try:
        game.wait_title()
        game.run(30)
        set_setting(game, "ms", ms)
        game.run(30)
        before = tick_stats(game)
        game.call("present_stats", reset=True)
        fields = 0
        for _ in range(PARTS):
            n = int(ARGS.seconds * 59.94 / PARTS)
            game.run(n)
            fields += n
            time.sleep(HELD_S)
        late = game.call("present_stats")["field_start_late_ms"]
        after = tick_stats(game)
        after["lua_ticks"] = game.lua("return SLOW.ticks", plugin=PLUGIN)["results"][0]
    finally:
        game.close()
    text = log.read_text(errors="replace")
    print(f"{label}: tick {ms} ms{f', the game thread {stall}' if stall else ''}: {fields} fields, {late['paced']} paced, latest {late['max']:.2f} ms late, over 4/20/40 ms: "
          f"{late['over_4']}/{late['over_20']}/{late['over_40']}; {after['lua_ticks']} ticks, its tick {after.get('ms', 0):.2f} ms (longest "
          f"{after.get('max_ms', 0):.2f}), the game waited {after.get('waits', 0) - before.get('waits', 0)} times, "
          f"{after.get('wait_total_ms', 0) - before.get('wait_total_ms', 0):.0f} ms", flush=True)
    return fields, late, before, after, text


def lateness(out):
    light = ARGS.light
    fields, late, before, after, _ = paced(out, f"tick-{light:g}", light, ARGS.stall)
    check(late["paced"] >= fields * 0.9 and late["over_4"] <= fields * 0.05,
          f"a {light:g} ms tick: the fields on time ({late['over_4']} of {late['paced']} over 4 ms late, latest {late['max']:.1f} ms)")
    check(light * 0.9 <= after.get("ms", 0) <= light + 15,
          f"a {light:g} ms tick: it ran beside the fields ({after.get('ms', 0):.1f} ms a tick; the game waited for it "
          f"{after.get('waits', 0) - before.get('waits', 0)} times, {after.get('wait_total_ms', 0) - before.get('wait_total_ms', 0):.0f} ms: "
          f"the fields just after a hold, whose cut comes sooner than a field)")
    fields, late, before, after, text = paced(out, "tick-40", 40)
    waits = after.get("waits", 0) - before.get("waits", 0)
    waited = after.get("wait_total_ms", 0) - before.get("wait_total_ms", 0)
    check(late["over_4"] >= late["paced"] * 0.5,
          f"a 40 ms tick: the fields late ({late['over_4']} of {late['paced']} over 4 ms)")
    check(waits >= fields * 0.8 and waited >= fields * 15,
          f"a 40 ms tick: the plugin is the cause: the game waited for it {waits} times in {fields} fields, {waited:.0f} ms")
    check(f"{PLUGIN} warn: its tick made the game wait" in text, "a 40 ms tick: the log names it")
    if ARGS.main:
        main = pathlib.Path(ARGS.main).resolve()
        binary = main / "pc/build/boot64/rood_battle_probe"
        env = dict(os.environ, ROOD_BINARY=str(binary), ROOD_SYMBOLS=str(binary))
        subprocess.run([sys.executable, __file__, "--only-main", "--seconds", str(ARGS.seconds), "--light", str(light), "--stall", ARGS.stall],
                       env=env, check=False)


def determinism(out):
    from checkpoints import launch_at
    burners = [subprocess.Popen([sys.executable, "-c", "while True: pass"]) for _ in range(ARGS.burners)]
    runs = []
    try:
        for index, jitter in enumerate((0, 30, 30)):
            game = launch_at("save_room", card=ARGS.card, fast=True, log=out / f"determinism-{index}.log",
                             extra_env=env_for(out, f"determinism-{index}"))
            try:
                game.run(10)
                set_setting(game, "jitter", jitter)
                trace = []
                for _ in range(30):
                    game.run(10)
                    h = game.state_hash()
                    r = game.lua("return SLOW.trace, SLOW.ticks, SLOW.heard", plugin=PLUGIN)["results"]
                    trace.append((h["vsync"], h["heap"], h["state"], r[0], r[1], r[2]))
                stats = tick_stats(game)
            finally:
                game.close()
            print(f"run {index} (jitter {jitter} ms): {len(trace)} steps, the game waited for the tick {stats.get('waits')} "
                  f"times ({stats.get('wait_total_ms', 0):.0f} ms), {stats.get('game_calls')} game calls; last {trace[-1]}",
                  flush=True)
            runs.append((jitter, trace, stats))
    finally:
        for b in burners:
            b.kill()
            b.wait()
    first = runs[0][1]
    for index, (jitter, trace, stats) in enumerate(runs[1:], 1):
        bad = next((k for k, (a, b) in enumerate(zip(first, trace)) if a != b), None)
        check(bad is None and len(trace) == len(first),
              f"run {index} (ticks 0..{jitter} ms, the game waited {stats.get('waits')} times) against run 0 (no wait): "
              + ("the same trace and state hashes" if bad is None else f"first difference at step {bad}: {first[bad]} against {trace[bad]}"))
    check(runs[0][1][-1][5] > 0 and runs[0][1][-1][4] > 250, f"the tick ran ({runs[0][1][-1][4]} ticks) and its game calls too "
          f"({runs[0][1][-1][5]} events heard)")


def main():
    global ARGS
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--seconds", type=float, default=3)
    ap.add_argument("--card", default=str(default_save()))
    ap.add_argument("--burners", type=int, default=4)
    ap.add_argument("--light", type=float, default=10, help="the tick under a field, ms")
    ap.add_argument("--stall", default="8:1", help="ROOD_TEST_STALL for the light tick: the game thread's own work")
    ap.add_argument("--main", help="another checkout (main's): its build's light tick, for comparison")
    ap.add_argument("--only-main", action="store_true", help=argparse.SUPPRESS)
    ap.add_argument("--only", choices=("lateness", "determinism"))
    ARGS = ap.parse_args()
    out = OUT / "plugin_thread"
    out.mkdir(parents=True, exist_ok=True)
    if ARGS.only_main:
        paced(out, f"main-tick-{ARGS.light:g}", ARGS.light, ARGS.stall)
        return 0
    if ARGS.only != "determinism":
        lateness(out)
    if ARGS.only != "lateness":
        if pathlib.Path(ARGS.card).exists():
            determinism(out)
        else:
            print("skip: determinism (no memory card)", ARGS.card)
    print("FAIL" if failures else "PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
