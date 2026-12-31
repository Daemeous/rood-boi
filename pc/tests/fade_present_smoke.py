#!/usr/bin/env python3
"""Fades at the display's rate (T2 slice 4: pc/docs/plans/2026-12-01-t2-display-rate.md): the title's fade-out, a door's screen fade and the Items
screen's background fade are continuous ramps, one new level on every presented image, and not one step a game frame.

    python3 pc/tests/fade_present_smoke.py [--card pc/build/test-saves] [--out DIR] [--hz 144] [--scenes NAME,...] [--windows]

Each scene is played on a simulated display (ROOD_PRESENT_SIM_HZ: the same images every run) at the display's rate and, as the control, with
every image pinned to its game frame's tick (RPC graphics pin_tick: the game frame's own picture, drawn by the same renderer), in games of their
own, the same inputs, a burst of as many images through the fade; the picture's
mean luminance of each image is the series (present_steps.luma_series: the share of the image pairs of the fade's stretch, the picture not
black, that changed it):

- at the display's rate the series changes on (nearly) every image pair: this FAILS on a fade stepped at the game's frames (that is 0.2 to 0.5);
- the game-frame pictures do not (the control: the measurement sees the game's steps, 30 or 60 a second, at most 0.6 of the display's images);
- the title's fade only falls (it never brightens between two images), and the first picture of the burst and the one once it is done are the
  game frames' own;
- the game's memory (RPC snapshot hash: statics, heap, overlays) is the same in both runs (the images between the game's frames drawn, or not);
- the game is held from first to last: every vsync it runs is one of the test's steps, so both runs' inputs are at the same vsyncs;
- info_band, info_band_out: the information box's band opening with the Option list and closing with it (the box grows or shrinks from the screen's bottom, its feather's edge a fraction of a game
  line at each image: pc_info_box_emit) darkens the picture's bottom right on (nearly) every image pair too;
- dialogue_open, dialogue_close and their vector variants: the first dialogue box's paper changes area between the game's opening and closing markers;
- title_items_in: the title menu's labels coming in (their light, then the chosen one's palette crossfade and outline), measured on the labels'
  own pixels;
- row_band: the field's command list, the hand down a row: the band of the row it leaves dims a level a game frame and the next row's lights,
  measured on the bands' own pixels; row_band_game the same with the shipped plugins off (the game's own rows, not rood.classic's);
  row_band_score Score's Titles (MENU9's own rows);
- menuf_time_end_pulse, menuf_cube_end_pulse: MENUF's end screens at rest (the time attack's with a new record, the cube puzzle's), their
  CLUT pulsing (3B8.c _pulseTimeAttackEnd, _pulseCubePuzzleEnd: two palettes cross-faded a game frame at a time), measured on the pulsed
  sprites' own pixels (the first record's time, the rank): screen art drawn between the two frames' palettes;
- title, on a 60 Hz simulated display (an image a vsync): each image is the game frame's level or the one between it and the next one's
  (never brighter, at most a step darker).

The pinned picture (the rule): an image at a game frame's tick is that frame's picture as the display showed it at its tick (phase 0 of
the vsync it arrived at). An image after the tick, inside the frame's interval (at most 8 vsyncs, where the display blends toward the next
frame), is the tick's whole picture again (game picture, post passes, classic and modern UI), copied when the tick's image was made. Past the
interval, where no game frame is due (the manual over a still picture, a load), the game's picture is still and the modern menus' own step is
the only clock: the image shows the menus at the step and phase the display's image used. The menus step by the game's vsyncs, never by
presents (an RPC's redraw steps nothing), so both runs reach a burst with the same menus.

--pics DIR keeps each scene's luminance series (text). SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import sys
import time
import numpy as np

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
import present_steps as PS  # noqa: E402

failures = []


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def title(g):
    """Start on the title's item: the picture fades to black over 64 game frames."""
    return lambda: (g.call("input", buttons=["start"], vsyncs=4), g.run(100)), 2.4


def go_to_room(g, **where):
    """RPC room_goto with the game held (hold: the test's steps carry the warp). Without hold the game runs by itself until the test's next
    step arrives, and pauses itself on arrival: a poll that lands on the vsync before that pause sees the room a vsync early, every later
    press comes a vsync early, and the two runs' memory differs. The wait is a late step: play's count of the vsyncs shows whether the game
    stood still through it."""
    g.call("room_goto", hold=True, **where)
    time.sleep(0.1)


class Steps:
    """The vsyncs a game ran against those the test asked for: they are equal when the game was held from first to last, and only then are
    two runs' inputs at the same vsyncs whatever the machine's load."""

    def __init__(self, g):
        self.g, self.call, self.asked, self.start = g, g.call, 0, g.status()["vsync"]
        g.call = self.counted

    def counted(self, method, **params):
        if method == "step":
            self.asked += params["vsyncs"]
        return self.call(method, **params)

    def free(self):
        return self.g.status()["vsync"] - self.start - self.asked


def door(g):
    state = g.state()
    rooms = [x for x in g.call("rooms")["rooms"] if x["zone"] == state["zone"] and x["room"] != state["room"] and x.get("entries")]
    return lambda: (go_to_room(g, zone=state["zone"], room=rooms[0]["room"]), g.run(200)), 3.0


def items(g):
    import classic_parity as cp
    from menu_nav import top_command
    PS.open_menu(g)
    g.run(40)
    top_command(g, cp.ITEMS_COMMAND)
    g.run(16)  # (the band of the row the hand left dims for eight game frames, sixteen vsyncs: the burst starts with the bands at rest)
    return lambda: (g.press("circle", vsyncs=2, settle=0), g.run(40)), 1.0


def items_out(g):
    """Items closing: its picture fades out, then the field's brightness comes back."""
    import classic_parity as cp
    from menu_nav import top_command
    PS.open_menu(g)
    g.run(40)
    top_command(g, cp.ITEMS_COMMAND)
    g.press("circle", vsyncs=2, settle=0)
    g.run(80)
    return lambda: (g.press("cross", vsyncs=2, settle=0), g.run(40)), 1.0


def menu_dim(g):
    """The field command menu opening: the field under it dims (the game scales the room's texture palettes a game frame: render_gain)."""
    g.run(60)
    return lambda: (g.press("triangle", vsyncs=2, settle=0), g.run(60)), 1.0


def info_band(g):
    """The Option list opening: its information box grows up from the screen's bottom (its band's feather a fraction of a game line further
    at each image) while the list comes in. The burst runs on past the ramp (to a picture at rest), so its last image is the same in both runs."""
    from menu_nav import top_command
    PS.open_menu(g)
    g.run(40)
    top_command(g, 7)
    return lambda: (g.press("circle", vsyncs=2, settle=0), g.run(110)), 2.0


def info_band_out(g):
    """The Option list closing: its information box's band shrinks back down the screen, the feather's edge a fraction of a line further at each image."""
    from menu_nav import top_command
    PS.open_menu(g)
    g.run(40)
    top_command(g, 7)
    g.press("circle", vsyncs=3, settle=0)
    g.run(80)
    def close():
        box = "vs_battle_textBoxes[7].state"
        if g.value(box) <= 0:
            raise RuntimeError("the INFORMATION box was not open before closing Options")
        first = g.call("present_stats")["presents"]
        g.call("input", buttons=["triangle"], vsyncs=2)
        for elapsed in range(1, 113):
            g.run(1)
            if g.value(box) == 0:
                end = g.call("present_stats")["presents"] - first
                if elapsed < 112:
                    g.run(112 - elapsed)
                return end
        raise RuntimeError("the INFORMATION box did not close during the burst")

    return close, 2.0


def dialogue(g, closing, narration=False):
    """Observe the first dialogue box's animation state around its image burst."""
    box = "vs_battle_textBoxes[0]"
    if closing:
        g.until(lambda: g.value(box + ".state") == g.value(box + ".unk22") + 1,
                what="the first dialogue box settling")
        # The layout RPC exposes the packed flag word. Bit 30 is the
        # variable-width printer's done flag (5BF94.h).
        g.until(lambda: g.value(box + ".flags") & (1 << 30), step=4,
                what="the first dialogue page finishing its typewriter reveal")
        g.run(6)
    if narration:
        # The same fixture as text_fade_smoke, a frameless version of the
        # first page on the immediate printer's closing path.
        g.store(box + ".flags", g.value(box + ".flags") & ~0xF)
        g.run(8)
        text_rect = (g.value(box + ".x"), g.value(box + ".y"),
                     g.value(box + ".charsPerLine") * 12 + 10, g.value(box + ".lineCount") * 13 + 4)

    def advance():
        origin = g.call("present_stats")["presents"]
        first = last = None
        for elapsed in range(80):
            if closing and first is None and elapsed % 8 == 0:
                g.call("input", buttons=["circle"], vsyncs=3)
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            state = g.value(box + ".state")
            active = state < 0 if closing else 0 < state <= g.value(box + ".unk22")
            if active:
                if first is None:
                    first = max(0, before - 1)
            elif first is not None:
                # The text box state updates before its drawing buffer is
                # shown. Include the settled or empty picture after the flip.
                g.run(4)
                last = g.call("present_stats")["presents"] - origin
                if elapsed < 75:
                    g.run(75 - elapsed)
                break
        if first is None or last is None:
            raise RuntimeError("the dialogue box did not complete its transition during the burst")
        return (first, last, text_rect) if narration else (first, last)

    return advance, 1.5 if closing else 1.0


