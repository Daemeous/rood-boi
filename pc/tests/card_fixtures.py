#!/usr/bin/env python3
"""Memory card safety and fixtures for tests that can save (pc/src/memory_card.c).

card_guard(): a test that can write a card runs inside it.

    with card_guard(out / "cards") as cards:
        game = launch_at("save_room", card=cards.card1, ...)

  - before: the sha256 and mtime of every player card (pc/save/card1.mcd and
    card2.mcd here and in the main checkout, found through git's common dir)
    and of every file in the native save folder (pc/save/saves)
  - ROOD_CARD1 is a copy of the tests' pinned card (run.py default_save(),
    never the live card) in the guard's directory, ROOD_CARD2 a missing temp
    path (slot 2 empty) or a copy, set in os.environ before any launch, so a
    launch that forgets card= still cannot reach a player card; neither may
    resolve to a player card; ROOD_OUT is set
  - after (finally): every player card's hash and mtime as before, or
    AssertionError. This checkout's cards fail hard. Another checkout's
    (the main one: the user plays there) may change under a concurrent play
    session; the error then names the games (rood*) running in that checkout
    outside this test's own tree (pids from /proc), so a save made while the
    test ran is told apart from a leak (the test's games always run with
    ROOD_CARD1 / ROOD_CARD2 set to temp paths)

Fixtures mirror memory_card.c's raw 128 KiB image (frame 0 "MC", directory
frames 1..15 with a next link at +8 and the name at +10, each frame's last
byte the XOR of the others, 8 KiB blocks) and MENU7's save files
(pc/src/game/MENU/MENU7.PRG/260.c: 3 blocks, BASLUS-01040VAG1..5, temps VAGA..E; the
header's key at 0x180 and the keystream from 0x184, checksums per 256-byte
sector with sector 1 XOR-ing to 0). Payloads are copied from saves the game
made; only a generation is rewritten (decoded, re-sealed, re-encoded with the
file's own key)."""
import contextlib
import hashlib
import os
import pathlib
import shutil
import struct
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]

CARD_SIZE = 0x20000
BLOCK = 0x2000
FRAME = 0x80
SAVE_BLOCKS = 3
SAVE_SIZE = 0x5C00  # sizeof(savedata_t)
TEMPLATE = "BASLUS-01040VAG"


# ---- the player's cards ----
def checkouts():
    roots = [ROOT]
    common = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], cwd=ROOT,
                            capture_output=True, text=True).stdout.strip()
    if common and pathlib.Path(common).parent.resolve() != ROOT.resolve():
        roots.append(pathlib.Path(common).parent)
    return roots


def player_cards():
    """Every player card path and native save folder (pc/save/saves: existing or not: a card made during the test is a
    change too)."""
    return [root / "pc/save" / name for root in checkouts() for name in ("card1.mcd", "card2.mcd", "saves")]


def _descendants(pid):
    """pid and every process under it (from /proc's parent links)."""
    parent = {}
    for d in pathlib.Path("/proc").iterdir():
        if d.name.isdigit():
            try:
                stat = (d / "stat").read_text()
                parent[int(d.name)] = int(stat[stat.rindex(")") + 2:].split()[1])
            except (OSError, ValueError):
                pass
    tree, grew = {pid}, True
    while grew:
        grew = False
        for p, pp in parent.items():
            if pp in tree and p not in tree:
                tree.add(p)
                grew = True
    return tree


def _players_in(root):
    """Games (rood*) outside this test's tree whose working directory is in checkout `root`."""
    ours = _descendants(os.getpid())
    found = []
    root = root.resolve()
    for d in pathlib.Path("/proc").iterdir():
        if not d.name.isdigit() or int(d.name) in ours:
            continue
        try:
            cwd = pathlib.Path(os.readlink(d / "cwd"))
            name = (d / "comm").read_text().strip()
        except OSError:
            continue
        if name.startswith("rood") and (cwd == root or root in cwd.parents):
            found.append(f"{name}[{d.name}]")
    return found


def _fingerprint(path):
    if not path.exists():
        return None
    if path.is_dir():  # a native save folder: every file's hash and mtime
        return tuple((str(f.relative_to(path)), hashlib.sha256(f.read_bytes()).hexdigest(), f.stat().st_mtime_ns)
                     for f in sorted(path.rglob("*")) if f.is_file())
    return hashlib.sha256(path.read_bytes()).hexdigest(), path.stat().st_mtime_ns


def default_save():
    """run.py's pinned test card ($ROOD_TEST_CARD, else pc/build/test-card1.mcd)."""
    sys.path.insert(0, str(ROOT / "pc/tests"))
    import run  # noqa: E402
    return run.default_save()


class Cards:
    def __init__(self, directory, card1, card2):
        self.dir, self.card1, self.card2 = directory, card1, card2


