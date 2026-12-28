#!/usr/bin/env python3
"""The glyph worker (pc/src/glyph_worker.c) built with ThreadSanitizer and stressed with real glyph fields (glyph_worker_tsan.c):
fields taken are the bytes the calling thread makes, a replaced list's never come back, a list left alone comes back whole,
a stop comes within a glyph's time.

    python3 pc/tests/glyph_worker_tsan.py
"""
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
out = ROOT / "pc/build/tests/glyph_worker_tsan"
out.mkdir(parents=True, exist_ok=True)
binary = out / "glyph_worker_tsan"
msdf = ROOT / "pc/third_party/msdfgen"
flags = ["-fsanitize=thread", "-O1", "-g", "-I" + str(ROOT / "pc/src"), "-I" + str(ROOT / "pc/third_party/imgui")]
objects = []
for source, compiler, extra in [(ROOT / "pc/src/glyph_worker.c", "gcc", ["-Wall", "-Werror"]),
                                (ROOT / "pc/tests/glyph_worker_tsan.c", "gcc", ["-Wall", "-Werror", "-Wno-unused-function"]),  # (stb_truetype STBTT_STATIC: the functions it does not call)
                                (ROOT / "pc/src/ui_msdf.cpp", "g++", ["-DMSDFGEN_PUBLIC=", "-I" + str(msdf)])] + \
        [(s, "g++", ["-DMSDFGEN_PUBLIC=", "-I" + str(msdf)]) for s in sorted((msdf / "core").glob("*.cpp"))]:
    obj = out / (source.stem + ".o")
    build = subprocess.run([compiler, *flags, *extra, "-c", str(source), "-o", str(obj)], capture_output=True, text=True)
    if build.returncode:
        print(build.stdout, build.stderr)
        sys.exit(1)
    objects.append(str(obj))
link = subprocess.run(["g++", "-fsanitize=thread", "-o", str(binary), *objects, "-lpthread"], capture_output=True, text=True)
if link.returncode:
    print(link.stdout, link.stderr)
    sys.exit(1)
run = subprocess.run([str(binary), str(ROOT / "pc/third_party/fonts/AsapCondensed/AsapCondensed-Bold.ttf")],
                     capture_output=True, text=True, timeout=600)
print(run.stdout.strip())
if run.returncode or "ThreadSanitizer" in run.stderr:
    print(run.stderr[-3000:])
    print("FAIL: glyph_worker_tsan")
    sys.exit(1)
print("PASS: glyph_worker_tsan")
