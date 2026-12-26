#!/usr/bin/env python3
"""The classic menus at the display's rate (T2 slice 2: pc/docs/plans/2026-12-01-t2-display-rate.md): the pointing hand glides between the cells the
game puts it on, windows and rows slide, a list scrolls, each drawn by its presenter from the record at the image's moment between
two game frames, and at the game's own frames the picture is the game's.

    python3 pc/tests/menu_present_smoke.py [--card pc/build/test-saves] [--out DIR] [--hz 144] [--scenes hand_command,...] [--pics DIR]

Scenes: the hand (command list, Abilities, Items, Status, Options, quick list, Container, the save's Yes / No ask), rows sliding in and out, and the Items list scrolling a row
(setup_items_list: the misc bag filled to fourteen kinds). Each scene is played on a simulated display (ROOD_PRESENT_SIM_HZ: the same images every
run) from one mark, the same inputs: at the display's rate, with every image pinned to its game frame's tick (the game frame's own picture), with
interpolation off (the game's memory), and at the display's rate with no input (the reference: the hand's bob, a band's light and the 3D move at
rest too) (present_steps.scene_rates); and again on a display at twice the field rate (present_steps.check_ticks):

- the game's memory (statics, heap, overlays) is the same, vsync by vsync, with and without drawing at the display's rate;
- on the display at twice the field rate every game-frame picture is one of the images, and the first and the settled image are the game frame's own;
- the piece (what the input changed: the images against the same ones at rest) changes only inside its box (the hand's path: a game-pixel
  box a little larger than its move);
- the piece changes on most image pairs while it moves (the display's rate), the game-frame pictures in its box only at the game's frames;
- (--glyph-gaps; with every scene) rows sliding in and out, render thread 0 and 2, at 1760x1216 and 1280x960: the gaps between the glyphs of a string
  (RPC text_glyphs: where each glyph's quad is drawn into the target, per layout call) are the same on every image while it moves.

--pics DIR keeps the images of each scene (the burst around the move, the menus-1 run, and a contact strip of the piece): game imagery, keep it
out of git. SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import shutil
import sys

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
import numpy as np  # noqa: E402
from scipy import ndimage  # noqa: E402
import present_steps as PS  # noqa: E402
import damage_numbers_smoke as D  # noqa: E402
from menu_nav import top_command  # noqa: E402

failures = []
COUNT = 70


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def screen(g):
    return g.value("vs_battle_menuState.currentMenu") & 0x3F


def wait_screen(g, want, guard=300):
    g.until(lambda: screen(g) == want, guard=guard, what=f"menu screen {want}")
    g.run(40)


# ---- the scenes: setup(g) brings a menu to rest, act(g) moves the piece once (the burst records it) ----
ROWS = {"box": None, "count": 110}  # a scene of sliding rows: no small box, a longer burst


def setup_command(g):
    g.run(120)
    g.call("input", buttons=["triangle"], vsyncs=3)
    g.run(100)


def act_down(g):
    g.call("input", buttons=["down"], vsyncs=3)
    g.run(40)


def act_up(g):
    g.call("input", buttons=["up"], vsyncs=3)
    g.run(40)


def setup_into(command, want, rest=0):
    def setup(g):
        setup_command(g)
        top_command(g, command)
        g.call("input", buttons=["circle"], vsyncs=3)
        wait_screen(g, want)
        g.run(rest or 1)
    return setup


def then(setup, *buttons):
    """`setup`, then each button pressed and the menu let to rest."""
    def deeper(g):
        setup(g)
        for b in buttons:
            if b != "wait":
                g.call("input", buttons=[b], vsyncs=3)
            g.run(70)
    return deeper


def setup_quick(g):
    g.run(120)
    g.call("input", buttons=["l2"], vsyncs=80)
    g.run(30)
    g.call("input", buttons=["up"], vsyncs=3)
    g.run(100)


def setup_container(g):
    import classic_parity as CP
    g.run(120)
    CP.storage_open(g)


def setup_save_confirm(g):
    """DATA > SAVE > the newest save: "Overwrite the file?", the hand on NO (MENU7's file menu, drawn at once: its hand published to glide,
    hud_bridge.c pc_ui_hand_now_begin)."""
    from ui_data_smoke import menu7_driver
    menu7_driver(g, "save_confirm", pathlib.Path(".")).open_data()  # (no pictures kept: its directory unused)
    g.press("circle", vsyncs=3, settle=150)  # SAVE: the list of saves, the NEW row first
    g.press("down", vsyncs=3, settle=30)
    g.press("circle", vsyncs=3, settle=150)  # the newest save: the ask, on NO
    g.run(60)


def act_button(button, run=70):
    def act(g):
        g.call("input", buttons=[button], vsyncs=3)
        g.run(run)
    return act


def setup_at_command(command):
    def setup(g):
        setup_command(g)
        top_command(g, command)
        g.run(40)
    return setup


def setup_items_list(downs, ups=0):
    """Items, the misc category with fourteen kinds in the bag (more rows than a page shows), the hand `downs` rows down, then `ups` rows up."""
    def setup(g):
        import struct
        import classic_parity as CP
        g.run(120)
        bag = [(323 + k, 3 + k) for k in range(14)]
        g.store_data("vs_main_inventory.misc", b"".join(struct.pack("<HBB", i, n, k + 1) for k, (i, n) in enumerate(bag))
                     + b"".join(struct.pack("<HBB", 0, 0, k + 1) for k in range(len(bag), 64)))
        g.store_data("vs_main_inventoryIndices.misc", bytes(range(1, len(bag) + 1)) + bytes(64 - len(bag)))
        g.store("vs_main_settings.cursorMemory", 0)
        CP.items_open(g)
        for _ in range(9):
            if (g.value("vs_menu_frameworkMenuMemory.unk3A.currentItemCategory") - 1) & 7 == 6:
                break
            g.call("input", buttons=["r1"], vsyncs=3)
            g.run(10)
            CP.items_ready(g)
        for button in ["down"] * downs + ["up"] * ups:
            g.call("input", buttons=[button], vsyncs=3)
            g.run(30)
        g.run(40)
    return setup


SCENES = {
    # name: (setup, act, what moves)
    "hand_command": (setup_command, act_down, "the field's command list, the hand down one row"),
    "hand_abilities": (then(setup_into(2, 3), "circle"), act_down, "Battle Abilities (MENU2's own hand)"),
    "hand_items": (then(setup_into(3, 4), "circle"), act_down, "Items, the hand down the list"),
    "hand_status": (then(setup_into(4, 5), "circle", "circle"), act_down, "Status, the limb list"),
    "hand_options": (then(setup_into(7, 8), "wait"), act_down, "the Options list (our pages)"),
    "hand_quick": (setup_quick, act_down, "the quick item list (L2 + Up)"),
    "hand_container": (setup_container, act_down, "Container (Storage's top menu)"),
    "hand_save_confirm": (setup_save_confirm, act_up, "DATA > SAVE's \"Overwrite the file?\", the hand from NO to YES (MENU7's file menu)"),
    # Piece 2: the rows slide in and out (a window's rows: the game eases their place by its own steps per frame; the images between show it)
    "rows_abilities_in": (setup_at_command(2), act_button("circle"), "Battle Abilities' rows slide in", ROWS),
    "rows_abilities_out": (setup_into(2, 3, 120), act_button("cross"), "Battle Abilities' rows slide out", ROWS),
    "rows_items_in": (setup_at_command(3), act_button("circle"), "Items' rows slide in", ROWS),
    "rows_items_to_command": (setup_into(3, 4, 80), act_button("cross"), "command rows return after Items closes", ROWS),
    # Piece 3: a list scrolls (the game rewrites each row's text a place on at once; the images between slide it)
    "scroll_items_down": (setup_items_list(8), act_down, "the Items list scrolls down a row", {"box": None, "count": 90, "scroll": True}),
    "scroll_items_up": (setup_items_list(12, 5), act_up, "the Items list scrolls up a row", {"box": None, "count": 90, "scroll": True}),
    "scroll_items_last": (setup_items_list(11), act_down, "the Items list scrolls down onto its last page", {"box": None, "count": 90, "scroll": True}),
    "scroll_items_first": (setup_items_list(12, 10), act_up, "the Items list scrolls up onto its first page", {"box": None, "count": 90, "scroll": True}),
    # the field's command list itself (a claim of its own: the rows and the COMMAND title, whole, each a straight line between the game's frames)
    "rows_command_in": (lambda g: g.run(120), act_button("triangle", 120), "the command list's rows and title slide in", ROWS),
    "rows_command_out": (setup_command, act_button("cross", 120), "the command list's rows and title slide out", ROWS),
    "rows_options_in": (setup_at_command(7), act_button("circle"), "the Options list slides in", ROWS),
}


def play(out, card, hz, scene, wide=False, tag=None):
    """The scene's burst at the display's rate, its game-frame pictures and at rest (present_steps.scene_rates): (images, game-frame images,
    memory the same, the digest, end pictures, images at rest)."""
    setup, act = SCENES[scene][:2]
    count = (SCENES[scene][3] if len(SCENES[scene]) > 3 else {}).get("count", COUNT)
    if wide:
        os.environ["ROOD_WINDOW"] = "1600x900"
    else:
        os.environ.pop("ROOD_WINDOW", None)
    return PS.scene_rates(out, card, hz, tag or f"menu_{scene}{'w' if wide else ''}", prepare(scene, wide), act, count, rest=True)


def prepare(scene, wide):
    setup = SCENES[scene][0]

    def ready(g):
        if wide:
            g.call("settings", apply="aspect 16:9")
            g.call("graphics", widescreen=True)
        setup(g)
    return ready


TICK_COUNT = 200  # images of the scene on the display at twice the field rate (100 vsyncs: its whole move and the rest after it)


def digest(frame):
    return frame.tobytes()


def span(frames):
    """The images that differ from the one before: (first, last), the bounding box (x0, y0, x1, y1) of every changed pixel, the list of them."""
    first = last = None
    box = [10 ** 9, 10 ** 9, -1, -1]
    which = []
    for i in range(1, len(frames)):
        d = (frames[i] != frames[i - 1]).any(axis=2)
        if not d.any():
            continue
        ys, xs = np.nonzero(d)
        box = [min(box[0], xs.min()), min(box[1], ys.min()), max(box[2], xs.max()), max(box[3], ys.max())]
        first = i if first is None else first
        last = i
        which.append(i)
    return first, last, box, which


def save_pics(pics, scene, tag, frames, box=None, lo=None, hi=None):
    from PIL import Image
    d = pathlib.Path(pics) / scene / tag
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    for i, f in enumerate(frames):
        if lo is None or lo - 2 <= i <= hi + 2:
            Image.fromarray(f).save(d / f"{i:03d}.png")
    if box is not None and lo is not None:
        x0, y0, x1, y1 = box
        pad = 12
        x0, y0, x1, y1 = max(0, x0 - pad), max(0, y0 - pad), x1 + pad, y1 + pad
        picks = list(range(max(0, lo - 1), min(len(frames), hi + 2)))
        if len(picks) > 12:  # (a long slide: twelve of its images, evenly)
            picks = [picks[k * (len(picks) - 1) // 11] for k in range(12)]
        tiles = [Image.fromarray(frames[i][y0:y1, x0:x1]) for i in picks]
        if tiles:
            sheet = Image.new("RGB", (tiles[0].width * len(tiles), tiles[0].height))
            for k, t in enumerate(tiles):
                sheet.paste(t, (k * t.width, 0))
            if len(tiles) <= 8:
                sheet = sheet.resize((sheet.width * 2, sheet.height * 2), Image.NEAREST)
            sheet.save(d / "strip.png")


MOVE_GAP = 2  # images without a change inside a move (a slow tail's); a game frame is hz / 29.97 images (4.8 at 144 Hz)
WARM = 16  # red over blue (0..255): the hand is gold; the menus' bands, their light and their text are blue and white


def piece(moving, still, hand=False):
    """The piece's own change: the images where what `act` changed (the display-rate images against the same ones at rest) is not what it was
    on the image before by more than present_steps.THRESHOLD in a channel, in a patch larger than a game pixel. With `hand` (a scene whose
    piece is the pointing hand) only where nothing moves at rest (the images at rest: the 3D, whose lighting's smoothing over the images
    before is host history the lanes do not share, a blinking arrow, the hand's bob where it was; a list's rows move where its band pulses at
    rest, so rows and scrolls keep them), and a changed pixel the hand is not on
    (blue or white in the four images it is compared over: none warmer than WARM) is the rows' band (the light moving from the row the hand left
    to the one it reached; it also pulses a level or two an image, under the threshold) or the screen's text the move changes, kept apart. (first, last), the bounding box of the
    piece's pixels, the list of its images (as span's), the bounding box of the band's or None."""
    first = last = None
    box = [10 ** 9, 10 ** 9, -1, -1]
    band = [10 ** 9, 10 ** 9, -1, -1]
    which = []
    n = min(len(moving), len(still))
    speck = (moving[0].shape[0] / 240) ** 2  # a game pixel's area in image pixels
    resting = np.zeros(moving[0].shape[:2], bool)  # what moves at rest (the 3D, a blinking arrow, the hand's bob where it was)
    for i in range(1, n if hand else 1):
        resting |= (np.abs(still[i].astype(np.int16) - still[i - 1]) > PS.THRESHOLD).any(axis=2)
    prev = None
    for i in range(n):
        now = moving[i].astype(np.int16) - still[i]
        if prev is not None:
            d = (np.abs(now - prev) > PS.THRESHOLD).any(axis=2) & ~resting
            patches, count = ndimage.label(d, structure=np.ones((3, 3)))
            if count:
                sizes = ndimage.sum(d, patches, range(1, count + 1))
                d = np.isin(patches, 1 + np.nonzero(sizes > speck)[0])
            warm = np.zeros_like(d)
            for f in (moving[i], moving[i - 1], still[i], still[i - 1]):
                warm |= f[..., 0].astype(np.int16) - f[..., 2] > WARM
            cool = d & ~warm if hand else np.zeros_like(d)
            if cool.any():
                ys, xs = np.nonzero(cool)
                band = [min(band[0], xs.min()), min(band[1], ys.min()), max(band[2], xs.max()), max(band[3], ys.max())]
            d &= ~cool
            if d.any():
                ys, xs = np.nonzero(d)
                box = [min(box[0], xs.min()), min(box[1], ys.min()), max(box[2], xs.max()), max(box[3], ys.max())]
                first = i if first is None else first
                last = i
                which.append(i)
        prev = now
    return first, last, box, which, (band if band[2] >= 0 else None)