def items_panel(g, kind, settled_x):
    """Open the weapon comparison from the Items list, with the cursor at rest."""
    import classic_parity as cp
    cp.items_open(g)
    if not cp.items_to_category(g, 0) or not any(20 <= i < 30 for i in cp.items_live(g)):
        raise RuntimeError("Items has no weapon row to inspect")
    g.run(20)

    def advance():
        origin = g.call("present_stats")["presents"]
        g.call("input", buttons=["square"], vsyncs=3)
        first = None
        for elapsed in range(95):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            panel = next((e for e in g.call("hud", action="list")["elements"]
                          if e["kind"] == kind and e["live"]), None)
            if panel is None:
                continue
            if first is None:
                first = max(0, before - 1)
            if panel["x"] == settled_x:
                g.run(4)
                end = g.call("present_stats")["presents"] - origin
                if elapsed < 90:
                    g.run(90 - elapsed)
                return first, end
        raise RuntimeError(f"the weapon comparison's {kind} did not settle during the burst")

    return advance, 1.75


def status_gauges(g):
    import classic_parity as cp
    go_to_room(g, zone=9, room=18, enemies=True, scripts=False)
    g.until(lambda: g.call("room_goto", action="status")["phase"] in (0, 4),
            step=10, what="the room with another actor loading")
    g.run(60)
    cp.status_open(g)

    def advance():
        origin = g.call("present_stats")["presents"]
        g.call("input", buttons=["r1"], vsyncs=3)
        first = None
        for elapsed in range(140):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            if cp.status_state(g)[0] != cp.STATUS_MENU:
                continue
            step = cp.menu4(g, "_basicStatsAnimState")
            if step > 0 and first is None:
                first = max(0, before - 1)
            if step == 4:
                g.run(4)
                last = g.call("present_stats")["presents"] - origin
                if elapsed < 135:
                    g.run(135 - elapsed)
                return first, last
        raise RuntimeError("Status did not finish bringing in the gauges")

    return advance, 2.5


def status_limb_labels(g, closing, leader=False):
    import classic_parity as cp
    from menu_present_smoke import setup_at_command
    if closing:
        cp.status_open(g)
    else:
        setup_at_command(cp.STATUS_COMMAND)(g)

    def advance():
        origin = g.call("present_stats")["presents"]
        g.call("input", buttons=["cross" if closing else "circle"], vsyncs=3)
        first = None
        for elapsed in range(130):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            if cp.status_state(g)[0] != cp.STATUS_MENU:
                continue
            step = cp.menu4(g, "limbAnimSteps", 4)
            # Sample the part of the entry that carries the leader lines.
            active = 0 < step <= 7 if leader else step != 0
            if active and first is None:
                first = max(0, before - 1)
            if first is not None and step == (8 if closing else 0):
                g.run(4)
                last = g.call("present_stats")["presents"] - origin
                if elapsed < 125:
                    g.run(125 - elapsed)
                return first, last
        raise RuntimeError("Status did not finish sliding the limb labels")

    return advance, 2.5


def items_status_strip(g):
    import classic_parity as cp
    from menu_present_smoke import setup_at_command
    setup_at_command(3)(g)

    def advance():
        origin = g.call("present_stats")["presents"]
        g.call("input", buttons=["circle"], vsyncs=3)
        first = None
        for elapsed in range(150):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            if cp.current_menu(g) & 0x3F != cp.ITEMS_MENU:
                continue
            step = cp.ovl(g, "menu3", "_statusCommandAnimationStep", 1)
            if step > 0 and first is None:
                first = max(0, before - 1)
            if step == 10:
                g.run(4)
                last = g.call("present_stats")["presents"] - origin
                if elapsed < 135:
                    g.run(135 - elapsed)
                return first, last
        raise RuntimeError("Items did not finish bringing in the STATUS strip")

    return advance, 2.5


def rename_grid(g, highlight=False):
    import classic_parity as cp
    cp.setup_rename_open(g)
    if highlight:
        column, row = cp.rename_column(g)
        if column >= 13:
            raise RuntimeError("the rename highlight fixture requires two adjacent cells")
        # A strip across both plates below the glyphs and pointing hand.
        left, top = 128 + 12 * column, 91 + 16 * row
        highlight_rect = (left, top, 22, 3)

    def advance():
        origin = g.call("present_stats")["presents"]
        initial = cp.rename_column(g) if highlight else cp.rename_state(g)
        g.call("input", buttons=["right" if highlight else "start"], vsyncs=3)
        first = None
        for elapsed in range(75):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            state = cp.rename_column(g) if highlight else cp.rename_state(g)
            if state != initial and first is None:
                first = max(0, before - 1)
            if first is not None and (highlight or state == (0, 10)):
                g.run(4)
                last = g.call("present_stats")["presents"] - origin
                if elapsed < 70:
                    g.run(70 - elapsed)
                return (first, last, highlight_rect) if highlight else (first, last)
        raise RuntimeError("the rename screen did not complete its transition")

    return advance, 1.0


def target_plate(g, closing, left=False):
    import classic_parity as cp
    if not cp.targeting(g):
        raise RuntimeError("the target sphere did not open")
    cp.clear_rows(g)
    name = cp.limb_names(g)[1][0]
    x = -4 if left else 248
    if closing:
        cp.write_row(g, 0, fade=0, x=x, y=32, text=name)
    g.run(20)
    y = 32 + g.value("vs_battle_targetColumnTopOffset")
    display_height = g.call("ui_upscale")["display"][3]

    def advance():
        origin = g.call("present_stats")["presents"]
        start_x = x if closing else (-72 if left else 320)
        if closing:
            g.store(f"{cp.ROWS}[0].unk0", 2 if left else 3)
        else:
            cp.write_row(g, 0, state=3 if left else 2, fade=0, x=start_x, y=32, text=name)
        first = None
        for elapsed in range(70):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            if first is None and g.value(f"{cp.ROWS}[0].unk4") != start_x:
                first = max(0, before - 1)
            if first is not None and cp.row_state(g, 0) == (0 if closing else 1):
                g.run(4)
                last = g.call("present_stats")["presents"] - origin
                if elapsed < 65:
                    g.run(65 - elapsed)
                return first, last, y, display_height
        raise RuntimeError("the target plate did not finish sliding")

    return advance, 1.0


def list_end(g, first_page):
    import classic_parity as cp
    from menu_present_smoke import setup_items_list
    setup_items_list(12, 10)(g) if first_page else setup_items_list(11)(g)

    def page():
        return cp.ovl(g, "mainmenu", "_subMenuPage", 2)

    def advance():
        expected = page() + (-1 if first_page else 1)
        origin = g.call("present_stats")["presents"]
        g.call("input", buttons=["up" if first_page else "down"], vsyncs=3)
        for elapsed in range(30):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            if page() == expected:
                g.run(5)
                last = g.call("present_stats")["presents"] - origin
                g.run(55 - elapsed)
                return max(0, before - 1), last
        raise RuntimeError("the list did not scroll to its end page")

    return advance, 1.0


def map_controls(g, closing):
    import classic_parity as cp
    from menu_present_smoke import setup_at_command
    if closing:
        cp.map_open(g)
    else:
        setup_at_command(cp.MAP_COMMAND)(g)

    def advance():
        origin = g.call("present_stats")["presents"]
        g.call("input", buttons=["cross" if closing else "circle"], vsyncs=3)
        first = None
        display_height = None
        for elapsed in range(110):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            in_map = cp.current_menu(g) & 0x3F == cp.MAP_MENU
            offset = cp.ovl(g, "menu5", "uiXOffset") if in_map else None
            if first is None and offset is not None and -128 < offset < 0:
                first = max(0, before - 1)
                display_height = g.call("ui_upscale")["display"][3]
            finished = (not in_map or cp.ovl(g, "menu5", "_backgroundBrightness") == 128) if closing else offset == 0
            if first is not None and finished:
                if not closing:
                    g.run(4)
                last = g.call("present_stats")["presents"] - origin
                if elapsed < 105:
                    g.run(105 - elapsed)
                return first, last, display_height
        raise RuntimeError("the map did not finish sliding its controls")

    return advance, 2.0


def classic_map_hide(g, hiding):
    import classic_parity as cp
    cp.map_open(g)

    def hidden():
        return bool(cp.ovl(g, "menu5", "_triggerHideUi"))

    if not hiding:
        g.press("select", vsyncs=3, settle=32)
    g.run(36)
    display_height = g.call("ui_upscale")["display"][3]
    action, _ = modern_toggle(g, "select", hidden, hiding, 22)

    def advance():
        first, last = action()
        return first, last, display_height

    return advance, 1.0


def storage_panel(g):
    import classic_parity as cp
    cp.storage_open(g)
    for _ in range(4):
        if cp.ovl(g, "menud", "vs_menu_containerControlsPanelSlideStep", 1) == 0:
            break
        g.run(6)
    if g.data("vs_menu_frameworkMenuMemory.unk9E", 1)[0] != 1:
        g.press("down", vsyncs=3, settle=8)
        cp.items_ready(g)

    def advance():
        origin = g.call("present_stats")["presents"]
        g.call("input", buttons=["circle"], vsyncs=3)
        first = None
        for elapsed in range(130):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            step = cp.ovl(g, "menud", "vs_menu_containerControlsPanelSlideStep", 1)
            if step and first is None:
                first = max(0, before - 1)
            if step == 10:
                g.run(4)
                last = g.call("present_stats")["presents"] - origin
                if elapsed < 125:
                    g.run(125 - elapsed)
                return first, last
        raise RuntimeError("Storage did not finish sliding in the controls and counts")

    return advance, 2.5


