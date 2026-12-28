#!/usr/bin/env python3
"""The end screen's words are set in the font, none drawn from the PS1 sheet, and the font is presentation only
(ui_traced.c).

    python3 pc/tests/end_screen_font_smoke.py [--card pc/build/test-saves] [--out DIR]

The boss-clear screen (MENUF 3B8.c: CONGRATULATIONS, Score, Map Completed, Riskbreaker Rank, Bonus), reached from the
save_room checkpoint by RPC `menuf` (submenu 0, the jump a boss fight makes) and played until its PRESS BUTTON prompt
is in and the bonus wheel spins at full speed, the game's own screens (modern menus off), at internal resolution 4,
once with ui_text font (the default) and once with ui_text original:
  - every score, map, rank and bonus picture is drawn in the font (ROOD_UI_TRACED_DEBUG logs a word line for each
    picture it sets), over its box with the margin (wider and taller than the picture), none falling back to the
    sheet (the log's "drawn as the original"); with ui_text original none is set in the font;
  - the game's memory is the same either way: the saved state's hashes (RPC snapshot hash: heap, game statics,
    overlays' statics, the saved draw items, the texture memory by image) equal at the same vsyncs all along the
    route (the layout and the margins are applied as the quads are drawn, never in the game's memory or its items);
  - no first-frame jump: each line's (and each wheel row's) places as laid out are logged when they change, and
    each is logged once (the same on its first frame and every later one, before and after its pictures are drawn);
  - the spinning wheel: no draw the font doesn't set reaches past a picture's box into the sheet's neighbouring
    pictures (the log's "sheet past box"), and its faded rows never blink out (in 16 frames at full speed the faded
    lines above and below the window always show: each frame differs from the same frame of a run without them, and
    a second run without them does not);
  - a variant run: the score line's wipe in strips of 6 (look.menuf.wipe.strip; the game's 12) draws each picture's
    own letters; the pictures moved by look.menuf.place.dx/dy keep the font (the lettering moved with them); and
    a rewind inside the end screen, from the stopped wheel back to the frame after the score line's wipe, lets the
    wheel's places go (the log's "state put back") and draws the frames 2 to 40 vsyncs on as a straight run does (the
    first, until one is drawn from the rewound state, may still show the frame before the rewind whole); RPC
    end_screen_font sets a field of the look and reads it back, refuses NaN (the look kept), reads the look's file again
    with its font (another font: in use from the next start) and saves it back whole (a copy of the file);
  - the wheel stopped (Circle): its window grown by the margin as it's drawn (the log's "wheel window at rest"), so the
    row's lettering reaches past the game's 18 lines (it differs there from ui_text original's frame).
The 1280 x 960 screenshots are left in the output folder (game imagery: keep them out of git)."""
import argparse
import json
import math
import os
import pathlib
import re
import shutil
import sys
import tempfile

os.environ.setdefault("ROOD_TEST_SNAPSHOTS", "0")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from checkpoints import launch_at  # noqa: E402
import classic_parity as cp  # noqa: E402
from rood_rpc import RpcError, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402

# The pictures (3B8.c's disIndexRank0*): a comma, BONUS, Riskbreaker Rank, Score, %, PTS., Map Completed, +, the colon.
PICTURES = {10: "comma", 11: "BONUS", 12: "Riskbreaker Rank", 18: "Score", 19: "%", 20: "PTS.", 21: "Map Completed",
            24: "+", 26: "colon"}
SIZES = {10: (4, 8), 11: (60, 16), 12: (154, 16), 18: (66, 22), 19: (12, 12), 20: (28, 14), 21: (170, 22), 24: (10, 10),
         26: (6, 12)}  # (the pictures' own boxes, PS1 pixels)
