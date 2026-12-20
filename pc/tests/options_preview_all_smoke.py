#!/usr/bin/env python3
"""Every Option page's rows offer the preview (hold Square: the menu steps aside for the live game; option_peek.h),
in the game's own Option screen (classic look: pc/src/ui/classic_options.c), driven by the pad (RPC input / press) and
read back through RPC options.

    python3 pc/tests/options_preview_all_smoke.py [--card CARD] [--out DIR]

From a copy of the card (skipped without one), the save room, the classic menus, ROOD_SETTINGS on a fresh file and
the fixture plugin test.menu (a page of its own with settings it defines: a provider's rows):
  - every entry of the Option list is walked (the core pages, Bindings under Controls, Plugins, the fixture's
    Tweaks); on each, every choice, toggle and slider offers the preview except the few the settings catalog opts
    out (OPT_OUT: their change shows only in the menus, which the preview hides, or from the next start) and a risky
    display change ("Keep these settings?" needs the menu); no action, binding, read-out, link, header or note does
  - for a sample of each page's rows (the first enabled one of each kind: choice, toggle, slider), Square held: the
    peek is on, the readout is set in a TrueType font (the UI typography, never the dev tools' monospace), and the
    menu's pixels are gone from the picture (of the pixels where the page differs from the field in play, at most a
    few still differ once the room's menu dim has faded out; the readout's band at the bottom left out); then Right
    (Left on a slider at its top) while held changes the value at once: the row and the setting itself (RPC
    settings for a catalog key), the peek still on; the other way while held applies at once too and puts it back (a
    value no step reaches, Lighting preset's Custom, put back through RPC settings); released, the page is back
  - the HUD: an Interface row (pc_ui_setting_row.hud) keeps it drawn during its preview (its pixels, found where
    the field in play differs from the first preview that hides it, and the menu screen shows as in play) while every
    menu pixel goes (where the page differs from that bare preview, the HUD's pixels left out, no pixel of the
    preview still shows the menu's colour); any other
    row's preview hides it; Text (Modern fonts / Original glyphs) changed while held changes the HUD's pixels
  - the same for the HUD row in battle mode with the weapon drawn (Options opened from its Triangle menu)
  - a row that offers none (a binding): Square held changes nothing, the page stays
--out keeps the pictures of each sample (game imagery: keep it out of git)."""
import argparse
import json
import pathlib
import shutil
import sys
import tempfile

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from card_fixtures import default_save  # noqa: E402
from menu_nav import top_command  # noqa: E402

OPTION_COMMAND = 7  # the top level's Option row (currentMenu 8: MENU8)
VANILLA_ROWS = 9
FIXTURE = ROOT / "pc/tests/lua/plugins/test.menu"
VALUE_KINDS = ("choice", "toggle", "slider")
# The rows ui_settings.cpp opts out (nopeek): their change shows only in the menus, or from the next start.
OPT_OUT = {"ui_menus", "ui_container_split", "list_page_step", "ui_menu_opacity", "ui_text_min", "ui_menu_tint",
           "ui_menu_tint_r", "ui_menu_tint_g", "ui_menu_tint_b", "skip_intro"}
# A sample row the test does not change: switching a plugin off unloads it (and its pages) under the test.
NO_CHANGE_PREFIX = ("plugin:rood.options/on_",)
HUD_ROW = "ui_text"  # an Interface row whose change shows in the HUD's gauges (their digits' font)
GONE = 40       # a channel difference that is the menu's, not noise
LEFT_OVER = 0.03  # at most this share of the menu's pixels still differs from the field in play while previewing
MENU_LEFT_OVER = 0.005  # a HUD row's preview: of the menu's pixels, at most this share still shows the menu
SAME = 24  # a pixel's channels within this of another picture's: the same colour


class Timeout(Exception):
    pass


