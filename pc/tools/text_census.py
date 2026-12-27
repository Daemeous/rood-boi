#!/usr/bin/env python3
"""The text census (pc/docs/plans/2026-12-21-text-census.md): which game code still draws its text as glyph quads, and which text a native
presenter draws, on real routes.

    ROOD_ARCH=64 pc/tools/text_census.py [route ...] [--out DIR] [--json FILE] [--list]

The game's RPC `item_census` (draw_items.c) tallies every frame's draw items by the callers that made them while it is on; an item that is
a glyph of the game's font pages or one of its word pictures (ui_text.c identify, ui_labels.h) is a glyph of its site, and it is
  free      the item itself is drawn: the game's own quad at the game's rate, the typography only swapping the glyph in its cell
            (the PS1 way: what this census looks for), or
  claimed   a record of a native presenter holds it (draw_items.c pc_frame_ui_add / _ordered: the damage numbers, the dialogue, the
            classic menus' windows and rows ...): the presenter draws it, at the display's rate, and the item is not drawn.
Each route turns the census on after its set-up, plays a stretch, reads the tally and turns it off. The callers' return addresses are
named from the binary's symbols; a site is named by its first three game functions past the plumbing (the printer, who called it, and
who called that). Per site: glyphs a frame it draws text in (free, claimed), the share of the route's frames it draws text in, the styles
(dialogue, menu, info, digits, status, labels, pictures, word pictures) and the longest text of one frame. The text is game text: it is
printed, never written to the repository.

Routes (each a fresh game from a checkpoint, the classic menus: ui_menus 0):"""
import argparse
import json
import os
import pathlib
import shutil
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
import effect_census as EC  # noqa: E402

STYLES = ("dialogue", "menu", "info", "digits", "status", "labels", "pictures", "word")
CLAIMS = {1024: "dialogue text", 1025: "dialogue face", 1026: "dialogue shadow", 1027: "dialogue band", 1028: "dialogue header",
          1029: "screen fade", 1030: "menu hand", 1031: "title menu", 1032: "menu row", 1033: "screen art", 1034: "window", 1035: "text"}


def site_name(table, chain, depth=3):
    """The site's first `depth` game functions past the plumbing, innermost first."""
    names = [EC.name_of(table, a) for a in chain]
    game = [n for n in names if EC.GAME.match(n) and not any(p in n for p in EC.PLUMBING)]
    if not game:
        game = ["(host) " + n for n in names if not any(p in n for p in EC.PLUMBING)][:1] or names[:1]
    out = []
    for n in game:
        n = n.split(".")[0]
        if not out or out[-1] != n:
            out.append(n)
    return " < ".join(out[:depth])


def text_rows(reply, table):
    frames = max(reply["frames"], 1)
    by = {}
    for s in reply["sites"]:
        if not s.get("glyphs_free") and not s.get("glyphs_claimed"):
            continue
        name = site_name(table, s["at"])
        e = by.setdefault(name, {"free": 0, "claimed": 0, "untagged": 0, "frames": 0, "styles": [0] * 8, "claim": 0, "text": ""})
        e["free"] += s["glyphs_free"]
        e["claimed"] += s["glyphs_claimed"]
        e["untagged"] += s.get("untagged", 0)
        e["frames"] = max(e["frames"], s["glyph_frames"])
        e["styles"] = [a + b for a, b in zip(e["styles"], s["styles"])]
        e["claim"] = s["claim"] or e["claim"]
        if len(s["text"]) > len(e["text"]):
            e["text"] = s["text"]
    rows = []
    for name, e in by.items():
        drawn = max(e["frames"], 1)
        rows.append({"site": name, "frames_with": e["frames"], "share": round(e["frames"] / frames, 3),
                     "free_per_frame": round(e["free"] / drawn, 1), "claimed_per_frame": round(e["claimed"] / drawn, 1), "untagged": e["untagged"],
                     "styles": {STYLES[k]: v for k, v in enumerate(e["styles"]) if v}, "claim": e["claim"], "text": e["text"]})
    rows.sort(key=lambda r: (-(r["free_per_frame"] > 0), -r["frames_with"]))
    return frames, rows