WORD = re.compile(r"\[ui_traced\] word (\d+): (\d+)x(\d+) texels at (\d+)x \((\d+)x(\d+)\)")
OUTLINE = re.compile(r"\[ui_traced\] word (\d+): .*?palette ([0-9a-f]{4}), outline entry \d+ [0-9a-f]{4} drawn ([0-9a-f]{4})")
FILL = re.compile(r"\[ui_traced\] word (\d+): .*?palette ([0-9a-f]{4}), .*?fill entry \d+ ([0-9a-f]{4})(?: drawn ([0-9a-f]{4}))?")
LINE = re.compile(r"\[ui_traced\] line (\d+) \[([^\]]*)\]: (.*)")
STEPS = (40, 60, 60, 60, 60, 60)  # vsyncs between the state hashes after the score line's wipe (the lines in, the wheel)
WIPES = 10  # frames of the score line's wipe, 4 vsyncs apart
STRIP, OFFSET = 6, (3, 2)  # the variant run: the wipe's strips (look.menuf.wipe.strip; 12 the game's), the pictures' offset
AFTER = (2, 4, 6, 8, 40)  # vsyncs after the score line's wipe of the end-screen frames a rewind back to it is compared at
FRESH_BY = 8  # (a rewind's first frames may still show the frame before it, whole: the first drawn from it is due by then)
WIPE_OFF = 50  # pixels of the score line's the strips of 6 may differ in by more than 48 (measured 0: the ramp's steps are under 16)
FADED_FLOOR = 300  # pixels the faded lines change in every spinning frame (measured 646 to 1366; without them 0)
SCALE = 4  # (1280 x 960, 4:3: a game pixel is 4 x 4)
FADED = ((100, 196, 250, 206), (100, 218, 250, 228))  # the wheel's faded lines above and below its window (screen / 4)
# The wheel stopped: its window (the game's lines 189..206, the log's "wheel window at rest"; on screen rows 810..887) and the
# margin's rows past it, right of the bonus line's colon (screen pixels): the row's outline reaches into them only if the window is
# grown as it's drawn.
REST_WINDOW = (189, 206)
PAST_WINDOW = ((545, 786, 1000, 810), (545, 888, 1000, 912))
PAST_FLOOR = 40  # pixels of the row's lettering past the game's window (measured 114; 0 when the window cuts it)
REST_LOG = re.compile(r"\[ui_traced\] wheel window at rest: lines (\d+)\.\.(\d+) drawn as (-?\d+)\.\.(\d+)")


LOOK = {}  # the variant's RPC end_screen_font round trip (its fields, on, blend before, set, put back)


def ppm(path):
    data = path.read_bytes()
    parts = data.split(maxsplit=4)
    return int(parts[1]), int(parts[2]), parts[4]


def faded_ink(path, without):
    """Pixels of the wheel's faded lines (above and below its window) that differ from the same frame without them
    (`without`: the run with ROOD_UI_TRACED_DEBUG_HIDE=faded; the scene behind is the same frame for frame). The faded
    lines are the game's own, dim (a pixel by a few levels): counted in pixels changed, not in lit pixels."""
    w, h, px = ppm(path)
    _, _, ref = ppm(without)
    n = 0
    for x0, y0, x1, y1 in FADED:
        for y in range(y0 * SCALE, y1 * SCALE):
            a, b = (y * w + x0 * SCALE) * 3, (y * w + x1 * SCALE) * 3
            n += sum(1 for i in range(a, b, 3) if px[i:i + 3] != ref[i:i + 3])
    return n


def past_window(path, ref):
    """Pixels past the stopped wheel's window (PAST_WINDOW) that differ from the same frame with ui_text original (`ref`: its
    pictures are the game's, cut by the window; the scene behind is the same)."""
    w, h, px = ppm(path)
    _, _, other = ppm(ref)
    n = 0
    for x0, y0, x1, y1 in PAST_WINDOW:
        for y in range(y0, y1):
            a, b = (y * w + x0) * 3, (y * w + x1) * 3
            n += sum(1 for i in range(a, b, 3) if px[i:i + 3] != other[i:i + 3])
    return n


