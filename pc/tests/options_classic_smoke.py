#!/usr/bin/env python3
"""The Option pages in the game's own Option screen (classic look:
pc/src/ui/classic_options.c, MENU8's ROOD_PC hooks; plan
pc/docs/plans/2026-10-18-lua-m1-options.md C1, E1, E2), driven by the pad
(RPC press) and read back through RPC options.

    python3 pc/tests/options_classic_smoke.py [--card CARD] [--out DIR] [--update]

From a copy of the card (skipped without one), the save room, the classic
menus, ROOD_SETTINGS on a fresh file and the fixture plugin test.menu (a page
of its own: a header, a help line, settings it defines, an action):
  - Option: the nine vanilla rows, then the page model's entries in order
    (Gameplay ... Controls, then Tweaks); the core pages' labels all fit their
    column (none cut)
  - Display: rows = rood.menu.rows(id, "classic") in order; the info line is
    the focused row's help (with the preview's hint after it), set as the
    game's own descriptions are (two lines of up to 270 pixels with its
    newline: Filter's in one box; one of three boxes, found among all
    pages', a box of two lines at a time); Right on Filter changes it live and Cross saves
    it (settings.cfg) on the way back; the list's cursor is back on Display
    (an entry past the nine: cursor memory)
  - Display's information box (the INFORMATION header and the text under it) is laid out in the real UI viewport, in 4:3 and in
    16:9 (one more shape: bars above and below): the header's ink starts info_box_inset game pixels from the view's left edge, the
    text info_box_inset + info_box_body_indent (a game pixel is the view's height / 240), the band black across the whole view
  - Scaling: Circle opens the game's flyout on the current choice, Down +
    Circle picks the next one (live), Cross in a flyout changes nothing
  - Controls > Bindings: the link opens the sub-page (depth 1), Cross comes
    back to Controls on the link
  - Tweaks (the fixture): the header is skipped (focus on Fast), Circle flips
    Fast (rood.settings), the action runs (the plugin's counter), the help
    line shows; editing the plugin's main.lua while the page is open reloads
    it: the new row shows, the focus stays
  - Graphics > Glowing surfaces offers a preview ("Hold SQUARE: preview." in
    its help): Square held hides the menu's rows (the live 3D view), Right
    changes the value live meanwhile, release brings the menu back exactly,
    the field does not move; and the game's own dim of the room (it scales the
    room's palettes down while a menu is open) fades out over ui_preview_fade
    seconds (the field's brightness matches the one in play: the palettes
    back, the picture's middle band within a few percent; 0 seconds: at once)
    and back in on release
  - Triangle on a page closes the menu
  - the game's own options (vs_main_settings) and the card are byte for byte
    what they were
Goldens (--update writes them; compared when present, else noted): the
Display page at rest, original glyphs and ui_text font, cropped to the menu
rows, in pc/build/golden/<renderer>/ (game imagery: never committed).
Waits are on conditions (RPC options screen + ready), never vsync counts."""
import argparse
import json
import os
import pathlib
import shutil
import sys
import tempfile

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy, save_digest  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from test_saves import default_save  # noqa: E402
from menu_nav import top_command  # noqa: E402

OPTION_COMMAND = 7  # the top level's Option row (currentMenu 8: MENU8)
VANILLA_ROWS = 9
FIXTURE = ROOT / "pc/tests/lua/plugins/test.menu"
CORE_PAGES = ["rood.options/gameplay", "rood.options/display", "rood.options/graphics", "rood.options/audio",
              "rood.options/interface", "rood.options/controls"]
GOLDEN = ROOT / "pc/build/golden"
PEEK_HINT = "Hold SQUARE: preview."  # (option_peek.c pc_option_peek_hint)
CROP = (180, 140, 960, 560)  # the page's rows at 960 x 720 (PS1 x 60..320, y 46..186)