def show(route, frames, rows):
    print(f"\n== {route}: {frames} game frames ==")
    print(f"{'site (printer < caller < caller)':84} {'share':>5} {'free':>5} {'claim':>5}  styles / record / text")
    for r in rows:
        styles = ",".join(r["styles"])
        claim = r["claim"]
        record = CLAIMS.get(abs(claim), f"hud {abs(claim)}") + (" (off)" if claim < 0 else "") if claim else "-"
        print(f"{r['site'][:84]:84} {r['share']:5.2f} {r['free_per_frame']:5.1f} {r['claimed_per_frame']:5.1f}  {styles}{' UNTAGGED ' + str(r['untagged']) if r['untagged'] else ''} / {record} / {r['text'][:60]}")


# ---- the routes ----
class Game:
    """One game at a checkpoint with settings of its own (the classic menus, the typography on: the defaults), its census window."""

    def __init__(self, out, tag, checkpoint="save_room", card=True):
        from checkpoints import launch_at
        d = out / tag
        shutil.rmtree(d, ignore_errors=True)
        d.mkdir(parents=True)
        (d / "settings.cfg").write_text("ui_menus 0\nui_text font\n")
        copy = d / "card1.mcd"
        if card:
            from rood_rpc import save_copy  # noqa: E402
            save_copy(default_save(), copy)
        else:
            copy.write_bytes(b"")  # (no card: the title's cursor rests on New Game)
        env = {"ROOD_SETTINGS": str(d / "settings.cfg"), "ROOD_AUDIO": "none", "ROOD_GI": "0", "ROOD_OUT": str(d), "ROOD_WINDOW": "960x720",
               "ROOD_LIGHTS": tempfile.mkdtemp(prefix="lights-", dir=d), "ROOD_PREFABS": str(d / "prefabs"), "ROOD_PLUGINS": str(d / "plugins"),
               "ROOD_PLUGIN_DATA": str(d / "plugin_data"), "ROOD_MATERIALS_BAKED": str(d / "baked"), "ROOD_IMGUI_INI": str(d / "imgui.ini"),
               "ROOD_BUTTON_PROMPTS": "original"}
        self.g = launch_at(checkpoint, card=copy, fast=True, log=d / "game.log", extra_env=env)
        self.g.store("vs_main_settings.cursorMemory", 0)
        self.total = {"frames": 0, "sites": []}

    def window(self, frames=0, action=None):
        """The census over `frames` vsyncs, or over `action`; the tallies added to the route's."""
        self.g.call("item_census", on=True, reset=True)
        try:
            (action or (lambda: self.g.run(frames)))()
        finally:
            reply = self.g.call("item_census", on=False)
        self.total["frames"] += reply["frames"]
        self.total["sites"] += reply["sites"]
        for key in ("lost", "untold", "untold_glyphs"):  # (sites the census could not keep or tell: a count that hides them)
            self.total[key] = self.total.get(key, 0) + reply.get(key, 0)
        tags = self.total.setdefault("tags", {})
        for key, value in reply.get("tags", {}).items():  # (the printers' tags against the calls they replace: draw_items.c census_tag)
            tags[key] = tags.get(key, []) + value if isinstance(value, list) else tags.get(key, 0) + value
        return reply

    def close(self):
        self.g.close()


def screens(out, tag, checkpoint, steps):
    """A game, and for each (name, opener) of `steps`: the opener run (never counted), then a window of 60 vsyncs at rest; a step that
    fails is reported and the game started again for the next."""
    results = {}
    game = None
    for name, opener, frames in steps:
        try:
            if game is None:
                game = Game(out, tag, checkpoint)
            opener(game.g)
            game.total = {"frames": 0, "sites": [], "lost": 0, "untold": 0, "untold_glyphs": 0}
            game.window(frames)
            results[name] = game.total
        except Exception as e:
            print(f"{tag}/{name}: {type(e).__name__}: {e}", flush=True)
            if game:
                game.close()
            game = None
    if game:
        game.close()
    return results