def loot_capacity(g):
    import classic_parity as cp
    import ui_loot_smoke as loot
    fixture = loot.Loot().misc((loot.CURE_ROOT, 3), (loot.CURE_BULB, 1)).hex()

    def advance():
        origin = g.call("present_stats")["presents"]
        if not g.call("loot", hex=fixture, chest=False).get("opened"):
            raise RuntimeError("the Loot screen did not open")
        first = None
        for elapsed in range(140):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            if cp.current_menu(g) & 0x3F != cp.LOOT_MENU:
                continue
            step = cp.ovl(g, "menub", "_inventoryCapacityFlyinTimer", 1)
            if 0 < step < 10 and first is None:
                first = max(0, before - 1)
            if step == 0 and first is not None:
                g.run(4)
                last = g.call("present_stats")["presents"] - origin
                if elapsed < 135:
                    g.run(135 - elapsed)
                return first, last
        raise RuntimeError("Loot did not finish sliding in the capacity strip")

    return advance, 2.5


def modern_shell_tab(g, tab, button):
    g.call("ui_menu", modern=True)
    g.press("triangle", vsyncs=3, settle=40)
    for _ in range(10):
        if g.call("ui_menu")["tab"] == tab:
            return
        g.press(button, vsyncs=3, settle=10)
    raise RuntimeError(f"the modern shell did not reach {tab}")


def modern_toggle(g, trigger, active, desired, fade_fields):
    def advance():
        origin = g.call("present_stats")["presents"]
        g.run(4)  # The burst must include the unchanged picture before input.
        g.call("input", buttons=[trigger], vsyncs=3)
        for elapsed in range(60):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            if active() == desired:
                g.run(fade_fields)
                last = g.call("present_stats")["presents"] - origin
                g.run(90 - fade_fields - elapsed)
                return max(0, before - 3), last
        raise RuntimeError(f"the modern shell did not handle {trigger}")

    return advance, 1.0


def modern_map_chrome(g, hiding):
    modern_shell_tab(g, "lea_monde", "r1")

    def state():
        return g.call("ui_menu").get("map") or {}

    g.press("circle", vsyncs=3, settle=5)
    g.until(lambda: state().get("state") == "ready", what="the modern Map")
    if not hiding:
        g.press("select", vsyncs=3, settle=28)
    g.run(60)
    g.until(lambda: g.call("ui_menu")["at_rest"], what="the Map chrome settling")
    return modern_toggle(g, "select", lambda: bool(state()["hide_ui"]), hiding, 9)


def modern_system_confirm(g, opening):
    def system():
        return g.call("ui_menu")["system"]

    modern_shell_tab(g, "system", "l1")
    for _ in range(50):
        if system()["item"] == "quit_title":
            break
        g.press("down", vsyncs=2, settle=3)
    else:
        raise RuntimeError("the System tab did not reach Quit to title")
    if not opening:
        g.press("circle", vsyncs=3, settle=28)
    g.run(60)
    g.until(lambda: g.call("ui_menu")["at_rest"], what="the System tab settling")
    return modern_toggle(g, "circle" if opening else "cross", lambda: bool(system()["quit"]["pending"]), opening, 11)


def manual_edge(g, top):
    from ui_manual_smoke import Session
    state = Session.__new__(Session)
    state.game, state.name = g, "Manual edge"
    state.fixture()
    state.open_shell()
    for _ in range(3):
        g.press("down", vsyncs=3, settle=8)
    g.press("circle", vsyncs=3, settle=20)
    page = state.wait_manual(lambda m: m["mode"] == "reading" and m["loaded"] == 1 and m["line_count"] > 1)
    if not top:
        g.press("up", vsyncs=3, settle=26)
        state.wait_manual(lambda m: m["line"] == m["line_count"])
    g.run(60)
    page = state.manual()
    scroll = next(r for r in page["hits"] if r["kind"] == "scroll")
    layout = (page["k"], scroll["x0"], scroll["y0"] if top else scroll["y1"])
    action, length = modern_toggle(g, "down" if top else "up",
                                   lambda: state.manual()["line"] != page["line"], True, 14)

    def advance():
        first, last = action()
        return first, last, *layout

    return advance, length


def modern_data_load(g):
    import classic_parity as cp
    from ui_data_smoke import Session, menu7_symbols
    session = Session.__new__(Session)
    session.g, session.name, session.modern = g, "Data load fade", True
    session.m7 = menu7_symbols()
    session.open_data()
    session.chooser(1)
    session.wait(lambda: (session.data() or {}).get("phase") == "files", "the list of saves")
    session.file_rows(0)
    session.confirm_pad()
    session.wait(lambda: (session.data() or {}).get("msg") == "loaded", "the file loading successfully")
    g.run(42)  # Hold the loaded notice until its completion flash has ended.

    def advance():
        origin = g.call("present_stats")["presents"]
        g.run(3)
        g.call("input", buttons=["circle"], vsyncs=3)
        first = None
        for elapsed in range(110):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            if session.data() is None:
                if first is None:
                    raise RuntimeError("Data closed before the load fade started")
                last = g.call("present_stats")["presents"] - origin
                g.run(116 - elapsed)
                return first, last
            if first is None and cp.ovl(g, "menu7", "_fileMenuScreenFade", 1) > 0:
                first = max(0, before - 1)
        raise RuntimeError("Data did not finish fading into the load")

    return advance, 1.6


TITLE_ITEMS = (782, 852, 870)  # (vsyncs from developer_end: the burst's start after the menu's panel is laid, the labels settled, the burst's end)
LOGO_STAGES = {
    "publisher_logo_out": (None, 366, 435, 2.0),
    "developer_logo_in": (366, 410, 435, 1.2),
    "developer_logo_out": (None, 730, 750, 1.0),
}


def boot_logo(g, scene):
    first_field, last_field, settled_field, length = LOGO_STAGES[scene]
    if first_field is not None:
        # Start the developer entry on the black field between logos.
        g.run(first_field - g.status()["vsync"])

    def advance():
        origin = g.call("present_stats")["presents"]
        g.run(last_field - g.status()["vsync"])
        last = g.call("present_stats")["presents"] - origin
        g.run(settled_field - g.status()["vsync"])
        return 0, last

    return advance, length


def title_items(g):
    """The title menu's labels coming in: the three choices brighten by their light (eight levels a game frame of about five vsyncs), then the chosen
    one's text crossfades its palette to the lit one and its outline lights and settles (a game frame of two vsyncs)."""
    g.run(TITLE_ITEMS[0] - g.status()["vsync"])

    def advance():
        origin = g.call("present_stats")["presents"]
        g.run(TITLE_ITEMS[1] - g.status()["vsync"])
        last = g.call("present_stats")["presents"] - origin
        g.run(TITLE_ITEMS[2] - g.status()["vsync"])
        return 0, last

    return advance, 1.5


def game_over_choices(g):
    import classic_parity as cp
    g.store("vs_battle_actors[0]->stats->currentHP", 0)
    g.until(lambda: g.state()["game_over"] and cp.data_state(g) == 1,
            step=1, guard=120, what="Game Over loading its art")

    def advance():
        origin = g.call("present_stats")["presents"]
        first = None
        for elapsed in range(120):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            if cp.data_state(g) != 2:
                continue
            level = cp.ovl(g, "menu7", "color1")
            if level > 0 and first is None:
                first = max(0, before - 1)
            if first is not None and level == 128:
                g.run(3)
                last = g.call("present_stats")["presents"] - origin
                if elapsed < 115:
                    g.run(115 - elapsed)
                return first, last
        raise RuntimeError("Game Over did not finish bringing in its choices")

    return advance, 2.0


def game_over_exit(g, quit_to_title):
    import classic_parity as cp
    g.store("vs_battle_actors[0]->stats->currentHP", 0)
    g.until(lambda: cp.data_state(g) == 2 and cp.ovl(g, "menu7", "color1") == 128,
            step=1, what="Game Over choices")
    if quit_to_title:
        g.press("down", vsyncs=3, settle=24)
    else:
        g.run(27)

    def advance():
        origin = g.call("present_stats")["presents"]
        g.run(3)
        g.call("input", buttons=["circle"], vsyncs=3)
        first = None
        for elapsed in range(100):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            if cp.data_state(g) == 2 and cp.ovl(g, "menu7", "color1") < 0:
                if first is None:
                    first = max(0, before - 1)
            elif first is not None:
                last = g.call("present_stats")["presents"] - origin
                g.run(85 - elapsed)
                return first, last
        raise RuntimeError("Game Over did not fade out after confirming a choice")

    return advance, 1.0


def credits_background(g):
    if not g.call("ending")["requested"]:
        raise RuntimeError("the ending did not start")

    def frames():
        return g.value("vs_ending_creditsElapsedFrames")

    # The credits script waits for the opening Phantom Pain card before
    # its first backdrop fade. Approach the end of that authored wait.
    g.until(lambda: frames() >= 298, step=2, guard=120, what="the credits before their first backdrop fade")

    def advance():
        origin = g.call("present_stats")["presents"]
        first = None

        def brightness():
            return g.value("vs_ending_creditsBackgroundBrightness")

        for elapsed in range(200):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            if brightness() > 0 and first is None:
                first = max(0, before - 1)
            if first is not None and brightness() == 128:
                g.run(4)
                last = g.call("present_stats")["presents"] - origin
                if elapsed < 190:
                    g.run(190 - elapsed)
                return first, last
        raise RuntimeError("the credits backdrop did not settle")

    return advance, 3.5


def credits_skip(g):
    if not g.call("ending")["requested"]:
        raise RuntimeError("the ending did not start")
    g.until(lambda: g.value("vs_ending_creditsElapsedFrames") >= 450,
            step=2, guard=160, what="the credits with the backdrop visible")

    def advance():
        origin = g.call("present_stats")["presents"]
        g.run(5)
        g.call("input", buttons=["start"], vsyncs=4)
        first = None
        for elapsed in range(152):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            if first is None and g.data("_skipInvoked", 1)[0]:
                first = max(0, before - 1)
            if first is not None and g.data("vs_ending_creditsHasFinished", 1)[0]:
                last = g.call("present_stats")["presents"] - origin
                g.run(165 - elapsed)
                return first, last
        raise RuntimeError("the credits did not finish skipping")

    return advance, 2.9