class Timeout(Exception):
    pass


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    parser.add_argument("--update", action="store_true", help="write the golden images")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "options_classic"
    out.mkdir(parents=True, exist_ok=True)
    work = pathlib.Path(tempfile.mkdtemp(prefix="options-", dir=out))
    card = work / "saves"
    save_copy(args.card, card)
    settings = work / "settings.cfg"
    plugins = work / "plugins"
    shutil.copytree(FIXTURE, plugins / "test.menu")
    (work / "lights").mkdir()
    env = {"ROOD_WINDOW": "960x720", "ROOD_SETTINGS": str(settings), "ROOD_LIGHTS": str(work / "lights"),
           "ROOD_GI": "0", "ROOD_PLUGINS": str(plugins), "ROOD_PLUGIN_DATA": str(work / "plugin-data")}
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    card_before = save_digest(card)
    game = launch_at("save_room", card=card, log=out / "game.log", extra_env=env)
    try:
        game.call("ui_menu", modern=False)  # the game's own menus
        game.run(120)
        play_image = capture(game, out / "play")[1]  # (the field in play, before any menu)
        play_clut = room_palette(game)

        def opt():
            return game.call("options")["classic"]

        def wait(screen, limit=900):
            for _ in range(limit):
                o = opt()
                if o["screen"] == screen and o["ready"]:
                    return o
                game.run(1)
            raise Timeout(f"options screen {screen}: {json.dumps(opt())[:300]}")

        def press(button):
            game.press(button, vsyncs=2, settle=2)

        def list_to(index):
            for _ in range(40):
                if wait("list")["list_focus"] == index:
                    return
                press("down")
            raise Timeout(f"Option list entry {index}")

        def page_to(row_id):
            for _ in range(80):
                o = wait("page")
                if o["focus_id"] == row_id:
                    return o
                press("down")
            raise Timeout(f"row {row_id}")

        def row(o, row_id):
            return next(r for r in o["rows"] if r["id"] == row_id)

        def row_help(row_id):
            return lua(f'for _, r in ipairs(rood.menu.rows("rood.options/display", "classic")) do '
                       f'if r.id == "{row_id}" then return r.help end end')[0]

        def shown_help(o, row_id):  # the help the information box shows: a row with a preview says how after it
            text = row_help(row_id)
            return text + (" " + PEEK_HINT if row(o, row_id).get("preview") else "")

        def lua(code):
            r = game.lua(code)
            if not r.get("ok", True) and r.get("error"):
                raise RuntimeError(r["error"])
            return r["results"]

        game_options = game.data("vs_main_settings", 32)

        # ---- the Option list ----
        game.press("triangle", vsyncs=3, settle=30)
        top_command(game, OPTION_COMMAND)
        press("circle")
        o = wait("list")
        entries = o["entries"]
        check(entries[:6] == CORE_PAGES and "test.menu/tweaks" in entries,
              f"Option entries after the nine rows: the core pages, then the plugin's ({entries})")
        check(not [c for c in o["cut"] if c], f"no label cut in the classic column ({o['cut']})")
        display = VANILLA_ROWS + entries.index("rood.options/display")

        # ---- the pages' labels with the modern font: every space the game left stays a space (a long word used to eat it:
        # WEAPONQUICK SLOTS, DOWNSAMPLEFILTER, SEE-THROUGHWALLS) and the words are whole, on every core page, each row ----
        from ui_text_smoke import LETTER_GAP, WORD_GAP, word_gaps
        game.call("settings", apply="ui_text font")
        for page in CORE_PAGES:
            list_to(VANILLA_ROWS + entries.index(page))
            press("circle")
            o = wait("page")
            worst_word, worst_space, pairs = 0.0, 1e9, 0
            for _ in range(len(o["rows"])):
                game.run(40)
                game.call("ui_text", lines=str(work / "lines.json"))
                lines = json.loads((work / "lines.json").read_text())["lines"]
                word, space, count = word_gaps([ln for ln in lines if ln["style"] == "menu"])
                worst_word, worst_space, pairs = max(worst_word, word), min(worst_space, space), pairs + count
                if o["focus_id"] == o["rows"][-1]["id"]:
                    break
                press("down")
                o = wait("page")
            check(pairs > 0 and worst_word <= LETTER_GAP and (worst_space == 1e9 or worst_space >= WORD_GAP),
                  f"{page}: the labels' words stay whole ({pairs} neighbours; widest gap in a word {worst_word:.2f}, "
                  f"narrowest space {worst_space if worst_space < 1e9 else 0:.2f} PS1 pixels)")
            press("cross")
            wait("list")
        game.call("settings", apply="ui_text original")

        # ---- Display ----
        list_to(display)
        press("circle")
        o = wait("page")
        classic_ids = lua('local t = {} for _, r in ipairs(rood.menu.rows("rood.options/display", "classic")) '
                          'do t[#t + 1] = r.id end return t')[0]
        check(o["page"] == "rood.options/display" and [r["id"] for r in o["rows"]] == classic_ids,
              f"Display: the page model's classic rows ({[r['id'] for r in o['rows']]})")
        check(o["info"] == row(o, o["focus_id"]).get("reason") or o["info"] == shown_help(o, o["focus_id"]),
              f"the information line is the focused row's help ({o['info']!r})")
        golden(game, out, args, check)
        info_layout(game, work, check, "4:3")
        aspect = str(game.call("settings", get="aspect")["line"])

        def reopen_page():  # (the page lays out again in the view it opens in)
            press("cross")
            wait("list")
            list_to(display)
            press("circle")
            wait("page")
            game.run(60)

        game.call("settings", apply="aspect 0")  # (fit: the 16:9 view in the window, square pixels)
        game.call("graphics", widescreen=True)
        reopen_page()
        info_layout(game, work, check, "16:9")
        game.call("graphics", widescreen=False)
        game.call("settings", apply=aspect)
        reopen_page()
        # the help set as the game's own descriptions are: up to two lines of up to 270 pixels, the game's newline
        o = page_to("filter")
        help_text = shown_help(o, "filter")
        check(o["info_boxes"] == 1 and 1 < len(o["info_lines"]) <= 2 and " ".join(o["info_lines"]) == help_text
              and all(len(line) <= 45 for line in o["info_lines"]),
              f"Filter's help (and the preview's hint) in one box of two lines, as the game's descriptions "
              f"({o['info_lines']})")
        before = row(o, "filter")["value"]
        press("right")
        o = wait("page")
        after = row(o, "filter")["value"]
        check(after != before and o["focus_id"] == "filter", f"Right on Filter: {before} -> {after}")
        filter_value = game.call("settings", get="filter")["line"]
        press("cross")
        o = wait("list")
        saved = settings.read_text() if settings.exists() else ""
        check(filter_value in saved.splitlines(), f"Cross: saved '{filter_value}'")
        check(o["list_focus"] == display, f"the list's cursor back on Display ({o['list_focus']} == {display})")

        # ---- a help longer than a box: boxes in turn, two lines each ----
        # The row is one whose help fills three boxes today, looked for on every page (a box holds up to 90 characters).
        boxes, long_row = {}, None
        for page in (e for e in entries if e.startswith("rood.options/")):
            helps = lua(f'local t = {{}} for _, r in ipairs(rood.menu.rows("{page}", "classic")) do '
                        f't[#t + 1] = r.id or "" t[#t + 1] = r.help or "" end return table.concat(t, "\\31")')[0].split("\x1f")
            helps = {i: h for i, h in zip(helps[::2], helps[1::2]) if i and 110 <= len(h) <= 270}
            if not helps:
                continue
            list_to(VANILLA_ROWS + entries.index(page))
            press("circle")
            o = wait("page")
            for row_id in sorted((r["id"] for r in o["rows"] if r["id"] in helps), key=lambda i: abs(len(helps[i]) - 190)):
                o = page_to(row_id)
                boxes[row_id] = o["info_boxes"]
                if o["info_boxes"] == 3:
                    long_row = row_id
                    break
            if long_row:
                break
            press("cross")
            wait("list")
        check(long_row, f"a row of the option pages has a help of three boxes ({boxes}); with none, the boxes in turn go untested")
        if long_row:
            lines = o["info_lines"]
            check(o["info_box"] == 0 and len(lines) == 2 and helps[long_row].startswith(" ".join(lines)),
                  f"{long_row}'s longer help: box 1 of {o['info_boxes']}, two lines ({lines})")
            press("cross")
            wait("list")
        list_to(display)

        # ---- Scaling: the flyout ----
        press("circle")
        o = page_to("aspect")
        current = row(o, "aspect")
        press("circle")
        wait("flyout")
        press("cross")  # back: nothing changes
        o = wait("page")
        check(row(o, "aspect")["value"] == current["value"] and o["focus_id"] == "aspect",
              f"Cross in the flyout: Scaling still {current['value']}")
        press("circle")
        wait("flyout")
        press("down")
        press("circle")
        o = wait("page")
        picked = row(o, "aspect")
        check(picked["index"] == (current["index"] + 1) % current["count"],
              f"flyout Down + Circle: Scaling {current['value']} -> {picked['value']}")
        check(game.call("settings", get="aspect")["line"] == f"aspect {picked['index']}",
              f"live: {game.call('settings', get='aspect')['line']}")
        press("cross")
        wait("list")

        # ---- Graphics: the preview (hold Square: the menu steps aside) ----
        list_to(VANILLA_ROWS + entries.index("rood.options/graphics"))
        press("circle")
        o = page_to("emissive")
        r = row(o, "emissive")
        check(r.get("preview") and o["info"].endswith("Hold SQUARE: preview."),
              f"Glowing surfaces offers a preview; its help says how ({o['info']!r})")
        player = game.state()["player"]
        game.run(60)  # (the page at rest: its rows' values are in)
        page_image = capture(game, out / "peek-page")[1]
        game.call("input", buttons=["square"], vsyncs=40)
        for _ in range(30):
            if opt()["peek"]:
                break
            game.run(1)
        game.run(2)  # (a present draws the readout)
        o = opt()
        peek_image = capture(game, out / "peek-on")[1]
        menu_font = next(st["font"] for st in game.call("ui_text")["styles"] if st["name"] == "menu")
        check(o.get("peek_font") == menu_font and menu_font.endswith(".ttf") and o.get("peek_size", 0) > 8,
              f"the readout is set in the page's row-label typography: the menu style's font {o.get('peek_font')!r} "
              f"(ui_text_menu_font {menu_font!r}), capitals {o.get('peek_size', 0):.1f} px")
        rows_area = np.abs(peek_image[60:560, 330:] - page_image[60:560, 330:]).max(axis=2)
        check(o["peek"] and o["screen"] == "page" and o["focus_id"] == "emissive"
              and float((rows_area > 40).mean()) > 0.2,
              f"Square held: the menu's rows step aside for the 3D view ({(rows_area > 40).mean() * 100:.0f}% "
              f"of their area changed; peek {o['peek']})")
        before = r["value"]
        game.call("input", buttons=["square", "right"], vsyncs=4)
        game.run(6)
        o = opt()
        during = row(o, "emissive")["value"]
        check(o["peek"] and during != before and game.call("settings", get="emissive")["line"].split()[-1]
              != before, f"Right during the preview changes the value live ({before} -> {during})")
        game.call("input", buttons=["square", "left"], vsyncs=4)
        game.run(6)
        for _ in range(120):  # the hold ends: Square let go
            if not opt()["peek"]:
                break
            game.run(2)
        o = wait("page")
        for _ in range(60):  # (the room's dim fading back in takes its 0.2 s)
            if (opt().get("peek_level") or 0) <= 0:
                break
            game.run(2)
        back_image = capture(game, out / "peek-off")[1]
        check(not o["peek"] and row(o, "emissive")["value"] == before
              and float(np.abs(back_image[:570] - page_image[:570]).mean()) < 1.0,  # (above the information box: its text scrolls with time)
              f"released: the menu exactly as before (mean difference "
              f"{np.abs(back_image[:570] - page_image[:570]).mean():.2f}, {row(o, 'emissive')['value']})")
        check(game.state()["player"] == player, "the field did not move during the preview (the menu holds it)")
        # ---- the preview shows the field as in play: the room's own menu dim fades out and back ----
        menu_clut = room_palette(game)
        check(menu_clut < 0.8 * play_clut,
              f"the game dims the room's palettes while the menu is open ({menu_clut / play_clut:.2f} of the field in play)")

        def level():
            v = opt().get("peek_level")
            return -1.0 if v is None else float(v)

        game.call("input", buttons=["square"], vsyncs=70)
        rise = []
        for _ in range(14):
            game.run(2)
            rise.append(level())
        check(rise[0] < 0.6 and all(b >= a for a, b in zip(rise, rise[1:])) and rise[-1] >= 0.999 and 0 < rise[3] < 1,
              f"Square held: the dim fades out over about 0.2 s (levels every 2 vsyncs {[round(v, 2) for v in rise]})")
        held_clut = room_palette(game)
        peek_play = capture(game, out / "peek-play")[1]
        H, W = play_image.shape[:2]
        band = (slice(int(H * 0.22), int(H * 0.62)), slice(int(W * 0.05), int(W * 0.95)))  # (the HUD and the readout lie outside)
        ratio = float(peek_play[band].mean() / play_image[band].mean())
        check(held_clut > 0.97 * play_clut and abs(ratio - 1.0) < 0.08,
              f"held: the room's palettes back ({held_clut / play_clut:.3f} of the field in play) and the picture as bright as in "
              f"play (the middle band {ratio:.3f} of it, mean difference "
              f"{float(np.abs(peek_play[band] - play_image[band]).mean()):.2f})")
        fall = []
        for _ in range(60):  # the hold ends
            game.run(2)
            fall.append(level())
            if len(fall) > 8 and not opt()["peek"] and fall[-1] <= 0.0:
                break
        check(fall[-1] <= 0.0 and any(0.05 < v < 0.95 for v in fall),
              f"released: the dim fades back in ({[round(v, 2) for v in fall if v > 0][:10]} ...)")
        check(room_palette(game) < 0.8 * play_clut, "released: the room's palettes dimmed again, as the menu has them")
        default_fade = float(game.call("settings", get="ui_preview_fade")["line"].split()[-1])
        game.call("settings", apply="ui_preview_fade 0")
        game.call("input", buttons=["square"], vsyncs=20)
        game.run(4)
        check(level() >= 0.999 and room_palette(game) > 0.97 * play_clut,
              f"ui_preview_fade 0: the dim is out at once (level {level()})")
        game.run(40)
        game.call("settings", apply="ui_preview_fade 0.2")
        check(abs(default_fade - 0.2) < 1e-6, f"ui_preview_fade is a setting, 0.2 s by default ({default_fade})")
        o = wait("page")
        press("cross")
        wait("list")

        # ---- Controls > Bindings ----
        list_to(VANILLA_ROWS + entries.index("rood.options/controls"))
        press("circle")
        page_to("rood.options/bindings")
        press("circle")
        o = wait("page")
        check(o["page"] == "rood.options/bindings" and o["depth"] == 1 and o["focus_id"] == "bind_circle",
              f"the Bindings link: its page, a level down ({o['page']}, depth {o['depth']}, {o['focus_id']})")
        press("cross")
        o = wait("page")
        check(o["page"] == "rood.options/controls" and o["depth"] == 0 and o["focus_id"] == "rood.options/bindings",
              f"Cross: back on Controls' link ({o['page']}, {o['focus_id']})")
        press("cross")
        wait("list")

        # ---- the fixture's page ----
        list_to(VANILLA_ROWS + entries.index("test.menu/tweaks"))
        press("circle")
        o = wait("page")
        check(o["rows"][0]["kind"] == "header" and o["focus_id"] == "plugin:test.menu/fast",
              f"Tweaks: the header skipped, focus on Fast ({o['focus_id']})")
        # a note is a row the cursor reaches, its text whole in the information box (it was a dim line over
        # nothing, cut with ".." and never read in full)
        note = next(r for r in o["rows"] if r["kind"] == "note")
        page_to(note["id"])
        check(opt()["info"] == "Changes apply at once.",
              f"a note row: the cursor reaches it, the information box reads it whole ({opt()['info']!r})")
        check(note["enabled"], f"a note row is drawn lit, not as the disabled colour ({note})")
        page_to("plugin:test.menu/fast")
        fast = row(o, "plugin:test.menu/fast")["value"]
        press("circle")
        o = wait("page")
        flipped = row(o, "plugin:test.menu/fast")["value"]
        check({fast, flipped} == {"On", "Off"}, f"Circle on Fast flips it ({fast} -> {flipped})")
        page_to("test.menu/clear")
        press("circle")
        wait("page")
        check(game.lua("return cleared", plugin="test.menu")["results"] == [1], "Circle on Clear runs the action")
        check(opt()["info"] == "Counts.", f"its help in the information box ({opt()['info']!r})")
        page_to("plugin:test.menu/fast")
        main_lua = plugins / "test.menu/main.lua"
        main_lua.write_text(main_lua.read_text().replace(
            '  "view_aspect",', '  "view_aspect",\n  { define = "extra", kind = "toggle", default = true, label = "Extra" },'))
        for _ in range(600):
            o = opt()
            if any(r["id"] == "plugin:test.menu/extra" for r in o["rows"]) and o["screen"] == "page":
                break
            game.run(2)
        check(any(r["id"] == "plugin:test.menu/extra" for r in o["rows"]) and o["focus_id"] == "plugin:test.menu/fast",
              f"hot reload with the page open: the new row shows, the focus stays ({o['focus_id']})")

        # ---- Triangle closes ----
        press("triangle")
        for _ in range(300):
            if opt()["screen"] == "none":
                break
            game.run(1)
        check(opt()["screen"] == "none", "Triangle on a page closes the menu")
        game.run(30)
        check(game.data("vs_main_settings", 32) == game_options,
              "the game's own options (vs_main_settings) unchanged")
    except Timeout as e:
        check(False, f"timed out: {e}")
    finally:
        game.close()
    check(save_digest(card) == card_before, "the saves' copy byte for byte as before")
    if not args.out:
        shutil.rmtree(work, ignore_errors=True)
    print("PASS" if not failures else f"FAIL: {len(failures)} check(s)")
    return 1 if failures else 0