def warp(g, zone, room, enemies=False):
    EC.warp(g, zone, room, enemies)


def route_title(out):
    def title(g):
        g.run(30)

    def cont(g):
        g.press("start", vsyncs=4, settle=90)
        g.run(90)
    return screens(out, "title", "title", [("title menu", title, 240), ("title continue", cont, 120)])


def route_opening(out):
    """New Game's opening from the title's choice: the cards, the burning town, the first talk bubbles, Circle pressed now and then."""
    r = Game(out, "opening", "opening", card=False)
    try:
        def play():
            for _ in range(40):
                r.g.run(110)
                r.g.press("circle", vsyncs=3, settle=2)
        r.window(action=play)
        return {"opening": r.total}
    finally:
        r.close()


def route_field(out):
    r = Game(out, "field")
    try:
        r.window(300)
        res = {"field (save room)": r.total}
        r.total = {"frames": 0, "sites": []}
        warp(r.g, 9, 18)  # (another room: its name on entering)
        r.window(400)
        res["field (room entered)"] = r.total
        return res
    finally:
        r.close()


def route_timer(out):
    """The puzzle timer (the time attack's, on the lower screen) over the save room's field."""
    import classic_parity as cp
    r = Game(out, "field")
    try:
        cp.timer_fixture(r.g, 12, 34, 56)
        r.window(120)
        return {"field (the puzzle timer shown)": r.total}
    finally:
        r.close()


def route_menus(out):
    import classic_parity as cp
    import menu_edges_tour_smoke as tour
    from menu_nav import MAP_COMMAND, top_command
    os.environ.pop("ROOD_TEST_SNAPSHOTS", None)  # (the tour's import turns save states off: the checkpoints resume theirs here)

    def map_(g):
        cp.map_open(g)
        g.run(40)

    def score(g):
        cp.score_open(g)
        g.run(30)

    def manual(g):
        cp.manual_open(g)
        g.run(30)

    def plugins(g):
        def wait(screen):
            for _ in range(400):
                o = g.call("options")["classic"]
                if o["screen"] == screen and o["ready"]:
                    return o
                g.run(1)
            raise RuntimeError(f"options screen {screen}")
        g.press("triangle", vsyncs=3, settle=30)
        top_command(g, cp.OPTION_COMMAND)
        g.press("circle", vsyncs=2, settle=40)
        o = wait("list")
        entry = next(e for e in o["entries"] if "plugins" in e)
        index = cp.VANILLA_OPTIONS + o["entries"].index(entry)
        for _ in range(40):
            if wait("list")["list_focus"] == index:
                break
            g.press("down", vsyncs=2, settle=4)
        g.press("circle", vsyncs=2, settle=40)
        wait("page")
        g.run(30)

    steps = []
    for name in ("command", "items_misc", "items_weapons", "items_status_view", "equip_list", "status", "status_equipment", "status_detail",
                 "abilities", "abilities_list", "data", "data_files", "option_list", "option_page", "quick_list"):
        steps.append((name, tour.SCREENS[name][0], 60))
    steps += [("map", map_, 60), ("score", score, 60), ("manual (help)", manual, 60), ("plugins page", plugins, 60)]
    res = {}
    # (one game a screen: each opener starts from the field)
    for name, opener, frames in steps:
        res.update(screens(out, "menus", "save_room", [(name, opener, frames)]))
    return res