def workshop_ok(g):
    import classic_parity as cp
    from ui_workshop_smoke import PICK
    bag = cp.setup_loose_parts(g)
    bag.o_setup()
    bag.o_command(0)
    bag.wait_ready(want=12)
    blades, grips = bag.bag().blade_pick(), bag.bag().grip_pick()
    bag.nav([11, 12], 11, "Blade")
    bag.press("circle", settle=8)
    bag.o_pick(blades, blades[1])
    bag.wait_ready(want=12)
    bag.press("circle", settle=8)
    bag.wait_ready(want=PICK)
    bag.press("down", grips.index(grips[1]), settle=4)

    def advance():
        origin = g.call("present_stats")["presents"]
        g.run(3)
        g.call("input", buttons=["circle"], vsyncs=3)
        first = None
        layout = None
        for elapsed in range(100):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            mark = next((e for e in g.call("hud", action="list")["elements"]
                         if e["kind"] == "ok_mark" and e["live"]), None)
            phase = cp.ovl(g, "menuc", "vs_menu_setupAssemblyOkBlinkPhase", 1)
            if mark and first is None:
                first = max(0, before - 1)
                layout = (mark["x"], mark["y"], g.call("ui_upscale")["display"][3])
            if first is not None and phase == 80:
                last = g.call("present_stats")["presents"] - origin
                g.press("cross", vsyncs=3, settle=24)
                g.run(125 - elapsed)
                return first, last, *layout
        raise RuntimeError("the Workshop OK pulse did not advance")

    return advance, 2.0


def container_ok(g):
    import classic_parity as cp
    cp.storage_store(g)  # (from Store's list back to the top menu, where the OK pulses, and in again: the pictures before and after are still)

    def advance():
        origin = g.call("present_stats")["presents"]
        g.call("input", buttons=["cross"], vsyncs=3)
        first = shown = layout = None
        for elapsed in range(160):
            before = g.call("present_stats")["presents"] - origin
            g.run(1)
            mark = next((e for e in g.call("hud", action="list")["elements"]
                         if e["kind"] == "ok_mark" and e["live"]), None)
            if mark and first is None:
                first, shown = max(0, before - 1), elapsed
                layout = (mark["x"], mark["y"], g.call("ui_upscale")["display"][3])
            if first is not None and elapsed - shown >= 64:  # (a whole pulse: 32 of the game's frames)
                last = g.call("present_stats")["presents"] - origin
                g.press("circle", vsyncs=3, settle=24)
                g.run(185 - elapsed)
                return first, last, *layout
        raise RuntimeError("Storage's OK did not show")

    return advance, 3.0


def row_band(g):
    """The field's command list, the hand down a row: the row it leaves dims its band (gradientState) a level a game frame, eight of them,
    and the row it comes to lights its own."""
    g.call("input", buttons=["triangle"], vsyncs=3)
    g.run(100)

    def advance():
        origin = g.call("present_stats")["presents"]
        g.run(2)
        first = g.call("present_stats")["presents"] - origin
        g.call("input", buttons=["down"], vsyncs=3)
        g.run(30)
        last = g.call("present_stats")["presents"] - origin
        rows = sorted((e for e in g.call("hud", action="list")["elements"] if e["kind"] == "menu_row" and e["live"]), key=lambda e: e["y"])
        g.run(30)
        return first, last, rows[0]["x"], rows[0]["y"], rows[0]["w"]

    return advance, 1.2


def row_band_score(g):
    """Score's Titles (MENU9 draws its rows itself, each one item 0 set again) with card_fixtures' "maxed" score: the hand down from the first title,
    won, whose band dims a level a game frame."""
    import classic_parity as cp
    from card_fixtures import score_fixture
    f = score_fixture("maxed")
    for off, data in f["scoredata"].items():
        g.store_data("vs_main_scoredata", data, offset=off)
    for off, data in f["state"].items():
        g.store_data("vs_main_stateFlags", data, offset=off)
    g.store("vs_main_settings.cursorMemory", 0)
    cp.score_open(g)
    for _ in range(30):
        g.press("circle", vsyncs=3, settle=6)
        if cp.score_state(g) != cp.SCORE_TOP:
            break
    cp.menu_wait(g, "Score's Titles", lambda: cp.score_state(g) == cp.SCORE_SECTIONS[0])
    g.run(60)

    def advance():
        origin = g.call("present_stats")["presents"]
        g.run(2)
        first = g.call("present_stats")["presents"] - origin
        g.call("input", buttons=["down"], vsyncs=3)
        g.run(30)
        last = g.call("present_stats")["presents"] - origin
        g.run(30)
        return first, last, 60, 56, 200  # (the titles from their band's left end, right of the hand and the numbers)

    return advance, 1.2


# name: (checkpoint, route, minimum cadence)
def menuf_pulse(g, screen):
    """MENUF's end screen `screen` (2: the time attack's, a new record; 5: the cube puzzle's) at rest, its CLUT pulsing (3B8.c
    _pulseTimeAttackEnd, _pulseCubePuzzleEnd): the burst over a stretch of the pulse."""
    import classic_parity as cp
    cp.menuf_open(g, screen)
    if screen == 2:
        cp.menuf_until(g, "the records shown", lambda: cp.menuf_state(g)[0] == 1)
    else:
        cp.menuf_until(g, "the prompt in", lambda: cp.menuf_state(g)[1] >= 138)
    g.run(120)

    def advance():
        origin = g.call("present_stats")["presents"]
        g.run(MENUF_PULSE_VSYNCS)
        return 0, g.call("present_stats")["presents"] - origin

    return advance, 0.8


MENUF_PULSE_VSYNCS = 40  # (the burst's stretch of the pulse: about two thirds of its 64 game frames' swing)


