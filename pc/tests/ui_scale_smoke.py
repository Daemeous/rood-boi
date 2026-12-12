#!/usr/bin/env python3
"""Modern menus at the largest Interface size (settings ui_scale, pc/src/ui/ui_draw.cpp pc_ui_layout_scale).

    python3 pc/tests/ui_scale_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--scale 175] [--shots]

From a copy of the card, in the save room, with the modern menus on:
  - ui_scale 100: the layout is 720 high and the picture's width over that (960 at 4:3, 1280 at 16:9): unchanged;
  - at the largest size, at 4:3 and at 16:9: every tab (Ashley, Equipment, Items, Abilities, Magick, Leá Monde, System),
    the System list's native pages (Score with its four sections, the settings pages) are drawn with no text past
    the layout's edges and no two texts on top of each other (RPC ui_menu "layout": the last full build's audit of
    every text it drew, as far as its clip rectangle shows it);
  - the layout's scale is the one asked for as far as the picture holds the theme's smallest layout (16:9 at 175 %:
    1.75; 4:3: 960 / layout_min_w);
  - ui_text_min 2.2 and 3.0 (the slider's largest; --text-min takes a list): the same screens, no overlap, overflow or
    text cut at the side by a clip rectangle either (the audit covers wrapped paragraphs too); a tab the tour cannot
    reach, or a screen it cannot open, FAILS;
  - the classic UI at the defaults: the screens at the start (keys absent) and with ui_scale 100, ui_text_min 0 set are
    the same pixels (the raw pictures are kept in --out as classic-*.ppm: compare them across builds);
  - the RPC ui_text {scale} round trip at ui_scale 150: "scale" is the stored value, "effective" times the layout's;
  - the Ashley tab's card at the largest size (its body a page: no room beside the model), each ui_ashley_card on each
    row (weapon, shield, condition, the first effect): drawn with the audit's checks; under its row, the page keeps the
    row and the whole card in view (or the card's top when it is taller than the window); in the model's place, no
    model; as a pop-up, Circle opens it and Cross closes it (the menu stays).
--shots: a picture of each screen (present_dump) in --out, and of the field's HUD at 100 % and the largest size."""
import argparse
import os
import pathlib
import shutil
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, wait_for_file  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from weapon_slots_smoke import default_card  # noqa: E402

