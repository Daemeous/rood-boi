#!/usr/bin/env python3
"""Save states survive an engine-only rebuild (64 bits; pc/src/snapshot.c,
pc/tools/snapshot_layout.py).

    ROOD_ARCH=64 python3 pc/tests/snapshot_resume_smoke.py

1. Relinks the game (build_boot.py's link_command.json) with an extra engine
   object in front of every other: the engine's code, read-only data, data
   and bss all move (a stand-in for an edit to a pc/src renderer file). The
   game's pinned symbols must keep their addresses; pc_tick must move.
2. Runs a copy of the game binary to the opening checkpoint, replaces the
   copy with the relinked binary and sends RPC restart {paused}: the process
   saves the auto-snapshot, runs the new executable and resumes there. The
   game state (RPC snapshot hash: guest RAM, scratchpad, I/O page, native
   game statics, overlay statics, VRAM) must equal the state before, the
   restarted image must be at another address (position-independent: the
   state names its places), and after FRAMES more vsyncs it must equal the original build resuming the
   same snapshot and running the same vsyncs. A clean quit (RPC quit with
   ROOD_AUTOSNAP set) writes the auto-snapshot again.
3. The opening snapshot's allocator links resolve at two heap and sentinel
   placements. A corrupted allocator link is refused.
4. A game-code change is refused: the snapshot with another code key exits
   with "the game's code changed" under ROOD_SNAPSHOT, and boots normally
   under ROOD_RESUME. The key itself: changing a byte of a game object's
   code changes its digest; the same change in a host unit's code does not
   (only its state layout counts).
On the 32-bit build (no pinned layout) the test is skipped."""
import json
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import checkpoints  # noqa: E402
import rood_rpc  # noqa: E402
import snapshot_diff  # noqa: E402
import snapshot_layout  # noqa: E402
from rood_rpc import Deadline, Game, RpcError, awake  # noqa: E402

FRAMES = 60
STATE_KEYS = ("heap", "state", "overlays", "images")
# The engine moved: code (and so every return address above the boundary),
# read-only data, data and bss.
PAD = """
.section .text.rood_test_pad,"axR",@progbits
.skip 65536, 0xcc
.section .rodata.rood_test_pad,"aR",@progbits
.skip 65536
.section .data.rood_test_pad,"awR",@progbits
.skip 4096
.section .bss.rood_test_pad,"awR",@nobits
.skip 1048576
.section .note.GNU-stack,"",@progbits
"""
failures = []


VS_HEAP_UNIT = 24  # the game heap's block unit (game_heap.h)