def look_rpc(g, work):
    """RPC end_screen_font: a field set and read back, then put back; NaN refused; the file read again with its font (another
    one: used from the next start, the file's kept), written back whole with the path's quotes and backslashes."""
    look = g.call("end_screen_font")
    blend = look["fields"]["blend"]["value"]
    tuned = g.call("end_screen_font", blend=2.5)["fields"]["blend"]["value"]
    back = g.call("end_screen_font", blend=blend)["fields"]["blend"]["value"]
    try:
        g.call("end_screen_font", blend=math.nan, margin=7)
        nan = "taken"
    except RpcError:
        nan = "refused"
    after = g.call("end_screen_font")["fields"]
    nan_kept = after["blend"]["value"] == blend and after["margin"]["value"] == look["fields"]["margin"]["value"]
    path = work / "look.json"
    kept = path.read_text()
    other = 'fonts\\Other "font".ttf'
    data = json.loads(kept)
    data["font"] = other
    path.write_text(json.dumps(data, indent=2))
    reread = g.call("end_screen_font", reload=True)
    g.call("end_screen_font", save=True)
    saved = json.loads(path.read_text())
    path.write_text(kept)  # (the look as it was)
    g.call("end_screen_font", reload=True)
    LOOK.update(fields=sorted(look["fields"]), on=look["on"], blend=(blend, tuned, back), nan=nan, nan_kept=nan_kept,
                font=(reread["font"] == other, reread["font_in_use"], saved.get("font") == other), font_back=look["font"])


def shoot(g, path):
    g.present_screenshot(str(path))
    g.wait_presents(2)
    g.present_screenshot(str(path))
    return path


