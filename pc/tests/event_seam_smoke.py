#!/usr/bin/env python3
"""The event load seam (pc/src/event_scripts.h, E2): every script the game runs is compiled from its document in
the content tree, with refusal instead of a fallback to the disc's bytes.

  - identity: three story scenes started through RPC cutscene start (two room entry scripts, a door script), each
    from a fresh game at the title, followed for FRAMES frames from its take's frame LEAD (the door's: the script
    places it visits, see SCENES). Every frame's state equals the state the same steps reached on main's
    binary, which ran the disc's bytes (--record writes it to pc/build/event_seam/, run with --binary on a build of
    main before the seam landed; a take plays on as it begins, so every run first brings it to the same frame).
    The recording keeps the main commit it was made from: one from a main that builds another game than the one
    this branch is on (git merge-base HEAD main; tests and docs aside) fails as stale before anything runs. The state is every range a save state holds
    (RPC snapshot ranges: the game heap, the game's and the overlays' statics) and VRAM. The seam changes the game's code, so its functions and constants move: a
    word that is exactly a function's address, or the start of a constant, is hashed as its name (nm), never as an address, and the
    host statics that point into the host's data are left out (Symbols), so two builds compare and any other
    difference still shows;
  - refused_on_corrupt_base: a broken events/evt-0041.json (a chained EVT) in a copy of the content tree: reaching
    evt-0041 logs "event evt-0041 refused", none of it runs, and the event ends as any does: the event camera back at
    the field camera's place, the player moving again;
  - door_refused: a base door document whose place (layout.size) runs past the room's door section: refused, never
    written past it, and the same ending;
  - oversize_refused: a user layer that adds 7,000 bytes of text to room-009-05: the game logs that the script is
    too big ("bytes, the buffer holds 6144") and its entry script does not run, never truncated;
  - layer_shows: a user layer that changes one line of room-009-05's text: the entry script installed is another
    (RPC cutscene event.digests, the compiled bytes' digest per source), so what runs is the document;
  - chain_runs: EVT 41, reached through room-069-00's entry script, runs from its document.

    python3 pc/tests/event_seam_smoke.py [--record [--main COMMIT]] [--binary PATH] [--out DIR] [--lanes identity,corrupt,door,oversize,layer,chain]
"""
import argparse
import hashlib
import json
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
ap = argparse.ArgumentParser()
ap.add_argument("--record", action="store_true", help="write the identity lane's hashes as the baseline")
ap.add_argument("--binary", help="the game to run (default: this build's)")
ap.add_argument("--main", help="with --record: the main commit the binary was built from (default: the main this "
                "branch is on)")
ap.add_argument("--out")
ap.add_argument("--lanes", default="identity,corrupt,door,oversize,layer,chain")
args = ap.parse_args()
if args.binary:
    os.environ["ROOD_BINARY"] = str(pathlib.Path(args.binary).resolve())
# Every game boots to the title: a resumed checkpoint has the game's memory but not all of the host units' statics a
# boot has (the sound driver's counters), and the recording on main's binary booted.
os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from rood_rpc import OUT, Deadline, RpcError  # noqa: E402
from checkpoints import launch_at  # noqa: E402

# (story scene, the events its take must run, whether its state is compared frame by frame): two entry scripts,
# compared by state; a door script, compared by the script places its take visits and the events it runs. The
# viewer reaches a door's (trigger) scene and a chained EVT's by playing the room's script before it unpaced, which
# does not stop on the same frame twice even on main's binary: their state is not comparable across runs. The
# refusal lane loads a chained EVT.
SCENES = [("room-001-00-s000", [0x1000], True), ("room-009-05-s002", [0x1000], True),
          ("door-025-04-0-s077", [0x2000], False)]
FRAMES = 600
BASELINE = ROOT / "pc/build/event_seam"
# A story scene's take plays on as it begins (cutscene.cpp: the viewer's), so where the first step lands depends on how
# soon the RPC pauses it. Every run starts from the same take frame instead: LEAD frames into the take, reached by a
# seek (steps on to it, or back to the take's first mark and on).
LEAD = 30
RECORDED_FROM = BASELINE / "main"


def git(*argv):
    return subprocess.run(["git", "-C", str(ROOT), *argv], check=True, capture_output=True, text=True).stdout.strip()