def check(ok, what):
    print(("ok:   " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)


def symbols(binary):
    out = subprocess.run(["nm", "-n", str(binary)], capture_output=True, text=True, check=True).stdout
    table = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3:
            table.setdefault(parts[2], int(parts[0], 16))
    return table


def relink(work):
    """The game linked again with the engine moved; its path."""
    command = json.loads((rood_rpc.BUILD / "link_command.json").read_text())
    pad_source, pad = work / "engine_pad.s", work / "engine_pad.o"
    pad_source.write_text(PAD)
    subprocess.run(["gcc", "-m64", "-c", str(pad_source), "-o", str(pad)], check=True)
    output = command.index("-o") + 1
    moved = work / "rood_moved"
    command[output] = str(moved)
    first = command.index("-Wl,--gc-sections") + 1  # before every object
    command[first:first] = [str(pad)]
    subprocess.run(command, cwd=ROOT, check=True)
    import layout_table
    layout_table.Table.from_binary(moved).write(layout_of(moved))  # (its own layout table, as the build writes one)
    return moved


def layout_of(binary):
    """The layout table beside an executable (the game names its statics from it)."""
    return binary.with_name(binary.name + ".layout")


def state(game):
    h = game.call("snapshot", action="hash")
    return {k: h[k] for k in STATE_KEYS}, h["vsync"]


def static_place(regions, bases, address):
    """The region (its id) and offset of the binary's static at `address`, from the regions a state holds."""
    for region, (base, _) in bases.items():
        if region in regions and base <= address < base + len(regions[region]):
            return region, address - base
    raise AssertionError(f"no saved region holds {address:#x}")


def allocator_relocation(work, snapshot, bases, root_address, pointer_size):
    regions = snapshot_diff.read(snapshot)["regions"]
    heap = regions[snapshot_diff.region_id("heap")]
    region, offset = static_place(regions, bases, root_address)
    root = regions[region][offset:offset + 2 * pointer_size + 8]
    source = pathlib.Path(__file__).with_name("snapshot_allocator_relocation.c")
    probe = work / "allocator_relocation"
    image = work / "allocator.image"
    image.write_bytes(heap + root)
    data = pathlib.Path(snapshot).read_bytes()
    capacity = struct.unpack_from("<Q", data, snapshot_diff.chunks_start(data) - 8)[0]  # the header's heap capacity
    subprocess.run(["gcc", "-m64", "-std=c17", "-DROOD_PC_LP64", "-I.", str(source),
                    "-o", str(probe)], cwd=ROOT, check=True)

    def layout(heap_base, root_base):
        return subprocess.check_output([str(probe), hex(heap_base), hex(root_base), str(image), hex(capacity), hex(len(heap))],
                                       text=True).splitlines()

    heap_address = 0x300000000  # (anywhere: the file's links are names)
    before = layout(heap_address, root_address)
    after = layout(heap_address + 0x20000000, root_address + 0x10000000)
    check(before == after and any(line.endswith(" free") for line in after)
          and any(line.endswith(" occupied") for line in after),
          f"allocator layout matches for all {len(after)} blocks with the heap and sentinel moved")


def wait_listening(path, process, old, timeout=120):
    """The restarted game's socket (a new file: never the old process's); `timeout`: a hang guard
    (awake seconds: a stopped game's pause is not counted)."""
    deadline = Deadline(timeout)
    gone = False
    while True:
        try:
            gone = gone or os.stat(path).st_ino != old
        except OSError:
            gone = True
        if gone and rood_rpc.listening(path):
            return
        if process.poll() is not None:
            raise RpcError(f"the game exited (status {process.returncode})")
        if deadline.passed():
            raise RpcError("the restarted game did not open its socket")
        time.sleep(0.02)


def main():
    if os.environ.get("ROOD_ARCH") != "64":
        print("SKIP: the pinned layout is 64-bit only (run with ROOD_ARCH=64)")
        return 0
    out = pathlib.Path(os.environ.get("ROOD_OUT") or rood_rpc.OUT)
    work = out / "snapshot_resume"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    original = rood_rpc.BINARY
    socket = f"/tmp/rood-resume-{os.getpid()}.sock"
    env = dict(checkpoints._base_env(work), ROOD_AUTOSNAP=str(work / "last.snap"))

    # 1. The engine moves, the game does not.
    moved = relink(work)
    a, b = symbols(original), symbols(moved)
    start, end = a["__start_rood_game_text"], a["rood_game_end"]
    pinned = {n: v for n, v in a.items() if start <= v < end}
    check(len(pinned) > 1000 and all(b.get(n) == v for n, v in pinned.items()),
          f"the relinked game keeps all {len(pinned)} pinned symbols at their addresses")
    check(a["pc_tick"] != b["pc_tick"] and a["pc_snap_boundary"] != b["pc_snap_boundary"],
          f"the engine moved (pc_tick {a['pc_tick']:#x} -> {b['pc_tick']:#x})")

    # 2. Restart into the relinked binary at the same moment.
    running = work / "rood_game"
    shutil.copy2(original, running)
    shutil.copy2(layout_of(original), layout_of(running))
    rood_rpc.BINARY = running
    game = checkpoints.launch_at("opening", fast=True, socket_path=socket, log=work / "game.log", extra_env=env)
    process = game.processes[0]
    before, vsync = state(game)
    image_before = game.field("vs_main_heapCapacity").address  # (a static: where this process loaded the image)
    shutil.copy2(moved, work / "rood_game.new")
    os.replace(work / "rood_game.new", running)  # as a rebuild replaces it
    shutil.copy2(layout_of(moved), layout_of(running))
    started = awake()
    old_socket = os.stat(socket).st_ino
    reply = game.call("restart", paused=True)
    game.file.close()
    game.sock.close()
    wait_listening(socket, process, old_socket)
    game = Game(socket, game.processes)
    after, vsync_after = state(game)
    image_after = game.field("vs_main_heapCapacity").address
    seconds = awake() - started
    check(reply.get("vsync") == vsync and vsync_after == vsync,
          f"restart resumed at the vsync it was asked at ({vsync}, {seconds:.2f} s to the socket)")
    check(after == before, "the game state after the restart equals the state before it")
    check(image_after != image_before, f"the restarted game's image is elsewhere ({image_before:#x} -> {image_after:#x}): "
          "a position-independent image, its places named in the state")
    log = work / "game.log"
    check("[snapshot] restarting" in log.read_text(errors="replace"), "the process ran the new executable")
    shutil.copyfile(work / "last.snap", work / "at-restart.snap")
    game.run(FRAMES)
    later_moved, _ = state(game)
    game.call("snapshot", action="save", path=str(work / "moved-end.snap"))
    game.call("quit")  # with ROOD_AUTOSNAP: saved at the next vsync, then exits
    try:
        process.wait(timeout=30)
    except subprocess.TimeoutExpired:
        process.kill()
    for p in game.processes[1:]:
        p.terminate()
    text = log.read_text(errors="replace")
    check(f"saved {work / 'last.snap'} at vsync {vsync + FRAMES}" in text, "a clean quit wrote the auto-snapshot")

    # The original build from the same snapshot, the same vsyncs.
    rood_rpc.BINARY = original
    game = Game.launch(fast=True, socket_path=socket, log=work / "reference.log", extra_env=env,
                       snapshot=work / "at-restart.snap")
    try:
        reference, _ = state(game)
        check(reference == before, "the original build resumes the same state")
        game.run(FRAMES)
        later_original, _ = state(game)
        game.call("snapshot", action="save", path=str(work / "original-end.snap"))
    finally:
        game.close()
    # The native statics hold the last vsync's wall-clock time: compared
    # without it, as snapshot_equivalence does.
    differs = [k for k in STATE_KEYS if k != "state" and later_moved[k] != later_original[k]]
    differs += snapshot_diff.diff(snapshot_diff.read(work / "moved-end.snap"),
                                  snapshot_diff.read(work / "original-end.snap"),
                                  snapshot_diff.Symbols(original))
    check(not differs, f"{FRAMES} vsyncs later the relinked and the original build are in the same state "
          "(guest memory, VRAM, native and overlay statics, SPU)")
    for line in differs[:20]:
        print("    " + str(line))

    # 3. A game-code change is refused.
    data = bytearray((work / "at-restart.snap").read_bytes())
    data[16] ^= 0xFF  # the header's code key (snapshot.c: magic, version, pointer size, code key)
    (work / "other-code.snap").write_bytes(bytes(data))
    rood_rpc.BINARY = moved
    try:
        Game.launch(fast=True, socket_path=socket, log=work / "refused.log", extra_env=env,
                    snapshot=work / "other-code.snap").close()
        check(False, "a snapshot of other game code is refused (ROOD_SNAPSHOT)")
    except RpcError:
        text = (work / "refused.log").read_text(errors="replace")
        check("the game's code changed" in text, "a snapshot of other game code is refused (ROOD_SNAPSHOT)")
    game = Game.launch(fast=True, socket_path=socket, log=work / "lenient.log",
                       extra_env=dict(env, ROOD_RESUME=str(work / "other-code.snap")))
    try:
        game.pause()
        booted = game.status()["vsync"] < 200
    finally:
        game.close()
    text = (work / "lenient.log").read_text(errors="replace")
    check(booted and "booting normally" in text, "ROOD_RESUME with a refused snapshot boots normally")

    # Repeating a memory chunk used to pass the range-count check while
    # leaving another region unrestored. Keep the number of chunks the same.
    data = (work / "at-restart.snap").read_bytes()
    _, _, pointer_size, _, _, _, _ = snapshot_diff.HEADER2.unpack_from(data)
    first = snapshot_diff.chunks_start(data)
    tag, _, size = snapshot_diff.CHUNK.unpack_from(data, first)
    second = first + snapshot_diff.CHUNK.size + size
    next_tag, _, next_size = snapshot_diff.CHUNK.unpack_from(data, second)
    assert tag == next_tag == snapshot_diff.CHUNK_MEMORY
    third = second + snapshot_diff.CHUNK.size + next_size
    duplicate = work / "duplicate-region.snap"
    duplicate.write_bytes(data[:second] + data[first:second] + data[third:])
    try:
        Game.launch(fast=True, socket_path=socket, log=work / "duplicate-region.log",
                    extra_env=env, snapshot=duplicate).close()
        check(False, "a snapshot with a duplicate memory region is refused")
    except RpcError:
        text = (work / "duplicate-region.log").read_text(errors="replace")
        check("invalid named memory region" in text, "a snapshot with a duplicate memory region is refused")

    bases = snapshot_diff.region_bases(original)
    allocator_relocation(work, work / "at-restart.snap", bases, a["heapA"], pointer_size)

    # Corrupt the allocator's first block ID at the named heapA sentinel.
    bad_links = bytearray(data)
    root_region, root_offset = static_place(snapshot_diff.read(work / "at-restart.snap")["regions"], bases, a["heapA"])
    offset = first
    while True:
        tag, region, size = snapshot_diff.CHUNK.unpack_from(data, offset)
        assert tag != snapshot_diff.CHUNK_END
        offset += snapshot_diff.CHUNK.size
        if tag == snapshot_diff.CHUNK_MEMORY and region == root_region:
            struct.pack_into("<Q", bad_links, offset + root_offset + pointer_size, 1 << 32)
            break
        offset += size
    (work / "bad-heap-links.snap").write_bytes(bad_links)
    try:
        Game.launch(fast=True, socket_path=socket, log=work / "bad-heap-links.log",
                    extra_env=env, snapshot=work / "bad-heap-links.snap").close()
        check(False, "a snapshot with an invalid allocator link is refused")
    except RpcError:
        text = (work / "bad-heap-links.log").read_text(errors="replace")
        check("invalid heap allocator links" in text, "a snapshot with an invalid allocator link is refused")

    # The header's heap capacity sizes the heap's range before anything is read: one past the reservation is refused,
    # and one that is not the capacity the state holds (the next 4 KB page: the saved heap's last free block ends short of it) too.
    for name, capacity, reason in (("heap-capacity-range.snap", 0xFFFFFFFF, "the heap's capacity is out of range"),
                                   ("heap-capacity-other.snap", None, "the heap's used extent does not end at its capacity")):
        changed = bytearray(data)
        at = first - 8
        if capacity is None:
            capacity = struct.unpack_from("<Q", data, at)[0] + 0x1000
        struct.pack_into("<Q", changed, at, capacity)
        (work / name).write_bytes(changed)
        try:
            Game.launch(fast=True, socket_path=socket, log=work / (name + ".log"), extra_env=env,
                        snapshot=work / name).close()
            check(False, f"a snapshot whose header gives the heap a capacity of {capacity:#x} is refused")
        except RpcError:
            text = (work / (name + ".log")).read_text(errors="replace")
            check(reason in text, f"a snapshot whose header gives the heap a capacity of {capacity:#x} is refused ({reason})")

    # A heap saved larger than its chunk: the chunk cut short, a valid end header written at the cut, while the
    # allocator's free list ends where the saved heap's did. The loader checks the chunk as the whole range with the
    # rest zero (no link or block size read past what the file holds), and refuses it: the cut is not the list's end.
    capacity = struct.unpack_from("<Q", data, first - 8)[0]
    at = first
    while True:
        chunk_tag, region, extent = snapshot_diff.CHUNK.unpack_from(data, at)
        assert chunk_tag != snapshot_diff.CHUNK_END, "no heap chunk"
        if chunk_tag == snapshot_diff.CHUNK_MEMORY and region == snapshot_diff.region_id("heap"):
            break
        at += snapshot_diff.CHUNK.size + extent
    # (64 units short of what the state saved: its used extent, or the whole range when a block in use ends the heap)
    units, body = capacity // VS_HEAP_UNIT - 1, at + snapshot_diff.CHUNK.size
    cut = (min(extent, capacity) // VS_HEAP_UNIT - 64) * VS_HEAP_UNIT
    heap = bytearray(data[body:body + cut])
    struct.pack_into("<I", heap, cut - VS_HEAP_UNIT + 2 * pointer_size, units - (cut // VS_HEAP_UNIT - 1))
    short = (data[:at] + snapshot_diff.CHUNK.pack(chunk_tag, region, cut) + bytes(heap)
             + data[body + extent:])
    (work / "heap-short.snap").write_bytes(short)
    try:
        Game.launch(fast=True, socket_path=socket, log=work / "heap-short.log", extra_env=env,
                    snapshot=work / "heap-short.snap").close()
        check(False, "a heap chunk shorter than its saved heap is refused")
    except RpcError:
        text = (work / "heap-short.log").read_text(errors="replace")
        check("the heap's used extent does not end at its last free block" in text,
              "a heap chunk shorter than its saved heap is refused (its free list ends elsewhere)")

    # The key: game code counts, host code does not.
    def flipped(name, pinned_object):
        copy = work / name
        shutil.copyfile(rood_rpc.BUILD / name, copy)
        elf = snapshot_layout.Elf(copy)
        text_section = next(s for s in elf.sections if s["name"].startswith(".text") and s["size"] > 16)
        data = bytearray(copy.read_bytes())
        data[text_section["offset"] + 8] ^= 0x55
        changed = work / ("changed-" + name)
        changed.write_bytes(bytes(data))
        return (snapshot_layout._info(copy, pinned_object)["digest"]
                != snapshot_layout._info(changed, pinned_object)["digest"])
    check(flipped("sdk.o", True), "a change to a game unit's code changes the code key")
    check(not flipped("gpu_hw.o", False), "a change to a host unit's code keeps the layout key")

    if not failures:
        for name in ("rood_moved", "rood_game"):
            (work / name).unlink(missing_ok=True)  # 100 MB each
    print("PASS" if not failures else f"FAIL ({len(failures)})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
