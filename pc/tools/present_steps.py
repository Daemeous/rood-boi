#!/usr/bin/env python3
"""Measurement only (T2 plan, pc/docs/plans/2026-12-01-t2-display-rate.md): which parts of the presented picture change
at the display's rate and which step at the game's. Touches no game code.

A game on a simulated display (ROOD_PRESENT_SIM_HZ, no waiting; display pacing, interpolation on, present_rate 0) presents
several images per game field (2.4 at 144 Hz); an RPC present_dump burst records them as the window shows them. A region
that moves smoothly differs from the image before on (nearly) every image; one the game steps differs once per game frame
(30 a second, one image pair in 4.8 at 144 Hz); one the host steps per field (the overlay: modern menus, HUD claims) one
pair in 2.4. So per region the "duty" is the share of image pairs, between its first and last change, in which at least 3
pixels changed (1.0 display rate, 0.42 at 144 Hz = 60 a second, 0.21 = 30 a second), and "per_second" is duty times the
display rate. Per pixel (heat maps, blue 30/s, yellow 60/s, green display rate, magenta slower or one-off) the mean gap
between a pixel's changes classes it; slow smooth motion (under a pixel an image) reads as 60/s there, so the duty of a
region is the number to trust, and the pop-up scene tracks one digit's place directly.

    pc/tools/present_steps.py --list
    ROOD_ARCH=64 pc/tools/present_steps.py menu_modern battle_mode popups --out DIR [--hz 144] [--card CARD] [--control]

--control also plays every scene with interpolation off (the reference: one image per field, changes only on game frames).
Needs the 64-bit build (pc/build/boot64) and the pinned test card (pc/build/test-card1.mcd). --out gets heat maps (PNG) and
present_steps.json: game imagery, keep it out of git. Scenes: field_walk, menu_classic, menu_modern, battle_mode, fight, combat,
popups, hud_elements, map_screen, title, dialogue (combat and hud_elements found nothing a hit or a held element could show:
the first never lands an attack, the second's synthetic elements are not drawn outside a fight; kept as the starting points).
"""
import argparse
import glob
import json
import os
import pathlib
import shutil
import sys

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
FIELD_HZ = 59.94
THRESHOLD = 4  # a channel's difference that counts as a changed pixel


def load(path):
    with open(path, "rb") as f:
        assert f.readline().strip() == b"P6"
        w, h = map(int, f.readline().split())
        f.readline()
        return np.frombuffer(f.read(), np.uint8).reshape(h, w, 3)


def burst(game, tag, count, action, out):
    """`count` presented images while `action()` runs (it advances the game); returns the images (uint8 arrays)."""
    base = pathlib.Path(out) / f"burst-{tag}"
    for old in glob.glob(f"{base}.*.ppm"):
        os.unlink(old)
    game.call("present_dump", path=str(base), count=count)
    action()
    paths = [pathlib.Path(f"{base}.{i:04d}.ppm") for i in range(count)]
    for _ in range(60):
        if all(p.exists() for p in paths):
            break
        game.run(1)
    frames = [load(p) for p in paths if p.exists()]
    for p in paths:
        p.unlink(missing_ok=True)
    return frames


