#!/usr/bin/env python3
"""The saved item list does not depend on display settings, and the settings place it as they did (pc/src/draw_items.c).

The frame's draw items (pc_item_frame, PC_SAVED_STATE) are the game's memory: a rewind or a state file puts them back. A setting that
only changes how the picture is presented must leave them byte for byte as they are. The widescreen layout (RPC graphics
widescreen_layout), the widescreen scene (widescreen_scene) and menu_slide each gate viewport layers the frame's ranges place items
on (draw_items.c layer_enabled). The items keep the placement of every combination of the settings, and the settings choose one as
they draw; that choice must be the placement the old rule gave, a range placing its items only on the layers the settings enabled.

    python3 pc/tests/item_frame_settings_smoke.py [--card SAVES] [--out DIR]

From a copy of the tests' pinned saves, 16:9 in a 1280 x 720 window, one game. Three marks: the save room at rest; the save room with the name window's
band held and rood.classic's text_band placed "centre" (a tunable: the band's view-pixel range lies inside the classic run's centred one, so with
the scene off the centred placement must hold); and Snowfly Forest (zone 40 room 6, a sky and weather: the native draws' world
layers). From each mark the same script runs with every setting on, then with each
combination below, rewound to the mark each time; the save room's script opens COMMAND (Triangle), goes to ITEMS, opens it (Circle:
the screen slides in) and closes it (Cross), the others wait. At every vsync read:
  - the game frame is the same one (the count and each item's kind, verts and depth): the script ran the same game;
  - every byte of every item is the same as with every setting on (the fields that differ are named, with the items and vsyncs);
  - each item's placement (RPC item_placements: its layer and geometry as pc_frame_item_placement resolves them) is the one the old
    rule gives under the run's settings, run here over the frame's placement events (each range, rewind and reversal of the list,
    as the game made them).
The one exception to the bytes is the widescreen layout's corner x (`x`): the GTE narrows a projection the game places 2D at (and
centres the narrowing on the screen's OFX) only with the layout off, so the 2D drawn at projected points carries the setting in its
corners. That comes from the hor+ design itself (the game projects and culls in narrowed space; the aspect shows in the items the
same way) and is written up in pc/docs/plans/2026-12-05-t6-display.md, "Saved items and the narrowing". Those differences are
listed as known, not passed over: every other field of the layout case is checked byte for byte, and its placements too.
"""
import argparse
import os
import pathlib
import shutil
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402

FOREST = (40, 6)  # Snowfly Forest: open to the sky, weather
SETTINGS = "widescreen 1\nmenu_slide 1\nmenu_fade plain\n"
ALL_ON = (True, True, True)  # (widescreen_layout, widescreen_scene, menu_slide)
CASES = {  # name: (the settings, the fields known to differ from every setting on)
    "widescreen_layout off": ((False, True, True), ("x",)),
    "widescreen_scene off": ((True, False, True), ()),
    "menu_slide off": ((True, True, False), ()),
    "widescreen_scene and menu_slide off": ((True, False, False), ()),
}
# draw_items.c / view.h: the layers (pc_view_layer) the old rule names
WORLD, VIEW_PIXELS, CENTERED_IMAGE, SLIDING_MENU = 9, 10, 11, 13
ALWAYS_ON = {17, 18, 19, 20}  # MINIMAP, FIXED_CENTER, FIXED_LEFT, FIXED_RIGHT
RANGE, REWIND, REVERSE = 0, 1, 2  # placement events (draw_items.c placement_event)
SLIDE_GEOMETRY = 7  # PC_VIEW_SLIDE
BAND_ANCHOR = 'M.look.text_band.place.anchor = "{}" return true'


def apply(g, settings):
    layout, scene, slide = settings
    g.call("graphics", widescreen_layout=layout, widescreen_scene=scene)
    g.call("settings", apply=f"menu_slide {int(slide)}")


def old_enabled(layer, settings):
    """draw_items.c layer_enabled as the old rule read it: under these settings, whether a range placed on `layer`."""
    layout, scene, slide = settings
    if layer == 0:
        return False
    if layer in ALWAYS_ON:
        return True
    if not layout:
        return False
    if layer in (WORLD, VIEW_PIXELS):
        return scene
    if layer == SLIDING_MENU:
        return slide
    return True


