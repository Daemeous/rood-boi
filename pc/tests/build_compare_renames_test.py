#!/usr/bin/env python3
"""Short comparison against a pre-rename Linux probe (e.g. 648e6a33a).

    python3 pc/tests/build_compare_renames_test.py OLD_BINARY [--old-plugins DIR]

Build both probes with build_boot.py --arch 64 --battle first. The state
lane visits the Data menu and the cast lane drives the first spell.
"""
import argparse
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("old", type=pathlib.Path)
    parser.add_argument("--old-plugins", type=pathlib.Path)
    args = parser.parse_args()
    compare = [sys.executable, str(ROOT / "pc/tools/build_compare.py"), str(args.old.resolve())]
    if args.old_plugins:
        compare += ["--old-plugins", str(args.old_plugins.resolve())]
    subprocess.run([*compare, "--states", "--seconds", "1", "--menus", "data"], cwd=ROOT, check=True)
    subprocess.run([*compare, "--casts", "spells", "--cast-limit", "1"], cwd=ROOT, check=True)


if __name__ == "__main__":
    main()