def analyse(frames, hz, regions=None, skip=2):
    """Per pixel, how often it changes: a pixel's changes are the image pairs whose difference passes THRESHOLD, and the mean gap
    between its changes (>= 3 of them) says how it moves. Under 10 ms: every image (the display's rate); 10 to 25 ms: every
    field (60 a second, the host's own); 25 to 50 ms: every game frame (30 a second); over 50 ms: slower (events, blinking)."""
    stack = np.stack(frames).astype(np.int16)
    changed = (np.abs(np.diff(stack, axis=0)).max(axis=3) > THRESHOLD)[skip:]  # pairs x h x w
    pairs = changed.shape[0]
    count = changed.sum(axis=0)
    idx = np.arange(pairs, dtype=np.float32)[:, None, None]
    first = np.where(changed, idx, pairs).min(axis=0)
    last = np.where(changed, idx, -1).max(axis=0)
    moving = count >= 3
    gap_ms = np.where(moving, (last - first) / np.maximum(count - 1, 1) / hz * 1000.0, 0.0)
    cls = np.zeros(count.shape, np.uint8)  # 0 static or rare, 1 display rate, 2 ~60/s, 3 ~30/s, 4 slower
    cls[moving & (gap_ms < 10.0)] = 1
    cls[moving & (gap_ms >= 10.0) & (gap_ms < 25.0)] = 2
    cls[moving & (gap_ms >= 25.0) & (gap_ms < 50.0)] = 3
    cls[moving & (gap_ms >= 50.0)] = 4
    result = {"hz": hz, "pairs": pairs, "seconds": round(pairs / hz, 3), "images": len(frames)}

    def summary(mask):
        n = int(mask.sum())
        c = cls[mask]
        m = max(int((c > 0).sum()), 1)
        return {"pixels": n, "moving": int((c > 0).sum()), "display": round(100.0 * (c == 1).sum() / m, 1),
                "field_60": round(100.0 * (c == 2).sum() / m, 1), "game_30": round(100.0 * (c == 3).sum() / m, 1),
                "slower": round(100.0 * (c == 4).sum() / m, 1)}

    def duty(mask):
        """The region's own cadence: the image pairs in which at least 3 of its pixels changed, as a fraction of the pairs between
        its first and last (its active stretch): 1.0 every image, ~60/hz every field, ~30/hz every game frame; and per second."""
        active = changed[:, mask].sum(axis=1) >= 3
        if active.sum() < 2:
            return {"active_pairs": int(active.sum())}
        at = np.nonzero(active)[0]
        span = int(at[-1] - at[0] + 1)
        return {"active_pairs": int(active.sum()), "span_pairs": span, "duty": round(float(active.sum()) / span, 2),
                "per_second": round(float(active.sum()) / span * hz, 1)}

    h, w = count.shape
    result["all"] = summary(np.ones(count.shape, bool))
    result["all"].update(duty(np.ones(count.shape, bool)))
    for name, (x0, y0, x1, y1) in (regions or {}).items():
        mask = np.zeros(count.shape, bool)
        mask[int(y0 * h):int(y1 * h), int(x0 * w):int(x1 * w)] = True
        result[name] = summary(mask)
        result[name].update(duty(mask))
    return result, cls, count


def heatmap(frame, cls, path):
    """The last image dimmed, each moving pixel coloured by its class: green display rate, yellow 60/s, blue 30/s, magenta slower."""
    from PIL import Image
    base = (frame.astype(np.float32) * 0.4).astype(np.uint8)
    for k, colour in ((1, (40, 255, 80)), (2, (255, 230, 40)), (3, (60, 120, 255)), (4, (255, 60, 220))):
        base[cls == k] = colour
    Image.fromarray(base).save(path)
    return path


SCENES = {}
COUNT = 120  # images per burst (a second at 120 Hz; the actions run 60 fields = 143 images at 144 Hz, so the burst always completes)
# Picture regions (x0, y0, x1, y1), fractions of the window at 4:3: the whole picture is the 3D plus everything drawn over it.
TOP, BOTTOM, LEFT, RIGHT = (0, 0, 1, 0.2), (0, 0.8, 1, 1), (0, 0, 0.25, 1), (0.75, 0, 1, 1)
CENTRE = (0.25, 0.2, 0.75, 0.8)
REGIONS = {"top": TOP, "bottom": BOTTOM, "left": LEFT, "right": RIGHT, "centre": CENTRE}
# The battle HUD (4:3 picture): gauges, BATTLE MODE, the figure, the lower-right panel, the targeting sphere's left edge and the 3D.
BATTLE = {"gauges": (0.02, 0.03, 0.47, 0.15), "battle_mode": (0.73, 0.03, 0.97, 0.10), "figure": (0.02, 0.82, 0.15, 1.0),
          "panel": (0.67, 0.69, 0.98, 0.98), "sphere_left": (0.08, 0.2, 0.3, 0.7), "centre": CENTRE}
# The modern menu's Ashley screen (layout units 1280 x 720 as fractions): list, model, info box, tabs, footer.
MODERN = {"list": (0.05, 0.28, 0.55, 0.72), "model": (0.57, 0.15, 0.88, 0.6), "info": (0.55, 0.62, 0.95, 0.9),
          "tabs": (0.05, 0.05, 0.95, 0.12), "footer": (0.05, 0.9, 0.95, 1.0)}


def scene(fn):
    SCENES[fn.__name__] = fn
    return fn