SCENES = {
    "title": ("title", title, 0.9),
    "door": ("save_room", door, 0.85),
    "items": ("save_room", items, 0.8),
    "items_out": ("save_room", items_out, 0.8),
    "menu_dim": ("save_room", menu_dim, 0.9),
    "info_band": ("save_room", info_band, 0.9),
    "info_band_out": ("save_room", info_band_out, 0.9),
    "dialogue_open": ("first_bubble_saved", lambda g: dialogue(g, False), 0.9),
    "dialogue_close": ("first_bubble_saved", lambda g: dialogue(g, True), 0.9),
    "dialogue_vector_open": ("first_bubble_saved", lambda g: dialogue(g, False), 0.9),
    "dialogue_vector_close": ("first_bubble_saved", lambda g: dialogue(g, True), 0.9),
    "narration_close": ("first_bubble_saved", lambda g: dialogue(g, True, narration=True), 0.9),
    "equip_stats_in": ("save_room", lambda g: items_panel(g, "equip_stats", 248), 0.9),
    "status_gauges_in": ("save_room", status_gauges, 0.9),
    "status_limbs_in": ("save_room", lambda g: status_limb_labels(g, False), 0.9),
    "status_limbs_out": ("save_room", lambda g: status_limb_labels(g, True), 0.9),
    "status_leader_in": ("save_room", lambda g: status_limb_labels(g, False, leader=True), 0.9),
    "items_status_in": ("save_room", items_status_strip, 0.9),
    "rename_commands_out": ("save_room", rename_grid, 0.9),
    "rename_grid_out": ("save_room", rename_grid, 0.9),
    "rename_highlight": ("save_room", lambda g: rename_grid(g, highlight=True), 0.9),
    "list_first_page": ("save_room", lambda g: list_end(g, True), 0.9),
    "list_last_page": ("save_room", lambda g: list_end(g, False), 0.9),
    "target_right_in": ("save_room", lambda g: target_plate(g, False), 0.9),
    "target_right_out": ("save_room", lambda g: target_plate(g, True), 0.9),
    "target_left_in": ("save_room", lambda g: target_plate(g, False, left=True), 0.9),
    "target_left_out": ("save_room", lambda g: target_plate(g, True, left=True), 0.9),
    "storage_controls_in": ("save_room", storage_panel, 0.9),
    "storage_counts_in": ("save_room", storage_panel, 0.9),
    "loot_capacities_in": ("save_room", loot_capacity, 0.9),
    "game_over_choices_in": ("save_room", game_over_choices, 0.9),
    "system_confirm_in": ("save_room", lambda g: modern_system_confirm(g, True), 0.9),
    "system_confirm_out": ("save_room", lambda g: modern_system_confirm(g, False), 0.9),
    "modern_map_hide": ("save_room", lambda g: modern_map_chrome(g, True), 0.9),
    "modern_map_show": ("save_room", lambda g: modern_map_chrome(g, False), 0.9),
    "credits_background_in": ("save_room", credits_background, 0.9),
    "publisher_logo_out": ("publisher_fade", lambda g: boot_logo(g, "publisher_logo_out"), 0.9),
    "developer_logo_in": ("developer_fade", lambda g: boot_logo(g, "developer_logo_in"), 0.9),
    "workshop_ok": ("save_room", workshop_ok, 0.9),
    "container_ok": ("save_room", container_ok, 0.9),
    "map_controls_in": ("save_room", lambda g: map_controls(g, False), 0.9),
    "map_controls_out": ("save_room", lambda g: map_controls(g, True), 0.9),
    "classic_map_hide": ("save_room", lambda g: classic_map_hide(g, True), 0.9),
    "classic_map_show": ("save_room", lambda g: classic_map_hide(g, False), 0.9),
    "game_over_continue_out": ("save_room", lambda g: game_over_exit(g, False), 0.9),
    "game_over_quit_out": ("save_room", lambda g: game_over_exit(g, True), 0.9),
    "data_load_out": ("save_room", modern_data_load, 0.9),
    "credits_skip_out": ("save_room", credits_skip, 0.9),
    "manual_top_edge": ("save_room", lambda g: manual_edge(g, True), 0.85),  # (the glide's ease-out tail steps under the threshold)
    "manual_bottom_edge": ("save_room", lambda g: manual_edge(g, False), 0.9),
    "developer_logo_out": ("developer_end", lambda g: boot_logo(g, "developer_logo_out"), 0.9),
    "title_items_in": ("developer_end", title_items, 0.9),
    "menuf_time_end_pulse": ("save_room", lambda g: menuf_pulse(g, 2), 0.9),
    "menuf_cube_end_pulse": ("save_room", lambda g: menuf_pulse(g, 5), 0.9),
    "row_band": ("save_room", row_band, 0.9),
    "row_band_game": ("save_room", row_band, 0.9),  # (the shipped plugins off: the game's own rows)
    "row_band_score": ("save_room", row_band_score, 0.9),
}
IDLE_MODEL = ("status_gauges_in",)  # (scenes that end on a character model playing its idle animation)
WINDOWS = ("1440x1080", "1920x1080", "2520x1080", "1760x1216")  # (--windows: the four sizes; the first is 4:3, the others are widescreen)
WIDE_WINDOWS = WINDOWS[1:]
VIEWPORTS = dict(zip(WINDOWS, ((0, 0, 1440, 1080), (0, 0, 1920, 1080), (300, 0, 1920, 1080), (0, 113, 1760, 990))))
DIALOGUE = ("dialogue_open", "dialogue_close", "dialogue_vector_open", "dialogue_vector_close", "narration_close")
PANELS = {"equip_stats_in": (0.73, 0.52, 1.0, 0.78),
    "status_gauges_in": (0.02, 0.0, 0.43, 0.145),
    "status_limbs_in": (0.71, 35 / 240, 0.995, 43 / 240),
    "status_limbs_out": (0.71, 35 / 240, 0.995, 43 / 240),
    "status_leader_in": (0.32, 38 / 224, 0.91, 56 / 224),
    "items_status_in": (0.0, 37 / 240, 0.29, 46 / 240),
    "rename_commands_out": (0.0, 0.14, 0.29, 0.4),
    "rename_grid_out": (0.45, 0.31, 1.0, 0.92),
    "rename_highlight": (0.35, 0.30, 0.57, 0.41),
    "list_first_page": (0.72, 52 / 240, 0.97, 64 / 240),
    "list_last_page": (0.72, 164 / 240, 0.97, 176 / 240),
    "target_right_in": (0.66, 0.12, 1.0, 0.21),
    "target_right_out": (0.66, 0.12, 1.0, 0.21),
    "target_left_in": (0.0, 0.12, 0.36, 0.21),
    "target_left_out": (0.0, 0.12, 0.36, 0.21),
    "storage_controls_in": (0.0, 36 / 240, 0.46, 63 / 240),
    "storage_counts_in": (0.0, 76 / 240, 0.45, 0.66),
    "loot_capacities_in": (0.54, 12 / 224, 0.99, 22 / 224),
    "game_over_choices_in": (0.36, 129 / 224, 0.64, 188 / 224),
    "system_confirm_in": (0.12, 0.38, 0.84, 0.61),
    "system_confirm_out": (0.12, 0.38, 0.84, 0.61),
    "modern_map_hide": (0.12, 0.041, 0.84, 0.105),
    "modern_map_show": (0.12, 0.041, 0.84, 0.105),
    "credits_background_in": (0.13, 0.08, 0.87, 0.33),
    "publisher_logo_out": (0.27, 83 / 224, 0.73, 138 / 224),
    "developer_logo_in": (0.30, 98 / 224, 0.70, 123 / 224),
    "workshop_ok": (0.54, 60 / 224, 0.61, 76 / 224),
    "container_ok": (0.62, 66 / 224, 0.69, 76 / 224),
    "map_controls_in": (0.0, 15 / 240, 0.33, 79 / 240),
    "map_controls_out": (0.0, 15 / 240, 0.33, 79 / 240),
    "classic_map_hide": (0.0, 15 / 240, 0.33, 79 / 240),
    "classic_map_show": (0.0, 15 / 240, 0.33, 79 / 240),
    "game_over_continue_out": (0.36, 129 / 224, 0.64, 188 / 224),
    "game_over_quit_out": (0.36, 129 / 224, 0.64, 188 / 224),
    "data_load_out": (0.25, 0.17, 0.76, 0.66),
    "credits_skip_out": (0.13, 0.08, 0.87, 0.25),
    "manual_top_edge": (0, 0, 0, 0),
    "manual_bottom_edge": (0, 0, 0, 0),
    "developer_logo_out": (0.30, 98 / 224, 0.70, 123 / 224),
    "title_items_in": (176 / 512, 264 / 480, 336 / 512, 380 / 480),  # (of the title's 4:3 picture: the menu's patch, the copyright line under it left out)
    "menuf_time_end_pulse": (220 / 320, 155 / 240, 305 / 320, 174 / 240),  # (of the 4:3 screen: the first record's time, in the pulsed CLUT)
    "menuf_cube_end_pulse": (96 / 320, 135 / 240, 235 / 320, 152 / 240),  # (the rank, in the pulsed CLUT)
    "row_band": (0, 0, 0, 0),  # (the first two rows' bands: placed from the rows)
    "row_band_game": (0, 0, 0, 0),
    "row_band_score": (0, 0, 0, 0),
}
TARGETS = ("target_right_in", "target_right_out", "target_left_in", "target_left_out")
LIST_ENDS = ("list_first_page", "list_last_page")
INVENTORY_PANELS = ("storage_controls_in", "storage_counts_in", "loot_capacities_in")
MAP_CONTROLS = ("map_controls_in", "map_controls_out", "classic_map_hide", "classic_map_show")
MODERN_MAP = ("modern_map_hide", "modern_map_show")
SYSTEM_CONFIRM = ("system_confirm_in", "system_confirm_out")
MANUAL_EDGES = ("manual_top_edge", "manual_bottom_edge")
MODERN_PANELS = (*SYSTEM_CONFIRM, *MODERN_MAP, *MANUAL_EDGES, "data_load_out")
ROW_BANDS = ("row_band", "row_band_game", "row_band_score")
SCREEN_ART = ("data_load_out", *LOGO_STAGES, "game_over_choices_in", "game_over_continue_out", "game_over_quit_out", "credits_background_in", "credits_skip_out",
              "workshop_ok", "container_ok", "title_items_in", *ROW_BANDS)
CROPPED = {"info_band": (0.80, 0.60), "info_band_out": (0.80, 0.60)}      # (the part of the picture that holds the ramp alone: rows from, columns from, as fractions)
# A rate of the game-frame pictures needs two of their steps inside the active span; the span starts and ends anywhere in a game frame, so
# it needs three frames' images at the game's 30 a second. A scene whose active span (at the display's rate) is shorter is SHORT: the rate is
# not measured there (the tick display below shows its pictures the game frames').
RATE_FRAMES = 3
OFF_AT_MOST = 0.6  # the control: the game-frame pictures change on at most this share of the display's images (30 or 60 a second is 0.2 to 0.42 at 144 Hz)


def to_tick(g):
    """Runs on until the newest game frame arrived at the vsync just run (RPC graphics arrivals): a burst's first image is that vsync's
    first (the images of the vsync just run are presented as the next one runs), so it is on the frame's tick. A screen the game draws no
    frames under (the manual over a still picture: no arrival in 16 vsyncs) has no tick to meet: the burst starts where it is.

    Why, and not a "settled" pin: the simulated display's vsyncs run on through the scene's setup, so a burst started anywhere begins on an
    in-between image (menu_dim's first is a pose between the two newest frames), which is neither the tick's picture nor the frame as drawn;
    pinning to the frame at the end of its interval differed just as much. Started on a tick, the burst's first image is that frame's tick
    image and is compared with the pinned one as every other tick is."""
    start = g.status()["vsync"]
    while g.status()["vsync"] < start + 16:
        if g.call("graphics")["arrivals"][1] == g.status()["vsync"]:
            return
        g.run(1)


def state_file(out, scene, pinned):
    return pathlib.Path(out) / f"{scene}-{'tick' if pinned else 'display'}.snap"


def first_differences(out, scene, limit=8):
    """The static or the heap word where the two runs' memory first differs, by symbol, member and offset, for a failure's line."""
    import rood_rpc
    import snapshot_diff
    files = [state_file(out, scene, pinned) for pinned in (False, True)]
    if not all(f.exists() for f in files):
        return f"no state to compare: {play.unsaved}"
    lines = snapshot_diff.diff(*(snapshot_diff.read(f) for f in files), snapshot_diff.Symbols(rood_rpc.BINARY), limit)
    return "; ".join(line.strip() for line in lines) or "the saved states are the same"


def drop_states(out, scene):
    for pinned in (False, True):
        state_file(out, scene, pinned).unlink(missing_ok=True)