def run(work, card, text, hide=None, variant=False):
    """One game to the end screen and through it (the same vsyncs in every run). hide: pictures (and "faded": the wheel's
    faded lines) not drawn (ROOD_UI_TRACED_DEBUG_HIDE). variant: wiped in by strips of STRIP, the pictures at OFFSET from the
    game's places at the PRESS BUTTON prompt, and, from the stopped wheel, a rewind to the end screen's frame after the score
    line's wipe (AFTER: its frames then, against the other runs' straight on)."""
    work.mkdir(parents=True)
    c = save_copy(card, work / ("saves" if pathlib.Path(card).is_dir() else "card1.mcd"))
    (work / "settings.cfg").write_text(f"aspect 4:3\nui_menus 0\nui_text {text}\n")
    env = {"ROOD_WINDOW": "1280x960", "ROOD_LIGHTS": str(work / "lights"), "ROOD_GI": "0", "ROOD_OUT": str(work),
           "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_SCALE": str(SCALE), "ROOD_UI_TRACED_DEBUG": "1"}
    if hide:
        env["ROOD_UI_TRACED_DEBUG_HIDE"] = hide
    if variant:  # (the look's file: a copy the RPC reads and writes)
        shutil.copy(ROOT / "pc/assets/ui/end_screen_font.json", work / "look.json")
        env["ROOD_UI_FONT_CONFIG"] = str(work / "look.json")
    log = work / "game.log"
    hashes, spin, rewound = [], [], []
    g = launch_at("save_room", card=c, fast=True, log=log, extra_env=env)
    try:
        g.call("ui_menu", modern=False)
        g.run(20)
        g.pause()
        if variant:
            cp.repl(g, "rood.classic", f"M.look.menuf.wipe.strip = {STRIP} return 1")
            look_rpc(g, work)  # (the look tuned live)
        cp.menuf_open(g, 0)
        cp.menuf_until(g, "the score line's wipe", lambda: cp.menuf_state(g)[1] >= 30)
        for i in range(WIPES):  # the score line wiped in (strips)
            g.run(4)
            shoot(g, work / f"wipe{i:02d}.ppm")
        if variant:  # (the end screen's frame the stopped wheel is rewound to; the game's strips from it on)
            g.call("snapshot", action="mark")
            cp.repl(g, "rood.classic", "M.look.menuf.wipe.strip = 12 return 1")
        for k, n in enumerate(STEPS):  # (fixed steps: every run hashes at the same vsyncs)
            if k == 0:  # (and the frames AFTER the wipe)
                at = 0
                for after in AFTER:
                    g.run(after - at)
                    shoot(g, work / f"after{after}.ppm")
                    at = after
                if n > at:
                    g.run(n - at)
            else:
                g.run(n)
            h = g.state_hash()
            hashes.append((h["vsync"], h["heap"], h["state"], h["overlays"], h["images"]))
        cp.menuf_until(g, "the PRESS BUTTON prompt in", lambda: cp.ovl(g, "menuf", "_elementAnimationState") >= 48)
        if variant:
            cp.repl(g, "rood.classic", f"M.look.menuf.place.dx = {OFFSET[0]} M.look.menuf.place.dy = {OFFSET[1]} return 1")
        g.run(30)
        shoot(g, work / "end_screen.ppm")
        if variant:  # (the wheel where the others draw it, from a few frames on)
            cp.repl(g, "rood.classic", "M.look.menuf.place.dx = 0 M.look.menuf.place.dy = 0 return 1")
        g.run(4)
        for i in range(16):  # the wheel at full speed, frame by frame
            g.run(1)
            spin.append(shoot(g, work / f"spin{i:02d}.ppm"))
        h = g.state_hash()
        hashes.append((h["vsync"], h["heap"], h["state"], h["overlays"], h["images"]))
        # the wheel stopped (Circle): its one row faded in, at rest in its window
        g.press("circle", vsyncs=3, settle=1)
        cp.menuf_until(g, "the wheel stopped", lambda: cp.menuf_state(g)[0] == 2)
        g.run(80)
        shoot(g, work / "stopped.ppm")
        h = g.state_hash()
        hashes.append((h["vsync"], h["heap"], h["state"], h["overlays"], h["images"]))
        if variant:  # (rewound from the stopped wheel's places to the frame after the wipe: those frames again)
            g.call("snapshot", action="rewind")
            at = 0
            for after in AFTER:
                g.run(after - at)
                rewound.append(shoot(g, work / f"rewound{after}.ppm"))
                at = after
    finally:
        g.close()
    return log.read_text(errors="replace"), hashes, spin, rewound


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--card", type=pathlib.Path, default=default_save())
    ap.add_argument("--out", type=pathlib.Path, default=None)
    a = ap.parse_args()
    out = a.out or pathlib.Path(tempfile.mkdtemp(prefix="end_screen_font_"))
    shutil.rmtree(out / "font", ignore_errors=True)
    shutil.rmtree(out / "original", ignore_errors=True)
    shutil.rmtree(out / "hidden", ignore_errors=True)
    shutil.rmtree(out / "variant", ignore_errors=True)
    fails = []
    text, font_hashes, spin, _ = run(out / "font", a.card, "font")
    set_in_font = {}
    for m in WORD.finditer(text):
        pid, w, h, f, dw, dh = (int(x) for x in m.groups())
        set_in_font[pid] = (w, h, dw // f, dh // f)
    for pid, name in PICTURES.items():
        if pid not in set_in_font:
            fails.append(f"{name} (picture {pid}) was not set in the font")
            continue
        w, h, dw, dh = set_in_font[pid]
        if (w, h) != SIZES[pid]:
            fails.append(f"{name} (picture {pid}) read as {w}x{h}, not its {SIZES[pid][0]}x{SIZES[pid][1]} box")
        if dw <= w or dh <= h:
            fails.append(f"{name} (picture {pid}) drawn in {dw}x{dh}: no margin round its {w}x{h} box")
    for line in text.splitlines():
        if "drawn as the original" in line or "sheet past box" in line:
            fails.append(f"the sheet drawn: {line.strip()}")
    print(f"font: {len(set_in_font)} pictures set in the font ({', '.join(str(p) for p in sorted(set_in_font))})")
    # no first-frame jump: each line's places logged once
    layouts = {}
    for m in LINE.finditer(text):
        layouts.setdefault((int(m[1]), m[2]), []).append(m[3])
    for (line, key), places in sorted(layouts.items()):
        if len(places) > 1:
            fails.append(f"line {line} [{key}] moved: {' -> '.join(places)}")
    heads = {line for line, _ in layouts}
    rows = sum(1 for line, key in layouts if line == 11 and not key.startswith("11 "))
    print(f"layouts: {len(layouts)} logged (lines {sorted(heads)}, {rows} wheel rows), "
          f"{sum(1 for v in layouts.values() if len(v) > 1)} moved")
    if not {18, 21, 11} <= heads or not rows:
        fails.append(f"the score, map and bonus lines' layouts were not all logged (lines {sorted(heads)}, {rows} rows)")
    _, _, hidden_spin, _ = run(out / "hidden", a.card, "font", hide="10,faded")
    var_text, _, var_spin, rewound = run(out / "variant", a.card, "font", hide="faded", variant=True)
    # one outline colour through each palette: the wheel's value (its figures, its sign) as the bonus line's words
    drawn = {}
    for m in OUTLINE.finditer(text):
        drawn.setdefault(m[2], {}).setdefault(m[3], set()).add(int(m[1]))
    for palette, colours in sorted(drawn.items()):
        if len(colours) > 1:
            fails.append(f"palette {palette}: outlines drawn in {len(colours)} colours "
                         f"({'; '.join(f'{c} for {sorted(p)}' for c, p in sorted(colours.items()))})")
    # ... and one fill colour: a comma, %, + or 2 as bright as the words, not in a shade of its anti-aliasing
    fills = {}
    for m in FILL.finditer(text):
        fills.setdefault(m[2], {}).setdefault(m[4] or m[3], set()).add(int(m[1]))
    for palette, colours in sorted(fills.items()):
        if len(colours) > 1:
            fails.append(f"palette {palette}: letters filled in {len(colours)} colours "
                         f"({'; '.join(f'{c} for {sorted(p)}' for c, p in sorted(colours.items()))})")
    print(f"fills: {len(fills)} palettes, one colour each: {all(len(c) == 1 for c in fills.values())}")
    if not fills:
        fails.append("no picture's fill was logged")
    bonus = [p for p, colours in drawn.items() if any(14 in ids for ids in colours.values())]  # (HP: the bonus's stats' palette)
    figures = {i for p in bonus for ids in drawn[p].values() for i in ids if i < 10}
    print(f"outlines: {len(drawn)} palettes, one colour each: {all(len(c) == 1 for c in drawn.values())}; "
          f"the bonus line's palette {bonus} with figures {sorted(figures)}")
    if not figures:
        fails.append("the bonus line's figures were not drawn through its words' palette")
    # a picture's empty margin over the one drawn before it: the comma's over the figure left of it, its outline unchanged
    commas = []
    for m in LINE.finditer(text):
        keys, places = m[2].split(), m[3].split()
        commas += [tuple(int(v) for v in place.split(",")) for key, place in zip(keys, places) if key == "10" and "," in place]
    w, h, shown = ppm(out / "font" / "end_screen.ppm")
    _, _, hidden = ppm(out / "hidden" / "end_screen.ppm")
    worst, changed, outline = 0, 0, 0
    for cx, cy in sorted(set(commas)):  # (its margin left of its box, 6 pixels, over the figure before it; its own ink from cx)
        for y in range((cy - 6) * SCALE, (cy + 14) * SCALE):
            for x in range((cx - 6) * SCALE, (cx - 1) * SCALE):
                i = (y * w + x) * 3
                most = max(abs(shown[i + k] - hidden[i + k]) for k in range(3))
                worst, changed = max(worst, most), changed + (most > 8)
                outline += sum(hidden[i:i + 3]) < 120
    print(f"margins: {len(set(commas))} commas' left margins over the figures before them: {outline} outline pixels, "
          f"{changed} changed, the most by {worst}")
    if not commas or not outline:
        fails.append(f"no comma's margin over a figure's outline to compare ({len(set(commas))} commas)")
    elif worst > 8:
        fails.append(f"a comma's empty margin changed the figure's outline under it (by up to {worst})")
    # the wheel's faded rows never blink out: every frame's above the floor; the variant's, drawn without them, under it
    ink = [faded_ink(f, r) for f, r in zip(spin, hidden_spin)]
    control = [faded_ink(f, r) for f, r in zip(var_spin, hidden_spin)]
    print(f"spin: faded lines' pixels by frame {ink}; a run without them {control}; floor {FADED_FLOOR}")
    if len(ink) != 16 or min(ink) < FADED_FLOOR:
        fails.append(f"the wheel's faded rows blinked out (pixels by frame {ink}, the floor {FADED_FLOOR})")
    if len(control) != 16 or max(control) >= FADED_FLOOR:
        fails.append(f"the faded lines' check does not tell them missing (a run without them {control})")
    # the variant: strips of 6, an offset, a rewind out of the end screen
    for line in var_text.splitlines():
        if "drawn as the original" in line or "sheet past box" in line:
            fails.append(f"the sheet drawn (strips of {STRIP}, offset {OFFSET}): {line.strip()}")
    # the wipe's strips of 6 draw each picture's own letters: the frames as the game's strips of 12 draw them (the lit ramp the same)
    band = (84 * SCALE, 114 * SCALE)  # (the score line's rows)
    worst, stepped = [], 0
    for i in range(WIPES):
        _, _, a12 = ppm(out / "font" / f"wipe{i:02d}.ppm")
        _, _, a6 = ppm(out / "variant" / f"wipe{i:02d}.ppm")
        lo, hi = band[0] * w * 3, band[1] * w * 3
        diff = [max(abs(a12[k + c] - a6[k + c]) for c in range(3)) for k in range(lo, hi, 3)]
        worst.append(sum(1 for d in diff if d > 48))
        stepped += sum(1 for d in diff if d)
    print(f"wipe: strips of {STRIP} against the game's 12, pixels of the score line off by more than 48, by frame {worst}")
    if not stepped:  # (the strips' own ramp shows: strips of 6 were drawn)
        fails.append(f"the wipe drawn with strips of {STRIP} is the one with 12: look.menuf.wipe.strip not taken")
    if max(worst) > WIPE_OFF:
        fails.append(f"strips of {STRIP} draw other letters than strips of 12 (pixels off by frame {worst})")
    # the offset: the lettering moved by it, set in the font as without it
    _, _, moved = ppm(out / "variant" / "end_screen.ppm")
    dx, dy = OFFSET[0] * SCALE, OFFSET[1] * SCALE
    rows = range(84 * SCALE, 138 * SCALE)  # (the score and map lines)
    def lit(x, y):  # (the lettering's fill)
        i = (y * w + x) * 3
        return shown[i + 1] > 230 and shown[i + 2] > 230
    fill = same = 0
    for y in rows:
        for x in range(2, w - dx - 2):
            # (inside the fill, 2 pixels from its edges: an edge pixel shows the outline's translucency over the scene, which stays)
            if all(lit(x + a, y + b) for a, b in ((0, 0), (-2, 0), (2, 0), (0, -2), (0, 2), (-1, 0), (1, 0), (0, -1), (0, 1))):
                i, j = (y * w + x) * 3, ((y + dy) * w + x + dx) * 3
                fill += 1
                same += max(abs(shown[i + c] - moved[j + c]) for c in range(3)) <= 24
    print(f"offset {OFFSET}: {same} of {fill} pixels inside the score and map lines' fill moved with it")
    if not fill or same < 0.995 * fill:
        fails.append(f"with the pictures offset by {OFFSET} the lettering is not the font's moved ({same} of {fill} pixels)")
    # the look tuned live: every drawing number a field, one set and read back
    print(f"look: {LOOK or 'not read'}")
    if not LOOK or not {"smooth_radius", "edge_level", "blend", "outline", "margin"} <= set(LOOK["fields"]) \
            or LOOK["blend"][1] != 2.5 or LOOK["blend"][2] != LOOK["blend"][0]:
        fails.append(f"the look's RPC end_screen_font did not set and read back its fields ({LOOK or 'nothing'})")
    elif LOOK["nan"] != "refused" or not LOOK["nan_kept"]:
        fails.append(f"RPC end_screen_font took NaN ({LOOK['nan']}, the look kept: {LOOK['nan_kept']})")
    elif LOOK["font"] != (True, False, True):
        fails.append("the look's file read again did not take its font, or saving did not write it back "
                     f"(read {LOOK['font'][0]}, in use {LOOK['font'][1]}, saved {LOOK['font'][2]})")
    # a rewind inside the end screen, from the stopped wheel's places to the frame after the score line's wipe: its places let
    # go, those frames as the straight run drew them
    let_go = re.findall(r"\[ui_traced\] state put back: (\d+) places and (\d+) names let go", var_text)
    print(f"rewind: let go (places, names) {let_go}")
    if len(let_go) != 1 or int(let_go[0][0]) == 0 or int(let_go[0][1]) == 0:
        fails.append(f"a rewind inside the end screen did not let its places go (let go {let_go})")
    if len(rewound) != len(AFTER):
        fails.append("the rewound frames were not taken")
    _, _, last = ppm(out / "variant" / "stopped.ppm")  # (the frame before the rewind)
    fresh = None
    for after, path in zip(AFTER, rewound):
        _, _, f0 = ppm(out / "font" / f"after{after}.ppm")
        _, _, f1 = ppm(path)
        differ = sum(1 for k in range(0, len(f0), 3) if f0[k:k + 3] != f1[k:k + 3])
        stale = f1 == last  # (the frame before the rewind still shown: none drawn from the rewound state yet)
        print(f"rewind: {after} vsyncs after the wipe, rewound from the stopped wheel: "
              + ("the frame before the rewind still shown" if stale and differ else f"{differ} pixels differ from straight on"))
        if stale and differ and fresh is None:
            continue
        fresh = after if fresh is None else fresh
        if differ:
            fails.append(f"rewound from the stopped wheel, the frame {after} vsyncs after the wipe differs in {differ} pixels")
    if fresh is None or fresh > FRESH_BY:
        fails.append(f"rewound from the stopped wheel, no frame drawn from the rewound state by {FRESH_BY} vsyncs (first {fresh})")
    plain_text, plain_hashes, _, _ = run(out / "original", a.card, "original")
    plain = WORD.findall(plain_text)
    print(f"original: {len(plain)} pictures set in the font")
    if plain:
        fails.append(f"ui_text original still set {len(plain)} pictures in the font")
    # the wheel at rest: its window grown as it's drawn, the stopped row's lettering not cut at its edges
    rests = sorted({tuple(int(x) for x in m.groups()) for m in REST_LOG.finditer(text)})
    past = past_window(out / "font" / "stopped.ppm", out / "original" / "stopped.ppm")
    print(f"at rest: windows grown {rests}; the stopped row's lettering past the game's window: {past} pixels")
    if not any(r[:2] == REST_WINDOW and r[2] < r[0] and r[3] > r[1] for r in rests):
        fails.append(f"the stopped wheel's window ({REST_WINDOW[0]}..{REST_WINDOW[1]}) was not grown as drawn (grown {rests})")
    if past < PAST_FLOOR:
        fails.append(f"the stopped row's lettering is cut by the game's window: {past} pixels past it (at least {PAST_FLOOR})")
    # the game's memory the same with the font and without
    names = ("vsync", "heap", "state", "overlays", "images")
    for f, o in zip(font_hashes, plain_hashes):
        differ = [n for n, x, y in zip(names, f, o) if x != y]
        if differ:
            fails.append(f"the saved state differs with the font at vsync {f[0]} / {o[0]}: {', '.join(differ)}")
    print(f"state: {len(font_hashes)} hashes compared, vsyncs {[h[0] for h in font_hashes]}")
    for f in fails:
        print("FAIL:", f)
    print("end_screen_font_smoke:", "FAIL" if fails else "PASS", f"({out})")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
