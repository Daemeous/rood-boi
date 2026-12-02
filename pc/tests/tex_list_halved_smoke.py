#!/usr/bin/env python3
"""A native list that reads the texture resources reads the halved pages too (pc/src/gpu_hw.c tex_list_visit, halved_page).

    python3 pc/tests/tex_list_halved_smoke.py [--card pc/save/card1.mcd]

The geometry shader halves the UVs of a polygon with distance and reads the page before its own (native.geom: tpage - 1, same CLUT): a page no polygon names, so the list's
walk of its pages did not bring it up to date. A save point's column (zone 45 room 0) drew thin, or not at all for seconds, through the resources after a save state was
restored: the page it halves to was not a current resource (layer 0, or a version long gone). ROOD_TEX_CHECK=1 audits every resource list draw, without filling: the log must say
that no page a list can read, nor its halved page, was not current. The save room is entered, a moment marked and rewound to (the picture memory fed to the store whole), and
the lists drawn after it are audited too. Vulkan only."""
import argparse
import pathlib
import re
import shutil
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from checkpoints import launch_at  # noqa: E402
from port_arena_smoke import default_card  # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_card()))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(tempfile.mkdtemp(prefix="tex-list-halved-"))
    shutil.copyfile(args.card, out / "card1.mcd")
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    game = launch_at("save_room", card=out / "card1.mcd", fast=True, log=out / "game.log",
                     extra_env={"ROOD_TEX_CHECK": "1", "ROOD_TEX_RESOURCES": "1", "ROOD_GI": "0"})
    try:
        game.run(240)
        game.pause(True)
        game.mark()
        game.run(60)
        for _ in range(3):
            game.rewind()
            game.run(120)
    finally:
        game.close()
    log = (out / "game.log").read_text(errors="replace")
    audit = re.findall(r"\[tex\] list audit: (\d+) pages and their halved pages checked, (\d+) were not current", log)
    check(bool(audit), "the audit ran and reported at exit")
    if audit:
        checked, stale = map(int, audit[-1])
        check(checked > 100, f"{checked} pages of resource lists audited")
        check(stale == 0, f"no page a list reads, nor its halved page, was not a current resource ({stale})")
    for line in [l for l in log.splitlines() if "which is not current" in l][:8]:
        print(line)
    print(f"{len(failures)} failure(s)" if failures else "tex_list_halved_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