def route_workshop(out):
    import classic_parity as cp
    os.environ.pop("ROOD_TEST_SNAPSHOTS", None)
    steps = [("workshop setup", lambda g: (cp.workshop_setup_open(g), g.run(30)), 60),
             ("workshop assemble", lambda g: (cp.setup_assemble_open(g), g.run(30)), 60),
             ("workshop gems", lambda g: (cp.setup_gems_open(g), g.run(30)), 60),
             ("workshop repair", lambda g: (cp.setup_repair_open(g), g.run(30)), 60),
             ("workshop rename grid", lambda g: (cp.setup_rename_open(g), g.run(30)), 60),
             ("container (storage)", lambda g: (cp.storage_open(g), g.run(30)), 60),
             ("loot", lambda g: (cp.loot_open(g), g.run(30)), 60),
             ("menuf congratulations", lambda g: (cp.menuf_open(g, 0), g.run(60)), 120),
             ("menuf time attack end", lambda g: (cp.menuf_open(g, 2, records="second"), g.run(60)), 120)]
    res = {}
    for name, opener, frames in steps:
        res.update(screens(out, "workshop", "save_room", [(name, opener, frames)]))
    return res


def route_battle(out):
    """Zone 9 room 18 with its enemies: the weapon drawn, the sphere's target rows (names, HP), a landed hit (the damage number), then
    the battle's HUD words by the game's own spawners (RPC hud show: status, chain, buff, damage, an action's name) and the words over
    Ashley (classic_parity.spawn_word: a combat label, MISS)."""
    import present_steps as PS
    import classic_parity as cp
    os.environ.pop("ROOD_TEST_SNAPSHOTS", None)
    res = {}
    r = Game(out, "battle")
    g = r.g
    try:
        warp(g, 9, 18, enemies=True)
        g.press("circle", 3, 30)
        g.run(560)
        PS.enemy_near(g)
        g.store("randIndex", 0)
        r.window(120)
        res["battle mode (HUD)"] = r.total

        def sphere():
            g.call("input", buttons=["circle"], vsyncs=3)
            g.run(60)
        r.total = {"frames": 0, "sites": []}
        r.window(action=sphere)
        res["target sphere"] = r.total

        def strike():
            g.call("input", buttons=["circle"], vsyncs=3)
            g.run(90)
        r.total = {"frames": 0, "sites": []}
        r.window(action=strike)
        res["landed hit"] = r.total
        for kind, args in (("status", {}), ("chain", {}), ("buff", {"slot": "BODY", "stat": "FIRE", "value": 3, "sign": 1}),
                           ("damage", {}), ("name_window", {})):
            r.total = {"frames": 0, "sites": []}

            def shown():
                try:
                    g.call("hud", action="show", kind=kind, **args)
                except Exception as e:
                    print(f"battle/hud {kind}: {e}", flush=True)
                g.run(60)
            r.window(action=shown)
            res[f"hud {kind}"] = r.total
            g.call("hud", action="clear")
            g.run(10)
        for label, kw in (("combat label (lowered)", {"kind": 2, "index": 5, "flags": 1}), ("combat label", {"kind": 2, "index": 2}),
                          ("MISS", {"kind": 1})):
            r.total = {"frames": 0, "sites": []}

            def word():
                cp.spawn_word(g, **kw)
                g.run(60)
            r.window(action=word)
            res[f"word {label}"] = r.total
        r.total = {"frames": 0, "sites": []}

        def risk():
            g.store("vs_battle_actors[0]->stats.risk", 100)
            g.run(60)
        r.window(action=risk)
        res["risk 100"] = r.total
        r.total = {"frames": 0, "sites": []}

        def game_over():
            g.store("vs_battle_actors[0]->stats.currentHP", 0)
            g.call("input", buttons=["circle"], vsyncs=3)
            g.run(900)
        r.window(action=game_over)
        res["game over (HP 0)"] = r.total
    except Exception as e:
        print(f"battle: {type(e).__name__}: {e}", flush=True)
    finally:
        r.close()
    return res


def route_casters(out):
    r = Game(out, "casters")
    try:
        warp(r.g, 48, 10, enemies=True)
        r.window(2400)
        return {"enemies casting (zone 48 room 10)": r.total}
    finally:
        r.close()


def route_spell(out):
    """Ashley casts through the menus (skip_charging_smoke's route, as effect_census.py's spell route): the Magick menu, the spell's
    name banner, its effect and numbers."""
    EC.ROUTE_ARGS["spells"] = 2
    total = EC.route_spell(out)
    return {"spell cast (menus)": total}