def picture(game, path):
    game.run(4)
    game.present_screenshot(path)
    image = np.asarray(Image.open(path).convert("RGB")).astype(np.int16)
    return image


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "options_preview_all"
    out.mkdir(parents=True, exist_ok=True)
    work = pathlib.Path(tempfile.mkdtemp(prefix="preview-", dir=out))
    card = work / "card1.mcd"
    shutil.copyfile(args.card, card)
    plugins = work / "plugins"
    shutil.copytree(FIXTURE, plugins / "test.menu")
    (work / "lights").mkdir()
    env = {"ROOD_WINDOW": "960x720", "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_LIGHTS": str(work / "lights"),
           "ROOD_GI": "0", "ROOD_PLUGINS": str(plugins), "ROOD_PLUGIN_DATA": str(work / "plugin-data")}
    failures = []
    shots = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    def shot(name):
        path = (pathlib.Path(args.out) if args.out else work) / f"{name}.png"
        shots.append(path)
        return path

    game = launch_at("save_room", card=card, log=out / "game.log", extra_env=env)
    try:
        game.call("ui_menu", modern=False)  # the game's own menus
        game.run(120)
        # A pass: the field in play before its menu opens; the HUD's pixels (where it differs from the pass's first
        # preview that hides the HUD) and that preview (the field without menu or HUD)
        ctx = {"tag": "field", "play": picture(game, shot("play")), "hud": {}}
        H = ctx["play"].shape[0]

        def opt():
            return game.call("options")["classic"]

        def wait(screen, limit=900):
            for _ in range(limit):
                o = opt()
                if o["screen"] == screen and o["ready"]:
                    return o
                game.run(1)
            raise Timeout(f"options screen {screen}: {json.dumps(opt())[:300]}")

        def wait_for(cond, what, limit=120):
            for _ in range(limit):
                o = opt()
                if cond(o):
                    return o
                game.run(1)
            raise Timeout(f"{what}: {json.dumps(opt())[:300]}")

        def press(button):
            game.press(button, vsyncs=2, settle=2)

        def list_to(index):
            for _ in range(60):
                if wait("list")["list_focus"] == index:
                    return
                press("down")
            raise Timeout(f"Option list entry {index}")

        def page_to(row_id):
            for _ in range(120):
                o = wait("page")
                if o["focus_id"] == row_id:
                    return o
                press("down")
            raise Timeout(f"row {row_id}")

        def row(o, row_id):
            return next(r for r in o["rows"] if r["id"] == row_id)

        def setting(row_id):
            if ":" in row_id:  # a provider's row: the page shows it
                return None
            return game.call("settings", get=row_id).get("line")

        def step(direction):
            """Left / Right pressed while Square stays held (RPC input holds add up), then the game runs on."""
            game.call("input", buttons=["square", direction], vsyncs=4)
            game.call("input", buttons=["square"], vsyncs=16)
            game.run(12)

        def sample(page, r):
            """Square held on row r: the menu steps aside, a change while held applies at once."""
            rid = r["id"]
            play, hud, tag = ctx["play"], ctx["hud"], ctx["tag"]
            o = page_to(rid)
            check(o["info"].endswith("Hold SQUARE: preview."), f"{page} > {rid}: its help says how ({o['info'][-40:]!r})")
            game.run(30)  # (the page at rest)
            name = f"{tag}-{page.replace('/', '-')}-{rid.replace(':', '-').replace('/', '-')}"
            menu = picture(game, shot(f"{name}-menu"))
            game.call("input", buttons=["square"], vsyncs=30)
            o = wait_for(lambda o: o["peek"], f"{rid}: the preview on")
            o = wait_for(lambda o: (o.get("peek_level") or 0) >= 0.999, f"{rid}: the room's menu dim faded out")
            game.call("input", buttons=["square"], vsyncs=8)  # (still held: a present draws the readout)
            peek = picture(game, shot(f"{name}-peek"))
            o = opt()
            rows = slice(0, int(H * 0.8))  # (the readout's band at the bottom left out)
            menu_pixels = np.abs(menu[rows] - play[rows]).max(axis=2) > GONE
            left = np.abs(peek[rows] - play[rows]).max(axis=2) > GONE
            share = float((left & menu_pixels).sum() / max(1, menu_pixels.sum()))
            check(o["peek"] and o["focus_id"] == rid and menu_pixels.mean() > 0.02 and share <= LEFT_OVER,
                  f"{tag}: {page} > {rid} ({r['kind']}): Square held, the menu steps aside ({share * 100:.1f}% of the "
                  f"{menu_pixels.mean() * 100:.0f}% of the picture the menu covered still differs from the field)")
            check(o.get("peek_font", "").endswith((".ttf", ".otf")) and o.get("peek_size", 0) > 8,
                  f"{rid}: the readout in the UI typography ({o.get('peek_font')!r}, {o.get('peek_size', 0):.1f} px)")
            check(bool(o.get("peek_hud")) == bool(r.get("hud")),
                  f"{rid}: the preview {'keeps' if r.get('hud') else 'hides'} the HUD (peek_hud {o.get('peek_hud')})")
            if not r.get("hud") and "mask" not in hud:
                top = slice(0, int(H * 0.25))  # (the HUD's gauges: the picture's top)
                hud["mask"] = np.zeros(play.shape[:2], bool)
                hud["mask"][top] = np.abs(play[top] - peek[top]).max(axis=2) > GONE
                hud["bare"] = peek
                check(hud["mask"].sum() > 500,
                      f"{tag}: {rid}: the HUD hidden during this preview ({hud['mask'].sum()} pixels)")
            hud_peek = peek
            if r.get("hud") and "mask" in hud:
                m, bare = hud["mask"], hud["bare"]
                # the HUD the menu screen shows (as in play there: not the BATTLE MODE notice, which the game itself
                # takes down while a menu is open, its place the menu's title)
                shown = m & (np.abs(menu - play).max(axis=2) <= GONE)
                kept = float((np.abs(peek[shown] - play[shown]).max(axis=1) <= GONE).mean())
                check(shown.sum() > 500 and kept >= 0.9,
                      f"{tag}: {rid}: the HUD drawn during the preview ({kept * 100:.0f}% of the {shown.sum()} pixels "
                      f"the menu screen shows of it as in play)")
                # every menu pixel gone: where the page differs from the field with neither menu nor HUD (the HUD's
                # own pixels and the readout's band left out), no pixel of this preview still shows the menu's colour
                # (the field's own motion between the pictures differs from both)
                menu_only = np.abs(menu - bare).max(axis=2) > GONE
                menu_only &= ~m
                menu_only[int(H * 0.8):] = False
                still = menu_only & (np.abs(peek - bare).max(axis=2) > GONE) & (np.abs(peek - menu).max(axis=2) <= SAME)
                left_over = float(still.sum() / max(1, menu_only.sum()))
                check(menu_only.mean() > 0.02 and left_over <= MENU_LEFT_OVER,
                      f"{tag}: {rid}: every menu pixel gone with the HUD kept ({left_over * 100:.2f}% of the "
                      f"{menu_only.mean() * 100:.0f}% the menu covered still shows it)")
            if rid.startswith(NO_CHANGE_PREFIX):
                game.run(8)
                wait_for(lambda o: not o["peek"], f"{rid}: the preview off (Square let go)")
                return
            before, line_before = row(o, rid)["value"], setting(rid)
            for up, down in (("right", "left"), ("left", "right")):  # (Left for a slider at its top)
                step(up)
                o = opt()
                during, line_during = row(o, rid)["value"], setting(rid)
                if during != before or r["kind"] != "slider":
                    break
            check(o["peek"] and during != before and (line_before is None or line_during != line_before),
                  f"{rid}: {up.capitalize()} while held changes it live ({before} -> {during}; "
                  f"{line_before} -> {line_during}), the preview still on")
            if rid == HUD_ROW and "mask" in hud:
                game.call("input", buttons=["square"], vsyncs=8)
                after = picture(game, shot(f"{name}-peek-changed"))
                m = hud["mask"]
                moved = float((np.abs(after[m] - hud_peek[m]).max(axis=1) > GONE).mean())
                check(moved > 0.05, f"{tag}: {rid}: the HUD changes with the value during the preview ({moved * 100:.0f}% of "
                                    f"its pixels; {before} -> {during})")
                hud["checked"] = rid
            step(down)
            o = opt()
            back = row(o, rid)["value"]
            if back != before and line_before and back != during:
                # (a value Left / Right never steps to: Lighting preset's Custom is what the other rows make it)
                game.call("settings", apply=line_before)
                game.run(4)
                back = row(opt(), rid)["value"]
            check(o["peek"] and back == before and setting(rid) == line_before,
                  f"{rid}: {down.capitalize()} while held applies at once too, and it is back ({during} -> {back})")
            game.run(8)
            o = wait_for(lambda o: not o["peek"], f"{rid}: the preview off (Square let go)")
            check(o["screen"] == "page" and o["focus_id"] == rid, f"{rid}: released, the page is back")

        # ---- the Option list ----
        game.press("triangle", vsyncs=3, settle=30)
        top_command(game, OPTION_COMMAND)
        press("circle")
        o = wait("list")
        entries = [e for e in o["entries"] if "/" in e]
        check("test.menu/tweaks" in entries and len(entries) >= 7, f"Option entries: {entries}")
        sampled = {}

        def walk(page, depth=0):
            o = wait("page")
            rows = o["rows"]
            wrong = [(r["id"], r["kind"]) for r in rows
                     if bool(r.get("preview")) != (r["kind"] in VALUE_KINDS and r["id"] not in OPT_OUT
                                                   and not r.get("confirm"))]
            check(not wrong, f"{page}: every value row offers the preview but the opt-outs, no other row does "
                             f"({len(rows)} rows; wrong: {wrong})")
            for kind in VALUE_KINDS:
                r = next((r for r in rows if r["kind"] == kind and r.get("preview") and r["enabled"]), None)
                if r:
                    sample(page, r)
                    sampled.setdefault(kind, []).append(f"{page}>{r['id']}")
            if not any(r.get("preview") for r in rows):
                r = next((r for r in rows if r["kind"] == "binding" and r["enabled"]), None)
                if r:
                    page_to(r["id"])
                    game.call("input", buttons=["square"], vsyncs=30)
                    game.run(20)
                    o = opt()
                    check(not o["peek"] and o["screen"] == "page", f"{page} > {r['id']}: no preview, the page stays")
                    game.run(8)
            for r in rows:  # sub-pages (Bindings under Controls)
                if r["kind"] == "link" and r["enabled"]:
                    page_to(r["id"])
                    press("circle")
                    o = wait_for(lambda o: o["screen"] == "page" and o["ready"] and o["depth"] == depth + 1,
                                 f"{r['id']}: the sub-page")
                    walk(o["page"], depth + 1)
                    press("cross")
                    wait_for(lambda o: o["screen"] == "page" and o["ready"] and o["depth"] == depth,
                             f"back from {r['id']}")

        for k, page in enumerate(entries):
            list_to(VANILLA_ROWS + k)
            press("circle")
            o = wait("page")
            walk(o["page"])
            press("cross")
            wait("list")
        check(ctx["hud"].get("checked") == HUD_ROW, f"the HUD row {HUD_ROW} sampled ({ctx['hud'].get('checked')})")
        check(all(len(sampled.get(k, [])) >= 4 for k in VALUE_KINDS),
              f"samples of each kind on several pages: {json.dumps(sampled)}")

        # ---- battle mode, the weapon drawn: the battle HUD kept for a HUD row, every menu pixel gone ----
        def page_of(page):
            list_to(VANILLA_ROWS + entries.index(page))
            press("circle")
            return wait("page")

        page_of("rood.options/gameplay")
        game.press("triangle", vsyncs=3, settle=60)  # (Triangle on a page closes the menu)
        game.run(60)
        game.press("circle", vsyncs=3, settle=60)  # the weapon drawn
        game.run(60)
        drawn = game.data("vs_battle_hudBattleMode", 1)[0]
        check(drawn == 1, f"battle mode: the weapon drawn (vs_battle_hudBattleMode {drawn})")
        ctx.update(tag="battle", play=picture(game, shot("battle-play")), hud={})
        game.press("triangle", vsyncs=3, settle=60)
        game.run(30)  # (the menu open: its cursor still on Option from the field's pass)
        top_command(game, OPTION_COMMAND)
        press("circle")
        try:
            wait("list", limit=120)
        except Timeout:  # (Circle taken while the menu slid in)
            press("circle")
            wait("list")
        o = page_of("rood.options/gameplay")
        sample("rood.options/gameplay", next(r for r in o["rows"] if r["kind"] == "toggle" and r.get("preview")
                                             and r["enabled"]))  # (a row that hides the HUD: the field bare)
        press("cross")
        wait("list")
        o = page_of("rood.options/interface")
        sample("rood.options/interface", row(o, HUD_ROW))
        check(ctx["hud"].get("checked") == HUD_ROW, f"battle: the HUD row {HUD_ROW} sampled")
        if not args.out:
            for p in shots:
                p.unlink(missing_ok=True)
    except Timeout as e:
        check(False, str(e))
    finally:
        game.close()
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS: every Option row previews")
    return 0


if __name__ == "__main__":
    sys.exit(main())