class Run:
    """One game on a simulated display, bursts measured while the scene plays."""

    def __init__(self, out, card, hz, interp, checkpoint="save_room", settings="", ui_menus=0, tag="x"):
        from checkpoints import launch_at
        self.out, self.hz, self.results = pathlib.Path(out), hz, {}
        d = self.out / tag
        shutil.rmtree(d, ignore_errors=True)
        d.mkdir(parents=True)
        self.dir = d
        (d / "settings.cfg").write_text("render_thread 2\npresent_pacing 1\naa off\nscreen_copy native\n"
                                        f"ui_menus {ui_menus}\ninterpolate {int(interp)}\n" + settings)
        copy = d / "card1.mcd"
        shutil.copyfile(card, copy)
        env = {"ROOD_SETTINGS": str(d / "settings.cfg"), "ROOD_AUDIO": "none", "ROOD_GI": "0", "ROOD_PRESENT_SIM_HZ": str(hz),
               "ROOD_OUT": str(d)}
        self.game = launch_at(checkpoint, card=copy, fast=True, log=d / "game.log", extra_env=env)
        self.game.call("graphics", interpolate=bool(interp), present_rate=0, present_pacing=1)
        self.interp = interp
        self.g = self.game
        self.regions = None

    def measure(self, label, action, regions=None, count=COUNT, before=None):
        if not self.interp:
            count = count // 2  # one image a field without in-betweens (59.94 a second whatever the display)
        if before:
            before()
        frames = burst(self.g, label.replace(" ", "_"), count, action, self.dir)
        res, cls, rate = analyse(frames, self.hz if self.interp else FIELD_HZ, regions or self.regions or REGIONS)
        heatmap(frames[-1], cls, self.dir / f"heat-{label.replace(' ', '_')}.png")
        self.results[label] = res
        return res

    def close(self):
        self.g.close()
        return self.results


def standard(g):
    """Leave the title and any prompt: the save room, field, nothing open."""
    g.run(60)


@scene
def field_walk(out, card, hz, interp):
    r = Run(out, card, hz, interp, tag="field_walk" + ("" if interp else "_c"))
    try:
        g = r.g
        g.run(60)
        r.measure("idle", lambda: g.run(60))
        r.measure("walk", lambda: (g.call("input", buttons=["up"], vsyncs=50), g.run(60)))
        r.measure("run turn", lambda: (g.call("input", buttons=["left"], vsyncs=40), g.run(60)))
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        results = r.close()
    return results


def open_menu(g):
    from menu_nav import top_command  # noqa: F401
    for _ in range(8):
        if g.value("vs_battle_menuState.currentMenu") & 0x3F != 0x3F:
            break
        g.press("triangle", vsyncs=3, settle=40)


@scene
def menu_classic(out, card, hz, interp):
    return menu(out, card, hz, interp, 0, "menu_classic")


@scene
def menu_modern(out, card, hz, interp):
    return menu(out, card, hz, interp, 1, "menu_modern")


def menu(out, card, hz, interp, modern, tag):
    r = Run(out, card, hz, interp, ui_menus=modern, tag=tag + ("" if interp else "_c"))
    r.regions = MODERN if modern else None
    try:
        g = r.g
        g.run(120)
        r.measure("menu open", lambda: (g.call("input", buttons=["triangle"], vsyncs=3), g.run(60)))
        g.run(40)
        r.measure("menu rest", lambda: g.run(60))
        r.measure("cursor down", lambda: (g.call("input", buttons=["down"], vsyncs=3), g.run(60)))
        r.measure("cursor held down", lambda: (g.call("input", buttons=["down"], vsyncs=30), g.run(60)))
        r.measure("enter submenu", lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(60)))
        r.measure("submenu cursor", lambda: (g.call("input", buttons=["down"], vsyncs=3), g.run(60)))
        r.measure("back out", lambda: (g.call("input", buttons=["cross"], vsyncs=3), g.run(60)))
        r.measure("menu close", lambda: (g.call("input", buttons=["cross"], vsyncs=3), g.run(60)))
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        results = r.close()
    return results


@scene
def battle_mode(out, card, hz, interp):
    """The save room: battle mode and an attack (the card's room, an enemy near): gauges, the targeting sphere, timing word."""
    r = Run(out, card, hz, interp, tag="battle_mode" + ("" if interp else "_c"))
    r.regions = BATTLE
    try:
        g = r.g
        g.run(60)
        r.measure("draw weapon", lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(60)))
        g.run(40)
        r.measure("battle idle", lambda: g.run(60))
        r.measure("target move", lambda: (g.call("input", buttons=["right"], vsyncs=3), g.run(60)))
        r.measure("attack", lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(120)), count=2 * COUNT)
        r.measure("attack second press", lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(120)), count=2 * COUNT)
        r.measure("leave battle mode", lambda: (g.call("input", buttons=["cross"], vsyncs=3), g.run(60)))
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        results = r.close()
    return results


