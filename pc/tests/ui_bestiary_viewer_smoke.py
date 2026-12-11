#!/usr/bin/env python3
"""Modern menus, the Score screen's Bestiary viewer (pc/src/ui/bestiary_bridge.c, model_host.c,
ui_score.cpp, ui_score_draw.cpp): a foe's live model through MENU9's own ZUD loader on the shared model
host, and MENU9's own Encyclopaedia viewer (the original path, ui_menus off) running on PC.

    python3 pc/tests/ui_bestiary_viewer_smoke.py [--card CARD] [--out DIR] [--only CASES]

Card-safe as ui_score_smoke.py (card_guard; Score writes RAM only). Skipped (77) without a card. From the
save room checkpoint with the "fresh" score fixture and every foe's kill flag set (all 78 unlocked).

Cases:
  original  ui_menus off: MENU9's Encyclopaedia, Circle on the first foe: MENU9 reaches its viewer (state
            20) with the foe in actor slot 1; R1 the next foe (back at state 20, another _selectedEnemy);
            Cross back to the list (state 14, slot 1 free); Triangle closes: the world runs again
  viewer    native: Circle on the first foe opens the viewer (sound 5): the model shows (model 2, the foe's
            record in actor slot 1, the world frozen); idle: no turning; the right stick and a pointer drag
            turn it; R1 the next foe (sound 11; the list's cursor memory unchanged); Cross back to the list
            (sound 6): slot 1 free, the heap's free list as before the viewer; Triangle closes: the world as
            before the open
  drain     native: Circle, then Triangle on the next tick (the load still running): the close waits for the
            load (results are held), then everything is given back: slot 1 free, the heap as before, the
            world running, the menu closed; the menu opened again: the Ashley tab's and Equipment's models build
  backdrop  native: Circle on a foe while the field HUD is sliding back out: the model builds only after the wait's own rule
            (two kept pictures after the HUD's last tick, or its 20-tick timeout): the Ashley tab's per-tick reset of its
            wait does not touch this one (RPC ui_menu backdrop_built: need > 0)
  closeload the viewer's load running when the menu is abandoned (the game leaves the top level): the load is finished
            there and then (slot 1 free, the loader idle, the world running)
  ashley    the Ashley tab's model still builds and turns on the shared host (its framing from theme.json)
--out keeps the pictures (game imagery: keep it out of git)."""
import argparse
import os
import pathlib
import struct
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from card_fixtures import card_guard  # noqa: E402
import ui_score_smoke as score  # noqa: E402

ALL_KILLED = [-1] * 26
STATE_LIST, STATE_VIEWER = 14, 20  # MENU9's _menuState: the Encyclopaedia's list, its viewer


class Run:
    def __init__(self, out, shots):
        self.out, self.shots = out, shots
        self.failures = []

    def check(self, ok, what):
        print(("PASS " if ok else "FAIL ") + what, flush=True)
        if not ok:
            self.failures.append(what)
        return ok


def picture(s, run, name):
    if not run.shots:
        return
    g = s.game
    ppm = (run.shots / f"{name}.ppm").resolve()
    if ppm.exists():
        ppm.unlink()
    g.call("present_dump", path=str(ppm))
    for _ in range(200):
        if ppm.exists() and ppm.stat().st_size > 0:
            break
        g.run(1)
    try:
        from PIL import Image
        Image.open(ppm).save(ppm.with_suffix(".png"))
        ppm.unlink()
    except Exception as e:  # noqa: BLE001
        print(f"note: {name}: kept as PPM ({e})")


def ptr(g, name):
    return g.value(name)


def heap_head(g):
    return g.data("heapA", 24)


def world(g):
    return struct.unpack("<i", g.data("vs_field_isFieldRenderingEnabled", 4))[0]


def to_bestiary(s):
    g = s.game
    row = g.value("vs_menu_frameworkMenuMemory.cursorMemories[2]")
    for _ in range((3 - row) & 3):
        s.step("down", None)
    g.run(6)
    return s.step("circle", "bestiary")


def sounds(s):
    """The Score screen's sounds asked for so far (the System tab's JSON)."""
    return (s.shell().get("system") or {}).get("score_sfx") or {}


def viewer(s):
    return (s.score() or {}).get("viewer") or {}


def wait_model(s, foe, limit=900):
    return s.wait(lambda: viewer(s).get("model") == 2 and viewer(s).get("model_foe") == foe, limit, 2)


