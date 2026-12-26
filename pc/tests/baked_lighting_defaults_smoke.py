#!/usr/bin/env python3
"""The room settings' project defaults by room class and GI method (pc/src/room_settings.cpp, lighting/README.md
"Project defaults"): the default pack's `set gi.path.baked_lighting 0.6`, `set gi.path.exterior.baked_lighting 1` and
`set gi.path.underground.baked_lighting 0.3` (its `underground` lines list the underground areas' rooms).

- the Keep's A Storm of Arrows (zone 29 room 3, roofed) with path-traced GI: baked_lighting defaults to 0.6, and the
  frame's value (RPC lights) is 0.6;
- Snowfly Forest (zone 40 room 6, open to the sky) with path-traced GI: 1.0;
- the Iron Maiden's The Cage (zone 55 room 0, underground) with path-traced GI: 0.3; with probes and with GI off 1.0;
  its own value wins there too;
- back in the roofed room, GI switched to probes at run time (RPC graphics gi_method): the default follows, 1.0; back to
  path: 0.6 again, and GI off: 1.0;
- a room's own value wins over the default (RPC room_settings, as the room's `set baked_lighting` line);
- the user's defaults.txt wins: a plain `set baked_lighting 0.9` there is the interior default under path GI too,
  underground too (The Cage), and leaves the pack's exterior line alone;
- an older build's user defaults.txt (every setting's default dumped as a plain line, and every exterior key_*, at each
  "Use as the project default") is migrated: the copied defaults go (the roofed room is 0.6 again under path GI), the
  user's own choices stay (one equal to the built-in value where the pack's differs too), and the file is rewritten with
  only those under the format's marker, the original kept as defaults.txt.bak;
- a hand-written user defaults.txt (a comment and `set baked_lighting 1`) is left byte for byte and wins indoors;
- a cutscene's look track (in the Wine Cellar: underground, 0.3 under path GI) holding baked_lighting while the GI method changes (path to probes): when the look clears,
  the setting takes the new method's default (1.0), not the one from before the change (0.6);
- path GI chosen but nothing traced (lighting_preset custom with gi_method path, ROOD_VK_RT=0): the roofed room keeps
  baked_lighting 1.0.

Without a path tracer (no Vulkan ray queries or GL compute shaders) the path-GI cases are skipped, with a message; where one exists,
Ultra must pick it and the log must show it ready.
"""
import argparse
import os
import pathlib
import shutil
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from editor_cutaway_smoke import default_card  # noqa: E402