GRID = {f"r{j}c{i}": (i / 4, j / 3, (i + 1) / 4, (j + 1) / 3) for j in range(3) for i in range(4)}


@scene
def hud_elements(out, card, hz, interp):
    """HUD elements summoned in the save room (RPC hud show, not held: they play out their own animation), with the look
    classic (the game's packets) and modern (the Lua claims' drawing): a 4 x 3 grid of regions, the cell(s) with the element."""
    results = {}
    for look in (0, 1):
        r = Run(out, card, hz, interp, ui_menus=look, tag=f"hud_elements_{look}" + ("" if interp else "_c"))
        r.regions = GRID
        try:
            g = r.g
            g.run(60)
            for kind, extra in (("damage", dict(value=123, pool="hp")), ("damage heal", dict(value=45, sign=1, pool="mp")),
                                ("status", dict(timing="success")), ("chain", dict(value=3)), ("buff", dict(value=1, stat="fire", slot="weapon"))):
                k = kind.split()[0]
                r.measure(f"{'modern' if look else 'classic'} {kind}",
                          lambda: (g.call("hud", action="show", kind=k, hold=False, **extra), g.run(60)))
        except Exception:
            import traceback
            traceback.print_exc()
        finally:
            results.update(r.close())
    return results


@scene
def combat(out, card, hz, interp):
    """Zone 9 room 18 (occlusion_smoke.py's fight: a Zombie comes): weapon drawn, attacks until hits land (damage numbers, MISS,
    the risk gauge, hit effects, the targeting sphere, the timing word)."""
    r = Run(out, card, hz, interp, tag="combat" + ("" if interp else "_c"))
    r.regions = dict(BATTLE, **{k: v for k, v in GRID.items() if k.startswith("r")})
    try:
        g = r.g
        g.call("room_goto", zone=9, room=18, enemies=True, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.press("circle", 3, 30)
        g.run(560)
        for k in range(8):
            r.measure(f"combat target {k}", lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(40)), count=COUNT)
            r.measure(f"combat attack {k}", lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(150)), count=2 * COUNT)
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        results = r.close()
    return results


def track_digit(frames, box, hz, colour):
    """Where a pop-up digit is in each image: the centroid of the pixels of its colour inside `box` (picture fractions). Returns
    (the images that show it moved from the image before, images with it, seconds they span)."""
    seq = []
    for f in frames:
        h, w, _ = f.shape
        c = f[int(box[1] * h):int(box[3] * h), int(box[0] * w):int(box[2] * w)].astype(int)
        m = colour(c)
        ys, xs = np.nonzero(m)
        seq.append((round(float(ys.mean()), 1), round(float(xs.mean()), 1)) if len(ys) >= 20 else None)
    seen = [x for x in seq if x]
    moved = sum(1 for a, b in zip(seq, seq[1:]) if a and b and a != b)
    return moved, len(seen), len(seen) / hz


@scene
def popups(out, card, hz, interp):
    """Battle number pop-ups over Ashley in the save room, made by the game's own status ticks (damage_numbers_smoke.py's route):
    a damage number (poison: white) and a heal number (regen: green), classic and modern look. The digit's place is tracked per
    image (its colour inside a box over Ashley's right shoulder): how many images show it somewhere new, per second."""
    import damage_numbers_smoke as D
    results = {}
    for look in (0, 1):
        r = Run(out, card, hz, interp, ui_menus=look, tag=f"popups_{look}" + ("" if interp else "_c"))
        try:
            g = r.g
            s = D.Session.__new__(D.Session)
            s.out, s.g = r.dir, g
            g.run(60)

            def start(bit):
                st = g.value(D.ACTOR2 + ".statuses")
                g.store(D.ACTOR2 + ".statuses", st | bit)
                g.store(D.ACTOR2 + ".statusTimers[5]", 2)
                for _ in range(400):
                    g.run(1)
                    if s.count() and s.label()["kind"] == 1:
                        break
                g.store(D.ACTOR2 + ".statuses", st & ~bit)
            for name, bit, hp, colour in (("damage", D.POISON, 100, lambda c: c.min(axis=2) > 180),
                                          ("heal", D.REGEN, 40, lambda c: (c[..., 1] > 150) & (c[..., 0] < 100) & (c[..., 2] < 100))):
                g.store(D.ACTOR2 + ".currentHP", hp)
                start(bit)
                frames = burst(g, f"{name}", 60, lambda: g.run(34), r.dir)
                moved, seen, seconds = track_digit(frames, (0.485, 0.25, 0.525, 0.62), hz if interp else FIELD_HZ, colour)
                label = f"{'modern' if look else 'classic'} {name} digit"
                r.results[label] = {"images_with_digit": seen, "images_that_moved_it": moved, "moves_per_second": round(moved / max(seconds, 1e-9), 1)}
                g.run(60)
        except Exception:
            import traceback
            traceback.print_exc()
        finally:
            results.update(r.close())
    return results