def info_layout(game, work, check, shape):
    """The Display page's information box in the real viewport: the header and the text at the view's left edge plus the look's
    numbers (settings info_box_*), the band black across the view's bottom rows and sides."""
    game.run(20)
    path = work / f"info-{shape.replace(':', 'x')}.ppm"
    image = np.asarray(Image.open(game.present_screenshot(str(path))).convert("RGB")).astype(int)
    path.unlink()
    window = game.call("ui_text")["overlay"]
    scale = image.shape[1] / 960.0
    vx, vy, vw, vh = (int(round(v * scale)) for v in window["view"])
    check(abs(vw / vh - (16 / 9 if shape == "16:9" else 4 / 3)) < 0.03, f"{shape}: the viewport is {vw}x{vh} at {vx},{vy}")
    unit = vh / 240.0  # (a game pixel)
    look = {k: float(str(game.call("settings", get=k)["line"]).split()[-1]) for k in ("info_box_inset", "info_box_body_indent")}

    def ink(rows, floor=110):
        part = image[vy + int(rows[0] * unit):vy + int(rows[1] * unit), vx:vx + int(0.25 * vw)]
        cols = np.nonzero((part.min(axis=2) > floor).any(axis=0))[0]
        return None if not len(cols) else cols.min() / unit

    header, text = ink((190, 203)), ink((206, 222))
    check(header is not None and abs(header - look["info_box_inset"]) <= 2.0,
          f"{shape}: the INFORMATION header's ink starts {header if header is None else round(header, 2)} game pixels from the view's left edge "
          f"(info_box_inset {look['info_box_inset']})")
    want = look["info_box_inset"] + look["info_box_body_indent"]
    check(text is not None and abs(text - want) <= 2.5,
          f"{shape}: the information text starts {text if text is None else round(text, 2)} game pixels from the view's left edge ({want})")
    bottom = image[vy + vh - max(2, int(2 * unit)):vy + vh, vx:vx + vw]
    side = image[vy + int(224 * unit):vy + vh, vx + vw - int(3 * unit):vx + vw]
    check(float(max(bottom.max(), side.max())) <= 6, f"{shape}: the band is black across the view's last rows and right side "
          f"(max {float(max(bottom.max(), side.max())):.0f})")


