#!/usr/bin/env python3
"""The battle's floating words drawn as text (gpu_hw.c ui_label_line, ui_miss_word, ui_word; hud_bridge.c publish_hud_text; ui_text.c
pc_ui_text_label_line; README "2D / UI").

    python3 pc/tests/status_labels_smoke.py [--card pc/build/test-saves] [--shots DIR]

The combat labels (BATTLE.PRG vs_battle_drawActorStatusLabel: Poison, ATTACK 50%, STR-down, +Air, ...: pictures of words, one or two
pieces of a 4-bit page) and MISS (vs_battle_drawLockedFloatingLabel: the small capitals' letters) over Ashley, from the card's save room
on a simulated 144 Hz display at 16:9 with interpolation. Each label of the game's table (vs_battle_statusLabelLayouts, the look's
"labels") is spawned as the game's spawner makes one (classic_parity.spawn_word) and, held:

- ui_text font: its words (the look's "words" of its pieces) are drawn as one line of text (RPC ui_text label_lines: the text, a glyph
  for each letter), none of its pieces drawn as the picture or matched to the fixed labels (RPC ui_text labels_drawn has none of the
  status labels' words), centred where the game centres the label (the HUD element's call_x) and over the point the game projects from
  Ashley's anchor (call_y inside the line);
- MISS: set as one word of the small capitals (RPC ui_text words: MISS);
- a 96-image burst while a label lives: the line is drawn in every presented image (label_line_glyphs grows by its glyphs an image) and
  the picture has it in each;
- ui_text original: the game's pictures (no line is set).

The battle's other words (hud show: the game's records), each held: two timing words and two chain counts (vs_battle_drawAbilityTimingResult,
vs_battle_drawChainCount: set as words of the status style from their HUD records: RPC ui_text status_glyphs grows at each image), two
equipment stat changes (vs_battle_drawEquipmentStatChange: slot and stat pictures, sign, digits) and the battle-mode word
(vs_battle_drawBattleHud): one line each where the game draws it; for every one the item census (RPC item_census) finds none of its
glyphs drawn as the game's quads and more held by records. A timing word's slide in changes the picture in most images (the display's
rate, not a game frame's). ui_text original: the game's glyphs and pictures.

--shots keeps an image of each label (game imagery: keep it out of git)."""
import argparse
import json
import os
import pathlib
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
import present_steps as PS  # noqa: E402
from classic_parity import battle_mode_fixture, spawn_word  # noqa: E402

LOOK = json.loads((ROOT / "pc/assets/ui/classic_actor_word.json").read_text())
# The status labels' own words (page 448, 256 of ui_labels.h): the fixed labels must not draw them while the line does.
STATUS_WORDS = {"Quicken", "Silent", "Paralysis", "Poison", "-up", "Numbness", "Curse", "Magic", "Ward", "Equip", "-down", "Air", "Fire",
                "Earth", "Water", "Resist", "Regenerate", "ATTACK", "Parry", "MOVE", "200%", "50%"}
BURST = 96

failures = []


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def expected_text(index):
    pieces = LOOK["labels"][index][1:]
    return "".join(LOOK["words"][p] for p in pieces).rstrip()


def clear_labels(g):
    g.store("vs_battle_floatingLabelCount", 0)
    g.run(2)


def word_element(g):
    for e in g.call("hud", action="list")["elements"]:
        if e["kind"] == "actor_word":
            return e
    return None


def line_of(g, text):
    lines = [l for l in g.call("ui_text")["label_lines"] if l["text"] == text]
    return max(lines, key=lambda l: l["vsync"]) if lines else None


def label_check(g, index, shots, lowered=False):
    text = expected_text(index)
    clear_labels(g)
    spawn_word(g, kind=2, flags=1 if lowered else 0, index=index)
    g.run(12)  # past its slide in (age 4), held
    e = word_element(g)
    line = line_of(g, text)
    what = f"label {index} {text!r}{' (lowered)' if lowered else ''}"
    if not check(e is not None and line is not None, f"{what}: drawn as a line of text ({line})"):
        return
    letters = sum(c != " " for c in text)
    check(line["glyphs"] == letters, f"{what}: a glyph for each letter ({line['glyphs']}, {letters})")
    x0, y0, x1, y1 = line["placed"]
    centre = (x0 + x1) / 2
    check(abs(centre - (e["call_x"] + LOOK["place"]["dx"])) <= 2.0 and y0 < e["call_y"] < y1,
          f"{what}: over the game's point for it (line {x0:.1f}..{x1:.1f} x {y0:.1f}..{y1:.1f}; point {e['call_x']}, {e['call_y']})")
    if shots:
        g.present_screenshot(shots / f"label{index:02d}{'-lowered' if lowered else ''}.png")