def case_original(card, run, env):
    s = score.Session("original", run.out, card, env, modern=False)
    try:
        g = s.game
        s.fixture("fresh", 1, [0] * 8, kill_flags=ALL_KILLED)
        w0 = world(g)
        run.check(s.open(), "original: MENU9 opens")
        run.check(to_bestiary(s), "original: the Encyclopaedia's list (state 14)")
        picture(s, run, "original-list")
        s.step("circle", None)
        ok = s.wait(lambda: s.menu_state() == STATE_VIEWER, 900, 2)
        g.run(30)
        first = g.value(s.m9["_selectedEnemy"]) if "_selectedEnemy" in s.m9 else None
        run.check(ok and ptr(g, "vs_actors_actorRecords[1]") != 0,
                  f"original: Circle loads the foe and MENU9 reaches its viewer (state {s.menu_state()}, slot 1 "
                  f"{ptr(g, 'vs_actors_actorRecords[1]'):#x})")
        picture(s, run, "original-viewer")
        s.step("r1", None)
        ok = s.wait(lambda: s.menu_state() == STATE_VIEWER, 900, 2)
        g.run(30)
        run.check(ok and ptr(g, "vs_actors_actorRecords[1]") != 0,
                  f"original: R1 loads the next foe, back in the viewer (state {s.menu_state()})")
        picture(s, run, "original-viewer-next")
        s.step("cross", None)
        ok = s.wait(lambda: s.menu_state() == STATE_LIST, 600, 2)
        run.check(ok and ptr(g, "vs_actors_actorRecords[1]") == 0,
                  f"original: Cross back to the list, slot 1 free (state {s.menu_state()})")
        s.step("triangle", None)
        run.check(s.wait_closed() and world(g) == w0, f"original: Triangle closes, the world as before ({world(g)})")
        _ = first
    finally:
        s.close()


def case_viewer(card, run, env):
    s = score.Session("viewer", run.out, card, env, modern=True)
    try:
        g = s.game
        s.fixture("fresh", 1, [0] * 8, kill_flags=ALL_KILLED)
        w0 = world(g)
        run.check(s.open(), "viewer: Score opens")
        run.check(to_bestiary(s), "viewer: the Bestiary")
        sc = s.score()
        foe = sc["focus"]
        cur0 = s.rd("vs_battle_menu9CursorMemory", 8)
        heap0, slot0 = heap_head(g), ptr(g, "vs_actors_actorRecords[1]")
        sfx0 = sounds(s)
        picture(s, run, "native-list")
        s.step("circle", None)
        v = viewer(s)
        run.check(v.get("on") and v.get("foe") == foe, f"viewer: Circle on an unlocked foe opens the viewer ({v})")
        ok = wait_model(s, foe)
        v = viewer(s)
        sfx = sounds(s)
        run.check(ok and ptr(g, "vs_actors_actorRecords[1]") != 0 and world(g) == 0 and sfx["open"] == sfx0["open"] + 1,
                  f"viewer: the foe's model shows (model {v.get('model')}, rect {v.get('rect')}, slot 1 "
                  f"{ptr(g, 'vs_actors_actorRecords[1]'):#x}, world {world(g)}, sound 5 x{sfx['open'] - sfx0['open']})")
        g.run(10)
        picture(s, run, "native-viewer")
        yaw, pitch = v["yaw"], v["pitch"]
        g.run(60)
        v = viewer(s)
        run.check((v["yaw"], v["pitch"]) == (yaw, pitch), f"viewer: idle, no turning (yaw {yaw} -> {v['yaw']})")
        g.call("input", right_stick=[1, 0], vsyncs=30)
        g.run(40)
        v = viewer(s)
        run.check(0 < (yaw - v["yaw"]) % 4096 < 2048, f"viewer: the right stick turns it (yaw {yaw} -> {v['yaw']})")
        picture(s, run, "native-viewer-turned")
        r = v["rect"]
        yaw, pitch = v["yaw"], v["pitch"]
        x, y = r[0] + r[2] / 2, r[1] + r[3] / 2
        for px, py, down in ((x, y, True), (x + 30, y + 20, True), (x + 30, y + 10, True), (x + 30, y + 10, False)):
            g.call("ui_menu", pointer={"x": px, "y": py, "down": down})
            g.run(2)
        g.call("ui_menu", pointer={"x": -1, "y": -1})
        g.run(4)
        v = viewer(s)
        dyaw, dpitch = (v["yaw"] - yaw) % 4096, v["pitch"] - pitch
        run.check(abs(dyaw - (4096 - 240)) <= 8 and abs(dpitch - 80) <= 8,
                  f"viewer: a pointer drag turns it (yaw {yaw} -> {v['yaw']}, pitch {pitch} -> {v['pitch']})")
        nxt = sc["text"]["bestiary"][foe]["next"]
        s.step("r1", None)
        ok = wait_model(s, nxt)
        v = viewer(s)
        sfx = sounds(s)
        run.check(ok and viewer(s)["foe"] == nxt and sfx["foe"] == sfx0["foe"] + 1
                  and s.rd("vs_battle_menu9CursorMemory", 8) == cur0,
                  f"viewer: R1 shows the next foe ({foe} -> {v.get('foe')}, model {v.get('model')}; sound 11, the "
                  f"cursor memory kept)")
        g.run(10)
        picture(s, run, "native-viewer-next")
        s.step("cross", None)
        ok = s.wait(lambda: viewer(s).get("model") == 0, 300, 2)
        sc = s.score()
        run.check(ok and not viewer(s)["on"] and sc["mode"] == "bestiary" and sc["focus"] == foe
                  and ptr(g, "vs_actors_actorRecords[1]") == slot0 and heap_head(g) == heap0,
                  f"viewer: Cross back to the list: slot 1 free, the heap's free list as before "
                  f"({heap_head(g) == heap0}), focus {sc['focus']}")
        s.step("triangle", None)
        run.check(s.wait_closed() and world(g) == w0, f"viewer: Triangle closes, the world as before ({world(g)})")
    finally:
        s.close()


