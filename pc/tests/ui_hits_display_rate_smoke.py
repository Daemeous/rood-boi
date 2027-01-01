#!/usr/bin/env python3
"""The modern menus' hit lists at the display's rate (pc/src/ui/ui_*_draw.cpp visual_pass()).

    python3 pc/tests/ui_hits_display_rate_smoke.py [--card CARD] [--out DIR]

The images between two builds are visual passes: the menus drawn again at an in-between moment (their glides further on), reading
no input and publishing nothing. The pointer's hit rectangles are the full build's (what a click is tested against on the next
build); a pass that published them would hand out glide positions that no build ever had.

On a simulated 144 Hz display (ROOD_PRESENT_SIM_HZ), the Score screen's Bestiary list with a focus move (the list glides), played
with frame interpolation (visual passes between the builds) and without (the builds alone), the same inputs: after each field the RPC's
hit rectangles (ui_menu system.score.hits) are the same in both runs. SKIP (77) without the card; needs the 64-bit Vulkan build."""
import argparse
import os
import pathlib
import sys
import tempfile

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from card_fixtures import card_guard  # noqa: E402
import ui_score_smoke as score  # noqa: E402
from ui_bestiary_viewer_smoke import ALL_KILLED, to_bestiary  # noqa: E402

STEPS = 4


def play(out, card, interp):
    settings = out / f"settings-{interp}.cfg"
    settings.write_text("render_thread 2\npresent_pacing 1\naa off\n")
    env = {"ROOD_SETTINGS": str(settings), "ROOD_TEST_INTERPOLATE": str(int(interp)), "ROOD_AUDIO": "none", "ROOD_GI": "0", "ROOD_PRESENT_SIM_HZ": "144"}
    s = score.Session(f"hits{interp}", out, card, env, modern=True)
    try:
        g = s.game
        g.call("graphics", interpolate=bool(interp), present_rate=0, present_pacing=1)
        s.fixture("fresh", 1, [0] * 8, kill_flags=ALL_KILLED)
        s.open()
        to_bestiary(s)
        g.run(60)
        rows = []
        for _ in range(14):  # (the list scrolls once the hand passes its visible rows)
            g.call("input", buttons=["down"], vsyncs=3)
            for _ in range(STEPS):
                g.run(1)
                g.wait_presents(3)  # (images between two builds: visual passes on the interpolating run)
                sc = s.score() or {}
                rows.append((sc.get("focus"), [(h["kind"], h["index"], round(h["x0"], 1), round(h["y0"], 1), round(h["x1"], 1),
                                                round(h["y1"], 1)) for h in sc.get("hits", [])]))
            g.run(20)
        return rows
    finally:
        s.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", type=pathlib.Path)
    parser.add_argument("--out")
    args = parser.parse_args()
    if not args.card or not args.card.exists():
        print("SKIP: no memory card (--card)")
        return 77
    out = pathlib.Path(args.out) if args.out else pathlib.Path(tempfile.mkdtemp(prefix="hits-"))
    out.mkdir(parents=True, exist_ok=True)
    failures = 0
    with card_guard(out / "cards", source=args.card) as cards:
        full = play(out, str(cards.card1), 0)
        mid = play(out, str(cards.card1), 1)
    moving = sum(1 for a, b in zip(full, full[1:]) if a[1] != b[1])
    print(f"{'PASS' if moving else 'FAIL'}: the focus move changes the hit rectangles ({moving} of {len(full) - 1} steps)")
    failures += not moving
    differ = [i for i, (a, b) in enumerate(zip(full, mid)) if a != b]
    print(f"{'PASS' if not differ else 'FAIL'}: at the display's rate the full build's rows are published, as at the game's ({len(differ)} of "
          f"{len(full)} steps differ{': step %d' % differ[0] if differ else ''})")
    failures += bool(differ)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
