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
    (RPC snapshot ranges: the game heap, the game's and the overlays' statics) and the texture memory by image name. A change to the game's code moves its functions,
    constants and statics: a word that is exactly a function's address, or the start of a constant, is hashed as its name (nm), never
    as an address, and a word that points into a static as that static's name and the offset; the statics are compared static by
    static, by name (a static only one build has is listed, not compared), and the host statics that point into the host's data are
    left out (Symbols), so two builds compare and any other difference still shows;
  - repeat: REPEAT's scene three times with one binary, each run's every frame equal to the first's (no recording:
    the build against itself; the third run's take reaches its frame LEAD by a rewind to a mark and a replay); a fourth
    goes back from step FRAMES/2 to FRAMES/6, is cut there and goes on: its frames, and the event frames, ids and script
    places its take reports, are the first run's;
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

    python3 pc/tests/event_seam_smoke.py [--record [--main COMMIT]] [--binary PATH] [--out DIR] [--lanes identity,repeat,corrupt,door,oversize,layer,chain]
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
ap.add_argument("--lanes", default="words,identity,repeat,corrupt,door,oversize,layer,chain")
ap.add_argument("--words-against", help="words lane: also read its words with another build's symbols (one whose statics "
                "moved): the same words read there are equal")
args = ap.parse_args() if __name__ == "__main__" else ap.parse_args([])  # (imported for its tables: the defaults)
if args.binary:
    os.environ["ROOD_BINARY"] = os.environ["ROOD_SYMBOLS"] = str(pathlib.Path(args.binary).resolve())
# Every game boots to the title: a resumed checkpoint has the game's memory but not all of the host units' statics a
# boot has (the sound driver's counters), and the recording on main's binary booted.
os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
# The states compared hold pointers into the heap and the host's data: two runs put them at the same addresses. (Not for a suite that
# imports this one's tables: snapshot_cast_windows_smoke resumes with the heap elsewhere.)
if __name__ == "__main__":
    os.environ["ROOD_NO_ASLR"] = "1"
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
# Host statics among the saved statics that hold the host's own machine state, not the game's: main.c's `_phaseJump` is the
# __builtin_setjmp buffer of the phase loop (a code address inside main.c and a stack pointer), which moves with any change to
# main.c's code. Left out of the comparison by name, as HOST_POINTER_STATICS are.
HOST_MACHINE_STATICS = ("_phaseJump",)
MASKED_STATICS = HOST_POINTER_STATICS + HOST_MACHINE_STATICS