def case_drain(card, run, env):
    s = score.Session("drain", run.out, card, env, modern=True)
    try:
        g = s.game
        s.fixture("fresh", 1, [0] * 8, kill_flags=ALL_KILLED)
        w0 = world(g)
        s.open()
        to_bestiary(s)
        heap0, slot0 = heap_head(g), ptr(g, "vs_actors_actorRecords[1]")
        g.call("input", buttons=["circle"], vsyncs=2)
        g.run(3)
        v = viewer(s)
        g.call("input", buttons=["triangle"], vsyncs=2)
        g.run(3)
        loading = v.get("model") == 1
        ok = s.wait_closed()
        g.run(30)
        run.check(ok and ptr(g, "vs_actors_actorRecords[1]") == slot0 and heap_head(g) == heap0 and world(g) == w0,
                  f"drain: Triangle during the load (loading {loading}): the menu closes after it, slot 1 free, "
                  f"the heap as before ({heap_head(g) == heap0}), the world as before ({world(g)})")
        # then the next screens: the Ashley tab's model and Equipment's build (slot 1 and the world were given back)
        g.press("triangle", vsyncs=3, settle=4)
        s.wait_shell()
        for _ in range(8):
            if s.shell()["tab"] == "ashley":
                break
            g.press("l1", vsyncs=3, settle=10)
        ok = s.wait(lambda: (s.shell().get("ashley") or {}).get("model") == 2, 900, 2)
        run.check(ok, "drain: the next menu's Ashley model builds")
        g.press("r1", vsyncs=3, settle=10)
        ok = s.wait(lambda: s.shell()["tab"] == "equipment" and (s.shell().get("equipment") or {}).get("valid"), 300, 2)
        run.check(ok, f"drain: Equipment's screen has its equipment model (tab {s.shell()['tab']}, "
                  f"{(s.shell().get('equipment') or {}).get('valid')}); world {world(g)}")
        g.press("triangle", vsyncs=3, settle=4)
        s.wait_closed()
        run.check(world(g) == w0, f"drain: the menu closes, the world as before ({world(g)})")
    finally:
        s.close()