@contextlib.contextmanager
def card_guard(directory, source=None, card2=None):
    """Player cards untouched; ROOD_CARD1 / ROOD_CARD2 are temp copies.
    source: the slot 1 card to copy (default: run.py default_save()); card2: a
    slot 2 card to copy (default: none, a missing path)."""
    directory = pathlib.Path(directory)
    directory.mkdir(parents=True, exist_ok=True)
    before = {p: _fingerprint(p) for p in player_cards()}
    source = pathlib.Path(source) if source else default_save()
    real = {p.resolve() for p in player_cards()}
    if source.resolve() in real:
        raise AssertionError(f"card_guard: the source {source} is a player card")
    card1 = directory / "card1.mcd"
    shutil.copyfile(source, card1)
    second = directory / "card2.mcd"
    second.unlink(missing_ok=True)
    pathlib.Path(str(second) + ".tmp").unlink(missing_ok=True)
    if card2:
        shutil.copyfile(card2, second)
    saved = {k: os.environ.get(k) for k in ("ROOD_CARD1", "ROOD_CARD2", "ROOD_OUT")}
    os.environ["ROOD_CARD1"] = str(card1)
    os.environ["ROOD_CARD2"] = str(second)
    os.environ.setdefault("ROOD_OUT", str(directory))
    for path in (card1, second):
        if path.resolve() in real:
            raise AssertionError(f"card_guard: {path} resolves to a player card")
    try:
        yield Cards(directory, card1, second)
    finally:
        for k, v in saved.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v
        after = {p: _fingerprint(p) for p in player_cards()}
        changed = [p for p in before if before[p] != after[p]]
        here = [str(p) for p in changed if ROOT.resolve() in p.resolve().parents]
        elsewhere = [p for p in changed if str(p) not in here]
        if here:
            raise AssertionError(f"card_guard: a player card changed: {here}")
        if elsewhere:
            notes = []
            for p in elsewhere:
                root = p.parents[2]  # <checkout>/pc/save/cardN.mcd (or .../saves)
                players = _players_in(root)
                notes.append(f"{p} (" + (f"running in that checkout outside this test: {', '.join(players)}; "
                                         "a save made there while the test ran changes it too"
                                         if players else "nothing else runs in that checkout now; if a game "
                                         "there saved and quit while the test ran, that changes it too") + ")")
            raise AssertionError("card_guard: a player card in another checkout changed: " + "; ".join(notes))


def sha256(path):
    return hashlib.sha256(pathlib.Path(path).read_bytes()).hexdigest()


# ---- the raw image (memory_card.c) ----
def seal(image, index):
    f = index * FRAME
    x = 0
    for b in image[f:f + FRAME - 1]:
        x ^= b
    image[f + FRAME - 1] = x


def blank():
    image = bytearray(CARD_SIZE)
    image[0:2] = b"MC"
    seal(image, 0)
    for block in range(15):
        free_entry(image, block)
    for i in range(16, 36):
        f = i * FRAME
        image[f:f + 4] = struct.pack("<I", 0xFFFFFFFF)
        image[f + 8:f + 10] = struct.pack("<H", 0xFFFF)
        seal(image, i)
    image[63 * FRAME:64 * FRAME] = image[0:FRAME]
    return image


def free_entry(image, block):
    f = (block + 1) * FRAME
    image[f:f + FRAME] = bytes(FRAME)
    image[f:f + 4] = struct.pack("<I", 0xA0)
    image[f + 8:f + 10] = struct.pack("<H", 0xFFFF)
    seal(image, block + 1)


def entry(image, block):
    f = (block + 1) * FRAME
    state, size, nxt = struct.unpack_from("<IIH", image, f)
    name = bytes(image[f + 10:f + 31]).split(b"\0")[0].decode("ascii", "replace")
    return state, size, nxt, name


def files(image):
    """{name: [blocks]} of the card's files."""
    out = {}
    for block in range(15):
        state, size, nxt, name = entry(image, block)
        if state != 0x51:
            continue
        chain, b = [block], nxt
        while b < 15 and len(chain) < 15:
            chain.append(b)
            b = entry(image, b)[2]
        out[name] = chain
    return out


def free_blocks(image):
    return [b for b in range(15) if entry(image, b)[0] & 0xF0 == 0xA0]


def create(image, name, blocks):
    chosen = free_blocks(image)[:blocks]
    if len(chosen) < blocks or name in files(image):
        raise ValueError(f"cannot create {name} ({blocks} blocks)")
    for i, block in enumerate(chosen):
        f = (block + 1) * FRAME
        image[f:f + FRAME] = bytes(FRAME)
        image[f:f + 4] = struct.pack("<I", 0x51 if i == 0 else 0x53 if i == blocks - 1 else 0x52)
        image[f + 8:f + 10] = struct.pack("<H", 0xFFFF if i == blocks - 1 else chosen[i + 1])
        if i == 0:
            image[f + 4:f + 8] = struct.pack("<I", blocks * BLOCK)
            image[f + 10:f + 10 + len(name)] = name.encode("ascii")
        seal(image, block + 1)
        image[(block + 1) * BLOCK:(block + 2) * BLOCK] = bytes(BLOCK)
    return chosen


def read_file(image, name):
    return b"".join(bytes(image[(b + 1) * BLOCK:(b + 2) * BLOCK]) for b in files(image)[name])