def old_layers(reply, settings):
    """The layer the old rule gave each item: the frame's events in order, a range placing on its enabled layer only (place_items:
    the innermost range wins, the first of equal ones; a sliding range takes only an item nothing placed, and any other range takes
    one placed on a sliding geometry)."""
    geometry = reply["layer_geometry"]
    held = {}  # item: (layer, span)
    for kind, a, b, layer, count in reply["events"]:
        if kind == REWIND:
            held = {i: v for i, v in held.items() if i < a}
        elif kind == REVERSE:
            held = {(a + b - i if a <= i <= b else i): v for i, v in held.items()}
        elif kind == RANGE and old_enabled(layer, settings):
            sliding, span = layer == SLIDING_MENU, b - a
            for i in range(a, min(b, count)):
                h = held.get(i)
                if h is None or (not sliding and ((geometry[h[0]] & 15) - 1 == SLIDE_GEOMETRY or span < h[1])):
                    held[i] = (layer, span)
    return [held.get(i, (0, 0))[0] for i in range(reply["count"])]


DESIGN_NOTE = 'pc/docs/plans/2026-12-05-t6-display.md, "Saved items and the narrowing"'

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


class Items:
    """The item list's layout (symbol_info: the game's own offsets) and a byte offset's field name."""

    def __init__(self, g):
        info = g.info("pc_item_frame.item[0]")
        self.stride = info["size"]
        self.fields = sorted(((f["offset"], f["size"], f["name"]) for f in info["fields"]), key=lambda f: f[0])
        self.named = {n: (o, s) for o, s, n in self.fields}

    def field(self, offset):
        for o, s, n in self.fields:
            if o <= offset < o + s:
                return n
        return "(padding)"

    def read(self, g):
        count = g.value("pc_item_frame.count")
        return count, g.data("pc_item_frame.item[0]", self.stride * count) if count else b"", g.call("item_placements")

    def value(self, raw, i, name):
        o, s = self.named[name]
        return int.from_bytes(raw[i * self.stride + o:i * self.stride + o + s], "little")


def room_script(g, sample):
    """The save room: rest, COMMAND, ITEMS opened and closed. sample(tag) reads the list at the vsync the game is paused at."""
    import classic_parity as cp
    from menu_nav import top_command
    for k in range(3):
        g.run(1)
        sample(f"rest {k}")
    g.press("triangle", vsyncs=3, settle=0)
    for k in range(30):
        g.run(1)
        sample(f"COMMAND {k}")
    top_command(g, cp.ITEMS_COMMAND)
    g.press("circle", vsyncs=2, settle=0)
    for k in range(24):
        g.run(1)
        sample(f"Items opening {k}")
    cp.items_ready(g)
    sample("Items at rest")
    g.press("cross", vsyncs=2, settle=0)
    for k in range(24):
        g.run(1)
        sample(f"Items closing {k}")


def forest_script(g, sample):
    for k in range(8):
        g.run(2)
        sample(f"forest {k}")


def band_script(g, sample):
    for k in range(6):
        g.run(1)
        sample(f"band {k}")


def run_script(g, items, script):
    reads = []
    script(g, lambda tag: reads.append((tag, *items.read(g))))
    return reads


def placements(label, reads, settings):
    """Each sampled item's placement (layer and geometry) is the old rule's under `settings`."""
    wrong, items, events, lost, cases = [], 0, 0, 0, set()
    for tag, count, _, reply in reads:
        lost += reply["lost"]
        events += len(reply["events"])
        cases.add(reply["case"])
        expected = old_layers(reply, settings)
        layers = bytes.fromhex(reply["layers"])
        shapes = bytes.fromhex(reply["geometry"])
        items += count
        for i in range(min(count, reply["count"])):
            if layers[i] != expected[i] or shapes[i] != reply["layer_geometry"][expected[i]]:
                wrong.append((tag, i, layers[i], shapes[i], expected[i]))
    check(not lost and events > 0, f"{label}: the frames' placement events were all logged ({events} events, {lost} lost)")
    example = "" if not wrong else (f" (wrong: {len(wrong)} item reads over {len({w[0] for w in wrong})} vsyncs; e.g. {wrong[0][0]} item "
                                    f"{wrong[0][1]}: layer {wrong[0][2]} geometry {wrong[0][3]:#x}, the old rule's layer {wrong[0][4]})")
    check(not wrong, f"{label}: every item's placement is the old rule's under these settings ({items} item reads){example}")
    return wrong