def miss_check(g, run, shots):
    clear_labels(g)
    before = g.call("ui_text")["word_glyphs"]
    spawn_word(g, kind=1, flags=2, index=12)
    g.run(10)
    path = run.dir / "lines.json"
    g.call("ui_text", lines=str(path))
    words = [w["text"] for w in json.loads(path.read_text()).get("words", [])]
    after = g.call("ui_text")["word_glyphs"]
    check("MISS" in words and after > before, f"MISS: set as a word of the small capitals (words {words}, word_glyphs +{after - before})")
    if shots:
        g.present_screenshot(shots / "miss.png")


def label_mask(frame, box, ref):
    h, w = frame.shape[:2]
    x0, y0, x1, y1 = box
    area = np.s_[max(0, int(y0)):min(h, int(y1)), max(0, int(x0)):min(w, int(x1))]
    return np.count_nonzero(np.abs(frame[area].astype(int) - ref[area].astype(int)).max(axis=2) > 60)


def display_rate(g, run):
    clear_labels(g)
    ref = PS.burst(g, "before", 4, lambda: g.run(4), run.dir)[-1]
    text = expected_text(1)
    start = g.call("ui_text")["label_line_glyphs"]
    frames = PS.burst(g, "label", BURST, lambda: (spawn_word(g, kind=2, index=1), g.run(40)), run.dir)
    line = line_of(g, text)
    end = g.call("ui_text")["label_line_glyphs"]
    if not check(len(frames) == BURST and line is not None, f"display rate: {len(frames)} images, line {line}"):
        return
    # Where it is on the picture: the view (16:9: compressed about the middle by 3/4) at the picture's scale.
    h, w = frames[0].shape[:2]
    x0, y0, x1, y1 = line["placed"]
    k = 0.75
    sx, sy = w / 320, h / 240
    box = ((160 + (x0 - 160) * k) * sx - 8, y0 * sy - 8, (160 + (x1 - 160) * k) * sx + 8, y1 * sy + 8)
    # (from its first image: the burst starts as it is spawned)
    counts = [label_mask(f, box, ref) for f in frames]
    first = next((i for i, c in enumerate(counts) if c >= 50), None)
    shown = counts[first:] if first is not None else []
    check(first is not None and first <= 8 and all(c >= 50 for c in shown),
          f"display rate: the words are on the picture from image {first} to the burst's end "
          f"(least {min(shown) if shown else 0} changed pixels in its box)")
    # (each image from its first on, and the few the present pass drew after the burst's last before the reply)
    images = (end - start) / line["glyphs"]
    check(first is not None and images >= BURST - first,
          f"display rate: the line is drawn in every presented image ({images:.1f} images' glyphs, {BURST - (first or 0)} images with it)")
    Image.fromarray(frames[min(len(frames) - 1, (first or 0) + 30)]).save(run.dir / "label.png")


# The battle's other words (hud show: the game's spawners' records): (kind, show args, text).
BATTLE_WORDS = [("status", {"timing": "slow"}, "SLOW!"), ("status", {"timing": "success", "variant": 3}, "RIGHT ON!"),
                ("chain", {"count": 3}, "3 CHAINS"), ("chain", {"count": 1}, "1 CHAIN"),
                ("buff", {"slot": "BODY", "stat": "FIRE", "value": 3, "sign": 1}, "BODY FIRE +3"),
                ("buff", {"slot": "WEAPON", "stat": "DARKNESS", "value": 12, "sign": -1}, "WEAPON DARKNESS -12"),
                ("battle_mode", None, "BATTLE MODE")]
# Where the game draws the battle-mode word's middle (game pixels: vs_battle_drawBattleHud's picture from 236, 73 wide); the stat change
# starts at 8 (vs_battle_drawEquipmentStatChange).
MIDDLES = {"battle_mode": 236 + 73 / 2}


def census(g, vsyncs=16):
    """Glyphs drawn as the game's quads (free) and held by a native presenter's record (claimed) over `vsyncs` (RPC item_census)."""
    g.call("item_census", on=True, reset=True)
    g.run(vsyncs)
    r = g.call("item_census", on=False)
    return sum(s.get("glyphs_free", 0) for s in r["sites"]), sum(s.get("glyphs_claimed", 0) for s in r["sites"])


def show_word(g, kind, args, hold=True, age=10):
    if kind == "battle_mode":
        battle_mode_fixture(g, mode=1, step=4)
    else:
        g.call("hud", action="show", kind=kind, hold=hold, age=age, **args)


def hide_word(g, kind):
    if kind == "battle_mode":
        battle_mode_fixture(g, mode=0, step=0)
    else:
        g.call("hud", action="clear", kind=kind)
    g.run(30)