def run_scene(scene, out, card, hz, pics, wide=False):
    label = scene + (" (16:9)" if wide else " (4:3)")
    moving, game, same_memory, state, _, still = play(out, card, hz, scene, wide=wide)
    n = min(len(moving), len(still))
    check(n >= 40 and len(game) >= 20, f"{label}: the bursts gave their images ({len(moving)}, at rest {len(still)}, the game's {len(game)})")
    check(same_memory, f"{label}: the game's memory is the same, vsync by vsync, with and without drawing at the display's rate ({state.get('ticks')} ticks)")
    PS.check_ticks(check, label, out, card, f"menu_{scene}{'w' if wide else ''}", prepare(scene, wide), SCENES[scene][1], TICK_COUNT)
    # (the hand's bob, a band's light and the 3D move at rest too: the piece is what the input changed, the images against the same ones at rest)
    limit = (SCENES[scene][3] if len(SCENES[scene]) > 3 else {}).get("box", 64)
    lo, hi, box, which, band = piece(moving, still, hand=bool(limit))
    check(len(which) >= 2, f"{label}: the piece moves ({len(which)} images change)")
    if len(which) < 2:
        return
    h, w, _ = moving[0].shape
    gp = 240.0 / h  # game pixels per view pixel
    bw, bh = (box[2] - box[0] + 1) * gp, (box[3] - box[1] + 1) * gp
    print(f"  the piece changes on {len(which)} images ({lo}..{hi}) inside a box of {bw:.0f} x {bh:.0f} game pixels; the rest (the rows' band, "
          f"a screen's text the move changes) in {'none' if not band else f'{(band[2] - band[0] + 1) * gp:.0f} x {(band[3] - band[1] + 1) * gp:.0f}'}",
          flush=True)
    if limit:
        check(bw <= limit and bh <= limit, f"{label}: only the piece's path changes ({bw:.0f} x {bh:.0f} game pixels, at most {limit} x {limit})")
    # (a hand's move: from the first change on while no more than MOVE_GAP images go by unchanged; after it the hand's bob, a game pixel a
    # game frame on the whole-pixel grid, changes once a game frame and is no part of the move. Rows: the first change to the last. A list's
    # scroll is one game step (the game rewrites the rows' text a place on at once): the images slide it from the first change to the game
    # frame whose picture shows the rows at their new place, the game-frame pictures' first change in the piece's box after it. After that
    # what moves at rest (the hand's bob, the list's arrows, the 3D) sits over other rows than at rest and does not cancel against the images
    # at rest: no part of the scroll)
    frame_images = hz / (PS.FIELD_HZ / 2)
    x0, y0, x1, y1 = box
    _, _, _, game_which = span([f[y0:y1 + 1, x0:x1 + 1] for f in game])
    if (SCENES[scene][3] if len(SCENES[scene]) > 3 else {}).get("scroll"):
        after = [i for i in game_which if i > lo]
        if not check(bool(after), f"{label}: the game-frame pictures show the list at its new place after the images start changing ({lo})"):
            return
        end = after[0]
        print(f"  the game-frame pictures show the list's new place on image {end}: the scroll runs {lo}..{end}", flush=True)
        move = [i for i in which if lo <= i <= end]
        pairs = end - lo + 1
    else:
        move = [lo]
        for i in which[1:]:
            if limit and i - move[-1] > MOVE_GAP + 1:
                break
            move.append(i)
        pairs = move[-1] - lo + 1
    moving_changes = len(move)
    print(f"  the move ({lo}..{lo + pairs - 1}: {pairs} image pairs) changes on {moving_changes}; in the piece's box the game-frame pictures "
          f"change {len(game_which)} times", flush=True)
    check(pairs >= frame_images - 1, f"{label}: the move goes on over the images of a game frame ({pairs} images, a game frame is "
                                     f"{frame_images:.1f})")
    # (a row's slow tail, a pixel or less a game frame, shows the same picture on some images: 0.75; the hand's glide and a long slide change on all)
    check(moving_changes >= 0.75 * pairs, f"{label}: the piece changes on most images while it moves (the display's rate)")
    check(len(game_which) <= 0.6 * (game_which[-1] - game_which[0] + 1) + 1 if game_which else True,
          f"{label}: the game-frame pictures change only at the game's frames (on {len(game_which)} fields)")
    if pics:
        save_pics(pics, scene + ("_wide" if wide else ""), "display", moving, box, lo, hi)
        save_pics(pics, scene + ("_wide" if wide else ""), "game", game)