def play(out, card, hz, scene, pinned=False):
    """The scene's burst at the display's rate, or (pinned: the control) with every image pinned to its game frame's tick."""
    checkpoint, route, _ = SCENES[scene]
    window = os.environ.get("ROOD_WINDOW", "")
    view = f"view_aspect {'16:9' if window in WIDE_WINDOWS else '4:3'}\n" if window else ""
    held = ""
    if scene in DIALOGUE:
        look, subpixel = ("vector", 1) if scene.startswith("dialogue_vector_") else ("original", 0)
        held = f"ui_bubbles {look}\nui_subpixel {subpixel}\n"
    if scene in TARGETS:
        held += "native_sphere 0\n"
    if scene in LIST_ENDS:
        held += "menu_end_fade 1\nmenu_end_fade_length 12\n"
    settings = f"{view}{held}"
    if scene == "row_band_game":  # (no shipped plugin: rood.classic does not claim the rows, the game draws them)
        os.environ["ROOD_PLUGINS_SHIPPED"] = str(pathlib.Path(out) / "no_shipped_plugins")
    else:
        os.environ.pop("ROOD_PLUGINS_SHIPPED", None)
    r = PS.Run(out, card, hz, True, checkpoint=checkpoint, settings=settings, ui_menus=int(scene in MODERN_PANELS),
               tag=f"fade_{scene}_{'tick' if pinned else 'display'}_{int(hz)}_{window or 'default'}")
    try:
        g = r.g
        steps = Steps(g)
        if pinned:
            g.call("graphics", pin_tick=True)
        if checkpoint != "first_bubble_saved" and scene not in LOGO_STAGES and scene != "title_items_in":
            g.run(120 if checkpoint != "title" else 30)
        action, length = route(g)
        if hz == PS.TICK_HZ:
            to_tick(g)  # (the burst's first image on a game frame's tick: run_scene's initial picture)
        marker = None

        def run_action():
            nonlocal marker
            marker = action()

        count = int(PS.COUNT * length) if hz != 60.0 else max(60, round(50 * length))
        frames = PS.burst(g, "fade", count, run_action, r.dir)
        if scene in CROPPED:
            top, left = CROPPED[scene]
            frames = [f[int(top * f.shape[0]):, int(left * f.shape[1]):] for f in frames]
        if scene == "items_out":
            marker = g.call("ui_text")["overlay"]["view"]
        if scene in DIALOGUE or scene in PANELS:
            marker = (*marker, tuple(g.call("ui_text")["overlay"]["view"]))
        if (scene in DIALOGUE and scene.endswith("_close")) or scene in ("rename_commands_out", "rename_grid_out"):
            # Wait for the next dialogue box or confirmation menu to
            # settle before comparing the endpoint. The active markers
            # still delimit the outgoing transition.
            g.run(40)
            if hz == PS.TICK_HZ:
                to_tick(g)  # (the settled image on a game frame's tick: the pinned picture is the display's there)
            frames += PS.burst(g, "settled", 1, lambda: g.run(1), r.dir)
        if scene == "data_load_out":
            # The loading card and the new room have transitions of their
            # own. Compare the held room once those transitions finish.
            g.run(280)
            if hz == PS.TICK_HZ:
                to_tick(g)
            frames += PS.burst(g, "settled", 1, lambda: g.run(1), r.dir)
        check(steps.free() == 0, f"{scene}: the game was held from first to last ({steps.free()} vsyncs run that no step asked for)")
        # (the hash is of the encoded image, links as region and offset: the two runs' heaps are where the system placed each)
        h = g.call("snapshot", action="hash")
        check(h["encoded"], f"{scene}: the game's memory encodes (every link as region and offset) for the comparison")
        kept = state_file(out, scene, pinned)
        kept.unlink(missing_ok=True)
        saved = g.call("snapshot", action="save", path=str(kept))  # (what differs, by name, when the hashes do)
        play.unsaved = saved.get("error") or (None if kept.exists() else "no file")
        if scene == "title" and hz == 60.0:  # (run_at_game_rate: where two runs' memory differs, when it does)
            play.where = (g.status()["vsync"], {x["name"]: x["hash"] for x in g.call("snapshot", action="ranges")["ranges"]})
        return frames, (h["state"], h["heap"], h["overlays"]), marker
    finally:
        r.close()


ITEMS_OUT_STEP = 0.5  # (the ramp's slope is about 0.9 levels an image)


def cut_at_jump(frames, jump=4.0):
    mean = [float(f.astype("float32").mean()) for f in frames]
    low = mean.index(min(mean))
    end = next((i for i in range(low, len(mean) - 1) if mean[i + 1] - mean[i] > jump), len(mean) - 1)
    return frames[:end + 1]


def same_span(r_on, on, off):
    """The game-frame pictures measured over the display's active stretch where the two series are the same images, image for image (their
    own steps can be further apart than a rest, LUMA_REST, when the game's frames are slow: the title's labels at 12 a second)."""
    return r_on.get("span") if len(on) == len(off) else None