def case_backdrop(card, run, env):
    s = score.Session("backdrop", run.out, card, env, modern=True)
    try:
        g = s.game
        s.fixture("fresh", 1, [0] * 8, kill_flags=ALL_KILLED)
        s.open()
        to_bestiary(s)
        foe = s.score()["focus"]
        g.store("vs_battle_hudSlideOffset", 0)  # the field HUD in again: it slides out under the screen
        g.call("input", buttons=["circle"], vsyncs=2)
        ok = wait_model(s, foe, 1200)
        built = g.call("ui_menu").get("backdrop_built")
        run.check(ok, f"backdrop: the foe's model shows after a wait with the HUD sliding ({viewer(s)})")
        run.check(isinstance(built, list) and built[1] > 0,
                  f"backdrop: the build waited for pictures after the HUD's last tick (backdrop_built [kept, need] {built})")
        s.step("triangle", None)
        s.wait_closed()
    finally:
        s.close()


def case_closeload(card, run, env):
    s = score.Session("closeload", run.out, card, env, modern=True)
    try:
        g = s.game
        s.fixture("fresh", 1, [0] * 8, kill_flags=ALL_KILLED)
        w0 = world(g)
        s.open()
        to_bestiary(s)
        heap0, slot0 = heap_head(g), ptr(g, "vs_actors_actorRecords[1]")
        g.call("input", buttons=["circle"], vsyncs=2)
        loading = 0
        for _ in range(30):  # (until the load is in flight: the loader past its first state)
            loading = g.value("vs_battle_loadObjectDataState")
            if loading:
                break
            g.run(1)
        run.check(loading != 0, f"closeload: the foe's load is in flight (loader state {loading})")
        g.store("vs_battle_menuState.currentMenu", 5)  # the game leaves the top level: the session is abandoned
        g.run(12)  # (the heartbeat ends the session once the top level is not ticked)
        g.store("vs_battle_menuState.currentMenu", 0x3F)
        run.check(g.value("vs_battle_loadObjectDataState") == 0 and ptr(g, "vs_actors_actorRecords[1]") == slot0
                  and world(g) == w0 and heap_head(g) == heap0,
                  f"closeload: abandoned during the load (state {loading}): finished: slot 1 free, the loader "
                  f"idle ({g.value('vs_battle_loadObjectDataState')}), the world as before ({world(g)}), heap as before")
    finally:
        s.close()


def case_ashley(card, run, env):
    s = score.Session("ashley", run.out, card, env, modern=True)
    try:
        g = s.game
        g.press("triangle", vsyncs=3, settle=4)
        s.wait_shell()
        for _ in range(8):
            if s.shell()["tab"] == "ashley":
                break
            g.press("r1", vsyncs=3, settle=10)
        ok = s.wait(lambda: (s.shell().get("ashley") or {}).get("model") == 2, 600, 2)
        a = s.shell()["ashley"]
        run.check(ok, f"ashley: the Ashley tab's model shows on the shared host (model {a.get('model')})")
        picture(s, run, "ashley")
        yaw = a["model_yaw"]
        g.call("input", right_stick=[1, 0], vsyncs=30)
        g.run(40)
        a = s.shell()["ashley"]
        run.check(0 < (yaw - a["model_yaw"]) % 4096 < 2048, f"ashley: the right stick turns it ({yaw} -> {a['model_yaw']})")
        theme = g.call("ui_menu").get("theme", {}).get("model", {})
        run.check(theme.get("ashley", {}).get("reference_height") == 145
                  and theme.get("bestiary", {}).get("distance_max") == 6144,
                  f"ashley: theme.json's model framing is read ({theme})")
        g.press("triangle", vsyncs=3, settle=4)
        s.wait_closed()
    finally:
        s.close()


CASES = {"original": case_original, "viewer": case_viewer, "drain": case_drain, "backdrop": case_backdrop,
         "closeload": case_closeload, "ashley": case_ashley}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", type=pathlib.Path)
    parser.add_argument("--out")
    parser.add_argument("--only", help="comma-separated cases: " + ",".join(CASES))
    args = parser.parse_args()
    if not args.card or not args.card.exists():
        print("SKIP: no memory card (--card)")
        return 77
    out = pathlib.Path(args.out) if args.out else pathlib.Path(tempfile.mkdtemp(prefix="bestiary-"))
    out.mkdir(parents=True, exist_ok=True)
    run = Run(out, out if args.out else None)
    names = args.only.split(",") if args.only else list(CASES)
    env = {}
    with card_guard(out / "cards", source=args.card) as cards:
        for n in names:
            CASES[n](str(cards.card1), run, env)
    print(f"{len(run.failures)} failure(s)")
    return 1 if run.failures else 0


if __name__ == "__main__":
    sys.exit(main())