# ---- the gaps inside a string stay while it moves (ui_text: a string is laid out as one run; each image's glyph places come from the RPC text_glyphs) ----
GLYPH_SCENES = ("rows_options_in", "rows_abilities_out")  # rows slide in, rows slide out
GLYPH_SETUPS = (("2", "1760x1216", "ui_text font;widescreen 1"), ("0", "1760x1216", "ui_text font;widescreen 1"),
                ("2", "1280x960", "ui_text font"), ("0", "1280x960", "ui_text font"),
                ("2", "1760x1216", "ui_text font;widescreen 1;ui_text_overlay off"))  # (render_thread, window, settings; the last: the text drawn into the target)
STRING_BREAK = 60.0  # pixels (target or window): a glyph further from the one before is another string
SAME = 0.01  # target pixels: two gaps this close are the same


def glyph_log(card, hz, scene, thread, window, settings):
    """The glyph places (target pixels) of every laid-out string drawn while `scene` plays: [(call, vsync, piece, x, y)] of the shown layout."""
    keep = {k: os.environ.get(k) for k in ("PRESENT_STEPS_SETTINGS", "ROOD_WINDOW", "ROOD_SCALE")}
    os.environ["PRESENT_STEPS_SETTINGS"] = f"render_thread {thread};{settings}"
    os.environ["ROOD_WINDOW"] = window
    os.environ["ROOD_SCALE"] = "4"
    try:
        setup, act = SCENES[scene][:2]
        r = PS.Run(pathlib.Path("pc/build/menu_present").resolve(), card, hz, True, tag=f"glyphs_{scene}_{thread}_{window}")
        try:
            g = r.g
            setup(g)
            g.call("text_glyphs", start=True)
            PS.burst(g, "glyphs", SCENES[scene][3]["count"], lambda: act(g), r.dir)
            g.call("text_glyphs", start=False)
            records, offset = [], 0
            while True:
                page = g.call("text_glyphs", offset=offset, limit=2000)
                records += page["glyphs"]
                if page["done"]:
                    break
                offset = page["next_offset"]
            return records
        finally:
            r.close()
    finally:
        for k, v in keep.items():
            os.environ.pop(k, None) if v is None else os.environ.__setitem__(k, v)


