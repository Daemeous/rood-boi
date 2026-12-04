#!/usr/bin/env python3
"""pc/tools/blender/subdivide_preview.py on the stand-in figure (pc/tools/blender/standin_figure.py): the export's part ids read, the .blend
and the three sheets written. Skipped when Blender is not installed.

    python3 pc/tests/subdivide_preview_test.py"""
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
BLENDER = shutil.which("blender") or "/usr/bin/blender"


def main():
    if not pathlib.Path(BLENDER).exists() and not shutil.which("blender"):
        print("subdivide_preview_test: skipped (no blender)")
        return 0
    with tempfile.TemporaryDirectory() as tmp:
        tmp = pathlib.Path(tmp)
        done = subprocess.run([sys.executable, str(ROOT / "pc/tools/blender/standin_figure.py"), str(tmp / "figure")],
                              capture_output=True, text=True)
        assert done.returncode == 0, done.stderr
        done = subprocess.run(["nice", "-n", "19", BLENDER, "-b", "--threads", "2", "-P", str(ROOT / "pc/tools/blender/subdivide_preview.py"), "--",
                               str(tmp / "figure"), "--out", str(tmp / "out"), "--cell", "160", "--levels", "1"],
                              capture_output=True, text=True, timeout=300)
        assert done.returncode == 0 and "Traceback" not in done.stdout + done.stderr, done.stdout[-2000:] + done.stderr[-2000:]
        assert "18 parts" in done.stdout, done.stdout[-1000:]
        for name in ("subdivide_preview.blend", "sheet_modes.png", "sheet_crease.png", "sheet_levels.png"):
            f = tmp / "out" / name
            assert f.exists() and f.stat().st_size > 1000, f"{name} missing or empty"
    print("subdivide_preview_test: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
