#!/usr/bin/env python3
"""The committed string headers (pc/names/string_headers: names and offsets) and table sizes against the user's disc files.

A different disc, or a changed key list, makes the offsets drift; this says so. SKIP (77) without the extracted tree."""
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]


def main():
    if not (ROOT / "data/MENU/ITEMNAME.BIN").exists():
        print("SKIP: no extracted disc (python3 pc/tools/extract_disc.py)")
        return 77
    return subprocess.run([sys.executable, str(ROOT / "pc/tools/string_assets.py"), "--check"]).returncode


if __name__ == "__main__":
    sys.exit(main())