def write_file(image, name, data):
    blocks = files(image).get(name) or create(image, name, (len(data) + BLOCK - 1) // BLOCK)
    for i, b in enumerate(blocks):
        chunk = data[i * BLOCK:(i + 1) * BLOCK]
        image[(b + 1) * BLOCK:(b + 1) * BLOCK + len(chunk)] = chunk


def save_name(n):
    return TEMPLATE + str(n)


def temp_name(n):
    return TEMPLATE + chr(ord("A") + n - 1)


def saves(image):
    """{file number 1..5: name} of MENU7's saves on the card."""
    return {int(n[-1]): n for n in files(image) if n.startswith(TEMPLATE) and n[-1] in "12345"}


# ---- MENU7's save file (260.c) ----
def decode(data):
    """_decode from 0x184 with the key at 0x180 (a copy)."""
    data = bytearray(data)
    key = struct.unpack_from("<I", data, 0x180)[0]
    for i in range(0x184, min(len(data), SAVE_SIZE)):
        key = (key * 0x19660D) & 0xFFFFFFFF
        data[i] = (data[i] - (key >> 24)) & 0xFF
    return data


def encode(plain):
    data = bytearray(plain)
    key = struct.unpack_from("<I", data, 0x180)[0]
    for i in range(0x184, min(len(data), SAVE_SIZE)):
        key = (key * 0x19660D) & 0xFFFFFFFF
        data[i] = (data[i] + (key >> 24)) & 0xFF
    return data


def checksums_ok(plain, sectors=92):
    """_verifySaveChecksums on decoded data."""
    sums = plain[0x1A4:0x1A4 + 0x5C]
    for i in range(sectors):
        if i == 1:
            continue
        x = 0
        for b in plain[i * 256:(i + 1) * 256]:
            x ^= b
        if x != sums[i]:
            return False
    x = 0
    for b in plain[256:512]:
        x ^= b
    return x == 0 and struct.unpack_from("<I", plain, 0x18C)[0] == 0x20000107


def generation(plain):
    return struct.unpack_from("<I", plain, 0x188)[0]


def with_generation(data, gen, hours=None):
    """The save with another generation (sector 1 re-sealed, re-encoded with its key); hours: also the
    header's play time (stats.gameTime at 0x190: frames, s, m, h) set to hours:00:00, a field
    _applyLoadedSaveFile copies to RAM (vs_main_gametime), so a load tells which file it read."""
    plain = decode(data)
    struct.pack_into("<I", plain, 0x188, gen)
    if hours is not None:
        plain[0x190:0x194] = bytes((0, 0, 0, hours))
    plain[0x1A4 + 1] = 0
    x = 0
    for b in plain[256:512]:
        x ^= b
    plain[0x1A4 + 1] = x
    return bytes(encode(plain))


def with_header(data, hours=None, map_completion=None):
    """The save with its header's play time hours (stats.gameTime.h at 0x193) and map completion (0x19E) set, sector
    1 re-sealed, re-encoded with its key (what MENU7's file panel reads: _readSaveFileInfo)."""
    plain = decode(data)
    if hours is not None:
        plain[0x193] = hours
    if map_completion is not None:
        plain[0x19E] = map_completion
    plain[0x1A4 + 1] = 0
    x = 0
    for b in plain[256:512]:
        x ^= b
    plain[0x1A4 + 1] = x
    out = bytes(encode(plain))
    if not checksums_ok(decode(out)):
        raise AssertionError("with_header: the checksums do not verify")
    return out


def stats(plain):
    """The header's stats (stats_t at 0x190)."""
    _f, s, m, h, saves, game_saves, hp, hp_max, loc, clear, mapc, _p, mp, mp_max = struct.unpack_from(
        "<BBBBHHHHBBBBHH", plain, 0x190)
    return {"time": (h, m, s), "saves": saves, "hp": (hp, hp_max), "mp": (mp, mp_max), "location": loc,
            "clear": clear, "map": mapc}


# ---- fixtures (from a card with at least one save) ----
def multi_hours(source_hours, n):
    """The 'multi' fixture's file n play time hours (file 1: the source's own; 2 and 4 distinct, < 99)."""
    return source_hours if n == 1 else (source_hours + (11 if n == 2 else 22)) % 99


def first_save(source):
    image = bytearray(pathlib.Path(source).read_bytes())
    found = saves(image)
    if not found:
        raise ValueError("the source card has no save")
    return read_file(image, found[min(found)])


def file_states_fixture(source, path, bag=None, layout=None):
    """MENU7's file panels' other states: file 1 at 100 hours and 100% map (with_header), file 2 a save one
    generation ahead (the journey's current save only once RAM's vs_main_settings.saveFileGeneration is that one
    too) holding, with bag and layout, the container built from `bag` (with_container), file 3 a temp without its
    save (Temporary), another game's file of 1 block: 5 blocks free, one slot for a save (4: New / Empty), 5 in use.
    Returns what build_container made ({} without a container)."""
    image = blank()
    payload = first_save(source)
    write_file(image, save_name(1), with_header(payload, hours=100, map_completion=100))
    made = {}
    data = payload
    if bag is not None:
        box, made = build_container(bag, layout)
        data = with_container(payload, box)
    write_file(image, save_name(2), with_generation(data, generation(decode(data)) + 1))
    write_file(image, temp_name(3), payload)
    write_file(image, "BESLES-00000FILLER", bytes(1 * BLOCK))
    pathlib.Path(path).write_bytes(bytes(image))
    return made


def fixture(kind, source, path):
    """Write fixture `kind` to path: multi, full, corrupt, orphan_temp, temp_only, file_states, blank, wrong_size."""
    path = pathlib.Path(path)
    if kind == "wrong_size":
        path.write_bytes(b"\0" * 1000)
        return path
    image = blank()
    if kind in ("multi", "corrupt", "orphan_temp", "temp_only", "one"):
        payload = first_save(source)
        gen = generation(decode(payload))
        if kind == "multi":  # files 1, 2 and 4: the source's save (current) and two older generations,
            # each with its own play time hours (multi_hours(): what a load of that file puts in RAM)
            write_file(image, save_name(1), payload)
            h = stats(decode(payload))["time"][0]
            write_file(image, save_name(2), with_generation(payload, max(gen - 1, 1), multi_hours(h, 2)))
            write_file(image, save_name(4), with_generation(payload, max(gen - 2, 1), multi_hours(h, 4)))
        elif kind == "corrupt":  # file 1 fine, file 2 with a flipped byte in its first 32 sectors
            write_file(image, save_name(1), payload)
            bad = bytearray(with_generation(payload, max(gen - 1, 1)))
            bad[0x1000] ^= 0x5A
            write_file(image, save_name(2), bytes(bad))
        elif kind == "orphan_temp":  # file 1 and its redundant temp (MENU7 erases it on a scan)
            write_file(image, save_name(1), payload)
            write_file(image, temp_name(1), payload)
        elif kind == "temp_only":  # file 3 a temp without its save (Temporary)
            write_file(image, save_name(1), payload)
            write_file(image, temp_name(3), payload)
        else:
            write_file(image, save_name(1), payload)
    elif kind == "file_states":  # MENU7's file panels' other states (file_states_fixture with no container)
        file_states_fixture(source, path)
        return path
    elif kind == "full":  # another game's files: two blocks free, no slot for a save
        write_file(image, "BESLES-00000FILLER", bytes(13 * BLOCK))
    elif kind != "blank":
        raise ValueError(kind)
    path.write_bytes(bytes(image))
    return path


if __name__ == "__main__":
    # python3 pc/tests/card_fixtures.py SOURCE OUTDIR: every fixture, and a summary
    src, out = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    for k in ("multi", "full", "corrupt", "orphan_temp", "temp_only", "file_states", "blank", "wrong_size"):
        p = fixture(k, src, out / f"{k}.mcd")
        if k != "wrong_size":
            img = bytearray(p.read_bytes())
            print(k, {n: len(b) for n, b in files(img).items()}, "free", len(free_blocks(img)),
                  {n: (generation(decode(read_file(img, nm))), checksums_ok(decode(read_file(img, nm)), 32))
                   for n, nm in saves(img).items()})


# ---- the Container (the card section, vs_menu_cardContainer, at 0x1DE0 of a save) ----
CONTAINER_AT = 0x1DE0  # savedata_t.containerData: _spmcimg + 0x79E0 = file image 2 + 0x1DE0


PROBE_SOURCES = ["pc/tests/container_ops_probe.c", "pc/src/ui/container_caps.c", "pc/src/ui/container_store.c",
                 "pc/src/ui/container_store_file.c", "pc/src/ui/container_move.c", "pc/src/ui/container_ops.c",
                 "pc/src/ui/name_sort.c"]  # container_ops_probe's sources (pc/CMakeLists.txt has the same list)


def build_probe(exe):
    """container_ops_probe built with gcc into `exe` (the CMake build's is pc/build/container_ops_probe)."""
    subprocess.run(["gcc", "-std=gnu11", "-funsigned-char", "-DPC_CONTAINER_OPS_PROBE", "-I", str(ROOT / "pc/src/ui"),
                    *[str(ROOT / s) for s in PROBE_SOURCES], "-o", str(exe)], check=True)


def container_layout(probe=None, out=None):
    """vs_menu_containerData's and the bag's layout from container_ops_probe --layout (the CMake
    build's, else built here with gcc into `out`): no record offsets in the tests."""
    import json
    candidates = [pathlib.Path(probe)] if probe else [ROOT / "pc/build/container_ops_probe"]
    exe = next((c for c in candidates if c.exists()), None)
    if exe is None:
        out = pathlib.Path(out or ROOT / "pc/build")
        out.mkdir(parents=True, exist_ok=True)
        exe = out / "container_ops_probe"
        build_probe(exe)
    return json.loads(subprocess.run([str(exe), "--layout"], capture_output=True, text=True, check=True).stdout)


def settings_offset(plain):
    """vs_main_settings_t in the save: found by its saveFileGeneration and save counts (the header's
    generation and stats), never hard-coded. Returns the struct's offset (containerEmpty: bit 4 of
    its first byte)."""
    gen = struct.unpack_from("<I", plain, 0x188)[0]
    saves, game_saves = struct.unpack_from("<HH", plain, 0x194)
    needle = struct.pack("<HHI", saves, game_saves, gen)
    hits = []
    i = plain.find(needle, 0x200)
    while i >= 0:
        hits.append(i)
        i = plain.find(needle, i + 1)
    if len(hits) != 1:
        raise ValueError(f"settings_offset: {len(hits)} candidates")
    return hits[0] - 24  # key (+20), cumulativeSaveCount (+24), currentGameSaveCount (+26), saveFileGeneration (+28)


def reseal(plain, sectors=92):
    """Every sector's sum (but sector 1's) recomputed, then sector 1 sealed to XOR 0 (_verifySaveChecksums)."""
    for i in range(sectors):
        if i == 1:
            continue
        x = 0
        for b in plain[i * 256:(i + 1) * 256]:
            x ^= b
        plain[0x1A4 + i] = x
    plain[0x1A4 + 1] = 0
    x = 0
    for b in plain[256:512]:
        x ^= b
    plain[0x1A4 + 1] = x


def build_container(bag, layout, misc_counts=(95, 70)):
    """A container's bytes (display order = slot order, as a save carries it) from the save's
    own bag `bag` (vs_main_inventory as RAM has it after the load): its first weapon with blade and
    grip (up to two gems set, as the grip's slots allow: synthetic gem records, the bag has none to
    copy), its first shield (one gem set when it has a slot, | 0x80), its first armor that is not
    an accessory (taken off), two loose gems, and two stacks (misc_counts) of the bag's first misc
    item plus one of its second. Returns (bytes, {what: slot}). Nothing is equipped."""
    L, F, S = layout["arrays"], layout["fields"], layout["sizes"]
    B = layout["bag"]
    box = bytearray(layout["container"])

    def rec(kind, src_off):
        return bytearray(bag[src_off:src_off + S[kind]])

    def put(kind, slot, data, index_field, index):
        data = bytearray(data)
        if index_field is not None:
            data[F[index_field]] = index
        box[L[kind] + slot * S[kind]:L[kind] + (slot + 1) * S[kind]] = data

    def bag_rec(kind, i):
        return rec(kind, B[kind] + i * S[kind])

    gem_slot = [0]
    made = {}

    def gem(gid, parent, strength):
        g = bytearray(S["gems"])
        struct.pack_into("<H", g, F["gem_id"], gid)
        g[F["gem_str"]] = strength
        struct.pack_into("<H", g, F["gem_parent"], parent)
        slot = gem_slot[0]
        struct.pack_into("<h", g, F["gem_index"], slot + 1)
        box[L["gems"] + slot * S["gems"]:L["gems"] + (slot + 1) * S["gems"]] = g
        gem_slot[0] += 1
        return slot

    # a weapon with its parts
    for w in range(8):
        wr = bag_rec("weapons", w)
        if wr[F["weapon_blade"]]:
            break
    else:
        raise ValueError("the bag has no weapon")
    blade = bag_rec("blades", wr[F["weapon_blade"]] - 1)
    # the bag's grip with the most gem slots (two at least: synthetic when none has them)
    grips = [bag_rec("grips", g) for g in range(16)]
    grips = [g for g in grips if struct.unpack_from("<H", g, 0)[0]]
    grip = max(grips, key=lambda g: g[F["grip_slots"]])
    if grip[F["grip_slots"]] < 2:
        grip[F["grip_slots"]] = 2
    blade[F["blade_parent"]] = 1
    put("blades", 0, blade, "blade_index", 1)
    struct.pack_into("<H", grip, F["grip_parent"], 1)
    struct.pack_into("<H", grip, F["grip_index"], 1)
    put("grips", 0, grip, None, 0)
    wr[F["weapon_blade"]] = 1
    wr[F["weapon_grip"]] = 1
    wr[F["weapon_equipped"]] = 0
    for i in range(4):
        wr[F["weapon_gems"] + i] = 0
    for i in range(min(2, grip[F["grip_slots"]])):
        wr[F["weapon_gems"] + i] = gem(263 + i, 1, 1 + i) + 1
    put("weapons", 0, wr, "weapon_index", 1)
    made["weapon"] = 0
    # a shield
    for s in range(8):
        sr = bag_rec("shields", s)
        if sr[4]:  # base.id
            sr[F["shield_equipped"]] = 0
            for i in range(4):
                sr[F["shield_gems"] + i] = 0
            if not sr[F["shield_slots"]]:
                sr[F["shield_slots"]] = 1  # synthetic: one slot for the shield's gem
            sr[F["shield_gems"]] = gem(265, 1 | 0x80, 2) + 1
            put("shields", 0, sr, "shield_index", 1)
            made["shield"] = 0
            break
    # an armor (not an accessory: category 7), taken off
    for a in range(16):
        ar = bag_rec("armor", a)
        if ar[0] and ar[3] != 7:
            ar[F["armor_limb"]] = 0
            put("armor", 0, ar, "armor_index", 1)
            made["armor"] = 0
            break
    for i in range(2):  # loose gems
        gem(266 + i, 0, 3)
    # misc: two stacks of the bag's first item, one of its second
    ids = []
    for i in range(64):
        mid = struct.unpack_from("<H", bag, B["misc"] + i * 4)[0]
        if mid and mid not in ids:
            ids.append(mid)
    if not ids:
        raise ValueError("the bag has no misc item")
    stacks = [(ids[0], misc_counts[0]), (ids[0], misc_counts[1])] + ([(ids[1], 1)] if len(ids) > 1 else [])
    for slot, (mid, n) in enumerate(stacks):
        m = bytearray(4)
        struct.pack_into("<H", m, F["misc_id"], mid)
        m[F["misc_count"]] = n
        m[F["misc_index"]] = slot + 1
        box[L["misc"] + slot * 4:L["misc"] + slot * 4 + 4] = m
    made["misc_id"] = ids[0]
    made["gems"] = gem_slot[0]
    return bytes(box), made


def with_container(payload, box):
    """The save with container bytes `box` at 0x1DE0 and its settings' containerEmpty cleared
    (settings_offset), every sector's sum recomputed and sector 1 re-sealed, re-encoded with its key."""
    plain = decode(payload)
    plain[CONTAINER_AT:CONTAINER_AT + len(box)] = box
    plain[settings_offset(plain)] &= ~0x10 & 0xFF
    reseal(plain)
    if not checksums_ok(plain):
        raise AssertionError("with_container: the checksums do not verify")
    return bytes(encode(plain))


def container_fixture(source, path, bag, layout, kind="container"):
    """A card (from `source`'s first save) whose file 1 holds the container built from `bag`
    (kind "container"); "container_none": the same with the header's generation one ahead of the
    settings' (MENU7's _findCurrentSave finds no save of this journey: emptyCard, then containerWarn)."""
    image = blank()
    payload = first_save(source)
    box, made = build_container(bag, layout)
    data = with_container(payload, box)
    if kind == "container_none":
        data = with_generation(data, generation(decode(data)) + 1)
    elif kind != "container":
        raise ValueError(kind)
    write_file(image, save_name(1), data)
    pathlib.Path(path).write_bytes(bytes(image))
    return made


INDEX_ORDER = ("weapons", "blades", "grips", "shields", "armor", "gems", "misc")  # vs_menu_containerIndices: one list per category


# ---- the resident container's native sidecar (pc/src/ui/container_store.c) ----
STORE_REC = 64  # a record's bytes in an item
STORE_CATEGORIES = ("weapons", "blades", "grips", "shields", "armor", "gems", "misc")


def store_digest(section):
    """FNV-1a 64 of a card's container section (container_store.c pc_store_digest)."""
    h = 1469598103934665603
    for byte in section:
        h = ((h ^ byte) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def store_sidecar(categories, section, version=1):
    """The sidecar file's bytes, written field by field as the game does (little endian): RCTR, u32 version, u64 digest of the
    card section it was written against, 7 x u32 counts, then each item: its record (STORE_REC bytes), 5 x i32 references,
    i32 parent, i32 parent_shield. `categories`: seven lists of (record bytes, [five references], parent, parent_shield)."""
    out = bytearray(b"RCTR" + struct.pack("<IQ", version, store_digest(section)))
    out += struct.pack("<7I", *[len(c) for c in categories])
    for items in categories:
        for rec, refs, parent, shield in items:
            out += bytes(rec).ljust(STORE_REC, b"\0") + struct.pack("<5i", *refs) + struct.pack("<ii", parent, shield)
    return bytes(out)


def parse_store(data):
    """store_sidecar's inverse: (digest, categories)."""
    assert data[:4] == b"RCTR", data[:4]
    version, digest = struct.unpack_from("<IQ", data, 4)
    counts = struct.unpack_from("<7I", data, 16)
    at, categories = 16 + 28, []
    for n in counts:
        items = []
        for _ in range(n):
            refs = list(struct.unpack_from("<5i", data, at + STORE_REC))
            parent, shield = struct.unpack_from("<ii", data, at + STORE_REC + 20)
            items.append((bytes(data[at:at + STORE_REC]), refs, parent, shield))
            at += STORE_REC + 28
        categories.append(items)
    return digest, categories


def store_problems(categories):
    """What is inconsistent in a store's references: every reference is inside the array it names, and a weapon's parts name
    the weapon back (blade, grip, gems), a shield's gems the shield. Returns a list of strings (empty: sound)."""
    weapons, blades, grips, shields, armor, gems, misc = categories
    bad = []

    def part(kind, items, ref, owner, shield=0):
        if not 1 <= ref <= len(items):
            bad.append(f"{kind} reference {ref} outside 1..{len(items)}")
        elif items[ref - 1][2] != owner or (kind == "gem" and items[ref - 1][3] != shield):
            bad.append(f"{kind} {ref} names {items[ref - 1][2]} (shield {items[ref - 1][3]}), not {owner} (shield {shield})")

    for i, (_, refs, _, _) in enumerate(weapons):
        if refs[0]:
            part("blade", blades, refs[0], i + 1)
        if refs[1]:
            part("grip", grips, refs[1], i + 1)
        for g in refs[2:5]:
            if g:
                part("gem", gems, g, i + 1, 0)
    for i, (_, refs, _, _) in enumerate(shields):
        for g in refs[:3]:
            if g:
                part("gem", gems, g, i + 1, 1)
    for kind, items in (("blade", blades), ("grip", grips)):
        for i, (_, _, parent, _) in enumerate(items):
            if parent and not 1 <= parent <= len(weapons):
                bad.append(f"{kind} {i + 1}: its weapon {parent} is outside 1..{len(weapons)}")
    for i, (_, _, parent, shield) in enumerate(gems):
        owners = shields if shield else weapons
        if parent and not 1 <= parent <= len(owners):
            bad.append(f"gem {i + 1}: its owner {parent} is outside 1..{len(owners)}")
    return bad[:8]


def big_store(box, layout, counts=(700, 999, 999, 500, 999, 999, 999)):
    """A resident container of `counts` items per category, built from the records of the container `box` (build_container's
    bytes: the card's legacy section: its first weapon, blade, grip, shield, armor, gems and stacks): the records are real
    (valid ids, materials, stats), the references wide. The first 700 blades and grips belong to the weapons, 300 gems to
    the first 300 weapons, 400 more to the first 400 shields; the rest are loose. Weapon names differ. Returns the seven
    lists store_sidecar takes."""
    L, S, F = layout["arrays"], layout["sizes"], layout["fields"]

    def rec(kind, slot):
        return bytearray(box[L[kind] + slot * S[kind]:L[kind] + (slot + 1) * S[kind]])

    def clear(r, *fields):  # the game's narrow references and its own index are not kept in a store
        for name, width in fields:
            r[F[name]:F[name] + width] = bytes(width)
        return r

    weapon = clear(rec("weapons", 0), ("weapon_index", 1), ("weapon_blade", 1), ("weapon_grip", 1), ("weapon_equipped", 1),
                   ("weapon_gems", 3))
    blade = clear(rec("blades", 0), ("blade_parent", 1), ("blade_index", 1))
    grip = clear(rec("grips", 0), ("grip_parent", 2), ("grip_index", 2))
    shield = clear(rec("shields", 0), ("shield_index", 1), ("shield_equipped", 1), ("shield_gems", 3))
    armor = clear(rec("armor", 0), ("armor_limb", 1), ("armor_index", 1))
    gem_recs = [clear(rec("gems", g), ("gem_parent", 2), ("gem_index", 2)) for g in range(5)]
    misc_recs = [clear(rec("misc", m), ("misc_index", 1)) for m in range(2)]
    nw, nb, ng, ns, na, ngem, nm = counts
    name_at = F["weapon_gems"] + 4  # (a weapon's name follows its 4 gem bytes)
    weapons, blades, grips, shields, armors, gems, miscs = [], [], [], [], [], [], []
    for i in range(nw):
        w = bytearray(weapon)
        w[name_at] = 0x21 + i % 90
        w[name_at + 1] = 0x21 + (i // 90) % 90
        weapons.append((w, [i + 1, i + 1, i + 1 if i < 300 else 0, 0, 0], 0, 0))
    for j in range(nb):
        blades.append((blade, [0] * 5, j + 1 if j < nw else 0, 0))
    for j in range(ng):
        grips.append((grip, [0] * 5, j + 1 if j < nw else 0, 0))
    for k in range(ns):
        shields.append((shield, [301 + k if k < 400 else 0, 0, 0, 0, 0], 0, 0))
    for _ in range(na):
        armors.append((armor, [0] * 5, 0, 0))
    for g in range(ngem):
        if g < 300:
            gems.append((gem_recs[g % 5], [0] * 5, g + 1, 0))
        elif g < 700:
            gems.append((gem_recs[g % 5], [0] * 5, g - 299, 1))
        else:
            gems.append((gem_recs[g % 5], [0] * 5, 0, 0))
    for m in range(nm):
        r = bytearray(misc_recs[m % 2])
        r[F["misc_count"]] = 1 + m % 100
        miscs.append((r, [0] * 5, 0, 0))
    return [weapons, blades, grips, shields, armors, gems, miscs]


# ---- the Score screen (MENU9: vs_main_scoredata, vs_main_stateFlags) ----
# vs_main_scoredata_t (pc/src/game/SLUS_010.40/main.h) field offsets, 0x114 bytes in all
SCOREDATA = {"titles": 0x00, "kills": 0x04, "attacks": 0x14, "trials": 0x28, "max_chain": 0x88, "clear_count": 0x8C,
             "minutes": 0x90, "map": 0x94, "chests": 0x98, "kill_flags": 0x9C, "streak": 0x104, "misc": 0x108}
SCOREDATA_SIZE = 0x114
# vs_main_flags_t: clearCount, the six boss flags (damascusGolem .. asura), gold / chest keys, chestsOpened[64]
STATE_FLAGS = {"clear_count": 0x00, "bosses": 0xCC, "gold_key": 0x383, "chest_key": 0x387, "chests": 0x3C0}
TRIAL_NONE = 0x800000


def trial(time=TRIAL_NONE, rnd=0, difficulty=0):
    """vs_trialScore_t: time:24, round:7, difficulty:1."""
    return struct.pack("<I", (time & 0xFFFFFF) | (rnd & 0x7F) << 24 | (difficulty & 1) << 31)


def score_fixture(kind, kill_flags=None):
    """RAM patches for the Score screen's tests (they start from a checkpoint, so the card's save never loads:
    the fixture is written into vs_main_scoredata / vs_main_stateFlags before each open): {"scoredata": {offset:
    bytes}, "state": {offset: bytes}}. Kinds: fresh (all zero, no time attack), midgame (some kills, three bosses,
    two time attacks), cleared (one clear in 420 minutes), maxed (every title condition, the score at its cap,
    every foe). kill_flags: 26 words for the Bestiary (default by kind). Every kind writes every stateFlags
    field it models (clearCount, the six bosses, the gold / chest keys, chestsOpened[64]), zero unless the kind
    sets it, so nothing an earlier fixture or case wrote carries over."""
    sd = {}
    st = {STATE_FLAGS["clear_count"]: bytes(1), STATE_FLAGS["bosses"]: bytes(6), STATE_FLAGS["gold_key"]: bytes(1),
          STATE_FLAGS["chest_key"]: bytes(1), STATE_FLAGS["chests"]: bytes(64)}
    trials = [trial() for _ in range(24)]
    kills, attacks = [0] * 6, [0] * 10
    flags = [0] * 26
    chain = clears = minutes = 0
    if kind == "fresh":
        pass
    elif kind == "midgame":
        kills, attacks = [120, 80, 45, 30, 4, 12], [300, 220, 40, 10, 0, 5, 0, 0, 2, 75]
        trials[0], trials[1], trials[2] = trial(0x011E09, 0), trial(0x011F00, 1), trial(0x020000, 2)
        trials[3 * 3] = trial(0x002A05, 0)
        flags[0], flags[4] = 0x80000001, 0x00000100
        chain = 17
        st[STATE_FLAGS["bosses"]] = bytes([1, 1, 1, 0, 0, 0])
        st[STATE_FLAGS["chests"]] = bytes([1] * 20 + [0] * 44)
    elif kind == "cleared":
        kills, attacks = [900, 700, 500, 300, 60, 120], [2000, 900, 300, 120, 80, 60, 40, 20, 10, 600]
        chain, clears, minutes = 31, 1, 420
        trials = [trial(0x003000 + i, i % 3) for i in range(24)]
        flags = [0x5555AAAA] * 26
        st[STATE_FLAGS["clear_count"]] = bytes([1])
        st[STATE_FLAGS["bosses"]] = bytes([1] * 6)
        st[STATE_FLAGS["gold_key"]] = bytes([1])
    elif kind == "maxed":
        kills, attacks = [9999] * 6, [9999] * 10
        chain, clears, minutes = 99, 9, 200
        trials = [trial(0x000100 + i, 5) for i in range(24)]
        flags = [-1] * 26
        st[STATE_FLAGS["clear_count"]] = bytes([9])
        st[STATE_FLAGS["bosses"]] = bytes([1] * 6)
        st[STATE_FLAGS["gold_key"]] = bytes([1])
        st[STATE_FLAGS["chest_key"]] = bytes([1])
        st[STATE_FLAGS["chests"]] = bytes([1] * 64)
    else:
        raise ValueError(kind)
    if kill_flags is not None:
        flags = list(kill_flags)
    sd[SCOREDATA["titles"]] = struct.pack("<I", 0)  # MENU9 only ORs into it: start from none
    sd[SCOREDATA["map"]] = struct.pack("<II", 0, 0)  # the high-water marks: raised by the open
    sd[SCOREDATA["kills"]] = struct.pack("<6H", *kills)
    sd[SCOREDATA["attacks"]] = struct.pack("<10H", *attacks)
    sd[SCOREDATA["trials"]] = b"".join(trials)
    sd[SCOREDATA["max_chain"]] = struct.pack("<H", chain)
    sd[SCOREDATA["clear_count"]] = struct.pack("<II", clears, minutes)
    sd[SCOREDATA["kill_flags"]] = struct.pack("<26i", *[f if f < 0x80000000 else f - (1 << 32) for f in flags])
    sd[SCOREDATA["streak"]] = struct.pack("<II", 1234 if kind != "fresh" else 0, 99 if kind == "maxed" else 0)
    if kind == "maxed":
        sd[SCOREDATA["streak"]] = struct.pack("<II", 900000000, 900000000)
    return {"scoredata": sd, "state": st}