def battle_words(g, shots):
    clear_labels(g)
    g.run(30)
    free0, claimed0 = census(g)
    for kind, args, text in BATTLE_WORDS:
        show_word(g, kind, args)
        g.run(12)
        status0, lines0 = g.call("ui_text")["status_glyphs"], g.call("ui_text")["label_line_glyphs"]
        free, claimed = census(g)
        reply = g.call("ui_text")
        letters = len(text.replace(" ", ""))
        check(free <= free0 and claimed > claimed0,
              f"{text}: none of its glyphs drawn as the game's quads (census: {free} free, {claimed} claimed; {free0}, {claimed0} without it)")
        if kind in ("status", "chain"):
            grown = reply["status_glyphs"] - status0
            check(grown >= letters * 16, f"{text}: set in the status style from its record at each image ({grown} glyphs in 16 vsyncs)")
        else:
            line = next((l for l in reply["label_lines"] if l["text"] == text), None)
            grown = reply["label_line_glyphs"] - lines0
            if check(line is not None and line["glyphs"] == letters and grown >= letters * 16,
                     f"{text}: one line of text ({line and line['glyphs']} glyphs, {grown} in 16 vsyncs)"):
                x0, y0, x1, y1 = line["placed"]
                if kind == "buff":
                    left = 8
                    check(abs(x0 - left) < 4 and 166 < (y0 + y1) / 2 < 180,
                          f"{text}: where the game draws it (left {x0:.1f}, middle row {(y0 + y1) / 2:.1f})")
                else:
                    check(abs((x0 + x1) / 2 - MIDDLES[kind]) < 2 and x1 < 320,
                          f"{text}: where the game draws it (middle {(x0 + x1) / 2:.1f}, right {x1:.1f})")
        if shots:
            g.present_screenshot(shots / f"{kind}-{text.replace(' ', '_').replace('!', '')}.png")
        hide_word(g, kind)


def battle_word_rate(g, run):
    """A timing word's slide in at the display's rate: the word's corner of the picture changes in most images, not once a game frame."""
    clear_labels(g)
    g.run(30)
    frames = PS.burst(g, "slide", 32, lambda: (g.call("hud", action="show", kind="status", timing="slow", hold=False, age=0),
                                               g.run(12)), run.dir)
    h, w = frames[0].shape[:2]
    area = np.s_[int(40 * h / 240):int(64 * h / 240), 0:int(w * 0.4)]
    changes = [np.count_nonzero(np.abs(a[area].astype(int) - b[area].astype(int)).max(axis=2) > 40) for a, b in zip(frames, frames[1:])]
    moving = sum(1 for c in changes[:24] if c > 20)
    check(moving >= 10, f"SLOW! slides in at the display's rate ({moving} of the first 24 images changed; {changes[:24]})")
    hide_word(g, "status")


def battle_words_original(g):
    g.call("graphics", ui_text="original")
    for kind, args, text in (BATTLE_WORDS[0], BATTLE_WORDS[4]):
        start = g.call("ui_text")
        show_word(g, kind, args)
        g.run(12)
        end = g.call("ui_text")
        check(end["status_glyphs"] == start["status_glyphs"] and end["label_line_glyphs"] == start["label_line_glyphs"],
              f"ui_text original: {text} the game's glyphs and pictures, not set")
        hide_word(g, kind)
    g.call("graphics", ui_text="font")


def original(g):
    g.call("graphics", ui_text="original")
    clear_labels(g)
    start = g.call("ui_text")["label_line_glyphs"]
    spawn_word(g, kind=2, index=1)
    g.run(12)
    end = g.call("ui_text")["label_line_glyphs"]
    check(end == start, f"ui_text original: the game's pictures, no line set ({end - start} glyphs)")
    g.call("graphics", ui_text="font")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", type=pathlib.Path, default=default_save())
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(os.environ.get("ROOD_OUT", "pc/build/status_labels")))
    parser.add_argument("--shots", help="keep an image of each label here (game imagery: keep it out of git)")
    args = parser.parse_args()
    if not args.card.is_file():
        print("SKIP: no test card")
        return 77
    shots = pathlib.Path(args.shots).resolve() if args.shots else None
    if shots:
        shots.mkdir(parents=True, exist_ok=True)
    os.environ["ROOD_WINDOW"] = "1280x720"
    run = PS.Run(args.out.resolve(), args.card, 144, True, settings="view_aspect 16:9\nui_text font\n", tag="16x9")
    try:
        g = run.g
        g.run(120)
        if not check(g.call("graphics")["view"]["n"] == 250000, "16:9"):
            return 1
        for index in range(len(LOOK["labels"])):
            label_check(g, index, shots)
        label_check(g, 5, shots, lowered=True)
        drawn = set(g.call("ui_text")["labels_drawn"]) & STATUS_WORDS
        check(not drawn, f"no status label's picture matched to the fixed labels ({sorted(drawn)})")
        miss_check(g, run, shots)
        display_rate(g, run)
        original(g)
        battle_words(g, shots)
        battle_word_rate(g, run)
        battle_words_original(g)
        log = (run.dir / "game.log").read_text(errors="replace")
        check("[crash]" not in log and g.status()["vsync"] > 0, "the game is still running")
    finally:
        run.close()
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