@scene
def map_screen(out, card, hz, interp):
    """The Map command of the field menu: the game's own (classic) and the modern Map frame; scrolling the map and the cursor."""
    from menu_nav import top_command, MAP_COMMAND
    results = {}
    for look in (0, 1):
        r = Run(out, card, hz, interp, ui_menus=look, tag=f"map_{look}" + ("" if interp else "_c"))
        r.regions = {"left": LEFT, "centre": CENTRE, "right": RIGHT, "top": TOP, "bottom": BOTTOM}
        name = "modern" if look else "classic"
        try:
            g = r.g
            g.run(120)
            for _ in range(8):
                if g.value("vs_battle_menuState.currentMenu") & 0x3F != 0x3F:
                    break
                g.press("triangle", vsyncs=3, settle=40)
            g.run(40)
            top_command(g, MAP_COMMAND)
            r.measure(f"{name} map open", lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(60)))
            g.run(40)
            r.measure(f"{name} map rest", lambda: g.run(60))
            r.measure(f"{name} map scroll", lambda: (g.call("input", buttons=["right"], vsyncs=40), g.run(60)))
            r.measure(f"{name} map zoom", lambda: (g.call("input", buttons=["r1"], vsyncs=20), g.run(60)))
        except Exception:
            import traceback
            traceback.print_exc()
        finally:
            results.update(r.close())
    return results


@scene
def title(out, card, hz, interp):
    r = Run(out, card, hz, interp, checkpoint="title", tag="title" + ("" if interp else "_c"))
    try:
        g = r.g
        r.measure("title rest", lambda: g.run(60))
        r.measure("title cursor", lambda: (g.call("input", buttons=["down"], vsyncs=3), g.run(60)))
        r.measure("new game fade", lambda: (g.call("input", buttons=["up"], vsyncs=3), g.run(10), g.call("input", buttons=["circle"], vsyncs=3), g.run(100)),
                  count=2 * COUNT)
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        results = r.close()
    return results


@scene
def dialogue(out, card, hz, interp):
    """The opening's first talk bubble zooming in and its text."""
    r = Run(out, card, hz, interp, checkpoint="first_bubble", tag="dialogue" + ("" if interp else "_c"))
    try:
        g = r.g
        r.measure("bubble zoom in", lambda: g.run(60), count=COUNT)
        r.measure("bubble text", lambda: g.run(60), count=COUNT)
        r.measure("bubble text 2", lambda: g.run(60), count=COUNT)
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        results = r.close()
    return results


@scene
def fight(out, card, hz, interp):
    """New Game to the prologue fight (vsync ~12000, glow_stability_smoke.py's route), then attacks."""
    r = Run(out, card, hz, interp, checkpoint="title", tag="fight" + ("" if interp else "_c"))
    r.regions = BATTLE
    try:
        g = r.g
        g.press("start")
        while g.status()["vsync"] < 12000:
            g.press("circle", 2, 100)
        r.measure("fight idle", lambda: g.run(60))
        for k in range(6):
            r.measure(f"fight attack {k}", lambda: (g.call("input", buttons=["circle"], vsyncs=2), g.run(150)), count=2 * COUNT)
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        results = r.close()
    return results





def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("scenes", nargs="*")
    parser.add_argument("--hz", type=float, default=144.0)
    parser.add_argument("--out", default=None)
    parser.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
    parser.add_argument("--control", action="store_true")
    parser.add_argument("--list", action="store_true")
    args = parser.parse_args()
    if args.list:
        print("\n".join(SCENES))
        return 0
    os.environ.setdefault("ROOD_ARCH", "64")
    out = pathlib.Path(args.out or os.environ.get("ROOD_OUT") or ROOT / "pc/build/present-steps")
    out.mkdir(parents=True, exist_ok=True)
    os.environ["ROOD_OUT"] = str(out)
    results = {}
    for name in args.scenes or list(SCENES):
        for interp in ((True, False) if args.control else (True,)):
            tag = name + ("" if interp else "-control")
            results[tag] = SCENES[name](out, args.card, args.hz, interp)
            print(json.dumps({tag: results[tag]}, indent=1), flush=True)
    (out / "present_steps.json").write_text(json.dumps(results, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