def same_game(a, b):
    """Whether two commits build the same game: nothing but tests and docs differ between them."""
    if a == b:
        return True
    try:
        git("diff", "--quiet", a, b, "--", ".", ":(exclude)pc/tests", ":(exclude)pc/docs", ":(exclude)*.md")
        return True
    except subprocess.CalledProcessError:
        return False


def branch_main():
    """The main commit this branch is on: what a recording must have been made from."""
    return git("rev-parse", "--short=9", git("merge-base", "HEAD", "main"))

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def environment(out, content, user):
    return {"ROOD_CARD1": str(out / "absent-card1.mcd"), "ROOD_CARD2": str(out / "absent-card2.mcd"),
            "ROOD_CUTSCENES": str(out / "cutscenes"), "ROOD_PHOTOS": str(out / "photos"), "ROOD_WINDOW": "640x480",
            "ROOD_CONTENT": str(content), "ROOD_USER_DATA": str(user), "ROOD_PLUGINS": str(out / "plugins-absent"),
            "ROOD_SETTINGS": str(out / "settings.cfg"), "ROOD_LIGHTS": str(out / "lights"),
            "ROOD_PREFABS": str(out / "prefabs"), "ROOD_PLUGIN_DATA": str(out / "plugin-data"),
            "ROOD_MATERIALS_BAKED": str(out / "baked"), "ROOD_IMGUI_INI": str(out / "imgui.ini"), "ROOD_AUDIO": "none",
            # as run.py's suites have them, so a recording made outside run.py compares inside it
            "ROOD_BUTTON_PROMPTS": "original", "ROOD_PAUSED_REDRAW_HZ": "20", "ROOD_SAVE_DIR": str(out / "saves")}


def import_tree(out, content):
    """The content tree for the lanes, imported once (--events-import)."""
    env = {**os.environ, **environment(out, content, out / "user-absent"), "ROOD_RENDERER": "null",
           "ROOD_HEADLESS": "null"}
    run = subprocess.run([str(rood_rpc.BINARY), "--events-import"], cwd=ROOT, capture_output=True, text=True,
                         env=env, timeout=600)
    if run.returncode != 0:
        raise RpcError(f"--events-import failed: {run.stderr[-2000:]}")
    return next(content.glob("*/v1"))


class Session:
    def __init__(self, out, name, content, user):
        self.log = out / f"{name}.log"
        self.game = launch_at("title", fast=True, log=self.log,
                              socket_path=f"/tmp/rood-event-seam-{name}-{os.getpid()}.sock",
                              extra_env=environment(out, content, user))
        self.game.call("graphics", interpolate=False)

    def cs(self, **params):
        return self.game.call("cutscene", **params)

    def settle(self, what, guard=300):
        deadline = Deadline(guard)
        while True:
            s = self.cs()
            if not s["busy"]:
                return s
            if deadline.passed():
                raise RpcError(f"{what}: still busy after {guard} s: {s}")
            time.sleep(0.05)

    def text(self):
        return self.log.read_text(errors="replace")

    def close(self):
        self.game.close()


# Host statics among the saved statics that hold pointers to the host's own data (disc paths, names, a host unit's
# own state): not game state, and an engine change moves what they point to. Left out of the comparison.
HOST_POINTER_STATICS = ("pc_import_regions", "pc_text_sources", "vcen_names", "host")