def run_scene(scene, out, card, hz, pics):
    _, _, floor = SCENES[scene]
    on, on_state, on_marker = play(out, card, hz, scene)
    off, off_state, off_marker = play(out, card, hz, scene, pinned=True)  # (the control: the game-frame pictures, image for image)
    off_hz = hz
    off_share = 1.0  # (the control's images are the display's: its changes are a share of them as they are)
    check(len(on) >= 60 and len(off) >= 60, f"{scene}: both runs gave their images ({len(on)}, {len(off)})")
    if scene == "info_band_out":
        # The field keeps changing after the box is gone. Stop both cadence
        # measurements at the game's box-close marker.
        whole = on, off
        if check(0 < on_marker <= len(on) and 0 < off_marker <= len(off),
                 f"{scene}: both runs finish the band (at present {on_marker} and {off_marker})"):
            on, off = on[:on_marker], off[:off_marker]
    if scene == "items_out":
        # Apply the 0.5-level change threshold to the rendered picture.
        # Window borders dilute the same luminance change at other window sizes.
        whole = on, off
        x, y, width, height = on_marker
        window_height, window_width = on[0].shape[:2]
        window = os.environ.get("ROOD_WINDOW")
        if window in WINDOWS:
            expect_w, expect_h = map(int, window.split("x"))
            check((window_width, window_height) == (expect_w, expect_h),
                  f"{scene}: present size is the requested {window} ({window_width}x{window_height})")
            aspect = 16 / 9 if window in WIDE_WINDOWS else 4 / 3
            check(height > 0 and abs(width / height - aspect) < 0.01,
                  f"{scene}: the viewport has the configured aspect ({width}x{height})")
        if check(tuple(on_marker) == tuple(off_marker) and width > 0 and height > 0
                 and 0 <= x <= window_width - width and 0 <= y <= window_height - height,
                 f"{scene}: both runs share a {width}x{height} viewport at {x},{y}"):
            on, off = (cut_at_jump([f[y:y + height, x:x + width] for f in frames]) for frames in whole)
    if scene == "menu_dim":
        # The field's picture dims (the room's palettes scaled a game frame), then the light settles at the game's frames about the characters
        # (not the dim: below): the series from its first change to the low, cut where the settling's first jump upward (over 0.4) begins.
        def dim_span(frames):
            mean = [float(f.astype("float32").mean()) for f in frames]
            first = next((i for i in range(len(mean) - 1) if abs(mean[i + 1] - mean[i]) > 0.05), 0)
            return cut_at_jump(frames[first:], 0.4)
        whole = on, off
        on, off = (dim_span(x) for x in (on, off))
    step = ITEMS_OUT_STEP if scene == "items_out" else PS.LUMA_STEP
    if scene in DIALOGUE:
        first, last, *layout, (x, y, w, h) = on_marker
        off_first, off_last, *_ = off_marker
        window = os.environ.get("ROOD_WINDOW")
        if window in WINDOWS:
            ww, wh = map(int, window.split("x"))
            check(on[0].shape[:2] == off[0].shape[:2] == (wh, ww)
                  and (x, y, w, h) == VIEWPORTS[window],
                  f"{scene}: {window} contains the configured viewport {w}x{h} at {x},{y}")
        if not check(tuple(on_marker[2:]) == tuple(off_marker[2:]) and 0 <= first < last <= len(on) and 0 <= off_first < off_last <= len(off),
                     f"{scene}: both runs have their active presents ({first}–{last - 1}, the control's {off_first}–{off_last - 1}) in one layout"):
            return

        def bubble_series(frames, first, last):
            # Measure the paper in the first box's part of the view. The
            # cutscene camera and actors keep moving underneath the box.
            mean = []
            ink = []
            tails = []
            for frame in frames[first:last]:
                crop = frame[y + h // 20:y + h * 3 // 5, x + w // 8:x + w * 7 // 8]
                paper = PS.paper(crop)
                mean.append(float(crop[paper].sum()) / crop.size)
                if scene.endswith("_open"):
                    # The first speaker's tail protrudes below the paper on
                    # the left. Find the lower edge from the middle of the
                    # bubble, then measure the protruding tip's swept area.
                    tail = np.zeros_like(paper)
                    columns = np.flatnonzero(paper.any(axis=0))
                    if columns.size >= 12:
                        left, right = columns[0], columns[-1]
                        width = right - left
                        centre = paper[:, left + width // 3:left + width * 2 // 3]
                        bottom = paper.shape[0] - 1 - centre[::-1].argmax(axis=0)
                        edge = int(np.median(bottom))
                        tail[edge + 2:, left:left + width // 4] = paper[edge + 2:, left:left + width // 4]
                    tails.append(tail[h * 17 // 100:h * 39 // 100, w * 7 // 100:w * 39 // 100])
                if scene.endswith("_close"):
                    # Only count ink enclosed by light paper on the same
                    # scanline. The wall and the outline lie outside. A
                    # pixel's ink is how far it lies below the paper (whose
                    # every channel is over 150), full at 100: font text
                    # drawn anti-aliased lightens as the box shrinks it, where
                    # the original's nearest-sampled glyphs stay dark.
                    width = paper.shape[1]
                    left = paper.argmax(axis=1)
                    right = width - 1 - paper[:, ::-1].argmax(axis=1)
                    col = np.arange(width)
                    inside = (col > left[:, None] + 2) & (col < right[:, None] - 2) & paper.any(axis=1)[:, None]
                    ink.append(np.where(inside, np.clip((150.0 - crop.max(axis=2)) / 50.0, 0.0, 1.0), 0.0))
            if scene.endswith("_open"):
                # The first authored state holds a collapsed box. Include
                # the last empty image and the first at full size.
                start = next((i for i, level in enumerate(mean) if level > 0), len(mean) - 1)
                end = mean.index(max(mean))
            else:
                # Include the first empty image after the buffer flip and
                # the last settled image from before the box starts to shrink.
                start = next((i for i, level in enumerate(mean) if mean[0] - level > step), len(mean) - 1)
                end = next((i for i in range(start, len(mean)) if abs(mean[i] - mean[-1]) <= step), len(mean) - 1)
            span = slice(max(0, start - 1), end + 1)
            mean = mean[span]
            def cadence(values):
                changed = sum(abs(b - a) > step for a, b in zip(values, values[1:]))
                return changed / max(1, len(values) - 1)

            duty = cadence(mean)
            result = {"changing": round(duty, 3), "per_second": round(duty * hz, 1)}
            def ink_cadence(inks):
                # A pair changes when at least 3 pixels' worth of ink moved (present_steps.track_ink's least change): a still
                # box's pairs measure 0 (the paper hides the room moving underneath), and a closing box's last images hold a few.
                changed = sum(float(np.abs(b - a).sum()) >= 3.0 for a, b in zip(inks, inks[1:]))
                return round(changed / max(1, len(inks) - 1), 3)

            if ink:
                result["ink"] = ink_cadence(ink[span])
            return result, mean, tails

        if scene == "narration_close":
            tx, ty, tw, th = layout[0]
            k = h / 240
            ox = x + w / 2 - 160 * k
            cols = slice(round(ox + tx * k), round(ox + (tx + tw) * k))
            rows = slice(round(y + ty * k), round(y + (ty + th) * k))
            # The same mask in both lanes samples the original glyph ink,
            # over a cutscene background that also moves during dismissal.
            mask = (off[off_first][rows, cols].min(axis=2) > 160) & (off[off_last - 1][rows, cols].max(axis=2) < 100)
            if not check(mask.sum() > 40, f"{scene}: the fade covers {mask.sum()} original ink pixels"):
                return
            r_on, mean_on = PS.luma_series([f[rows, cols][mask] for f in on[first:last]], hz, step)
            r_off, mean_off = PS.luma_series([f[rows, cols][mask] for f in off[off_first:off_last]], off_hz, step)
        else:
            r_on, mean_on, tail_on = bubble_series(on, first, last)
            r_off, mean_off, tail_off = bubble_series(off, off_first, off_last)
        if scene.endswith("_close") and scene != "narration_close":
            check(r_on["ink"] >= floor and r_off["ink"] * off_share <= OFF_AT_MOST,
                  f"{scene}: closing ink cadence {r_on['ink']} / {r_off['ink'] * off_share:.3f} "
                  f"(at least {floor} at the display's rate, at most {OFF_AT_MOST} in the game-frame pictures)")
        if scene.endswith("_open"):
            # Binary paper masks still use the same 0.02 luminance step.
            # Trim the tail's active interval independently of the paper
            # because its tip emerges after the body starts moving.
            tail_result_on, _ = PS.luma_series([mask[..., None] * 255 for mask in tail_on], hz, step, spatial=True)
            tail_result_off, _ = PS.luma_series([mask[..., None] * 255 for mask in tail_off], off_hz, step, spatial=True)
            on_cadence, off_cadence = (result.get("changing") for result in (tail_result_on, tail_result_off))
            off_cadence = off_cadence * off_share if off_cadence is not None else None
            check(on_cadence is not None and on_cadence >= floor and off_cadence is not None and off_cadence <= OFF_AT_MOST,
                  f"{scene}: speaker tail cadence {on_cadence} / {off_cadence} "
                  f"(at least {floor} at the display's rate, at most {OFF_AT_MOST} in the game-frame pictures)")
    elif scene in PANELS:
        first, last, *layout, (x, y, w, h) = on_marker
        off_first, off_last, *_ = off_marker
        window = os.environ.get("ROOD_WINDOW")
        if window in WINDOWS:
            ww, wh = map(int, window.split("x"))
            check(on[0].shape[:2] == off[0].shape[:2] == (wh, ww) and (x, y, w, h) == VIEWPORTS[window],
                  f"{scene}: {window} contains the configured viewport {w}x{h} at {x},{y}")
        if not check(tuple(on_marker[2:]) == tuple(off_marker[2:]) and 0 <= first < last <= len(on) and 0 <= off_first < off_last <= len(off),
                     f"{scene}: both runs have their active presents ({first}–{last - 1}, the control's {off_first}–{off_last - 1}) in one layout"):
            return
        u0, v0, u1, v1 = PANELS[scene]
        cols = slice(x + int(u0 * w), x + int(u1 * w))
        rows = slice(y + int(v0 * h), y + int(v1 * h))
        if scene == "rename_highlight":
            tx, ty, tw, th = layout[0]
            k = h / 240
            ox = x + w - 320 * k
            cols = slice(round(ox + tx * k), round(ox + (tx + tw) * k))
            rows = slice(round(y + ty * k), round(y + (ty + th) * k))
        if scene in TARGETS:
            ty, display_height = layout
            k = h / 240
            ox = x + w / 2 - 160 * k
            lo, hi = (0, 72) if scene.startswith("target_left") else (248, 320)
            cols = slice(round(ox + lo * k), round(ox + hi * k))
            scale_y = h / display_height
            rows = slice(round(y + (ty - 1) * scale_y), round(y + (ty + 10) * scale_y))
            print(f"  {scene}: plate y={ty} in {display_height} lines, samples rows {rows.start}–{rows.stop - 1}", flush=True)
        if scene in MANUAL_EDGES:
            page_scale, scroll_x, edge_y = layout
            k = h / 720
            paper_w = 300 * page_scale
            right = scroll_x - 2
            # (the page_scale is the reader's text unit now: its column is half of 300 units wide, at the left of the scroll bar's row)
            cols = slice(int(x + (right - paper_w) * k), int(x + (right - paper_w / 2) * k))
            top = edge_y if scene == "manual_top_edge" else edge_y - 16
            rows = slice(int(y + top * k), int(y + (top + 16) * k))
        if scene in ("workshop_ok", "container_ok"):
            tx, ty, display_height = layout
            k = h / 240
            ox = x + w - 320 * k  # (the word holds the menu's right edge in a wider view)
            cols = slice(round(ox + (tx - 1) * k), round(ox + (tx + 18) * k))
            rows = slice(round(y + ty * h / display_height), round(y + (ty + 10) * h / display_height))
        if scene in ("title_items_in", "menuf_time_end_pulse", "menuf_cube_end_pulse"):
            ox = x + (w - h * 4 / 3) / 2  # (the title's picture keeps 4:3 in the middle of a wider view)
            cols = slice(round(ox + u0 * h * 4 / 3), round(ox + u1 * h * 4 / 3))
        if scene in ROW_BANDS:
            tx, ty, tw = layout
            k = h / 240
            ox = x + w / 2 - 160 * k if scene == "row_band_score" else x + w - 320 * k  # (the command list holds the view's right edge; Score's list is in the middle)
            cols = slice(round(ox + (tx + 4) * k), round(ox + (tx + tw) * k))  # (the hand's tip, bobbing at the game's rate, left out)
            rows = slice(round(y + ty * k), round(y + (ty + 28) * k))
        if scene in MAP_CONTROLS:
            scale_y = h / layout[0]
            rows = slice(round(y + 16 * scale_y), round(y + 31 * scale_y))
        chrome_ink = None
        if scene in (*MODERN_MAP, *MANUAL_EDGES):
            hidden = scene == "modern_map_hide"
            chrome = off[0 if hidden else -1][rows, cols]
            field = off[-1 if hidden else 0][rows, cols]
            change = np.abs(chrome.astype(np.float32) - field).mean(axis=2)
            chrome_ink = change > 20
            if not check(chrome_ink.sum() > 40, f"{scene}: measured {chrome_ink.sum()} pixels in the Map tab strip"):
                return
        if scene in ("title_items_in", *ROW_BANDS):
            # The labels' own pixels (lit once they are in, against the backdrop before them): the mean of those alone, so a label's
            # light a fraction of a level on is not lost in the backdrop around it.
            change = np.abs(off[-1][rows, cols].astype(np.float32) - off[0][rows, cols]).max(axis=2)
            chrome_ink = change > 20
            if not check(chrome_ink.sum() > 400, f"{scene}: measured {chrome_ink.sum()} pixels of the labels"):
                return

        def panel_frames(frames, first, last):
            for frame in frames[first:last]:
                crop = frame[rows, cols]
                if scene in ("title_items_in", *ROW_BANDS):
                    yield crop[chrome_ink]
                    continue
                if chrome_ink is not None:
                    crop = np.where(chrome_ink[..., None], crop, 0)
                if scene in ("status_limbs_in", "status_limbs_out", "loot_capacities_in"):
                    # Measure neutral text ink independently of the model underneath.
                    crop = np.where(PS.paper(crop)[..., None], crop, 0)
                if scene in MAP_CONTROLS:
                    # The legend's top row crosses the field. Measure
                    # its bright, neutral glyphs independently of the map.
                    crop = np.where(PS.paper(crop)[..., None], crop, 0)
                if scene == "status_leader_in":
                    red, green, blue = crop.astype(np.int16).transpose(2, 0, 1)
                    leader = (green > red + 22) & (blue > red + 20)
                    crop = np.where(leader[..., None], crop, 0)
                if scene in TARGETS:
                    # Bank zero's blue plate stays distinct from the room,
                    # even when the field background moves during targeting.
                    red, green, blue = crop.astype(np.int16).transpose(2, 0, 1)
                    plate = (blue > 48) & (blue > red + 45) & (blue > green)
                    crop = np.where(plate[..., None], crop, 0)
                yield crop

        spatial = scene in ("status_gauges_in", "status_limbs_in", "status_limbs_out", "status_leader_in",
                            "items_status_in", "rename_highlight", *ROW_BANDS, *TARGETS, *LIST_ENDS, *MAP_CONTROLS, *MODERN_MAP, *SYSTEM_CONFIRM, *MANUAL_EDGES, *INVENTORY_PANELS)
        on_frames, off_frames = list(panel_frames(on, first, last)), list(panel_frames(off, off_first, off_last))
        r_on, mean_on = PS.luma_series(on_frames, hz, step, spatial=spatial)
        r_off, mean_off = PS.luma_series(off_frames, off_hz, step, spatial=spatial, span=same_span(r_on, on_frames, off_frames))
    else:
        r_on, mean_on = PS.luma_series(on, hz, step)
        r_off, mean_off = PS.luma_series(off, off_hz, step, span=same_span(r_on, on, off))
    off_changing = round(r_off["changing"] * off_share, 3) if r_off.get("changing") is not None else None
    print(f"  {scene}: luminance changes on {r_on.get('changing')} of the image pairs ({r_on.get('per_second')} a second) at the display's rate; "
          f"the game-frame pictures {r_off.get('per_second')} a second ({off_changing} of the display's images)", flush=True)
    if "plateau_pairs" in r_on and "plateau_pairs" in r_off:
        print(f"  {scene}: longest unchanged run in the active crop was {r_on['plateau_pairs']} pairs at the display's rate, "
              f"{r_off['plateau_pairs']} in the game-frame pictures", flush=True)
    memory_diff = [name for name, a, b in zip(("statics", "heap", "overlays"), on_state, off_state) if a != b]
    check(not memory_diff, f"{scene}: the game's memory (statics, heap, overlays) is the same with the images between frames and without"
          + (f" (differing ranges: {memory_diff}; {first_differences(out, scene)})" if memory_diff else ""))
    check(r_on.get("changing") is not None and r_on["changing"] >= floor,
          f"{scene}: the luminance changes on {r_on.get('changing')} of active image pairs (at least {floor})")
    short = r_on.get("span_pairs", 0) < RATE_FRAMES * hz / 30
    if short:
        print(f"  {scene}: SHORT ({r_on.get('span_pairs', 0)} active image pairs, under {RATE_FRAMES * hz / 30:.1f}): the game-frame pictures' rate is not measured", flush=True)
    else:
        check(off_changing is not None and off_changing <= OFF_AT_MOST,
              f"{scene}: the game-frame pictures step at the game's rate ({off_changing} of the display's images, at most {OFF_AT_MOST})")
    if scene in (*MODERN_MAP, *MANUAL_EDGES):
        # The native map's cursor ring pulses on the overlay's own clock (ImGui time + the pass's phase), not the game's: a ring's
        # few hundred pixels (under 0.1 % of the picture) differ between two runs by design; the rest of the picture is the same. (The manual's
        # soft edge: one anti-aliased pixel of the page differs between a picture made of passes and one of builds.)
        def same_picture(a, b):
            return (a != b).any(axis=2).mean() < 0.001
    else:
        def same_picture(a, b):
            return not (a != b).any()
    if scene in ("items_out", "info_band_out", "menu_dim"):
        on, off = whole
    # The game frames' own pictures on a display with an image at every field's start (present_steps.TICK_HZ): at 144 Hz no image falls on
    # a game frame's tick, so an image between frames is never the game frame's picture there. Every game-frame picture is one of the
    # display's images, the first image is the game frame's own, and so is the last game frame's first (the settled picture).
    tick_on, tick_off = (play(out, card, PS.TICK_HZ, scene, pinned=pin)[0] for pin in (False, True))
    n = min(len(tick_on), len(tick_off))
    tick_on, tick_off = tick_on[:n], tick_off[:n]
    missing = [i for i in PS.tick_pictures_shown(tick_on, tick_off) if not any(same_picture(f, tick_off[i]) for f in tick_on)]
    check(n >= 60 and not missing, f"{scene}: on a {PS.TICK_HZ:.2f} Hz display every game-frame picture "
          f"({len({f.tobytes() for f in tick_off})} distinct, {n} images) is one of the images (missing: the ones at {missing[:8]})")
    settle = n - 1
    while settle > 0 and np.array_equal(tick_off[settle - 1], tick_off[n - 1]):
        settle -= 1
    same_first = n > 0 and same_picture(tick_on[0], tick_off[0])
    # (a character model's idle never stops: the settled picture is not one at rest there, so only the first is the game frame's)
    same_last = scene in IDLE_MODEL or (n > 0 and same_picture(tick_on[settle], tick_off[settle]))
    check(same_first and same_last, f"{scene}: on a {PS.TICK_HZ:.2f} Hz display the initial and settled pictures are the game frames' own "
          f"(initial={same_first}, settled={same_last} at image {settle})")
    if scene == "title":
        fall = [float(x) for x in mean_on]
        fall = fall[:next((i for i, x in enumerate(fall) if x < 0.05), len(fall)) + 1]  # (to black: what comes after is the next screen)
        rise = max((b - a for a, b in zip(fall[:-1], fall[1:])), default=0.0)
        check(rise <= 0.05, f"{scene}: the fade never brightens between two images (largest rise {rise:.3f})")
    if scene in LOGO_STAGES:
        direction = 1 if scene.endswith("_in") else -1
        reversal = max((-direction * (b - a) for a, b in zip(mean_on[:-1], mean_on[1:])), default=0.0)
        check(reversal <= 0.05, f"{scene}: no reversal during the logo fade (largest {reversal:.3f})")
    if pics:
        directory = pathlib.Path(pics)
        if os.environ.get("ROOD_WINDOW"):
            directory /= os.environ["ROOD_WINDOW"]
        directory.mkdir(parents=True, exist_ok=True)
        (directory / f"{scene}.txt").write_text("display " + " ".join(f"{x:.2f}" for x in mean_on) + "\ngame    " + " ".join(f"{x:.2f}" for x in mean_off) + "\n")
        if scene in TARGETS:
            from PIL import Image
            Image.fromarray(on[0]).save(directory / f"{scene}-start.png")
            Image.fromarray(on[last - 1]).save(directory / f"{scene}-end.png")
        if (scene in DIALOGUE or scene in PANELS) and not (same_first and same_last):
            from PIL import Image
            for label, a, b in (("first", tick_on[0], tick_off[0]), ("last", tick_on[settle], tick_off[settle])):
                if a is not None and b is not None:
                    Image.fromarray(a).save(directory / f"{scene}-{label}-on.png")
                    Image.fromarray(b).save(directory / f"{scene}-{label}-off.png")


def run_at_game_rate(out, card):
    """A 60 Hz display shows an image a vsync: in a game frame of two vsyncs the second image is between the game's level and the next one's."""
    on, on_state, _ = play(out, card, 60.0, "title")
    on_where = play.where
    off, off_state, _ = play(out, card, 60.0, "title", pinned=True)
    off_where = play.where
    n = min(len(on), len(off))
    # The fade's layer leaves the game's picture alone at the frame (the step it adds is the fraction of the way to the next): the game's own
    # level, which title_fade_smoke checks against the CPU display. Here: never brighter than the game frame's picture, and below it by the
    # one step (8 of 255) and no more.
    above = [int(np.max(on[i].astype(int) - off[i].astype(int))) for i in range(n)]
    below = [int(np.max(off[i].astype(int) - on[i].astype(int))) for i in range(n)]
    check(n >= 60 and max(above) <= 0 and max(below) <= 9,
          f"title at 60 Hz: an image is the game frame's level or the one between (never brighter: {max(above)}; at most {max(below)} of 255 darker, one step is 8)")
    differ = sorted(k for k in on_where[1] if on_where[1][k] != off_where[1].get(k))
    check(on_state == off_state, "title at 60 Hz: the game's memory is the same with the images between frames and without"
          + ("" if on_state == off_state else f" (vsync {on_where[0]} against {off_where[0]}; the ranges that differ: {differ[:20]}; "
                                                 f"{first_differences(out, 'title')})"))
    drop_states(out, "title")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--pics", help="keep the luminance series here")
    parser.add_argument("--hz", type=float, default=144.0)
    parser.add_argument("--scenes", default=",".join(SCENES))
    parser.add_argument("--part", help="K/N: only the K-th of N equal runs of the scenes (run.py splits the suite so each stays within its time)")
    parser.add_argument("--windows", action="store_true", help="each scene in the four window sizes")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else pathlib.Path("pc/build/fade_present")).resolve()
    out.mkdir(parents=True, exist_ok=True)
    scenes = args.scenes.split(",")
    if args.part:
        k, n = (int(x) for x in args.part.split("/"))
        size = -(-len(scenes) // n)
        scenes = scenes[(k - 1) * size:k * size]
    for window in (WINDOWS if args.windows else (None,)):
        if window:
            os.environ["ROOD_WINDOW"] = window
            print(f"-- window {window}", flush=True)
        for scene in scenes:
            run_scene(scene, out, args.card, args.hz, args.pics)
            drop_states(out, scene)
    if "title" in scenes:
        run_at_game_rate(out, args.card)
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