def route_ending(out):
    r = Game(out, "ending")
    try:
        r.g.call("ending")
        r.window(1200)
        res = {"credits": r.total}
        r.total = {"frames": 0, "sites": []}
        r.g.press("start", vsyncs=4, settle=200)
        r.window(900)
        res["mission complete / score"] = r.total
        return res
    finally:
        r.close()


ROUTES = {"title": route_title, "opening": route_opening, "field": route_field, "timer": route_timer, "menus": route_menus, "workshop": route_workshop,
          "battle": route_battle, "casters": route_casters, "spell": route_spell, "ending": route_ending}
__doc__ += "\n  " + "\n  ".join(f"{k:10} {(v.__doc__ or '').strip().splitlines()[0] if v.__doc__ else ''}" for k, v in ROUTES.items())


def summary(results, table):
    """Every site over the routes: the routes it drew text in (free glyphs first), its glyphs a frame, its longest text."""
    by = {}
    for route, reply in results.items():
        frames, rows = text_rows(reply, table)
        for r in rows:
            e = by.setdefault(r["site"], {"routes": [], "free": 0.0, "claimed": 0.0, "styles": set(), "claim": 0, "text": ""})
            e["routes"].append(f"{route} {r['share']:.2f}")
            e["free"] = max(e["free"], r["free_per_frame"])
            e["claimed"] = max(e["claimed"], r["claimed_per_frame"])
            e["styles"] |= set(r["styles"])
            e["claim"] = r["claim"] or e["claim"]
            if len(r["text"]) > len(e["text"]):
                e["text"] = r["text"]
    print("\n== every route: sites that draw text ==")
    for name, e in sorted(by.items(), key=lambda kv: (-(kv[1]["free"] > 0), -len(kv[1]["routes"]))):
        claim = e["claim"]
        record = CLAIMS.get(abs(claim), f"hud {abs(claim)}") + (" (off)" if claim < 0 else "") if claim else "-"
        print(f"{name}\n    free {e['free']:.1f} claimed {e['claimed']:.1f}  {','.join(sorted(e['styles']))}  record {record}  "
              f"text {e['text'][:60]!r}\n    routes: {'; '.join(e['routes'])}")
    return by


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("routes", nargs="*", help="(default: all)")
    ap.add_argument("--out", help="the games' directories (default: a temporary one)")
    ap.add_argument("--json", help="the tallies by route and the summary (game text: keep it out of git)")
    ap.add_argument("--list", action="store_true")
    args = ap.parse_args()
    if args.list:
        print("\n".join(ROUTES))
        return 0
    if os.environ.get("ROOD_ARCH") != "64":
        print("text_census.py: needs ROOD_ARCH=64 (the census reads the 64-bit build's symbols)")
        return 2
    if not (ROOT / "pc/build/test-card1.mcd").exists():
        print("SKIP: no pc/build/test-card1.mcd")
        return 77
    from rood_rpc import BINARY
    table = EC.symbols(BINARY)
    out = pathlib.Path(args.out or tempfile.mkdtemp(prefix="text-census-"))
    out.mkdir(parents=True, exist_ok=True)
    results = {}
    for name in args.routes or ROUTES:
        try:
            got = ROUTES[name](out)
        except Exception as e:
            print(f"{name}: {type(e).__name__}: {e}", flush=True)
            continue
        for sub, reply in got.items():
            frames, rows = text_rows(reply, table)
            show(sub, frames, rows)
            if reply.get("tags"):
                print(f"{sub}: tags {reply['tags']}", flush=True)
            results[sub] = reply
    by = summary(results, table)
    if args.json:
        pathlib.Path(args.json).write_text(json.dumps({"routes": {k: text_rows(v, table) for k, v in results.items()},
                                                       "sites": {k: {**v, "styles": sorted(v["styles"])} for k, v in by.items()}}, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