def string_gaps(records):
    """{(path, row): {(letters, gaps): images}}: the strings of the log (a chain of glyphs on one row of one image, none further than STRING_BREAK from
    the one before; one drawn into the target (path 0) or held for the window (path 1)), with their letters, the distances between their glyphs' left
    edges (None for a glyph off the grid's whole pixels) and how many images drew them."""
    quads = {}
    for call, vsync, layout, piece, image, x, y, path, ident in records:
        q = quads.setdefault((path, call, ident, piece), [x, y, image])
        q[0] = min(q[0], x)
    chains = {}
    for (path, call, ident, piece), (x, y, image) in sorted(quads.items(), key=lambda kv: (kv[0][:2], round(kv[1][1] / 2), kv[1][0])):  # (the pieces come in any order: by row, left to right)
        chain = chains.setdefault((path, call), [])
        if chain and abs(chain[-1][-1][2] - y) < 0.5 and 0 < x - chain[-1][-1][1] <= STRING_BREAK:
            chain[-1].append((piece, x, y, image))
        else:
            chain.append([(piece, x, y, image)])
    seen = {}
    for (path, call), chain in chains.items():
        for string in chain:
            if len(string) < 3:
                continue
            letters = tuple(g[3] for g in string)
            whole = all(abs(g[1] - round(g[1])) <= SAME for g in string)  # (every glyph on a whole pixel of the grid it is drawn on)
            gaps = tuple(round(b[1] - a[1], 2) for a, b in zip(string, string[1:])) if whole else None
            row = seen.setdefault((path, round(string[0][2] / 2)), {})
            row[(letters, gaps)] = row.get((letters, gaps), 0) + 1
    return seen


