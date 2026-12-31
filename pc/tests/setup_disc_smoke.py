#!/usr/bin/env python3
"""Checking and unpacking the player's disc image in the game itself (pc/src/setup_disc.c), through its command line:

    rood --setup check IMAGE           rood --setup unpack IMAGE ROOT           rood --setup sha256-selftest

    python3 pc/tests/setup_disc_smoke.py [--exe rood_battle_probe]

Every failure is one sentence that says what to do, never an exception or a digest. An unpacked tree is byte for byte what
extract_disc.py writes, and is marked (data/.unpacked) only once every file has matched its digest: not after a damaged file, a full
disk, a cancel or a kill, and the next unpack goes on where that one stopped. No window, no GPU.

The image is ROOD_DISC or disks/SLUS-01040.bin (skipped without one). Changed copies of it live in the test's own folder and are deleted."""
import argparse
import json
import os
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from rood_rpc import OUT  # noqa: E402

SECTOR = 2352
IMAGE = pathlib.Path(os.environ.get("ROOD_DISC") or ROOT / "disks/SLUS-01040.bin")
failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)


def places():
    rows = {}
    for line in (ROOT / "pc/names/disc_files.tsv").read_text(encoding="utf-8").splitlines():
        if line and not line.startswith("#"):
            path, kind, first, sectors, size = line.split("\t")
            rows[path] = int(first), int(sectors), int(size), kind
    return rows


PLACES = places()


def flip(image, path):
    """Turns one bit of the first data byte of a file of the image (and back)."""
    with image.open("r+b") as f:
        at = PLACES[path][0] * SECTOR + 24
        f.seek(at)
        byte = f.read(1)[0]
        f.seek(at)
        f.write(bytes([byte ^ 1]))