def compare(items, label, on, off, known=()):
    if not check(len(on) == len(off) and all(a[0] == b[0] for a, b in zip(on, off)), f"{label}: the script read the same vsyncs"):
        return
    same_frame, fields = True, {}
    for (tag, count_a, raw_a, _), (_, count_b, raw_b, _) in zip(on, off):
        if count_a != count_b or any(items.value(raw_a, i, n) != items.value(raw_b, i, n)
                                     for i in range(count_a) for n in ("kind", "verts", "depth")):
            same_frame = False
            print(f"      {label}: {tag}: the frame differs (count {count_a} on, {count_b} off)")
            continue
        if raw_a == raw_b:
            continue
        for i in range(count_a):
            a, b = raw_a[i * items.stride:(i + 1) * items.stride], raw_b[i * items.stride:(i + 1) * items.stride]
            if a == b:
                continue
            for name in sorted({items.field(o) for o in range(items.stride) if a[o] != b[o]}):
                f = fields.setdefault(name, {"items": 0, "tags": [], "example": None, "kinds": {}})
                f["items"] += 1
                kind = items.value(raw_a, i, "kind")
                f["kinds"][kind] = f["kinds"].get(kind, 0) + 1
                if not f["tags"] or f["tags"][-1] != tag:
                    f["tags"].append(tag)
                if f["example"] is None and name in items.named:
                    f["example"] = (tag, i, items.value(raw_a, i, name), items.value(raw_b, i, name))
    check(same_frame, f"{label}: the same game frames with the setting on and off (count, kinds, verts, depths)")
    def summary(chosen):
        return "; ".join(f"{n}: {f['items']} item reads (kinds {dict(sorted(f['kinds'].items()))}) over {len(f['tags'])} vsyncs "
                         f"({f['tags'][0]} .. {f['tags'][-1]}), "
                         f"e.g. {f['example'][0]} item {f['example'][1]}: {f['example'][2]} on, {f['example'][3]} off"
                         if f["example"] else f"{n}: {f['items']} item reads" for n, f in sorted(chosen.items()))
    unknown = {n: f for n, f in fields.items() if n not in known}
    if known:
        listed = {n: f for n, f in fields.items() if n in known}
        print(f"      {label}: known to differ, the GTE's narrowing ({DESIGN_NOTE}): " + (summary(listed) if listed else "none this run"))
    what = "every byte" if not known else "every field but " + ", ".join(known)
    check(not unknown, f"{label}: {what} of the saved items is the same as with every setting on"
          + (f" (differ: {summary(unknown)})" if unknown else f" ({sum(r[1] for r in on)} item reads)"))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--card", type=pathlib.Path, default=default_save())
    ap.add_argument("--out", type=pathlib.Path)
    args = ap.parse_args()
    if not args.card.exists():
        print("SKIP: no pinned test saves", args.card)
        return 77
    out = args.out or OUT / "item_frame_settings"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    settings = out / "settings.cfg"
    settings.write_text(SETTINGS)
    card = save_copy(args.card, out / "saves")
    g = launch_at("save_room", card=card, fast=True, log=out / "game.log", socket_path=f"/tmp/rood-item-frame-{os.getpid()}.sock",
                  extra_env={"ROOD_SETTINGS": str(settings), "ROOD_WINDOW": "1280x720", "ROOD_AUDIO": "none"})
    try:
        g.call("graphics", view_aspect="16:9", widescreen_layout=True, widescreen_scene=True)
        items = Items(g)
        import classic_parity as cp
        g.call("item_placements", on=True)
        for place, script in (("save room", room_script), ("band", band_script), ("forest", forest_script)):
            if place == "forest":
                g.repl(op="eval", plugin="rood.classic", code=BAND_ANCHOR.format("game"))
                g.call("hud", action="show", kind="name_window", hold=False)
                cp.warp(g, *FOREST)
            if place == "band":  # (the save room still, the name window's band held, rood.classic's text_band centred)
                g.repl(op="eval", plugin="rood.classic", code=BAND_ANCHOR.format("centre"))
                g.call("hud", action="show", kind="name_window", hold=True)
                check(bool(g.until(lambda: any(e["kind"] == "text_band" and e["live"] for e in g.call("hud", action="list")["elements"]),
                                   step=1, guard=120)), "band: the name window's band is up")
            g.run(60)
            g.pause()
            g.mark()
            g.rewind()  # (every run from a rewind, this one too)
            apply(g, ALL_ON)
            on = run_script(g, items, script)
            placements(f"{place}, every setting on", on, ALL_ON)
            if place == "band":
                nested = any(e[0] == RANGE and e[3] == VIEW_PIXELS and any(o[0] == RANGE and o[3] == CENTERED_IMAGE and o[1] <= e[1]
                                                                           and e[2] <= o[2] and o[2] - o[1] > e[2] - e[1]
                                                                           for o in r[3]["events"])
                             for r in on for e in r[3]["events"])
                check(nested, "band: a view-pixel range lies inside a centred one (the band in its classic run)")
            for name, (settings, known) in CASES.items():
                g.rewind()
                apply(g, settings)
                off = run_script(g, items, script)
                apply(g, ALL_ON)
                g.rewind()
                compare(items, f"{place}, {name}", on, off, known)
                placements(f"{place}, {name}", off, settings)
    finally:
        g.close()
    print(f"{len(failures)} failure(s)" if failures else "item_frame_settings_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