def changing(seen):
    """The strings (path, row, letters) whose glyphs are not at the same distances on every image: two sightings of one string (a row sliding in or out
    shows the first glyphs of it only, so one's letters may begin the other's) with gaps that differ by more than SAME, or a glyph off the grid's pixels."""
    bad = set()
    for (path, row), sightings in seen.items():
        for (la, ga), (lb, gb) in ((a, b) for a in sightings for b in sightings):
            if ga is None:
                bad.add((path, row, la))
            elif gb is not None and la != lb and lb[:len(la)] == la or (la == lb and ga != gb and gb is not None):
                if max([abs(x - y) for x, y in zip(ga, gb)] or [0]) > SAME:
                    bad.add((path, row, la)), bad.add((path, row, lb))
    return bad


def check_glyph_gaps(card, hz):
    for scene in GLYPH_SCENES:
        for thread, window, settings in GLYPH_SETUPS:
            label = f"{scene}, render_thread {thread}, {window}"
            seen = string_gaps(glyph_log(card, hz, scene, thread, window, settings))
            strings = {(path, row, letters) for (path, row), sightings in seen.items() for letters, _ in sightings}
            drawn = sum(n for sightings in seen.values() for n in sightings.values())
            bad = changing(seen)
            paths = sorted({path for path, _, _ in strings})
            print(f"  {label}: {len(strings)} strings (drawn {'into the target' if paths == [0] else 'for the window' if paths == [1] else 'both ways'}), "
                  f"seen {drawn} times, {len(bad)} with gaps that change", flush=True)
            check(len(strings) >= 10 and drawn >= 200, f"{label}: the slide's strings were found ({len(strings)}, seen {drawn} times)")
            check(not bad, f"{label}: the gaps between a string's glyphs are the same on every image while it moves ({len(bad)} of {len(strings)} strings change)")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--pics", help="keep the images here")
    parser.add_argument("--hz", type=float, default=144.0)
    parser.add_argument("--scenes", default=",".join(SCENES))
    parser.add_argument("--wide", action="store_true", help="also 16:9")
    parser.add_argument("--glyph-gaps", action="store_true", help="only the check of the gaps between glyphs while rows slide")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else pathlib.Path("pc/build/menu_present")).resolve() / "menu_present"
    out.mkdir(parents=True, exist_ok=True)
    if args.glyph_gaps:
        check_glyph_gaps(args.card, args.hz)
        print("FAIL" if failures else "PASS", flush=True)
        return 1 if failures else 0
    for scene in args.scenes.split(","):
        run_scene(scene, out, args.card, args.hz, args.pics)
        if args.wide:
            run_scene(scene, out, args.card, args.hz, args.pics, wide=True)
    if args.scenes == ",".join(SCENES):
        check_glyph_gaps(args.card, args.hz)
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