CLOSED = 0x3F
TABS = ("ashley", "equipment", "items", "abilities", "magick", "lea_monde", "system")
SCORE_SECTIONS = ("titles", "records", "trials", "bestiary")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_card()))
    parser.add_argument("--out", help="keep the log and pictures here")
    parser.add_argument("--scale", type=int, default=175)
    parser.add_argument("--shots", action="store_true", help="a picture of each screen")
    parser.add_argument("--aspects", default="4:3,16:9")
    parser.add_argument("--text-min", default="2.2,3.0", help="comma list of ui_text_min percents (0: none)")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "ui_scale"
    out.mkdir(parents=True, exist_ok=True)
    card = out / "card1.mcd"
    shutil.copyfile(args.card, card)
    lights = pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=out))
    env = {"ROOD_WINDOW": "1280x720", "ROOD_LIGHTS": str(lights), "ROOD_GI": "0"}
    os.environ.pop("ROOD_SETTINGS", None)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    g = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=env)
    try:
        state = g.state()
        if (state["zone"], state["room"]) != (9, 17):
            print(f"FAIL: not in the save room after Continue: {state}")
            return 1

        def shell():
            return g.call("ui_menu")

        def current_menu():
            return g.value("vs_battle_menuState.currentMenu")

        def settle(frames=240):
            """The glides at rest (real time), then two more full builds for the audit."""
            for _ in range(frames // 10):
                if shell().get("at_rest", True):
                    break
                g.run(10)
            g.run(4)
            return shell()

        def audit(where, tag):
            s = settle()
            lay = s.get("layout") or {}
            if "-min" in tag:
                check(lay.get("text_min_px", 0) > 0, f"{where}: the smallest text on ({lay.get('text_min_px')} px)")
            check(lay.get("texts", 0) > 0, f"{where}: drawn ({lay.get('texts')} texts, scale {lay.get('scale')}, "
                  f"{lay.get('w')} x {lay.get('h')})")
            check(lay.get("offscreen") == 0, f"{where}: no text past the edges ({lay.get('offscreen')}: "
                  f"{lay.get('first_offscreen')!r})")
            check(lay.get("clipped") == 0, f"{where}: no text cut at the side ({lay.get('clipped')}: "
                  f"{lay.get('first_clipped')!r})")
            check(lay.get("overlaps") == 0, f"{where}: no text on text ({lay.get('overlaps')}: "
                  f"{lay.get('first_overlap')!r})")
            if args.shots:
                name = f"{tag}-{where.replace(' ', '_').replace('/', '-').replace('>', '')}.png"
                g.present_screenshot(out / name)
            return s

        def open_shell():
            g.press("triangle", vsyncs=3, settle=40)
            for _ in range(30):
                if shell()["visible"]:
                    break
                g.run(10)

        def close_shell():
            for _ in range(4):
                if current_menu() == CLOSED and not shell()["visible"]:
                    return
                g.press("triangle", vsyncs=3, settle=60)

        def go_tab(tab):
            for _ in range(10):
                if shell()["tab"] == tab:
                    return True
                g.press("r1", vsyncs=3, settle=12)
            return shell()["tab"] == tab

        def go_row(row, limit=20):
            for _ in range(limit):
                if shell().get("row") == row:
                    return True
                g.press("down", vsyncs=3, settle=6)
            return shell().get("row") == row

        def tour(tag):
            open_shell()
            for tab in TABS:
                if not go_tab(tab):
                    check(False, f"{tag}: the {tab} tab is reachable (at {shell()['tab']})")
                    continue
                audit(f"{tag} {tab}", tag)
            # the System list's native pages
            go_tab("system")
            rows = [r["id"] for r in shell().get("rows", []) if r.get("enabled", True)]
            for row in rows:
                if row in ("options", "quit", "data", "manual", "status") or row.startswith("quit"):
                    continue  # (the game's own screens, the save list, the manual: other tests)
                if not go_row(row):
                    check(False, f"{tag}: the {row} row is reachable (at {shell().get('row')})")
                    continue
                g.press("circle", vsyncs=3, settle=30)
                s = shell()
                sysv = s.get("system") or {}
                if row == "score":
                    sc = sysv.get("score") or {}
                    for _ in range(60):
                        sc = (shell().get("system") or {}).get("score") or {}
                        if sc.get("mode") == "home" and sc.get("valid"):
                            break
                        g.run(6)
                    audit(f"{tag} score home", tag)
                    for i, sec in enumerate(SCORE_SECTIONS):
                        for _ in range(8):
                            sc = (shell().get("system") or {}).get("score") or {}
                            if sc.get("home") == i:
                                break
                            g.press("down", vsyncs=3, settle=8)
                        g.press("circle", vsyncs=3, settle=30)
                        for _ in range(60):
                            sc = (shell().get("system") or {}).get("score") or {}
                            if sc.get("mode") == sec and sc.get("valid"):
                                break
                            g.run(6)
                        check(sc.get("mode") == sec, f"{tag}: Score > {sec} ({sc.get('mode')})")
                        audit(f"{tag} score {sec}", tag)
                        g.press("cross", vsyncs=3, settle=30)
                    g.press("cross", vsyncs=3, settle=30)
                elif sysv.get("mode") == "page":
                    audit(f"{tag} system {row}", tag)
                    g.press("cross", vsyncs=3, settle=20)
                else:
                    # another screen (left the shell): back
                    if not s["visible"]:
                        g.press("cross", vsyncs=3, settle=120)
                    continue
                if shell().get("tab") != "system" or not shell()["visible"]:
                    close_shell()
                    open_shell()
                    go_tab("system")
            close_shell()

        def ashley_row(row):
            for _ in range(12):
                if (shell().get("ashley") or {}).get("row") == row:
                    return True
                g.press("down", vsyncs=3, settle=6)
            return (shell().get("ashley") or {}).get("row") == row

        def ashley_cards(tag):
            """The Ashley card where ui_ashley_card puts it on a page (ui_ashley_draw.cpp ashley_card_layout)."""
            for value, name in ((0, "under"), (1, "model"), (2, "popup")):
                g.call("settings", apply=[f"ui_ashley_card {value}"])
                open_shell()
                if not go_tab("ashley"):
                    check(False, f"{tag}: the ashley tab is reachable")
                    close_shell()
                    continue
                a = settle().get("ashley") or {}
                check(a.get("card") == name, f"{tag} ashley card {value}: placed {a.get('card')!r} (want {name!r})")
                rows = ["weapon", "shield", "condition"] + (["effect0"] if a.get("effects") else [])
                for row in rows:
                    if not ashley_row(row):
                        check(False, f"{tag} ashley card {name}: the {row} row is reachable")
                        continue
                    if name == "popup":
                        g.press("circle", vsyncs=3, settle=20)
                        s = shell()
                        check(s.get("tab") == "ashley" and (s.get("ashley") or {}).get("popup") is True,
                              f"{tag} ashley card popup {row}: Circle opens it (tab {s.get('tab')}, "
                              f"popup {(s.get('ashley') or {}).get('popup')})")
                    s = audit(f"{tag} ashley card {name} {row}", tag)
                    if name == "under":
                        scroll, target, fy0, fy1, top, bottom = ((s.get("layout") or {}).get("page") or [0] * 6)[:6]
                        whole = fy1 - scroll <= bottom + 1 and fy0 - scroll >= top - 1
                        tall = fy1 - fy0 > bottom - top and abs(fy0 - scroll - top) <= 1
                        check(whole or tall, f"{tag} ashley card under {row}: the row and its card in view "
                              f"(focus {fy0:g}..{fy1:g}, scroll {scroll:g}, window {top:g}..{bottom:g})")
                    if name == "popup":
                        g.press("cross", vsyncs=3, settle=20)
                        s = shell()
                        check(s.get("visible") and not (s.get("ashley") or {}).get("popup"),
                              f"{tag} ashley card popup {row}: Cross closes it, not the menu")
                if name == "model":
                    a = shell().get("ashley") or {}
                    check(a.get("model") == 0, f"{tag} ashley card model: no model (state {a.get('model')})")
                close_shell()
            g.call("settings", apply=["ui_ashley_card 0"])

        def classic_shots(name):
            """The Items and System screens as raw presented pixels (no encoder): {tab: bytes}."""
            got = {}
            open_shell()
            for tab in ("items", "system"):
                if not go_tab(tab):
                    check(False, f"classic {name}: the {tab} tab is reachable")
                    continue
                settle()
                ppm = out / f"classic-{name}-{tab}.ppm"
                if ppm.exists():
                    ppm.unlink()
                g.call("present_dump", path=str(ppm.resolve()))
                if not wait_for_file(ppm, 60):
                    check(False, f"classic {name}: {tab}: no frame presented")
                    continue
                got[tab] = ppm.read_bytes()
            close_shell()
            return got

        g.call("ui_menu", modern=True)
        g.call("graphics", widescreen=False)
        g.run(20)
        classic_before = classic_shots("absent")  # (neither key set yet: the defaults)
        classic_again = classic_shots("absent2")  # (the same again: what moves by itself between two pictures)
        # the keys set to their defaults are the same pixels as the keys absent (the first screens, the same state): no
        # more of them differ than between two pictures of the keys absent
        g.call("settings", apply=["ui_scale 100", "ui_text_min 0"])
        classic_after = classic_shots("defaults")
        for tab, before in classic_before.items():
            after, again = classic_after.get(tab), classic_again.get(tab)
            if after is None or again is None:
                continue
            noise = sum(a != b for a, b in zip(before, again))
            diff = sum(a != b for a, b in zip(before, after))
            check(diff <= noise * 1.5 + 64 and len(after) == len(before),
                  f"classic UI at the defaults: the {tab} screen is the keys-absent picture ({diff} bytes differ; "
                  f"{noise} between two pictures of the keys absent)")
        for aspect in args.aspects.split(","):
            wide = aspect == "16:9"
            g.call("graphics", widescreen=wide)
            g.run(20)
            # 100 %: the layout as designed
            g.call("settings", apply=["ui_scale 100", "ui_text_min 0"])
            open_shell()
            lay = settle().get("layout") or {}
            want_w = 1280 if wide else 960
            check(lay.get("scale") == 1 and abs(lay.get("h", 0) - 720) < 0.5 and abs(lay.get("w", 0) - want_w) < 2,
                  f"{aspect} 100 %: the layout {lay.get('w')} x {lay.get('h')} at scale {lay.get('scale')}")
            if args.shots:
                g.present_screenshot(out / f"{aspect.replace(':', 'x')}-100-ashley.png")
            close_shell()
            if args.shots:  # the field's HUD (claimed elements scale about their corner: hud_draw.cpp)
                g.run(30)
                g.present_screenshot(out / f"{aspect.replace(':', 'x')}-100-field.png")
            # the largest size
            tag = f"{aspect.replace(':', 'x')}-{args.scale}"
            g.call("settings", apply=[f"ui_scale {args.scale}", "ui_text_min 0"])
            open_shell()
            lay = settle().get("layout") or {}
            limit = min(args.scale / 100, want_w / 720.0, 720 / 405.0)  # the theme's layout_min_w x _h
            check(abs(lay.get("scale", 0) - limit) < 0.01,
                  f"{aspect} {args.scale} %: scale {lay.get('scale')} (want {limit:.3f}), layout {lay.get('w')} x {lay.get('h')}")
            close_shell()
            if args.shots:
                g.run(30)
                g.present_screenshot(out / f"{aspect.replace(':', 'x')}-{args.scale}-field.png")
            tour(tag)
            ashley_cards(tag)
            # TV text: the smallest text 2.2 % of the height
            for text_min in [float(v) for v in args.text_min.split(",") if v.strip()]:
                if text_min > 0:
                    g.call("settings", apply=[f"ui_scale {args.scale}", f"ui_text_min {text_min}"])
                    tour(tag + f"-min{text_min:g}")
            g.call("settings", apply=["ui_scale 100", "ui_text_min 0"])
        # the popup scale round trip at an Interface size other than 100 (the panel shows and sets the stored value)
        g.call("graphics", widescreen=True)
        g.run(20)
        g.call("settings", apply=["ui_scale 150", "ui_text_min 0"])
        open_shell()
        layout_scale = settle().get("layout", {}).get("scale", 1)
        close_shell()
        g.call("ui_text", scale=1.5)
        r = g.call("ui_text")
        check(abs(r.get("scale", 0) - 1.5) < 1e-3 and abs(r.get("effective", 0) - 1.5 * layout_scale) < 1e-3,
              f"ui_text scale round trip at ui_scale 150: scale {r.get('scale')} (want 1.5), effective "
              f"{r.get('effective')} (want {1.5 * layout_scale:g})")
        g.call("ui_text", scale=1)
        g.call("settings", apply=["ui_scale 100", "ui_text_min 0"])
    finally:
        g.close()
    print(f"{'FAIL' if failures else 'PASS'}: {len(failures)} check(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