def files_of(tree):
    return sorted(p.relative_to(tree).as_posix() for p in tree.rglob("*") if p.is_file())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=pathlib.Path, default=ROOT / "pc/build/boot64/rood_battle_probe")
    args = parser.parse_args()
    if not IMAGE.exists():
        print("SKIP: no disc image")
        return 77
    out = OUT / "setup_disc"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)

    def setup(*words, env=None):
        run = subprocess.run([str(args.exe.resolve()), "--setup", *map(str, words)], cwd=ROOT, capture_output=True, text=True,
                             env={**os.environ, **(env or {})}, timeout=600)
        lines = [json.loads(line) for line in run.stdout.splitlines()]
        result = lines[-1] if lines else {"result": None, "message": run.stderr[-300:]}
        if words[0] != "sha256-selftest":
            text = result.get("message") or ""
            check((run.returncode == 0) == (result["result"] == "OK"), f"{words[0]}: exit {run.returncode} with {result['result']}")
            check(text.endswith(".") and not any(w in text.lower() for w in ("errno", "sha", "exception", "0x")),
                  f"a sentence: {text}")
        return result, [line for line in lines[:-1] if "progress" in line]

    try:
        result, _ = setup("sha256-selftest")
        check(result["result"] == "OK", "SHA-256 gives FIPS 180-4's three digests")

        # ---- check ----
        result, _ = setup("check", IMAGE)
        check(result["result"] == "OK" and result["serial"] == "SLUS-01040", "the image passes")
        folder = out / "my games é"
        folder.mkdir()
        link = folder / "Vagrant Story (USA) é.bin"
        link.symlink_to(IMAGE.resolve())
        result, _ = setup("check", link)
        check(result["result"] == "OK", "a path with spaces and an accent")
        cue = folder / "disc.cue"
        cue.write_text(f'\ufeffFILE "{link.name}" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n', encoding="utf-8")
        result, _ = setup("check", cue)
        check(result["result"] == "OK", "a .cue: the .bin its FILE line names")
        cue.write_text('FILE "gone.bin" BINARY\n')
        result, _ = setup("check", cue)
        check(result["result"] == "NO_FILE" and "gone.bin" in result["message"], "a .cue whose .bin is missing names it")
        result, _ = setup("check", out / "nothing.bin")
        check(result["result"] == "NO_FILE", "no such file")

        iso = out / "disc.iso"
        with IMAGE.open("rb") as f, iso.open("wb") as o:
            for lba in range(200):
                f.seek(lba * SECTOR + 24)
                o.write(f.read(2048))
        result, _ = setup("check", iso)
        check(result["result"] == "ISO" and "BIN/CUE" in result["message"], "2048-byte sectors")
        other = out / "other.bin"
        other.write_bytes(b"CHDx" * 100000)
        result, _ = setup("check", other)
        check(result["result"] == "NOT_RAW" and "BIN/CUE" in result["message"], "not a disc image at all")
        other.write_bytes(b"")
        result, _ = setup("check", other)
        check(result["result"] == "NOT_RAW", "an empty file")

        copy = out / "changed.bin"
        with IMAGE.open("rb") as f:
            head = bytearray(f.read(200 * SECTOR))
        at = PLACES["SYSTEM.CNF"][0] * SECTOR + 24
        cnf = bytes(head[at:at + 68])
        for name, serial, words in ((b"SLES_027.54", "SLES-02754", ("European", "SLUS-01040")),
                                    (b"SLUS_999.99", "SLUS-99999", ("SLUS-01040",))):
            changed = cnf.replace(b"SLUS_010.40", name)
            check(changed != cnf, "SYSTEM.CNF names the executable")
            head[at:at + 68] = changed
            copy.write_bytes(head)
            result, _ = setup("check", copy)
            check(result["result"] == "WRONG_RELEASE" and all(w in result["message"] for w in (serial, *words)), f"{serial} is refused by name")

        print("copying the image", flush=True)
        copy.unlink()
        subprocess.run(["cp", "--reflink=auto", str(IMAGE.resolve()), str(copy)], check=True)
        copy.chmod(0o644)
        flip(copy, "BATTLE/BATTLE.PRG")
        result, _ = setup("check", copy)
        check(result["result"] == "STARTUP_MISMATCH" and result["mismatched"] == 1, "one byte of BATTLE.PRG")
        root = out / "refused"
        result, _ = setup("unpack", copy, root)
        check(result["result"] == "STARTUP_MISMATCH" and not root.exists(), "unpack refuses it and writes nothing")
        flip(copy, "BATTLE/BATTLE.PRG")

        # ---- unpack ----
        root = out / "unpacked é"
        result, progress = setup("unpack", IMAGE, root)
        total = progress[-1]["total"]
        done = [line["progress"] for line in progress]
        check(result["result"] == "OK", "unpacked")
        check(done == sorted(done) and done[-1] == total == sum(size for _, _, size, kind in PLACES.values() if kind in ("File", "XA")),
              f"the progress only grows, to the {total} bytes of the disc's files")
        want = out / "extract_disc"
        subprocess.run([sys.executable, str(ROOT / "pc/tools/extract_disc.py"), "--image", str(IMAGE), "--out", str(want)], check=True)
        got_files, want_files = files_of(root / "data"), files_of(want)
        check(got_files == sorted([".unpacked", *want_files]), f"{len(want_files)} files, the marker, and nothing else")
        differ = [p for p in want_files if (root / "data" / p).read_bytes() != (want / p).read_bytes()]
        check(not differ, f"byte for byte extract_disc.py's tree {differ[:5]}")
        verify = subprocess.run([sys.executable, str(ROOT / "pc/tools/extract_disc.py"), "--image", str(IMAGE), "--out", str(root / "data"),
                                 "--verify"], capture_output=True, text=True)
        check(verify.returncode == 0, f"extract_disc.py --verify: {verify.stdout.strip()[-80:]}")
        shutil.rmtree(want)
        marker = root / "data/.unpacked"
        marked = marker.read_text()
        check(f"files={len(want_files)}\n" in marked, "the marker counts the files")

        # A file damaged since is written again; the rest is only read
        victim = root / "data/MAP/MAP416.MPD"
        good = victim.read_bytes()
        victim.write_bytes(bytes([good[0] ^ 1]) + good[1:])
        kept = root / "data/BATTLE/BATTLE.PRG"
        before = kept.stat().st_mtime_ns
        result, progress = setup("unpack", IMAGE, root)
        check(result["result"] == "OK" and victim.read_bytes() == good and kept.stat().st_mtime_ns == before,
              "unpacking again repairs a changed file and leaves the others")
        check(progress[0]["progress"] == total - len(good), "what is already there counts as done")

        late = max((p for p, row in PLACES.items() if row[3] == "File"), key=lambda p: PLACES[p][0])
        flip(copy, late)
        root2 = out / "damaged"
        result, _ = setup("unpack", copy, root2)
        check(result["result"] == "BAD_FILE" and result["path"] == late and late in result["message"], f"a damaged {late} is named")
        check(not (root2 / "data/.unpacked").exists() and not (root2 / "data" / late).exists(), "no marker, and the damaged file is not kept")
        # the same over a finished tree: a bad source never leaves the marker of a tree that is not whole
        (root / "data" / late).unlink()
        result, _ = setup("unpack", copy, root)
        check(result["result"] == "BAD_FILE" and not marker.exists(), "a finished tree that lost a file loses its marker")
        flip(copy, late)
        shutil.rmtree(root)

        short = out / "short.bin"
        os.truncate(copy, (PLACES["ENDING/ENDING.XA"][0] + 100) * SECTOR)
        copy.rename(short)
        result, _ = setup("check", short)
        check(result["result"] == "BAD_FILE" and result["path"] == "ENDING/ENDING.XA" and "ends" in result["message"], "an image cut short")
        short.unlink()

        # ---- no space, no permission, a kill ----
        shutil.rmtree(root2)
        result, _ = setup("unpack", IMAGE, root2, env={"ROOD_TEST_SETUP_FREE": "1000000"})
        check(result["result"] == "NO_SPACE" and result["bytes_needed"] > 0 and " MB" in result["message"], "too little room from the start")
        shutil.rmtree(root2)
        result, _ = setup("unpack", IMAGE, root2, env={"ROOD_SETUP_SPACE_CAP": "50000000"})
        check(result["result"] == "NO_SPACE" and 0 < result["bytes_needed"] < total, "the disk fills on the way")
        names = files_of(root2 / "data")
        check(".unpacked" not in names and not [n for n in names if n.endswith(".part")], "no marker and no partial file")
        wrong = [n for n in names if (root2 / "data" / n).stat().st_size != PLACES[n][2]]
        check(names and not wrong, f"the {len(names)} files written before that are whole")
        shutil.rmtree(root2)

        root2.mkdir()
        root2.chmod(0o555)
        result, _ = setup("unpack", IMAGE, root2)
        root2.chmod(0o755)
        check(result["result"] == "WRITE_FAILED", "a folder that cannot be written")

        run = subprocess.Popen([str(args.exe.resolve()), "--setup", "unpack", str(IMAGE), str(root2)], cwd=ROOT, stdout=subprocess.PIPE,
                               stderr=subprocess.DEVNULL, text=True)
        reached = 0
        for _ in range(30):
            reached = json.loads(run.stdout.readline())["progress"]
        run.kill()
        run.wait()
        run.stdout.close()
        check(not (root2 / "data/.unpacked").exists(), "killed on the way: no marker")
        result, progress = setup("unpack", IMAGE, root2)
        check(result["result"] == "OK" and progress[0]["progress"] >= reached > 0,
              f"the next one goes on from there ({progress[0]['progress']} bytes, {reached} at the kill)")
        check((root2 / "data/.unpacked").read_text() == marked and not [n for n in files_of(root2 / "data") if n.endswith(".part")],
              "and ends with the same marker and no partial file")
    finally:
        shutil.rmtree(out, ignore_errors=True)
    print("FAIL: " + "; ".join(failures) if failures else "PASS: the disc is checked and unpacked, each failure in a sentence")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