ROOFED = (29, 3)
OUTDOOR = (40, 6)
UNDERGROUND = (55, 0)  # The Cage


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--card", default=str(default_card()))
    args = ap.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = OUT / "baked_lighting_defaults_smoke"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    shutil.copyfile(args.card, out / "card1.mcd")
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    def run(name, user_defaults, body, settings=None, extra=None):
        user = out / name
        user.mkdir()
        if user_defaults:
            (user / "defaults.txt").write_text(user_defaults)
        # The packs: the repository's (ROOD_LIGHTS alone would load none, pc/README.md).
        env = {"ROOD_LIGHTS": str(user), "ROOD_LIGHTING": str(ROOT / "lighting"), "ROOD_GI": "1",
               "ROOD_LIGHTING_PRESET": "ultra"}
        os.environ.pop("ROOD_SETTINGS", None)
        if settings:  # a settings file of its own, its lighting choices in place of Ultra's
            (user / "settings.cfg").write_text(settings)
            env["ROOD_SETTINGS"] = str(user / "settings.cfg")
            del env["ROOD_LIGHTING_PRESET"]
        env.update(extra or {})
        socket = os.environ.get("ROOD_RPC") or f"/tmp/rood-baked-{os.getpid()}-{name}.sock"
        log = out / f"game-{name}.log"
        game = launch_at("save_room", card=out / "card1.mcd", fast=True, log=log, extra_env=env, socket_path=socket)
        try:
            body(game, user)
        finally:
            game.close()
        return log

    def warp(game, zone, room):
        if (game.state()["zone"], game.state()["room"]) == (zone, room):
            return True
        game.call("room_goto", zone=zone, room=room)
        for _ in range(90):
            game.run(20)
            if game.call("room_goto", action="status")["phase"] in (0, 4):
                break
        game.run(60)
        st = game.state()
        return (st["zone"], st["room"]) == (zone, room)

    def baked(game, frames=4):
        game.run(frames)  # (the frame's header takes the defaults for the class and GI method)
        s = game.call("room_settings")["baked_lighting"]
        return s["value"], s["default"], s["room"], game.call("lights")["baked"]

    def near(a, b):
        return abs(a - b) < 1e-4

    traced = {}
    dump = {}  # the defaults as an older build's save would have written them (GI off: no gi.<method> line counts)

    def pack(game, _):
        g = game.call("graphics")
        traced["caps"] = g["lighting_caps"]
        traced["on"] = bool(g["lighting_caps"].get("traced"))
        check(warp(game, *ROOFED), "in the roofed room")
        if not traced["on"]:
            print(f"SKIP: no path tracer here ({g['lighting_caps']}): the path-GI cases", flush=True)
            game.call("graphics", gi_method="off")
            value, default, _, frame = baked(game)
            check(near(default, 1) and near(frame, 1), f"GI off: 1.0 (default {default}, frame {frame})")
            dump["in"] = {k: v["default"] for k, v in game.call("room_settings").items()}
            check(warp(game, *OUTDOOR), "in Snowfly Forest")
            dump["out"] = {k: v["default"] for k, v in game.call("room_settings").items() if k.startswith("key_")}
            return
        if not check(g.get("gi_method") == "path", f"Ultra traces paths here (gi_method {g.get('gi_method')})"):
            return
        value, default, room, frame = baked(game)
        check(near(default, 0.6) and near(value, 0.6) and not room and near(frame, 0.6),
              f"a roofed room under path GI: baked_lighting defaults to 0.6 (value {value}, default {default}, "
              f"frame {frame})")
        check(warp(game, *OUTDOOR), "in Snowfly Forest")
        value, default, room, frame = baked(game)
        check(near(default, 1) and near(value, 1) and near(frame, 1),
              f"a room open to the sky under path GI: 1.0 (value {value}, default {default}, frame {frame})")
        dump["out"] = {k: v["default"] for k, v in game.call("room_settings").items() if k.startswith("key_")}
        check(warp(game, *UNDERGROUND), "in The Cage")
        value, default, room, frame = baked(game)
        check(near(default, 0.3) and near(value, 0.3) and not room and near(frame, 0.3),
              f"an underground room under path GI: 0.3 (value {value}, default {default}, frame {frame})")
        s = game.call("room_settings")
        check(near(s["key_elevation"]["default"], 45) and near(s["key_red"]["default"], 1),
              f"and the interior key light there (key_elevation {s['key_elevation']['default']}, key_red {s['key_red']['default']})")
        game.call("graphics", gi_method="probes")
        check(near(baked(game)[1], 1), "The Cage with probes: 1.0")
        game.call("graphics", gi_method="off")
        value, default, _, frame = baked(game)
        check(near(default, 1) and near(frame, 1), f"The Cage with GI off: 1.0 (default {default}, frame {frame})")
        game.call("graphics", gi_method="path")
        game.call("room_settings", baked_lighting=0.5)
        value, default, room, frame = baked(game)
        check(room and near(value, 0.5) and near(default, 0.3) and near(frame, 0.5),
              f"The Cage's own value wins (value {value}, default {default})")
        game.call("room_settings", baked_lighting="default")
        check(near(baked(game)[0], 0.3), "reset: 0.3")
        check(warp(game, *ROOFED), "back in the roofed room")
        check(near(baked(game)[0], 0.6), "roofed again: 0.6")
        game.call("graphics", gi_method="probes")
        value, default, _, frame = baked(game)
        check(near(default, 1) and near(value, 1) and near(frame, 1),
              f"GI switched to probes at run time: the default follows, 1.0 (value {value}, frame {frame})")
        game.call("graphics", gi_method="path")
        check(near(baked(game)[0], 0.6), "back to path: 0.6")
        game.call("graphics", gi_method="off")
        check(near(baked(game)[0], 1), "GI off: 1.0")
        dump["in"] = {k: v["default"] for k, v in game.call("room_settings").items()}
        game.call("graphics", gi_method="path")
        game.call("room_settings", baked_lighting=0.8)
        value, default, room, frame = baked(game)
        check(room and near(value, 0.8) and near(default, 0.6) and near(frame, 0.8),
              f"the room's own value wins (value {value}, default {default}, overridden {room})")
        game.call("graphics", gi_method="probes")
        check(near(baked(game)[0], 0.8), "and keeps winning when the GI method changes")
        game.call("graphics", gi_method="path")
        game.call("room_settings", baked_lighting="default")
        check(near(baked(game)[0], 0.6), "reset to the default: 0.6")

    def user(game, _):
        check(warp(game, *ROOFED), "in the roofed room (user defaults)")
        value, default, _, _ = baked(game)
        check(near(default, 0.9) and near(value, 0.9),
              f"the user's plain line wins over the pack's gi.path one indoors (value {value}, default {default})")
        check(warp(game, *OUTDOOR), "in Snowfly Forest (user defaults)")
        value, default, _, _ = baked(game)
        check(near(default, 1) and near(value, 1), f"and leaves the pack's exterior line alone (default {default})")
        check(warp(game, *UNDERGROUND), "in The Cage (user defaults)")
        value, default, _, _ = baked(game)
        check(near(default, 0.9) and near(value, 0.9),
              f"the user's plain line wins over the pack's gi.path.underground one (value {value}, default {default})")

    def old(game, user):
        check(warp(game, *ROOFED), "in the roofed room (an older build's defaults.txt)")
        value, default, _, _ = baked(game)
        want = 0.6 if traced["on"] else 1
        check(near(default, want) and near(value, want),
              f"the copied plain baked_lighting line is gone: the pack's default ({want}) again (default {default})")
        s = game.call("room_settings")
        check(near(s["key_gain"]["default"], 2.5), f"the user's own key_gain stays (default {s['key_gain']['default']})")
        check(warp(game, *OUTDOOR), "in Snowfly Forest (an older build's defaults.txt)")
        s = game.call("room_settings")
        check(near(s["key_red"]["default"], 0.7) and near(s["key_elevation"]["default"], 45)
              and near(s["key_green"]["default"], 0.92),
              f"the user's own exterior key_red and key_elevation (45: the built-in value, the pack's is 50) stay, the "
              f"pack's key_green holds (key_red {s['key_red']['default']}, key_elevation "
              f"{s['key_elevation']['default']}, key_green {s['key_green']['default']})")
        lines = (user / "defaults.txt").read_text().splitlines()
        check(lines and "format 2" in lines[0] and sorted(l for l in lines if l.startswith("set ")) ==
              ["set exterior.key_elevation 45", "set exterior.key_red 0.7", "set key_gain 2.5"],
              f"the file is rewritten with the marker and only the user's own lines: {lines}")
        bak = user / "defaults.txt.bak"
        check(bak.exists() and bak.read_text() == old_dump["text"], "the original is kept beside it as defaults.txt.bak")

    hand_text = "# keep the full baked light indoors\nset baked_lighting 1\n"

    def hand(game, user):
        check(warp(game, *ROOFED), "in the roofed room (a hand-written defaults.txt)")
        value, default, _, _ = baked(game)
        check(near(default, 1) and near(value, 1),
              f"the hand-written `set baked_lighting 1` wins indoors (value {value}, default {default})")
        check((user / "defaults.txt").read_text() == hand_text and not (user / "defaults.txt.bak").exists(),
              "and the file is left byte for byte, no .bak")

    def look(game, _):
        def cs(**params):
            return game.call("cutscene", **params)

        def settle():
            for _ in range(9000):
                if not cs()["busy"]:
                    return
                time.sleep(0.02)
            check(False, "the cutscene settles")

        scene = "room-009-04-s001"
        cs(action="start", scene=scene)
        settle()
        cs(action="seek", frame=300)
        settle()
        game.wait_presents(4)
        s = game.call("room_settings")["baked_lighting"]
        if not check(near(s["default"], 0.3) and not s["room"],
                     f"in the scene's room (the Wine Cellar: underground) under path GI: default 0.3 (default {s['default']})"):
            return
        cs(action="look", op="add", frame=300, target="baked_lighting", value=0.2, ease="step")
        game.wait_presents(4)
        check(near(game.call("room_settings")["baked_lighting"]["value"], 0.2), "the look track holds baked_lighting at 0.2")
        game.call("graphics", gi_method="probes")
        game.wait_presents(4)
        check(near(game.call("room_settings")["baked_lighting"]["value"], 0.2), "and keeps it while GI changes to probes")
        for k in cs(action="look")["keys"]:
            cs(action="look", op="delete", id=k["id"])
        game.wait_presents(4)
        s = game.call("room_settings")["baked_lighting"]
        check(near(s["value"], 1) and near(s["default"], 1),
              f"the look cleared: probes' default, 1.0 (value {s['value']}, default {s['default']})")

    def untraced(game, _):
        g = game.call("graphics")
        check(g.get("gi_method") == "path" and not g["lighting_caps"].get("traced"),
              f"Custom keeps gi_method path with nothing to trace it (gi_method {g.get('gi_method')}, "
              f"traced {g['lighting_caps'].get('traced')})")
        check(warp(game, *ROOFED), "in the roofed room (ROOD_VK_RT=0)")
        value, default, _, frame = baked(game)
        check(near(default, 1) and near(value, 1) and near(frame, 1),
              f"nothing traced: the roofed room keeps baked_lighting 1.0 (value {value}, default {default}, frame {frame})")

    log = run("user", None, pack)
    if traced.get("on"):
        check("path-traced global illumination ready" in log.read_text(errors="replace"),
              "the path tracer came up (game log)")
    run("user-own", "set baked_lighting 0.9\n", user)
    run("user-hand", hand_text, hand)
    old_dump = {}
    if "in" in dump and "out" in dump:
        own = {"key_red": 0.7, "key_elevation": 45}  # exterior choices (key_elevation: the built-in value, the pack's 50)
        text = "# rood-boi project defaults for per-room settings (see pc/src/room_settings.cpp)\n"
        for k, v in dump["in"].items():
            text += f"set {k} {2.5 if k == 'key_gain' else v:g}\n"
            if k in dump["out"]:
                text += f"set exterior.{k} {own.get(k, dump['out'][k]):g}\n"
        old_dump["text"] = text
        run("user-old", text, old)
    else:
        check(False, "the defaults were read for an older build's dump")
    if traced.get("on"):
        run("look", None, look)
    run("untraced", None, untraced, settings="lighting_preset custom\ngi_method path\n", extra={"ROOD_VK_RT": "0"})
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS: baked_lighting defaults by room class and GI method")
    return 0


if __name__ == "__main__":
    sys.exit(main())