class Symbols:
    """The executable's symbols. The game's code and read-only data are pinned at fixed addresses, but a change to
    the game's code moves its functions and its constants, and the game's state holds pointers to both (handler
    tables, callbacks, an effect's source table); the game's statics (the saved state's sections and the overlays')
    move too, and the state points into them. A range of statics is hashed static by static (split), each under its
    name; a local name (`spare.56`, numbered as the compiler makes them) is told apart by its place among the statics
    of that name in its section. MASKED_STATICS are left out.

    A word whose value lies in the game's code, its read-only data or its saved sections may be an address of the
    game's, or one of its numbers (a picture's pixels, a CLUT's colours) that lands there in one build and not in
    another. Such a word is left out of the hash and kept as a word of its own: its offset, its value, and what it names
    (name): the function or constant it starts (a name several units use, an overlay's `source.0`, told apart by its
    place among the symbols of that name; Zig's unnamed constants, __anon_N, by their bytes), what it points at inside
    the read-only data (the object and offset, or in the pool of the strings the compiler merged, the string's bytes up
    to the NUL), the static it starts or the static and offset it lies at; None inside a function or between statics.
    Two readings of such a word are equal when the value is the same or when both name the same thing (same_word).
    Every other word is compared as it is (a host address, one of the game's numbers)."""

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
        held = []  # (start, end, section) of the sections a save state holds: the game's statics and the overlays'
        for line in sections.stdout.splitlines():
            parts = line.replace("[ ", "[").split()
            if len(parts) > 5 and (parts[1] in ("rood_state_data", "rood_state_bss") or parts[1].startswith("rood_ovl_")):
                held.append((int(parts[3], 16), int(parts[3], 16) + int(parts[5], 16), parts[1]))
        held.sort()
        self.held = np.array([(h[0], h[1]) for h in held], dtype=np.uint64)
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
            if len(parts) == 4 and parts[3] in MASKED_STATICS:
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
        found = {}  # address -> (size or 0, name): every data symbol in the saved sections, one name per address
        for line in nm.stdout.splitlines():
            parts = line.split()
            if len(parts) not in (3, 4) or parts[-2] not in "dDbBgGsSvVu" or parts[-1].startswith(("__start_", "__stop_")):
                continue
            address, size, name = int(parts[0], 16), int(parts[1], 16) if len(parts) == 4 else 0, parts[-1]
            if any(h[0] <= address < h[1] for h in held) and (address not in found or (size, name) > found[address]):
                found[address] = (size, name)
        starts = sorted(found)
        statics, place = [], {}
        for i, address in enumerate(starts):
            size, name = found[address]
            section = next(h for h in held if h[0] <= address < h[1])
            # (a static runs to the next one: an unsized symbol, as an assembler or a linker script defines one, and a sized one whose size
            # covers the statics after it, as the battle's globalised blocks have (battle_statics.py), alike)
            following = min(starts[i + 1] if i + 1 < len(starts) else section[1], section[1])
            end = min(address + size, following) if size else following
            base = name.split(".")[0] if name.split(".")[-1].isdigit() else name
            n = place[(section[2], base)] = place.get((section[2], base), -1) + 1
            statics.append((address, end, f"{section[2]}:{base}#{n}"))
        self.statics = statics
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
        if masked != set(MASKED_STATICS):
            raise RpcError(f"{binary}: host statics {sorted(set(MASKED_STATICS) - masked)} not found")
        self.rows, self.text = rows, text
        self.static_list = [a for a, _, _ in statics]

    def pointee(self, address):
        """What a word inside the read-only data that starts no object points at."""
        import bisect
        i = bisect.bisect_right(self.object_starts, address) - 1
        if i >= 0 and address < self.objects[i][1]:
            start, _, name = self.objects[i]
            what = f"{name}+{address - start}"
        else:
            at = address - self.rodata[0]
            end = self.rodata_bytes.find(b"\0", at)
            what = f"str:{self.rodata_bytes[at:end if end >= 0 else len(self.rodata_bytes)].hex()}"
        return what

    def normal(self, data, start, bias=0):
        """The range at `start` (a link address; the words hold addresses where the process loaded the image, `bias` past
        them) with every aligned word that may be an address of the game's (one in its code, its read-only
        data or its saved sections) zeroed and listed as a word of its own: [byte offset in the range, value, what it names
        or None] (see the class)."""
        import numpy as np
        whole = len(data) // 8 * 8
        words = np.frombuffer(data[:whole], dtype=np.uint64).copy()
        linked = words - np.uint64(bias)  # (a word below the bias wraps: no address of the game's)
        section = np.searchsorted(self.held[:, 0], linked, side="right") - 1
        held = section >= 0
        held[held] &= linked[held] < self.held[section[held], 1]
        address = held | ((linked >= self.text[0]) & (linked < self.text[1])) | ((linked >= self.rodata[0]) & (linked < self.rodata[1]))
        for low, size in self.masks:
            low, high = max(low, start), min(low + size, start + whole)
            if low < high:
                words[(low - start) // 8:(high - start + 7) // 8] = 0
                address[(low - start) // 8:(high - start + 7) // 8] = False
        listed = []
        for i in np.nonzero(address)[0]:
            listed.append([8 * int(i), int(linked[i]), self.name(int(linked[i]))])
            words[i] = 0
        return words.tobytes() + data[whole:], listed

    def name(self, value):
        """What an address of the game's names, the same in every build: a function or a constant it starts, what it points
        at in the read-only data (pointee), the static it starts or the static and offset it lies at; None for one inside
        a function or between statics."""
        import bisect
        if value in self.rows:
            return self.rows[value]
        if self.rodata[0] <= value < self.rodata[1]:
            return self.pointee(value)
        n = bisect.bisect_right(self.static_list, value) - 1
        if n >= 0 and value < self.statics[n][1]:
            first, _, static = self.statics[n]
            return static if value == first else f"{static}+{value - first}"
        return None

    def split(self, data, start, bias=0):
        """The range at `start` (normal, bias too) as {name: hash}: each static in it under its name, the bytes between them (any there
        are: which there are depends on the layout alone, never on what they hold) under the name of the static before
        ("+after"), and a range that holds no static (the heap) whole, under "*"."""
        import bisect
        data, listed = self.normal(data, start, bias)
        end = start + len(data)
        first = bisect.bisect_left(self.static_list, start) if len(self.statics) else 0
        out, at, before = {}, start, "*"
        words = iter(listed + [[len(data), 0, None]])
        word = next(words)

        def part(low, high):
            """[low, high)'s hash, and with its words of their own (offsets from low) [hash, words]."""
            nonlocal word
            own = []
            while word[0] < high - start:
                own.append([word[0] - (low - start), word[1], word[2]])
                word = next(words)
            digest = hashlib.sha256(data[low - start:high - start]).hexdigest()[:16]
            return [digest, own] if own else digest

        for i in range(first, len(self.statics)):
            low, high, name = self.statics[i]
            if low >= end:
                break
            if low > at:
                out[before + "+after"] = part(at, low)
            out[name] = part(low, min(high, end))
            at, before = min(high, end), name
        if end > at or not out:
            out[before + "+after" if out else "*"] = part(at, end)
        return out


class StateHasher:
    """Per frame: each saved range as {static: hash} (Symbols.split; a range whose raw hash did not change keeps its last)."""

    def __init__(self, session, dump_dir):
        self.session, self.dump = session, dump_dir / "range.bin"
        self.symbols = Symbols(rood_rpc.BINARY)
        known = "vs_main_heapCapacity"  # (the image is where this process loaded it: one bias for every address)
        self.bias = session.game.field(known).address - rood_rpc.layout().symbol(known)["address"]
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
                self.cache[raw] = self.symbols.split(self.dump.read_bytes(), r["start"] - self.bias, self.bias)
            out[name] = self.cache[raw]
        if not any(k.endswith(":vs_main_stateFlags#0") for r in out.values() for k in r):
            raise RpcError("the saved ranges hold none of the executable's statics: their addresses are not the ones it names")
        out["images"] = game.call("snapshot", action="hash", images=True)["images_by_name"]  # (by image name; "unnamed": the rest)
        return out


# A recording keeps each frame as what changed since the frame before (a frame's statics are a few thousand names; few change).
FORMAT = 4  # (4: a word that may be an address of the game's kept as a word of its own, _phaseJump left out)


def delta(frames):
    """Each frame as what changed since the frame before: the names whose hash changed, and None for a name (or a whole
    range) the frame no longer has, so undelta gives every frame back exactly."""
    out, last = [], {}
    for frame in frames:
        change = {}
        for r in set(frame) | set(last):
            if r not in frame:
                change[r] = None
                continue
            names = {k: h for k, h in frame[r].items() if last.get(r, {}).get(k) != h}
            names.update({k: None for k in set(last.get(r, {})) - set(frame[r])})
            if names or r not in last:
                change[r] = names
        out.append(change)
        last = frame
    return out


def undelta(frames):
    out, last = [], {}
    for change in frames:
        frame = {r: dict(names) for r, names in last.items()}
        for r, names in change.items():
            if names is None:
                frame.pop(r, None)
                continue
            got = frame.setdefault(r, {})
            for k, h in names.items():
                if h is None:
                    got.pop(k, None)
                else:
                    got[k] = h
        out.append(frame)
        last = frame
    return out


def same_word(a, b):
    """Two readings of a word of its own ([offset, value, what it names or None], Symbols): the same value, or the same
    thing named in both (a word named in one build only is equal only by its value)."""
    return a[1] == b[1] or (a[2] is not None and a[2] == b[2])


def unlike(name, a, b):
    """Why two readings of a name (a hash, or [hash, words of their own]) differ: [] if they do not. The hash of the rest
    first; then each word of its own that differs, with its offset and both readings."""
    (ha, wa), (hb, wb) = (x if isinstance(x, list) else [x, []] for x in (a, b))
    out = [name] if ha != hb else []
    wa, wb = {w[0]: w for w in wa}, {w[0]: w for w in wb}
    for off in sorted(set(wa) | set(wb)):
        x, y = wa.get(off), wb.get(off)
        if x and y and same_word(x, y):
            continue
        read = [f"{w[1]:#x} ({w[2] or 'names nothing'})" if w else "not an address" for w in (x, y)]
        out.append(f"{name}+{off}: {read[0]} vs {read[1]}")
    return out


def differ(a, b, every=False):
    """What two frames hold differently, in the ranges and names both have (unlike); every: also each name (or range)
    only one of them has (two frames of one build: the same layout, so the same names)."""
    names = sorted(x for r in set(a) & set(b) for k in set(a[r]) & set(b[r])
                   for x in unlike(f"{r}:{k}" if k != "*" else r, a[r][k], b[r][k]))
    return sorted(names + one_sided(a, b)) if every else names


def one_sided(a, b):
    """The names only one frame has (a static one build has and the other has not): listed, not compared, between builds."""
    return sorted(f"{r}:{k}" for r in set(a) | set(b) for k in set(a.get(r, {})) ^ set(b.get(r, {})))


def play(out, content, name, sid, wants, state, late=False, cut=None):
    """One scene from a fresh game at the title: its take brought to frame LEAD, then FRAMES steps, each frame's state
    hashed (state) and what its event did. None when it did not get that far. late: paused only once the take has
    played past frame 2 x LEAD, so the seek goes back to a mark and on (rewound and replayed), not on by steps.
    cut (ahead, back): at step ahead the take goes back to step back (a seek) and is cut there ("Cut here": live from
    there, the log after it dropped), and the steps go on from back."""
    session = Session(out, name, content, out / "user-absent")
    try:
        hasher = StateHasher(session, out)
        s = session.cs(action="start", scene=sid)
        s = session.settle(f"starting {sid}", 600)
        if not check(s["on"] and s["scene"] == sid, f"{sid}: a take at its first frame ({s['message']})"):
            return None
        deadline = Deadline(120)
        while late and s["frame"] <= s["first"] + 2 * LEAD and not deadline.passed():
            time.sleep(0.05)
            s = session.cs()
        session.cs(action="pause")
        s = session.settle(f"{sid}: a pause")
        start = s["first"] + LEAD
        if late:
            check(s["frame"] > start, f"{sid}: paused past frame {LEAD} (at {s['frame']}): the seek rewinds")
        session.cs(action="seek", frame=start)
        s = session.settle(f"{sid}: frame {start}")
        if not check(s["frame"] == start, f"{sid}: the take at its frame {LEAD} (frame {s['frame']}, first {s['first']})"):
            return None
        frames, said = [], {}
        n = 0
        while n < FRAMES:
            if cut and n == cut[0]:
                n, cut = cut[1], None
                session.cs(action="seek", frame=start + n)
                s = session.settle(f"{sid}: back to frame {start + n}")
                session.cs(action="cut")
                s = session.settle(f"{sid}: cut at frame {start + n}")
                if not check(s["frame"] == start + n and s["head"] <= start + n + 1,
                             f"{sid}: cut at frame {start + n} (frame {s['frame']}, head {s['head']})"):
                    return None
                del frames[n:]
                said["after cut"] = told(session)
            n += 1
            session.cs(action="step", frames=1)
            s = session.settle(f"{sid}: a step")
            # A step is busy until its frame has run (cutscene.cpp); a binary from before that (a recording's: main's)
            # can answer first, so the frame itself is waited for too: the state hashed is that frame's, never the one before.
            deadline = Deadline(60)
            while s["frame"] < start + n and not deadline.passed():
                time.sleep(0.01)
                s = session.cs()
            if s["frame"] != start + n:
                check(False, f"{sid}: step {n} at frame {start + n} (frame {s['frame']})")
                return None
            if n == FRAMES // 6 and "after cut" not in said:
                said["at"] = told(session)
            if state:
                frames.append(hasher.frame())
        ran = session.cs()["take_event"]
        # 0x1000 is any room entry script, 0x2000 any door script ((source << 12) | the last EVT file's number).
        check(all(any(i == w or (w >= 0x1000 and i >> 12 == w >> 12) for i in ran["ids"]) for w in wants),
              f"{sid}: its events ran ({ran['frames']} frames, events {[hex(i) for i in ran['ids']]}, "
              f"wants {[hex(i) for i in wants]})")
        log = session.text()
        check("[crash]" not in log and " refused" not in log, f"{sid}: no crash, no script refused")
        return {"frames": frames, "event_frames": ran["frames"], "ids": ran["ids"], "places": ran["places"], **said}
    finally:
        session.close()


def told(session):
    """What the take says its event did so far: frames, dialogue frames, ids, script places."""
    t = session.cs()["take_event"]
    return {k: t[k] for k in ("frames", "dialogue", "ids", "places")}


def compare(sid, r, want, against, every=False):
    """r's frames against want's, by name: the first frame that differs and its names (every: see differ)."""
    first = next((i for i, (a, b) in enumerate(zip(r["frames"], want["frames"])) if differ(a, b, every)), -1)
    where = ""
    if first >= 0:
        names = differ(r["frames"][first], want["frames"][first], every)
        where = f": first at frame {first + 1}, {len(names)} differ: " + ", ".join(names[:12]) + (", ..." if len(names) > 12 else "")
    check(first == -1 and len(r["frames"]) == len(want["frames"]) and r["ids"] == want["ids"]
          and r["event_frames"] == want["event_frames"],
          f"{sid}: {len(r['frames'])} frames' state identical to {against}{where} "
          f"(events {r['ids']}, {r['event_frames']} event frames; {against} {want['ids']}, {want['event_frames']})")


REPEAT = "room-001-00-s000"


def repeat(out, content):
    """REPEAT's scene played three times with one binary, each from a fresh game: the second and third runs' every frame
    equals the first's. Where the RPC's pause lands (the wall clock's) decides how the take reaches its frame LEAD
    (steps on to it, or back to a mark and on): the third run pauses late, so its take is rewound and replayed, and its
    state is the same."""
    sid, wants, state = next(x for x in SCENES if x[0] == REPEAT)
    first = play(out, content, f"repeat-{sid}-1", sid, wants, state)
    for n in (2, 3):
        again = play(out, content, f"repeat-{sid}-{n}", sid, wants, state, late=n == 3)
        if first and again:
            compare(sid, again, first, f"run 1's (run {n})", every=True)
    # what the take says its event did (frames, ids, places) after a cut takes back the log's end: as a straight run's
    cut = play(out, content, f"repeat-{sid}-cut", sid, wants, state, cut=(FRAMES // 2, FRAMES // 6))
    if first and cut:
        check(cut["after cut"] == first["at"], f"{sid}: cut at step {FRAMES // 6}, the take's event is what it was there "
              f"({cut['after cut']}; run 1 at that step {first['at']})")
        check(cut["places"] == first["places"], f"{sid}: after a cut, {cut['places']} script places as run 1's {first['places']}")
        compare(sid, cut, first, "run 1's (cut at a seek back)", every=True)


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
    compared = {sid: state for sid, _, state in SCENES}
    for sid, wants, state in SCENES:
        r = play(out, content, f"identity-{sid}", sid, wants, state)
        if r:
            recorded[sid] = r
    if args.record:
        if not check(not failures and len(recorded) == len(SCENES), "a recording of every scene"):
            return
        BASELINE.mkdir(parents=True, exist_ok=True)
        for sid, r in recorded.items():
            kept = json.loads(json.dumps(delta(r["frames"])))
            if not check(undelta(kept) == r["frames"], f"{sid}: its recording gives every frame back (delta, then undelta)"):
                return
            (BASELINE / f"{sid}.json").write_text(json.dumps({**r, "frames": kept, "format": FORMAT}))
        RECORDED_FROM.write_text(made_from + "\n")
        print(f"recorded {len(recorded)} scenes into {BASELINE} from main {made_from}")
        return
    for sid, r in recorded.items():
        path = BASELINE / f"{sid}.json"
        if not check(path.exists(), f"{sid}: a recording from main's binary ({path})"):
            continue
        want = json.loads(path.read_text())
        if not check(want.get("format") == FORMAT, f"{sid}: the recording is in this hasher's format ({want.get('format')}, "
                     f"wants {FORMAT}; re-record it: see the identity line above)"):
            continue
        want["frames"] = undelta(want["frames"])
        if not compared[sid]:
            check(r["ids"] == want["ids"] and r["places"] == want["places"],
                  f"{sid}: the same events and script places as main's (events {r['ids']}, {r['places']} places; "
                  f"main {want['ids']}, {want['places']})")
            continue
        if r["frames"] and want["frames"]:
            alone = one_sided(r["frames"][0], want["frames"][0])
            print(f"{sid}: {len(alone)} statics only one build has (not compared): {', '.join(alone[:20])}"
                  + (", ..." if len(alone) > 20 else ""), flush=True)
        compare(sid, r, want, "main's")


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


def words():
    """The rule for words of their own (Symbols, same_word) on words made up in one static: a pointer into another static and a
    number in that static's address range. Read again unchanged they are equal; the pointer moved to another offset of
    its static differs, and the number changed by one differs. With --words-against, the same words written with the
    other build's addresses (its statics moved) are equal: the pointer names the same static and offset, the number has
    the same value; and so is a number that is a function's address in one build (a CLUT's colours can be)."""
    def made(symbols, pointer, number, third=0):
        statics = {name: (low, high) for low, high, name in symbols.statics}
        target = statics["rood_ovl_battle_battle_prg_bss:vs_battle_roomData#0"]
        holder = statics["rood_ovl_battle_battle_prg_data:vs_render_actorCameraMatrix#0"]
        data = bytearray(holder[1] - holder[0])
        struct.pack_into("<QQQ", data, 0, target[0] + pointer, number(target[0]), third)
        return symbols.split(bytes(data), holder[0])

    own = Symbols(rood_rpc.BINARY)
    function = next(a for a, name in sorted(own.rows.items()) if own.text[0] <= a < own.text[1] and name == "vs_main_memcpy")
    base = made(own, 4, lambda at: at + 16, function)
    held = base.get("rood_ovl_battle_battle_prg_data:vs_render_actorCameraMatrix#0")
    check(isinstance(held, list) and len(held[1]) == 3, f"words: a pointer into a static, a number in its range and a function's address are "
          f"kept as words of their own ({held})")
    check(not differ({"r": base}, {"r": made(own, 4, lambda at: at + 16, function)}), "words: read again, the same words are equal")
    moved = differ({"r": base}, {"r": made(own, 12, lambda at: at + 16, function)})
    check(moved == ["r:rood_ovl_battle_battle_prg_data:vs_render_actorCameraMatrix#0+0: "
                    f"{held[1][0][1]:#x} (rood_ovl_battle_battle_prg_bss:vs_battle_roomData#0+4) vs {held[1][0][1] + 8:#x} (rood_ovl_battle_battle_prg_bss:vs_battle_roomData#0+12)"],
          f"words: a pointer moved to another offset of its static differs, named with both readings ({moved})")
    bumped = differ({"r": base}, {"r": made(own, 4, lambda at: at + 17, function)})
    check(len(bumped) == 1 and bumped[0].startswith("r:rood_ovl_battle_battle_prg_data:vs_render_actorCameraMatrix#0+8: "),
          f"words: a number in a static's range changed by one differs ({bumped})")
    if args.words_against:
        other = Symbols(pathlib.Path(args.words_against).resolve())
        number = held[1][1][1]
        theirs = made(other, 4, lambda at: number, function)
        where = [next(low for low, _, name in x.statics if name == "rood_ovl_battle_battle_prg_bss:vs_battle_roomData#0") for x in (own, other)]
        check(where[0] != where[1] and not differ({"r": base}, {"r": theirs}),
              f"words: read with {args.words_against}'s symbols (vs_battle_roomData at {where[1]:#x}, not {where[0]:#x}), the pointer to the same static and offset "
              f"and the unchanged numbers are equal ({differ({'r': base}, {'r': theirs})})")


def main():
    out = pathlib.Path(args.out) if args.out else OUT / "event_seam"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True, exist_ok=True)
    content = out / "content"
    tree = import_tree(out, content)
    lanes = args.lanes.split(",")
    if "words" in lanes:
        words()
    if "identity" in lanes:
        identity(out, content)
    if not args.record:
        if "repeat" in lanes:
            repeat(out, content)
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