def room_palette(game):
    """The sum of the room's three palettes (VRAM x 768..1023, y 224..226) as the renderer holds them: the game's dim of the room
    (a menu open) scales them down."""
    import struct
    words = struct.unpack("<768H", bytes.fromhex(game.call("texmem", x=768, y=224, w=256, h=3)["hex"]))
    return float(sum((w & 31) + (w >> 5 & 31) + (w >> 10 & 31) for w in words))


def capture(game, path):
    """The presented window image (RGB), taken twice: the page at rest is the same frame."""
    images = []
    for k in range(2):
        game.run(4)
        p = path.with_name(f"{path.stem}-{k}.png")
        game.present_screenshot(p)
        images.append(np.asarray(Image.open(p).convert("RGB")).astype(np.int16))
        p.unlink()
    return images


def golden(game, out, args, check):
    """The Display page at rest with original glyphs and with ui_text font: compared with (or, --update,
    written to) pc/build/golden/<renderer>/options-display-<text>.png, cropped to the rows."""
    renderer = os.environ.get("ROOD_RENDERER") or "vulkan"
    folder = GOLDEN / renderer
    for text in ("original", "font"):
        game.call("graphics", ui_text=text)
        name = f"options-display-{text}"
        a, b = capture(game, out / name)
        x0, y0, x1, y1 = CROP
        a, b = a[y0:y1, x0:x1], b[y0:y1, x0:x1]
        if np.abs(a - b).mean() > 0.5:
            print(f"note: {name}: the page is not at rest between two frames: no golden comparison")
            continue
        ref = folder / f"{name}.png"
        if args.update:
            folder.mkdir(parents=True, exist_ok=True)
            Image.fromarray(a.astype(np.uint8)).save(ref)
            print(f"note: wrote {ref}")
            continue
        if not ref.exists():
            print(f"note: no golden {ref} (run with --update to write it)")
            continue
        expect = np.asarray(Image.open(ref).convert("RGB")).astype(np.int16)
        diff = np.abs(a - expect)
        mean, share = float(diff.mean()), float((diff.max(axis=2) > 32).mean())
        ok = expect.shape == a.shape and mean <= 1.0 and share <= 0.004
        if not ok:
            Image.fromarray(a.astype(np.uint8)).save(out / f"{name}-actual.png")
        check(ok, f"golden {name}: mean {mean:.2f}, {share * 100:.2f}% pixels apart")
    game.call("graphics", ui_text="original")


if __name__ == "__main__":
    sys.exit(main())