class Symbols:
    """The executable's symbols. The game's code and read-only data are pinned at fixed addresses, but a change to
    the game's code moves its functions and its constants, and the game's state holds pointers to both (handler
    tables, callbacks, an effect's source table): a word that is exactly the address of a function of the game's
    code, or the start of an object of its read-only data, is hashed as that symbol's name. A local name several
    units use (an overlay's `source.0`) is told apart by its place among the symbols of that name, the same in every
    build. A word inside the game's read-only data that starts no object (a menu's table of its strings points into
    the strings the compiler pooled, which have no symbols, and a string added anywhere before them moves them) is
    hashed as what it points at: the object it lies in and its offset there, or in the pool the string it points at
    (its bytes up to the NUL: the linker merges a string into the tail of a longer one, and which longer one holds it
    changes as strings are added or go). Zig's unnamed constants (__anon_N, numbered
    as the compiler makes them) are named by their bytes. HOST_POINTER_STATICS are left out. Every
    other word is compared as it is (a host data address, or an address inside a function, is not named: the game's
    numbers, a CLUT's coordinates, land on one in one build and not the other)."""

    def __init__(self, binary):
        import numpy as np
        rows = {}
        nm = subprocess.run(["nm", "-n", "-S", "--defined-only", str(binary)], capture_output=True, text=True,
                            check=True)
        sections = subprocess.run(["readelf", "-SW", str(binary)], capture_output=True, text=True, check=True)
        pinned = {}
        for line in sections.stdout.splitlines():
            parts = line.replace("[ ", "[").split()
            if len(parts) > 5 and parts[1] in ("rood_game_text", "rood_game_rodata"):
                pinned[parts[1]] = (int(parts[3], 16), int(parts[3], 16) + int(parts[5], 16))
        if set(pinned) != {"rood_game_text", "rood_game_rodata"}:
            raise RpcError(f"{binary}: no pinned game code or constants (rood_game_text, rood_game_rodata)")
        text, rodata = pinned["rood_game_text"], pinned["rood_game_rodata"]
        self.rodata = rodata
        for line in sections.stdout.splitlines():
            parts = line.replace("[ ", "[").split()
            if len(parts) > 5 and parts[1] == "rood_game_rodata":
                with open(binary, "rb") as f:
                    f.seek(int(parts[4], 16))
                    self.rodata_bytes = f.read(rodata[1] - rodata[0])
        self.objects = []  # (start, end, name#n) of the sized objects of the read-only data
        constants, sizes = {}, {}
        self.masks, masked = [], set()
        for line in nm.stdout.splitlines():
            parts = line.split()
            if len(parts) == 4 and parts[3] in HOST_POINTER_STATICS:
                self.masks.append((int(parts[0], 16), int(parts[1], 16)))
                masked.add(parts[3])
            if len(parts) not in (3, 4):
                continue
            address, kind, name = int(parts[0], 16), parts[-2], parts[-1]
            if kind in "Tt" and text[0] <= address < text[1] and (address not in rows or name < rows[address]):
                rows[address] = name  # one name per address, the same in every build
            elif kind in "Rr" and rodata[0] <= address < rodata[1]:
                constants.setdefault(address, set()).add(name)
                if len(parts) == 4:
                    sizes[address] = max(sizes.get(address, 0), int(parts[1], 16))
        seen = {}
        for address in sorted(constants):
            name = min(constants[address])
            if name.startswith("__anon_") and sizes.get(address):
                # (Zig's unnamed constants are numbered in the order the compiler makes them: one added anywhere renumbers the
                # rest, so one is named by its bytes)
                at = address - rodata[0]
                name = "anon:" + self.rodata_bytes[at:at + sizes[address]].hex()
            seen[name] = seen.get(name, -1) + 1
            rows.setdefault(address, f"{name}#{seen[name]}")
            if sizes.get(address):
                self.objects.append((address, address + sizes[address], rows[address]))
        self.object_starts = [o[0] for o in self.objects]
        if masked != set(HOST_POINTER_STATICS):
            raise RpcError(f"{binary}: host statics {sorted(set(HOST_POINTER_STATICS) - masked)} not found")
        self.addresses = np.array(sorted(rows), dtype=np.uint64)
        self.keys = np.array([int.from_bytes(hashlib.sha256(rows[a].encode()).digest()[:8], "little")
                              for a in sorted(rows)], dtype=np.uint64)

    def pointee(self, address):
        """The key of a word inside the read-only data that starts no object: what it points at."""
        import bisect
        i = bisect.bisect_right(self.object_starts, address) - 1
        if i >= 0 and address < self.objects[i][1]:
            start, _, name = self.objects[i]
            what = f"{name}+{address - start}"
        else:
            at = address - self.rodata[0]
            end = self.rodata_bytes.find(b"\0", at)
            what = f"str:{self.rodata_bytes[at:end if end >= 0 else len(self.rodata_bytes)].hex()}"
        return int.from_bytes(hashlib.sha256(what.encode()).digest()[:8], "little")

    def hash(self, data, start):
        """sha256 of the range at `start`, every aligned word that is a named address replaced by its name."""
        import numpy as np
        whole = len(data) // 8 * 8
        words = np.frombuffer(data[:whole], dtype=np.uint64).copy()
        at = np.searchsorted(self.addresses, words)
        at[at == len(self.addresses)] = 0
        named = self.addresses[at] == words
        words[named] = self.keys[at[named]]
        inside = ~named & (words >= self.rodata[0]) & (words < self.rodata[1])
        for i in np.nonzero(inside)[0]:
            words[i] = self.pointee(int(words[i]))
        for address, size in self.masks:
            low, high = max(address, start), min(address + size, start + whole)
            if low < high:
                words[(low - start) // 8:(high - start + 7) // 8] = 0
        return hashlib.sha256(words.tobytes() + data[whole:]).hexdigest()[:16]


class StateHasher:
    """Per frame: each saved range's hash, symbol-relative (a range whose raw hash did not change keeps its last)."""

    def __init__(self, session, dump_dir):
        self.session, self.dump = session, dump_dir / "range.bin"
        self.symbols = Symbols(rood_rpc.BINARY)
        self.cache = {}

    def frame(self):
        game = self.session.game
        ranges = game.call("snapshot", action="ranges")["ranges"]
        seen, out = {}, {}
        for index, r in enumerate(ranges):
            seen[r["name"]] = seen.get(r["name"], -1) + 1
            name = f"{r['name']}#{seen[r['name']]}"
            raw = (name, r["hash"], r["size"])
            if raw not in self.cache:
                self.dump.unlink(missing_ok=True)
                game.call("snapshot", action="ranges", dump=index, path=str(self.dump))
                self.cache[raw] = self.symbols.hash(self.dump.read_bytes(), r["start"])
            out[name] = self.cache[raw]
        out["images"] = game.call("snapshot", action="hash")["images"]
        return out


def identity(out, content):
    """Each scene, from a fresh game at the title, frame by frame against main's."""
    if args.record:
        made_from = git("rev-parse", "--short=9", args.main or branch_main())
    else:
        made_from = RECORDED_FROM.read_text().strip() if RECORDED_FROM.exists() else "nothing (no baseline in this checkout)"
        current = branch_main()
        stale = "" if same_game(made_from, current) else (
            f": the baseline ({BASELINE}) is from another main commit than the one this branch is on, so it is stale, not a "
            f"failure of this branch; re-record it from a build of {current} (on main itself: event_seam_smoke.py --record; on a "
            f"branch: build {current}, then event_seam_smoke.py --record --binary <that build>)")
        if not check(not stale, f"identity: baseline recorded from {made_from}, main is {current}{stale}"):
            return
    recorded = {}
    clean = True
    compared = {sid: state for sid, _, state in SCENES}
    for sid, wants, state in SCENES:
        session = Session(out, f"identity-{sid}", content, out / "user-absent")
        try:
            hasher = StateHasher(session, out)
            s = session.cs(action="start", scene=sid)
            s = session.settle(f"starting {sid}", 600)
            if not check(s["on"] and s["scene"] == sid, f"{sid}: a take at its first frame ({s['message']})"):
                continue
            session.cs(action="pause")
            s = session.settle(f"{sid}: a pause")
            start = s["first"] + LEAD
            session.cs(action="seek", frame=start)
            s = session.settle(f"{sid}: frame {start}")
            if not check(s["frame"] == start,
                         f"{sid}: the take at its frame {LEAD} (frame {s['frame']}, first {s['first']})"):
                continue
            frames = []
            for _ in range(FRAMES):
                session.cs(action="step", frames=1)
                session.settle(f"{sid}: a step")
                if state:
                    frames.append(hasher.frame())
            ran = session.cs()["take_event"]
            recorded[sid] = {"frames": frames, "event_frames": ran["frames"], "ids": ran["ids"],
                             "places": ran["places"]}
            # 0x1000 is any room entry script, 0x2000 any door script ((source << 12) | the last EVT file's number).
            check(all(any(i == w or (w >= 0x1000 and i >> 12 == w >> 12) for i in ran["ids"]) for w in wants),
                  f"{sid}: its events ran ({ran['frames']} frames, events {[hex(i) for i in ran['ids']]}, "
                  f"wants {[hex(i) for i in wants]})")
            log = session.text()
            clean = clean and "[crash]" not in log and " refused" not in log
        finally:
            session.close()
    check(clean, "no crash, no script refused")
    if args.record:
        if not check(not failures and len(recorded) == len(SCENES), "a recording of every scene"):
            return
        BASELINE.mkdir(parents=True, exist_ok=True)
        for sid, r in recorded.items():
            (BASELINE / f"{sid}.json").write_text(json.dumps(r))
        RECORDED_FROM.write_text(made_from + "\n")
        print(f"recorded {len(recorded)} scenes into {BASELINE} from main {made_from}")
        return
    for sid, r in recorded.items():
        path = BASELINE / f"{sid}.json"
        if not check(path.exists(), f"{sid}: a recording from main's binary ({path})"):
            continue
        want = json.loads(path.read_text())
        if not compared[sid]:
            check(r["ids"] == want["ids"] and r["places"] == want["places"],
                  f"{sid}: the same events and script places as main's (events {r['ids']}, {r['places']} places; "
                  f"main {want['ids']}, {want['places']})")
            continue
        first = next((i for i, (a, b) in enumerate(zip(r["frames"], want["frames"])) if a != b), -1)
        where = ""
        if first >= 0:
            a, b = r["frames"][first], want["frames"][first]
            where = f": first at frame {first + 1}, " + ", ".join(sorted(k for k in set(a) | set(b) if a.get(k) != b.get(k)))
        check(first == -1 and len(r["frames"]) == len(want["frames"]) and r["ids"] == want["ids"]
              and r["event_frames"] == want["event_frames"],
              f"{sid}: {len(r['frames'])} frames' state identical to main's{where} "
              f"(events {r['ids']}, {r['event_frames']} event frames; main {want['ids']}, {want['event_frames']})")


def wait_log(session, needle, guard=300):
    deadline = Deadline(guard)
    while needle not in session.text() and not deadline.passed():
        time.sleep(0.2)
    return next((ln for ln in session.text().splitlines() if needle in ln), "")


def after_refusal(session, what):
    """A refused script ends as any event does: no script runs, the event camera goes back to the field camera's
    place (within a unit: the field takes the camera over as it arrives) and the player moves again (a refused
    chain: what its parent held for it let go)."""
    deadline = Deadline(120)
    while session.cs()["event"]["running"] and not deadline.passed():
        time.sleep(0.2)
    s = session.cs()
    check(not s["event"]["running"] and not s["event"]["threads"], f"{what}: the event ended: {s['event']}")
    session.cs(action="stop")
    game = session.game
    game.run(180)

    def vector(path):
        return struct.unpack("<3i", game.field(path).data[:12])

    eye = vector("vs_event_camera->eye.current"), vector("vs_event_camera->eye.position")
    look = vector("vs_event_camera->lookAt.current"), vector("vs_event_camera->lookAt.position")
    near = all(abs(a - b) < 0x10000 for pair in (eye, look) for a, b in zip(*pair))
    check(near, f"{what}: the event camera is back at the field camera's place (eye {eye[0]} / "
          f"{eye[1]}, look-at {look[0]} / {look[1]})")
    before = game.call("state")["player"]
    moved = None
    for button in ("left", "down", "right", "up"):
        game.hold(button, 40)
        game.run(10)
        after = game.call("state")["player"]
        if before and after and (after["x"], after["z"]) != (before["x"], before["z"]):
            moved = button
            break
    check(moved is not None, f"{what}: the player moves after it ({before} -> {game.call('state')['player']})")
    check("[crash]" not in session.text(), f"{what}: no crash")


def refused_on_corrupt_base(out, tree):
    """A base document that does not parse: that script (a chained EVT) is refused, the event ends, the game goes on."""
    content = out / "content-corrupt"
    shutil.rmtree(content, ignore_errors=True)
    shutil.copytree(tree.parents[1], content)
    corrupt = next(content.glob("*/v1")) / "events/evt-0041.json"
    corrupt.write_text('{"schema": "rood.event-script", "script": ')
    session = Session(out, "corrupt", content, out / "user-absent")
    try:
        session.cs(action="start", scene="evt-0041")
        line = wait_log(session, "event evt-0041 refused")
        check(bool(line), f"reaching evt-0041 logs its refusal: {line!r}")
        check(session.cs()["event"]["digests"][0] == "0", "nothing was installed for it")
        after_refusal(session, "the refused chain")
    finally:
        session.close()


def door_refused(out, tree):
    """A base door document whose place runs past the room's door section: refused, never written past it."""
    content = out / "content-door"
    shutil.rmtree(content, ignore_errors=True)
    shutil.copytree(tree.parents[1], content)
    path = next(content.glob("*/v1")) / "events/door-025-04-0.json"
    doc = json.loads(path.read_text())
    doc["layout"]["size"] = 60000
    path.write_text(json.dumps(doc))
    session = Session(out, "door-refused", content, out / "user-absent")
    try:
        session.cs(action="start", scene="door-025-04-0-s077")
        line = wait_log(session, "event door-025-04-0 refused")
        check("runs past the room's door section" in line, f"the door script is refused with its place: {line!r}")
        after_refusal(session, "the refused door")
    finally:
        session.close()


def oversize_refused(out, content):
    """A layer that makes room-009-05's entry script larger than the 6,144-byte buffer: refused, not truncated."""
    user = out / "user-oversize"
    shutil.rmtree(user, ignore_errors=True)
    (user / "events").mkdir(parents=True)
    (user / "events/room-009-05.json").write_text(json.dumps(
        {"script": {"text": [{"id": "line-900", "markup": "A" * 7000}]}}))
    session = Session(out, "oversize", content, user)
    try:
        session.cs(action="start", scene="room-009-05-s002")
        line = wait_log(session, "event room-009-05 refused")
        session.cs(action="pause")
        check("bytes, the buffer holds 6144" in line, f"the oversized entry script is refused with its size: {line!r}")
        s = session.cs()
        check(not s["event"]["running"], f"no script runs: {s['event']}")
        check("[crash]" not in session.text(), "no crash")
    finally:
        session.close()


def layer_shows(out, tree):
    """A user layer that changes one line of room-009-05's text: the game runs the changed script (its compiled
    bytes' digest is another), so what runs is the document and never the disc's bytes."""
    doc = json.loads((tree / "events/room-009-05.json").read_text())
    line = doc["script"]["text"][0]
    user = out / "user-edit"
    shutil.rmtree(user, ignore_errors=True)
    (user / "events").mkdir(parents=True)
    (user / "events/room-009-05.json").write_text(json.dumps(
        {"script": {"text": [{"id": line["id"], "markup": line["markup"] + " (edited)"}]}}))
    digests = {}
    for name, layer in (("plain", out / "user-absent"), ("edited", user)):
        session = Session(out, f"layer-{name}", tree.parents[1], layer)
        try:
            session.cs(action="start", scene="room-009-05-s002")
            s = session.settle(f"{name}: starting room-009-05-s002", 600)
            session.cs(action="step", frames=30)
            s = session.settle(f"{name}: stepping")
            digests[name] = s["event"]["digests"][1]
            check(s["on"] and 0x1000 in s["take_event"]["ids"] and " refused" not in session.text(),
                  f"{name}: the entry script runs ({s['take_event']['ids']}, entry digest {digests[name]})")
        finally:
            session.close()
    check(digests.get("plain", "0") != "0" and digests.get("edited", "0") not in ("0", digests.get("plain")),
          f"the edited line is what runs: entry digest {digests.get('edited')}, without the layer {digests.get('plain')}")


def chain_runs(out, tree):
    """The chained EVT reached from room-069-00's entry script runs from its document."""
    session = Session(out, "chain", tree.parents[1], out / "user-absent")
    try:
        session.cs(action="start", scene="evt-0041")
        s = session.settle("starting evt-0041", 900)
        session.cs(action="step", frames=60)
        s = session.settle("stepping evt-0041")
        check(s["on"] and 41 in s["take_event"]["ids"] and s["event"]["digests"][0] != "0"
              and " refused" not in session.text(),
              f"EVT 41 runs from its compiled document (events {s['take_event']['ids']}, digests "
              f"{s['event']['digests']})")
    finally:
        session.close()


def main():
    out = pathlib.Path(args.out) if args.out else OUT / "event_seam"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True, exist_ok=True)
    content = out / "content"
    tree = import_tree(out, content)
    lanes = args.lanes.split(",")
    if "identity" in lanes:
        identity(out, content)
    if not args.record:
        if "corrupt" in lanes:
            refused_on_corrupt_base(out, tree)
        if "door" in lanes:
            door_refused(out, tree)
        if "oversize" in lanes:
            oversize_refused(out, content)
        if "layer" in lanes:
            layer_shows(out, tree)
        if "chain" in lanes:
            chain_runs(out, tree)
    if failures:
        print(f"FAIL event seam: {len(failures)} check(s)")
        return 1
    print("PASS event seam: scripts run from their documents, digests as main's; refusals instead of fallbacks")
    return 0


if __name__ == "__main__":
    sys.exit(main())
