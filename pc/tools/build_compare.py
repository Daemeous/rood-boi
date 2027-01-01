#!/usr/bin/env python3
"""Does a change alter the game? The same fight on two builds, frame by frame.

    python3 pc/tools/build_compare.py OLD_BINARY [NEW_BINARY] [--card CARD] [--seconds 30]
    (the fight's extra settings.cfg lines, for both builds: BUILD_COMPARE_SETTINGS=$'render_thread 2\n'; for NEW only: --new-env ROOD_RENDER_THREAD=2,
     which also prints each build's renderer thread [mode, active] so a lane that never started the thread says so)

Every step the named fields of every actor (RPC battle_state: its record, stats, object and AI state) are
compared too, which shows what an off-screen actor does. Afterwards every enemy is defeated (its HP written to 0) and the loot the game builds
is compared too: how many drop nodes, each one's actor id and item bytes.

Runs are deterministic (no wall clock in game logic, no input), so two builds of
the same behaviour draw the same frames. A room with enemies is entered from the
save room checkpoint and left to play: the enemies walk, attack and cast. Every
quarter second the frame's hash is taken and, at the end, what was cast. NEW_BINARY
defaults to this tree's build. OLD's shipped plugins are discovered beside the probe or in its checkout.
Use --old-plugins DIR when keeping OLD outside that tree. Lean by default: OLD and NEW run once each. --control adds OLD against OLD
again as the control (for when a lane differs and flakiness is suspected): if that differs, the comparison
proves nothing and the tool says so. Every lane renders at 1x internal resolution (--scale N; ROOD_SCALE in the
environment wins; a lane with the path tracer on, BUILD_COMPARE_GI other than 0, keeps the game's own default).
Exit 0 when the frames
match, and the sound: the room's recorded mix (this room, then zone 15 room 0 with its script) must be byte for byte the same
(--audio off skips it; on a mismatch the first differing time is printed). Covers this fight and this sound only, not every screen or effect.

    python3 pc/tools/build_compare.py OLD_BINARY --casts [spells,arts] [--cast-limit N]

The wider lane: instead of the fight, Ashley casts every spell of the four schools (and
the equipped category's Break Arts) through the menus, as tests/charge_skip_soak.py does,
and the display is hashed every few vsyncs through each action. Old and new (and with --control old
again) are compared action by action. Where the new build records them
(RPC effect_sites), the effect polygon call sites that ran are mapped to plugin
functions and counted against all of the build's (the coverage the frames cover).
Slow (several minutes); its actions are the spells' effect plugins, not every one.

    python3 pc/tools/build_compare.py OLD_BINARY --states [--rooms 'zone,room;..'] [--menus a,b]

The state lane (the routine gate; no picture, no GPU, a few minutes): the fight (and each room of --rooms) and the menu routes of
--menus (default: the whole list in STATE_ROUTES) played with the null renderer, and compared as the game's own state: the fight's
actors, objects, AI and effects field by field at each sample (RPC battle_state), the game's memory hashes (RPC snapshot hash: state,
heap, overlays) at each sample of every route, and the drawing stream's chain (the items the game made). Nothing the renderer does
can change them, so a difference is a logic or draw-data bug. The statics are compared with every word that points into the engine's own image read as zero
(a build that moves its code or rodata shifts those pointers: 9 words of state_data point at the engine's strings), so a rodata shift reads "equal" and a changed value still shows.

    python3 pc/tools/build_compare.py OLD_BINARY --menus [ending,menuf] [--vram-stream] [--menu-sample N] [--claims off] [--aspect 16:9] [--new-env K=V]

The menus' lane: the screens the classic UI draws, reached by the routes classic_parity.py tours them by (the
save room's game, the classic look: the shipped plugins on, so rood.classic's claims draw what they claim;
--claims off leaves the game's own drawing), with the display hashed every N vsyncs (default 10) through
everything each route does. Old and new (with --control, old again too) are compared route by route. The routes are
SCENES below: a new screen's route is one function there, or one of classic_parity.py's tours wrapped as the others are. Routes:
mainmenu, manual, manual_cross (the manual with Cross confirming: its ○ / × exchanged), levelled, buff (the HUD buff rows), emote_arrow (the off-screen emote arrow and the balloons), items, magic, arts, abilities, status, score, map, data (MENU7's SAVE and LOAD file menus), setup, loot,
storage, ending, menuf, dialogue (the talk bubble's every shape: first_bubble), title (its menu and its file menu's copy) and gameover
(MENU7's game over LOAD). opening_quote (the opening skipped to its quote: JO.GIM), opening_events (the opening played through, the scanlines forced on) and script_<zone>_<room> (a room's own event script, for the rooms with a door into them) and platforms (the platform shadows of rooms 9-5, 15-7, 24-2, 25-2, 32-0) and story_<scene id> (a story scene of pc/assets/cutscenes/story.json played as the cutscene player plays it, from the title: the rooms and events no warp reaches; the wipes, the screen effect, its border).
"""
import argparse
import atexit
import contextlib
import hashlib
import json
import numpy
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
ROOM = tuple(int(n) for n in os.environ.get("BUILD_COMPARE_ROOM", "48,10").split(","))  # (zone, room) of the fight; another room has other enemies and abilities


ROOM_ENEMIES = range(2, 10)  # vs_battle_actors slots of the room's enemies


def loot(g):
    """Defeat the room's enemies and read the drop list: [(actor id, item bytes hash)]."""
    for slot in ROOM_ENEMIES:
        if g.value(f"vs_battle_actors[{slot}]") and g.value(f"vs_battle_actors[{slot}]->stats"):
            g.store(f"vs_battle_actors[{slot}]->stats->currentHP", 0)
    head = lambda: g.value("_lootListHead")
    for _ in range(40):
        g.run(15)
        if head():
            break
    g.run(60)
    drops, node = [], "_lootListHead"  # (the list: a node's path is its predecessor's ->next)
    while g.value(node) and len(drops) < 64:
        drops.append([g.value(node + "->actorId"), hashlib.sha256(g.data(node + "->loot")).hexdigest()[:16]])
        node += "->next"
    return drops


def own_shaders():
    """The game reloads shaders from $ROOD_SHADERS (default pc/shaders/vulkan of the working directory) over the SPIR-V
    built into the binary (pc/src/shader_reload.cpp), so a probe built from one tree would draw with another tree's
    shader sources. An empty folder turns that off: each probe draws with the shaders it was built with."""
    empty = ROOT / "pc/build/build-compare-no-shaders"
    empty.mkdir(parents=True, exist_ok=True)
    os.environ.update(ROOD_SHADERS=str(empty), ROOD_SHADERS_GENERATED=str(empty))


def cover(binary):
    """BUILD_COMPARE_COVER=<log>: this tree's own build runs under gdb (pc/tools/line_coverage.py), the lines it reaches
    appended to the log; ROOD_BINARY is the wrapper, ROOD_SYMBOLS stays the binary."""
    wrapper = os.environ.get("BUILD_COMPARE_WRAPPER")  # a script that runs COV_REAL (e.g. under gdb with a probe of its own)
    if wrapper and pathlib.Path(binary).resolve() == pathlib.Path(os.environ.get("BUILD_COMPARE_COVER_BINARY") or ROOT / "pc/build/boot64/rood_battle_probe").resolve():
        os.environ.update(ROOD_BINARY=wrapper, COV_REAL=str(pathlib.Path(binary).resolve()))
        return
    log = os.environ.get("BUILD_COMPARE_COVER")
    work = ROOT / "pc/build/line_coverage"
    if log and pathlib.Path(binary).resolve() == pathlib.Path(os.environ.get("BUILD_COMPARE_COVER_BINARY") or ROOT / "pc/build/boot64/rood_battle_probe").resolve() and (work / "wrap").exists():
        os.environ.update(ROOD_BINARY=str(work / "wrap"), COV_REAL=str(pathlib.Path(binary).resolve()), COV_PROBE=str(work / "probe.py"),
                          COV_TARGETS=str(work / "targets.txt"), COV_LOG=log)


def frozen_plugins(out):
    """The shipped plugins as they are now, copied into the lane's folder: the game watches its plugin files and reloads a changed one, and
    shader files likewise (setting shader_reload, off in every lane below), so a lane that runs while its worktree is switched or edited
    (a checkout, a merge, a rebuild) would draw with the files of the moment they changed: a run of the GI platforms lane differed from its
    own control for its whole length that way (shaders hot reloaded at boot, 'rood.options files changed: reloading'). The lane
    tests the build and its files as they were when it started."""
    dst = pathlib.Path(out) / "shipped-plugins"
    if not dst.exists():
        plugins = pathlib.Path(os.environ.get("BUILD_COMPARE_PLUGINS", ROOT / "pc/plugins"))
        shutil.copytree(plugins, dst)
    return str(dst)


def old_plugins(binary, override):
    """Find the shipped plugins beside the probe or in its source tree."""
    if override is not None:
        plugins = pathlib.Path(override).resolve()
        if not plugins.is_dir():
            sys.exit(f"build_compare: --old-plugins is not a directory: {plugins}")
        return plugins
    binary = pathlib.Path(binary)
    for path in (binary.absolute(), binary.resolve()):
        for parent in path.parents:
            for plugins in (parent / "plugins", parent / "pc/plugins"):
                if plugins.is_dir():
                    return plugins
    sys.exit(f"build_compare: cannot find shipped plugins for {binary}; pass --old-plugins DIR")


def old_layout(binary, out):
    """Expose today's names through the old image's own types and addresses."""
    from layout_table import Table

    table = Table.for_binary(binary, cache=False)
    names = Table()
    names.load_names()
    for name in table.syms:
        prefix, sep, symbol = name.rpartition(":")
        if symbol in names.aliases:
            alias = prefix + sep + names.aliases[symbol]
            if table.symbol(alias) is None:
                table.aliases[alias] = name
    members = {}
    for t in table.types.values():
        if t["name"] in names.faliases:
            members.setdefault(t["name"], set()).update(f[0] for f in t["fields"])
    for scope, present in members.items():
        aliases = table.faliases.setdefault(scope, {})
        for name, previous in names.faliases[scope].items():
            if name not in present and previous in present:
                aliases[name] = previous
    path = pathlib.Path(out).resolve() / "compare.layout"
    table.write(path)
    return str(path)


def lane_env(lane, args, out, env=None):
    env = dict(os.environ if env is None else env)
    env.setdefault("ROOD_PLUGINS", str(pathlib.Path(out).resolve() / "plugins"))
    env.setdefault("ROOD_PLUGIN_DATA", str(pathlib.Path(out).resolve() / "plugin_data"))
    if lane == "old":
        env["BUILD_COMPARE_PLUGINS"] = str(old_plugins(args.old, args.old_plugins))
        env["ROOD_LAYOUT"] = old_layout(args.old, out)
    else:
        env["BUILD_COMPARE_PLUGINS"] = str(ROOT / "pc/plugins")
    return env


def start(card, out, name):
    """A game in the fight's room, scripts off, the settings the comparison needs."""
    from checkpoints import launch_at
    g = launch_at("save_room", card=card, fast=True, log=out / f"{name}.log", extra_env={
        "ROOD_GI": os.environ.get("BUILD_COMPARE_GI", "0"), "ROOD_INTERPOLATE": "1" if INTERP else "0", "ROOD_SETTINGS": str(out / "settings.cfg"), "ROOD_AUDIO": "none",
        "ROOD_WINDOW": "960x720", "ROOD_LIGHTS": str(out / "lights"), "ROOD_PREFABS": str(out / "prefabs"),
        "ROOD_PLUGINS_SHIPPED": frozen_plugins(out)})
    g.call("graphics", interpolate=bool(INTERP), **({"present_rate": INTERP} if INTERP else {}))
    g.call("room_goto", hold=True, zone=ROOM[0], room=ROOM[1], enemies=True, scripts=False)
    for _ in range(80):
        g.run(20)
        if g.call("room_goto", action="status")["phase"] in (0, 4):
            break
    return g


INTERP = int(os.environ.get("BUILD_COMPARE_INTERP", "0"))  # --interp N: frame interpolation on, N images presented per vsync, the presented pictures compared (implies --present)
PRESENT = os.environ.get("BUILD_COMPARE_PRESENT") == "1" or INTERP > 0  # --present: each sample also carries the presented picture (RPC present_dump, what the player sees); the comparison is on it


def present_hash(g, out):
    """The hash of the picture the window shows (RPC present_dump), not of the game-side mirror the RPC screenshot reads."""
    ppm = pathlib.Path(out) / "present.ppm"
    ppm.unlink(missing_ok=True)
    g.wait_presents(3)
    g.call("present_dump", path=str(ppm.resolve()))
    for _ in range(200):
        if ppm.exists():
            break
        g.wait_presents(1)
    return hashlib.sha256(ppm.read_bytes()).hexdigest()[:12]


def view(h):
    """What is compared: the presented picture's part of a sample (--present), else the whole sample."""
    return h.split("~", 1)[1] if PRESENT and "~" in h else h


def shot_view(h):
    return h.split("~", 1)[0]


STREAM = os.environ.get("BUILD_COMPARE_STREAM") == "1"  # --stream: every vsync's drawing digest (RPC stream) is kept and compared


def stream_take(g, taken):
    """The digests of the frames closed since the last call (`taken`: [closed so far, digests]); a build without the RPC
    leaves them None."""
    if not STREAM or taken[1] is None:
        return
    try:
        r = g.call("stream", count=256)
    except Exception:
        taken[1] = None
        return
    missed = r["closed"] - taken[0] - len(r["frames"])
    new = r["closed"] - taken[0] - max(missed, 0)
    if missed > 0:
        taken[1].append("gap")  # more frames closed than the ring holds: a hole the comparison must not hide
    taken[1] += [[f[0], f[3]] for f in r["frames"][len(r["frames"]) - new:]] if new else []
    taken[0] = r["closed"]


def stream_start(g):
    taken = [0, []]
    if STREAM:
        try:
            g.call("stream", reset=True, on=True)
        except Exception:
            taken[1] = None
    return taken


RAW_PACKET_LINE = "[ot] a raw packet is linked in a table"  # (boot_runtime.c raw_tripwire: a screen that still links a packet by hand)
TRIPWIRES = []


def tripwire(out):
    """In a play child: the games' logs under `out` that hold the tripwire's line, as TRIPWIRE lines on stdout for the parent."""
    for path in sorted(pathlib.Path(out).rglob("*.log")):
        try:
            for line in path.read_text(errors="replace").splitlines():
                if RAW_PACKET_LINE in line:
                    print(f"TRIPWIRE {path.name}: {line.strip()}")
                    break
        except OSError:
            pass


def note_tripwire(stdout):
    """In the parent: what a child reported; the lanes fail when any game linked a raw packet (the exit status is made at exit)."""
    TRIPWIRES.extend(line[len("TRIPWIRE "):] for line in stdout.splitlines() if line.startswith("TRIPWIRE "))


def _tripwire_exit():
    if TRIPWIRES:
        print("FAIL: a raw packet is linked in an ordering table (the tables are going: T4), the tripwire in the games' logs:")
        for line in sorted(set(TRIPWIRES)):
            print("   ", line)
        sys.stdout.flush()
        os._exit(1)


atexit.register(_tripwire_exit)


def census_start(g):
    """BUILD_COMPARE_VRAM_CENSUS=DIR: the VRAM role census (pc/tools/vram_census.py) counts from here."""
    if os.environ.get("BUILD_COMPARE_VRAM_CENSUS"):
        try:
            g.call("vram_census", on=True, reset=True)
        except Exception:
            pass


def census_write(g, name):
    out = os.environ.get("BUILD_COMPARE_VRAM_CENSUS")
    if out:
        try:
            pathlib.Path(out).mkdir(parents=True, exist_ok=True)
            (pathlib.Path(out) / f"{os.getpid()}-{name}.json").write_text(json.dumps(g.call("vram_census")))
        except Exception:
            pass


def play(binary, seconds, card, out):
    """In a process of its own (ROOD_BINARY is read at import): the hashes, the casts and the drops, as JSON on stdout."""
    os.environ.update(ROOD_BINARY=binary, ROOD_SYMBOLS=binary, ROOD_HEADLESS="egl", ROOD_RENDERER="vulkan", ROOD_ARCH="64", ROOD_TEST_SNAPSHOTS="0")
    own_shaders()
    sys.path[:0] = [str(ROOT / "pc/tools"), str(ROOT / "pc/tests")]
    cover(binary)
    out = pathlib.Path(out)
    (out / "settings.cfg").write_text("qol_skip_charging 0\nui_menus 0\nshader_reload 0\n" + os.environ.get("BUILD_COMPARE_SETTINGS", ""))
    g = start(card, out, "fight")
    sites = []
    try:
        try:
            g.call("effect_sites", on=True, reset=True)
        except Exception:
            pass
        g.call("skip_charging", reset=True)
        frames, states = [], []
        taken = stream_start(g)
        census_start(g)
        for _ in range(seconds * 4):
            g.run(15)
            stream_take(g, taken)
            shot = out / "frame.ppm"
            if PRESENT:  # (no RPC screenshot: reading the display back bakes the text overlay into the picture where a stale area is read, which changes what is shown from then on, in the build that has one)
                frames.append("-~" + present_hash(g, out))
                keep = os.environ.get("BUILD_COMPARE_KEEP")  # (a directory: every sampled frame kept, for looking at a difference)
                if keep:
                    pathlib.Path(keep).mkdir(parents=True, exist_ok=True)
                    (pathlib.Path(keep) / f"fight-{os.getpid()}-{len(frames) - 1:04d}.ppm").write_bytes((out / "present.ppm").read_bytes())
            else:
                g.screenshot(str(shot))
                frames.append(hashlib.sha256(shot.read_bytes()).hexdigest()[:16])
            try:  # a build older than the RPC has none: the comparison says so
                states.append(g.call("battle_state"))
            except Exception:
                states.append(None)
        census_write(g, "fight")
        ended = g.call("skip_charging").get("ended", "")
        try:
            thread = g.call("render_thread")
        except Exception:
            thread = None
        try:
            sites = g.call("effect_sites")["sites"]
        except Exception:
            pass
    finally:
        g.close()
    # A second game: the enemies defeated while idle (one mid-cast does not die at once).
    g = start(card, out, "loot")
    try:
        drops = loot(g)
    finally:
        g.close()
    casts = [e for e in (entry.split(":") for entry in ended.split()) if len(e) >= 4 and int(e[0]) != 0 and e[2] == "1"]
    tripwire(out)
    keep_logs = os.environ.get("BUILD_COMPARE_LOGS")  # (a directory: the games' logs kept, as the casts and menus lanes keep them)
    if keep_logs:
        pathlib.Path(keep_logs).mkdir(parents=True, exist_ok=True)
        for log in out.glob("*.log"):
            (pathlib.Path(keep_logs) / f"{os.getpid()}-{log.name}").write_bytes(log.read_bytes())
    print("RESULT" + json.dumps({"frames": frames, "casts": casts, "drops": drops, "states": states, "sites": sites, "stream": taken[1], "render_thread": thread and [thread.get("mode"), thread.get("active")]}))


def engine_image(pid):
    """The running game's engine image as (start, end) addresses: the executable's PT_LOAD segments (from its ELF headers, at the base it is mapped at) below the guest's, which sit from 0x18000000: its code, read-only data, relocated data and bss."""
    exe = os.readlink(f"/proc/{pid}/exe")
    with open(exe, "rb") as f:
        head = f.read(64)
        (phoff,) = struct.unpack_from("<Q", head, 32)
        phentsize, phnum = struct.unpack_from("<HH", head, 54)
        f.seek(phoff)
        table = f.read(phentsize * phnum)
    loads = []
    for i in range(phnum):
        kind, flags, _, vaddr, _, _, memsz, _ = struct.unpack_from("<IIQQQQQQ", table, i * phentsize)
        if kind == 1 and vaddr < 0x10000000:
            loads.append((vaddr, memsz))
    low = min(v for v, _ in loads) & ~0xFFF
    base = None
    for line in pathlib.Path(f"/proc/{pid}/maps").read_text().splitlines():
        if line.endswith(exe):
            base = int(line.split("-")[0], 16) - low
            break
    return [(base + v, base + v + m) for v, m in loads] if base is not None else []


def masked_statics(g, spans, out):
    """The game's statics (state_data, state_bss) hashed with every word that points into the engine's image (its code, read-only data,
    data and bss: engine_image) read as zero: a build that moves any of it (a page more or less of code or strings moves everything
    after) moves those pointers and changes nothing in the game. The bytes are read from the game's memory (/proc/PID/mem; where that is
    not allowed, RPC snapshot ranges' dump); a number that happens to fall inside the image's addresses reads as zero too."""
    pid = g.processes[0].pid
    if pid not in ranges_of:
        ranges_of[pid] = [(r["name"], r["start"], r["size"]) for r in g.call("snapshot", action="ranges")["ranges"] if r["name"] in ("state_data", "state_bss")]
    starts, ends = numpy.array([lo for lo, _ in spans], dtype="<u8"), numpy.array([hi for _, hi in spans], dtype="<u8")
    order = numpy.argsort(starts)
    starts, ends = starts[order], ends[order]
    digest = hashlib.blake2b(digest_size=8)
    for name, start, size in ranges_of[pid]:
        try:
            with open(f"/proc/{pid}/mem", "rb", buffering=0) as mem:
                mem.seek(start)
                data = mem.read(size)
        except OSError:
            index = next(i for i, r in enumerate(g.call("snapshot", action="ranges")["ranges"]) if r["name"] == name)
            path = pathlib.Path(out) / f"statics-{name}.bin"
            g.call("snapshot", action="ranges", dump=index, path=str(path))
            data = path.read_bytes()
        words = numpy.frombuffer(data, dtype="<u8")[: size // 8].copy()
        at = numpy.searchsorted(starts, words, side="right") - 1
        words[(at >= 0) & (words < ends[numpy.maximum(at, 0)])] = 0
        digest.update(words.tobytes())
    return digest.hexdigest()[:8]


ranges_of = {}  # (game pid -> its statics ranges: name, address, size)
masked_cache = {}  # ((the engine's statics hash, the executable) -> masked_statics' hash)


def state_hash(g, out=None):
    """The game's memory as RPC snapshot hash has it (not the VRAM array, the layout or the code key, which a build changes without the game's state changing);
    with `out` (a scratch directory) the statics' part is masked_statics (pointers into the engine's image read as zero), so two builds compare equal across a shift of the engine's image."""
    h = g.call("snapshot", action="hash")
    key = (h["state"], os.readlink(f"/proc/{g.processes[0].pid}/exe")) if out else None
    if out and key not in masked_cache:  # (statics the engine hashed alike read alike masked: a still screen costs one dump)
        spans = engine_image(g.processes[0].pid)
        masked_cache[key] = masked_statics(g, spans, out) if spans else h["state"][:8]
    statics = masked_cache[key] if out else h["state"][:8]
    return ":".join([statics, h["heap"][:8], h["overlays"][:8]]) + (":g" if h.get("guard_free") else "")  # (g: heap and overlays hashed without the stack guard, which a run draws at random: a build without it compares the game's statics only)


def play_states(binary, seconds, card, out):
    """The fight with the null renderer: at each sample the battle state and the game's memory hashes, as JSON on stdout."""
    os.environ.update(ROOD_BINARY=binary, ROOD_SYMBOLS=binary, ROOD_ARCH="64", ROOD_TEST_SNAPSHOTS="0")
    own_shaders()  # (the null renderer draws nothing, but every lane that launches a game says so: build_compare_shaders_test)
    sys.path[:0] = [str(ROOT / "pc/tools"), str(ROOT / "pc/tests")]
    cover(binary)
    from checkpoints import launch_at
    out = pathlib.Path(out)
    (out / "settings.cfg").write_text("qol_skip_charging 0\nui_menus 0\nshader_reload 0\n" + os.environ.get("BUILD_COMPARE_SETTINGS", ""))
    g = launch_at("save_room", card=card, fast=True, headless="null", log=out / "states.log", extra_env={
        "ROOD_SETTINGS": str(out / "settings.cfg"), "ROOD_AUDIO": "none", "ROOD_PLUGINS_SHIPPED": frozen_plugins(out), "ROOD_OUT": str(out)})
    states, hashes, layout, images = [], [], None, {}
    try:
        layout = g.call("snapshot", action="hash").get("layout_key")
        try:
            g.call("images", on=True, reset=True)
        except Exception:
            images = None
        g.call("room_goto", hold=True, zone=ROOM[0], room=ROOM[1], enemies=True, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        for _ in range(seconds * 4):
            g.run(15)
            states.append(g.call("battle_state"))
            hashes.append(state_hash(g, out))
        if images is not None:
            images = {k: v for k, v in g.call("images").items() if k != "entries"}
    finally:
        g.close()
    print("RESULT" + json.dumps({"states": states, "hashes": hashes, "layout_key": layout, "images": images}))


DRIVE_CRASHES = {}  # action id -> why the driver skips it (none: a valid id does not crash)
# The rooms whose enemies have, together, every ability the 182 rooms with enemies give them (a scan of stats + 0x8C0 of the first 59 zones'
# rooms, greedily): the lane `--casts enemies` drives each ability once.
ENEMY_ROOMS = ("56,22;24,1;48,25;48,18;52,5;29,0;40,24;50,14;55,1;22,0;24,0;24,4;24,15;49,1;51,16;56,6;13,9;25,1;40,11;48,20;50,6;51,1;51,9;"
               "51,21;55,21;56,10;12,1;13,2;16,0;24,11;40,22;48,26;49,0;50,0;51,6;51,12;52,6;53,23;53,29;54,4;55,14;56,1;56,5")
SCHOOLS = (("warlock", 18), ("shaman", 6), ("sorcerer", 18), ("enchanter", 8))
SAMPLE = int(os.environ.get("ROOD_CAST_SAMPLE", 6))  # vsyncs between display hashes in an action (to narrow a difference: 1)
CAST_EXTRA = [int(i) for i in os.environ.get("ROOD_CAST_EXTRA", "").split(",") if i]  # --casts enemies: action ids the first enemy of each room is also made to start (abilities no enemy has: the effects the game plays from scripts, or never)
DRIVE_ONLY = [int(i) for i in os.environ.get("ROOD_DRIVE_ONLY", "").split(",") if i]  # --casts drive: only these action ids driven (the menus' casts that capture the states are all made)
CAST_ONLY = [int(i) for i in os.environ.get("ROOD_CAST_ONLY", "").split(",") if i]  # --casts: only these spell ids (the enemies lane: these action ids)


def play_casts(binary, card, out, kinds, limit):
    """Every spell (and art) cast with its holds skipped, the display hashed through each: {action: [hashes]}, and
    the effect polygon call sites the build recorded (empty for a build without the RPC)."""
    os.environ.update(ROOD_BINARY=binary, ROOD_SYMBOLS=os.environ.get("ROOD_CAST_SYMBOLS", binary), ROOD_HEADLESS="egl",
                      ROOD_RENDERER="vulkan", ROOD_ARCH="64", ROOD_TEST_SNAPSHOTS="0")
    own_shaders()
    sys.path[:0] = [str(ROOT / "pc/tools"), str(ROOT / "pc/tests")]
    cover(binary)
    from checkpoints import launch_at
    from rood_rpc import save_copy
    import skip_charging_smoke as smoke
    import charge_skip_soak as soak
    out = pathlib.Path(out)
    (out / "prefabs").mkdir()
    (out / "lighting").mkdir()
    env = {"ROOD_PERF": "1"} if os.environ.get("BUILD_COMPARE_PERF") else {}
    env |= {"ROOD_WINDOW": "960x720", "ROOD_LIGHTS": str(out / "lights"), "ROOD_PREFABS": str(out / "prefabs"),
           "ROOD_LIGHTING": str(out / "lighting"), "ROOD_GI": os.environ.get("BUILD_COMPARE_GI", "0"), "ROOD_INTERPOLATE": "0", "ROOD_AUDIO": "none", "ROOD_OUT": str(out),
           "ROOD_PLUGINS_SHIPPED": frozen_plugins(out)}
    if os.environ.get("BUILD_COMPARE_ASPECT") == "16:9":  # (the casts in the widescreen picture: a wide window and the setting on)
        env |= {"ROOD_WINDOW": "1280x720", "ROOD_WIDESCREEN": "1"}
    os.environ.pop("ROOD_SETTINGS", None)
    (out / "settings.cfg").write_text("shader_reload 0\n" + os.environ.get("BUILD_COMPARE_SETTINGS", ""))  # (the shaders as built: no reload from the worktree)
    env["ROOD_SETTINGS"] = str(out / "settings.cfg")
    card_copy = save_copy(card, out / "saves")
    socket = f"/tmp/rood-bcompare-{os.getpid()}.sock"
    snap = out / "room.snap"
    g = launch_at("save_room", card=card_copy, fast=True, log=out / "boot.log", extra_env=env, socket_path=socket)
    try:
        g.call("room_goto", hold=True, zone=smoke.ROOM[0], room=smoke.ROOM[1], enemies=True, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(smoke.APPROACH)
        g.call("snapshot", action="save", path=str(snap))
    finally:
        g.close()

    class Cast(soak.Soak):
        def cast(self, what):
            """soak.Soak.run_action, hashing the display every SAMPLE vsyncs from the target's confirmation."""
            g = self.g
            g.call("skip_charging", reset=True)
            g.press("circle", vsyncs=3, settle=1)
            try:
                self.wait(lambda: self.mode_now() == (2, smoke.CLOSED), 120, "")
            except TimeoutError:
                return None
            g.run(10)
            for _ in range(6):
                g.call("input", buttons=["circle"], vsyncs=3)
                g.run(4)
                if self.camera_mode() not in (1, 2, 3):
                    break
                g.run(30)
            if self.camera_mode() in (1, 2, 3):
                for _ in range(4):
                    g.press("cross", vsyncs=3, settle=10)
                    if self.mode_now()[0] != 2:
                        break
                return None
            return self.watch(what)

        def watch(self, what):
            """The display hashed every SAMPLE vsyncs through the action, until the player is free again."""
            g = self.g
            hashes = []
            self.last_states = []
            perf = os.environ.get("BUILD_COMPARE_PERF")  # ROOD_PERF's game-thread time per vsync through the action
            if perf:
                g.call("perf", reset=True)
            for i in range(soak.WATCHDOG // SAMPLE):
                g.run(SAMPLE)
                shot = out / "frame.ppm"
                g.screenshot(str(shot))
                hashes.append(hashlib.sha256(shot.read_bytes()).hexdigest()[:12])
                keep = os.environ.get("BUILD_COMPARE_KEEP")  # a directory: the action's frames, by process, action and sample
                if keep:
                    pathlib.Path(keep).mkdir(parents=True, exist_ok=True)
                    (pathlib.Path(keep) / f"cast-{os.getpid()}-{what.replace(' ', '_')}-{len(hashes) - 1:04d}.ppm").write_bytes(shot.read_bytes())
                try:
                    state = g.call("battle_state")
                    if os.environ.get("ROOD_CAST_VIEW"):  # the scene's view record (vs_view; the scratchpad at 0x1F800010 before it)
                        state["view"] = g.data("vs_view", 0x58).hex()
                    self.last_states.append(state)
                except Exception:
                    self.last_states.append(None)
                if i > 2 and self.mode_now()[0] == 1:
                    break
            if perf:
                sections = g.call("perf").get("cpu_sections", {})
                print(f"build_compare: perf {what}: {len(hashes) * SAMPLE} vsyncs, game {sections.get('game')} ms/vsync, "
                      f"draw {sections.get('draw')}", file=sys.stderr, flush=True)
            g.run(4)
            return hashes

    def drive(self, action_id, what, actor=None):
        """The action driver (pc/src/action_driver.c): action `action_id` started through the game's own entry with the state a
        menu-driven cast left, the display hashed through it. None when it could not start (and why, printed)."""
        g = self.g
        g.call("skip_charging", reset=True)
        before = g.call("action")["started"]
        reply = g.call("action", id=action_id) if actor is None else g.call("action", id=action_id, actor=actor)
        if not reply["accepted"]:
            print(f"build_compare: action {action_id} not started: no captured state", file=sys.stderr)
            self.why[what] = "no captured state"
            return None
        for _ in range(300):  # (the request waits for the battle to be free: an action of the enemies' own may be running, and takes its time)
            g.run(2)
            if g.call("action")["started"] > before:
                return self.watch(what)
        print(f"build_compare: action {action_id} not started: the game was not free to act", file=sys.stderr)
        self.why[what] = "the game was not free to act"
        return None

    Cast.drive = drive
    Cast.why = {}  # (an action's name: why it was not started, for the result)
    r = Cast("casts", snap, card_copy, env, out, socket, fast=True)
    g = r.g
    actions, sites, peak, states = {}, [], 0, {}
    try:
        def prepare():
            g.call("ui_menu", modern=True)
            g.call("skip_charging", mode="skip", who="all", name=smoke.NAME_SECONDS)
            g.store("vs_main_settings.information", 1)
            g.store("vs_main_settings.menuFlags", g.value("vs_main_settings.menuFlags") | 1)
            for name, size in SCHOOLS:
                for i in g.data(f"vs_battle_{name}SpellIds", size):
                    g.store(f"vs_main_actions[{i}].unlocked", 1)
            g.run(4)
            try:
                g.call("effect_sites", on=True, reset=True)
            except Exception:
                pass
        prepare()
        count = 0
        by_actor = set()
        found = {}
        name0 = lambda i: g.data(f"vs_main_actions[{i}].name", 1)[0]  # (an action's name: 0xE7 ends it, 0 none)
        def drive_actors(tag, attack):
            """The game's own entry for an actor's action (vs_battle_beginActorActionSelection: the base attack's, and what the actor commands run for the
            enemies, which choose from their own list of abilities, stats + 0x8C0: armor[6][4] of 4 bytes, the id first): Ashley's
            attack with his weapon drawn, then each ability of each enemy of the room (its effect data is the room's)."""
            nonlocal count
            todo = [(0, 1)] if attack else []
            for slot in ROOM_ENEMIES:
                stats = f"vs_battle_actors[{slot}]->stats"
                if g.value(f"vs_battle_actors[{slot}]") and g.value(stats):
                    todo += [(slot, i) for i in sorted({g.value(f"{stats}.armor[{k // 4}][{k % 4}].id") for k in range(24)}) if 0 < i < 256]
            first_enemy = next((slot for slot, _ in todo if slot), None)
            if first_enemy:
                todo += [(first_enemy, i) for i in CAST_EXTRA]
            for slot, action_id in todo:
                if (name0(action_id) in (0xE7, 0) and action_id not in CAST_EXTRA) or action_id in by_actor or (CAST_ONLY and action_id not in CAST_ONLY) or (limit and count >= limit):
                    continue
                by_actor.add(action_id)  # (one actor's run of an action: the effect is the same for any other)
                g.rewind()
                g.run(20)
                r.refill()
                if slot == 0:
                    g.press("circle", vsyncs=3, settle=60)  # (the weapon drawn)
                print(f"build_compare: driving action {action_id} by {'Ashley' if slot == 0 else f'enemy {slot} of {tag}'}", file=sys.stderr, flush=True)
                hashes = r.drive(action_id, f"actor {action_id}", actor=slot)
                actions[f"actor {action_id}"] = hashes
                states[f"actor {action_id}"] = r.last_states if hashes else None
                count += hashes is not None
        if "drive" in kinds:
            g.pause()
            g.mark()  # (the room as it is, for after the menus' casts)
            g.call("action", capture=True)  # (every menu-driven cast below leaves its state for the driver, one per kind of target)
            saved = os.environ.get("BUILD_COMPARE_STATES")  # (a file: the captured states of an earlier run, loaded instead of the menus' casts)
            if saved and pathlib.Path(saved).exists():
                g.call("action", load=saved)
                kinds = kinds.replace("drive", "driven")
        for name, size in (SCHOOLS if "spells" in kinds or ("drive" in kinds and "driven" not in kinds) else ()):
            r.refill()
            r.shell("magick")
            for _ in range(6):
                if r.ui()["magick"].get("sub") == name:
                    break
                g.press("r2", vsyncs=3, settle=4)
            spells = next(s["spells"] for s in r.ui()["magick"]["schools"] if s.get("id") == name)
            for row, spell in enumerate(spells):
                if limit and count >= limit:
                    break
                if CAST_ONLY and spell["id"] not in CAST_ONLY:
                    continue
                r.refill()
                r.shell("magick")
                for _ in range(6):
                    if r.ui()["magick"].get("sub") == name:
                        break
                    g.press("r2", vsyncs=3, settle=4)
                for _ in range(24):
                    c = r.ui()["magick"]["cursor"]
                    if c == row:
                        break
                    g.press("down" if c < row else "up", vsyncs=3, settle=4)
                hashes = r.cast(f"spell {spell['id']}")
                actions[f"spell {name} {spell['id']}"] = hashes
                states[f"spell {name} {spell['id']}"] = r.last_states if hashes else None
                count += hashes is not None
        if "drive" in kinds and "driven" not in kinds:
            # The items: a misc item of each kind of target (the action each names: its type and shape of target), used from the Items screen.
            misc = b"".join(struct.pack("<HBB", soak.FIRST_MISC + k, 2, k + 1) for k in range(64))
            g.store_data("vs_main_inventory.misc", misc)
            g.run(4)
            seen = set()
            for row in range(64):
                r.refill()
                r.shell("items")
                for _ in range(8):
                    if r.ui().get("items", {}).get("category") == "misc":
                        break
                    g.press("r2", vsyncs=3, settle=4)
                lst = r.ui()["items"]["list"]
                if row < len(lst) and lst[row]["use_reason"].startswith("Loading"):
                    try:  # (MAINMENU is loaded again after an action)
                        r.wait(lambda: not r.ui()["items"]["list"][row]["use_reason"].startswith("Loading"), 240, "", step=4)
                    except TimeoutError:
                        pass
                    lst = r.ui()["items"]["list"]
                if row >= len(lst):
                    break
                if not lst[row]["usable"] or lst[row]["action"] == 0:
                    continue
                key = (g.value(f"vs_main_actions[{lst[row]['action']}].type"), g.value(f"vs_main_actions[{lst[row]['action']}].unk2_4"))
                if key in seen:
                    continue
                seen.add(key)
                for _ in range(70):
                    c = r.ui()["items"]["cursor"]
                    if c == row:
                        break
                    g.press("down" if c < row else "up", vsyncs=3, settle=2)
                g.press("circle", vsyncs=3, settle=4)
                for _ in range(10):
                    m = r.ui()["items"]
                    if m.get("mode") == "actions" and m["actions"][m["action"]]["id"] == "use":
                        break
                    g.press("down", vsyncs=3, settle=4)
                actions[f"item {lst[row]['id']}"] = r.cast(f"item {lst[row]['id']}")
                states[f"item {lst[row]['id']}"] = r.last_states if actions[f"item {lst[row]['id']}"] else None
        if "arts" in kinds or ("drive" in kinds and "driven" not in kinds):
            art0, _ = r.learn_art()
            for k in range(4):
                g.store(f"vs_main_actions[{art0 + k}].unlocked", 1)
            r.shell("abilities")
            cat = r.ab()["equipped_category"]
            g.store(f"vs_main_artsStatus.artsLearned[{cat % 10}]", 4)
            r.shell_close()
            for k in range(4):
                r.refill()
                r.art_menu(art0)
                for _ in range(6):
                    if r.ab()["art"] == k:
                        break
                    g.press("down", vsyncs=3, settle=4)
                actions[f"art {art0 + k}"] = r.cast(f"art {art0 + k}")
                states[f"art {art0 + k}"] = r.last_states
        if "drive" in kinds or "driven" in kinds:
            g.call("action", capture=False)
            if "driven" not in kinds and os.environ.get("BUILD_COMPARE_STATES"):
                g.call("action", save=os.environ["BUILD_COMPARE_STATES"])
            kept = g.call("action")
            print(f"build_compare: the driver captured {kept['kinds_captured']} kinds of action in the menus' casts: {kept['keys']}", file=sys.stderr)
            count = 0
            # The menus' casts left the game wherever they left it: back to the room as it was before them (the driver's captured
            # states are host data and stay).
            g.rewind()
            g.run(30)
            print(f"build_compare: after the rewind {g.call('action')['kinds_captured']} kinds are kept", file=sys.stderr)
            # Every action the game's table defines, but those that cannot take the captured state: a different kind of target (the
            # action's type and shape) or no name. Each skip is said, with its reason.
            name0 = lambda i: g.data(f"vs_main_actions[{i}].name", 1)[0]
            skipped = {}
            crashers = DRIVE_CRASHES
            for action_id in range(int(os.environ.get("BUILD_COMPARE_FROM", "0")), 256):
                if limit and count >= limit:
                    break
                if DRIVE_ONLY and action_id not in DRIVE_ONLY:
                    continue
                if action_id in crashers:
                    skipped[action_id] = crashers[action_id]
                    continue
                if name0(action_id) in (0xE7, 0):
                    skipped[action_id] = "no name"
                    continue
                g.rewind()  # (each action from the room as it was: an action that leaves the game in a state of its own cannot spoil the next)
                g.run(20)
                r.refill()
                print(f"build_compare: driving action {action_id}", file=sys.stderr, flush=True)
                hashes = r.drive(action_id, f"drive {action_id}")
                actions[f"drive {action_id}"] = hashes
                states[f"drive {action_id}"] = r.last_states if hashes else None
                count += hashes is not None
                if hashes is None:
                    skipped[action_id] = f"no menu-driven cast left a state for its kind of target (type {g.value(f'vs_main_actions[{action_id}].type')}), or it could not start"
            drive_actors("this room", True)
            reasons = {}
            for action_id, why in skipped.items():
                reasons.setdefault(why, []).append(action_id)
            for why, ids in reasons.items():
                print(f"build_compare: actions not driven ({why}): {len(ids)}: {ids[:12]}{'...' if len(ids) > 12 else ''}", file=sys.stderr)
        if "enemies" in kinds:
            # Every ability the enemies of the game have, each by an enemy of a room that has it (the room's effect data loaded): the rooms
            # ENEMY_ROOMS (or BUILD_COMPARE_ENEMY_ROOMS, zone,room;zone,room) one after the other.
            by_actor.clear()
            count = 0
            for zone, room in (tuple(int(n) for n in w.split(",")) for w in os.environ.get("BUILD_COMPARE_ENEMY_ROOMS", ENEMY_ROOMS).split(";")):
                # Each room in a game of its own, from the same room snapshot: what an earlier room's last action left (the player's
                # hurt or dead, the enemies' acting, a battle mode that never returns to free) is not the next room's start. A room run
                # after others ended the game in an effect script (zone 29 room 0 after five others) that it never reaches alone, and
                # rooms' actions "could not start" because the battle was not free.
                try:
                    reply = g.call("effect_sites")
                    found.update({json.dumps(site): site for site in reply["sites"]})
                    peak = max(peak, reply["peak_items"])
                except Exception:
                    pass
                r.close()
                r = Cast("casts", snap, card_copy, env, out, socket, fast=True)
                g = r.g
                prepare()
                g.call("room_goto", hold=True, zone=zone, room=room, enemies=True, scripts=False)
                for _ in range(80):
                    g.run(20)
                    r.refill()
                    if g.call("room_goto", action="status")["phase"] in (0, 4):
                        break
                # (the room's enemies get the approach's time to reach and attack Ashley: he is kept alive, or the frame phase the
                # room is reached at decides whether he dies to them first and the battle ends in the game over screen)
                for _ in range(smoke.APPROACH // 20):
                    g.run(20)
                    r.refill()
                g.pause()
                g.mark()
                print(f"build_compare: enemies of zone {zone} room {room}", file=sys.stderr, flush=True)
                drive_actors(f"{zone},{room}", False)
                g.pause(False)
        try:
            reply = g.call("effect_sites")
            found.update({json.dumps(site): site for site in reply["sites"]})  # (the games of the enemies' rooms keep theirs)
            sites, peak = list(found.values()), max(peak, reply["peak_items"])
        except Exception:
            sites, peak = [], 0
    finally:
        r.close()
    keep = os.environ.get("BUILD_COMPARE_LOGS")  # (a directory: the games' logs kept, for what a build says with its own debug switches)
    if keep:
        pathlib.Path(keep).mkdir(parents=True, exist_ok=True)
        for log in out.glob("*.log"):
            (pathlib.Path(keep) / f"{os.getpid()}-{log.name}").write_bytes(log.read_bytes())
    tripwire(out)
    print("RESULT" + json.dumps({"actions": actions, "states": states, "sites": sites, "peak": peak, "why": Cast.why}))


MENU_SAMPLE = 10  # vsyncs between display hashes in a menu route


def hashed(g, out, sample, hashes, taken=None, first=None):
    """g.run in steps that end on multiples of `sample` vsyncs, the display hashed at each: the hashes are the
    route's, whatever the route waits on (classic_parity.py's tours run a vsync at a time and press buttons)."""
    run, shot, state = g.run, out / "frame.ppm", {"t": 0}

    def stepping(vsyncs):
        left = vsyncs
        while left > 0:
            step = min(left, sample - state["t"] % sample)
            run(step)
            state["t"] += step
            left -= step
            if taken is not None:
                stream_take(g, taken)
            if state["t"] % sample == 0:
                if os.environ.get("BUILD_COMPARE_ITEMS"):  # (the null renderer draws no pixels: the sample is the drawing stream's chain, RPC stream)
                    hashes.append(g.call("stream", count=0)["chain"][:12] + (":" + state_hash(g, out) if os.environ.get("BUILD_COMPARE_STATES") else ""))
                elif PRESENT:  # (the presented picture alone: see the fight lane)
                    hashes.append("-~" + present_hash(g, out))
                else:
                    g.screenshot(str(shot))
                    hashes.append(hashlib.sha256(shot.read_bytes()).hexdigest()[:12])
                if first and len(hashes) == 1:
                    first()  # (counters of what is drawn count from here: the frames drawn before the first sample, while a route seeks or the game boots free to its first pause, are as many as the host's timing gave)
                if os.environ.get("BUILD_COMPARE_VRAM_STREAM"):  # --vram-stream: the VRAM stream's running digest (RPC vram_stream) with the picture
                    hashes[-1] += ":" + g.call("vram_stream")["total"]["hash"][:10]
                if os.environ.get("BUILD_COMPARE_REPLAY"):  # the interpolated frame's target (RPC gpu_dump replay) with the picture: the screenshot shows the game's own frame
                    g.call("gpu_dump", path=str(out / "replay.ppm"), replay=True)
                    hashes[-1] += ":" + hashlib.sha256((out / "replay.ppm").read_bytes()).hexdigest()[:10]
                    keep_replay = os.environ.get("BUILD_COMPARE_REPLAY_KEEP")  # (a directory: the replay target and the live target of the samples named in BUILD_COMPARE_REPLAY_AT, for looking at a difference)
                    if keep_replay and len(hashes) - 1 in {int(i) for i in os.environ.get("BUILD_COMPARE_REPLAY_AT", "").split(",") if i}:
                        pathlib.Path(keep_replay).mkdir(parents=True, exist_ok=True)
                        g.call("gpu_dump", path=str(pathlib.Path(keep_replay) / f"live-{len(hashes) - 1}.ppm"), replay=False)
                        (pathlib.Path(keep_replay) / f"replay-{len(hashes) - 1}.ppm").write_bytes((out / "replay.ppm").read_bytes())
                keep = os.environ.get("BUILD_COMPARE_KEEP")  # (a directory: every sampled frame kept, for looking at a difference)
                if keep:
                    pathlib.Path(keep).mkdir(parents=True, exist_ok=True)
                    # (--present: the presented picture, present.ppm; else the RPC screenshot's)
                    (pathlib.Path(keep) / f"{os.getpid()}-{len(hashes) - 1:04d}.ppm").write_bytes(((out / "present.ppm") if PRESENT and not os.environ.get("BUILD_COMPARE_ITEMS") else shot).read_bytes())
                    (pathlib.Path(keep) / f"{os.getpid()}-{len(hashes) - 1:04d}.vsync").write_text(str(g.status()["vsync"]))  # (the game's vsync: what a log of the build says it drew then)
    g.run = stepping


def scene_ending(g, cp):
    """The credits skipped, MISSION COMPLETE coming in, at rest and left with Cross (its fade-out)."""
    from ending_smoke import RANK_SCREEN_STEP
    step = lambda: int.from_bytes(g.data(RANK_SCREEN_STEP, 4), "little")
    g.call("ending")
    g.run(1200)
    g.press("start", vsyncs=4, settle=200)
    g.until(lambda: step() > 0x120, step=30, guard=1800, what="the MISSION COMPLETE screen")
    g.run(120)
    g.press("cross", vsyncs=3, settle=240)


def scene_mainmenu(g, cp):
    """The menu opened from the field, each top command entered, moved through and left."""
    g.press("triangle", vsyncs=3, settle=60)
    for _ in range(9):
        g.press("circle", vsyncs=3, settle=60)
        for button in ("down", "down", "up", "right", "left"):
            g.press(button, vsyncs=3, settle=12)
        g.press("cross", vsyncs=3, settle=40)
        g.press("down", vsyncs=3, settle=12)
    g.press("cross", vsyncs=3, settle=60)


def scene_manual(g, cp):
    """The Quick Manual (MENUE): the list, a topic's pages, back (classic_parity.py's own opening). Confirm and cancel are the buttons
    the roles give them (qol_confirm_cross: a lane with Cross confirming sees the same pages, its ○ / × exchanged)."""
    from menu_nav import top_command
    roles = g.call("button_roles")
    confirm, cancel = roles["confirm"], roles["cancel"]
    g.store("vs_main_settings.menuFlags", g.value("vs_main_settings.menuFlags") | 1 << cp.MANUAL_COMMAND)
    g.press("triangle", vsyncs=3, settle=30)
    top_command(g, cp.MANUAL_COMMAND)
    g.press(confirm, vsyncs=2, settle=2)
    g.run(400)  # (a fixed wait: the manual's own state is read by symbol, and not by every build's)
    for button in ("down", "down", "up", confirm):
        g.press(button, vsyncs=3, settle=40)
    for button in ("down", "down", "up", "up"):
        g.press(button, vsyncs=3, settle=20)
    for _ in range(2):
        g.press(cancel, vsyncs=3, settle=40)


def scene_manual_cross(g, cp):
    """The Quick Manual with Cross confirming (RPC button_roles confirm_cross, set once in the room: the title and the checkpoint's way
    in press the buttons as they are): its ○ MENU key drawn as the × cell."""
    g.call("button_roles", confirm_cross=True)
    scene_manual(g, cp)


def scene_levelled(g, cp):
    """The original Magic menu's LV picker (MENU0 84.c), a levelled Warlock spell with LV1 and LV2 learned: to LV1, to LV2,
    then LV1 again (menu0_levelled_smoke.py's route: its setup and its walk to the picker, the pad sequence the same)."""
    import struct
    import menu0_levelled_smoke as m
    s = m.Session.__new__(m.Session)
    s.g, s.out, s.shots = g, pathlib.Path("."), False
    g.call("ui_menu", modern=False)
    g.store("vs_main_settings.menuFlags", g.value("vs_main_settings.menuFlags") | 1)
    for level in range(4):
        s.set_learned(m.EXPLOSION + level, level < 2)
    g.run(2)
    spells = [i for i in g.data("vs_battle_warlockSpellIds", 18) if s.learned(i)]
    s.fill_mp(s.cost(m.EXPLOSION) + 10)
    for _ in range(4):
        g.press("triangle", vsyncs=3, settle=10)
        if s.wait(lambda: m.MAGIC_ITEM in s.menu_items(), 60, "", step=4, quiet=True) is not None:
            break
    s.wait_ready(m.MAGIC_ITEM)
    s.nav(range(0, 10), m.MAGIC_ITEM)
    g.press("circle", vsyncs=3, settle=10)
    s.wait_ready(m.WARLOCK_ITEM)
    s.nav(range(10, 15), m.WARLOCK_ITEM)
    g.press("circle", vsyncs=3, settle=10)
    s.wait_ready(m.SPELL_ITEM)
    g.run(10)
    s.nav(range(m.SPELL_ITEM, m.SPELL_ITEM + len(spells)), m.SPELL_ITEM + spells.index(m.EXPLOSION))
    g.press("circle", vsyncs=3, settle=4)
    s.wait(lambda: s.levels()[1] == 2, 60, "the LV picker")
    for button in ("right", "left", "right", "right", "left"):
        g.press(button, vsyncs=3, settle=20)
    g.run(40)


def scene_menuf(g, cp):
    """MENUF's screens, each played through and again skipped (classic_parity.py tour_menuf)."""
    cp.tour_menuf(g, lambda *args, **kwargs: None, lambda: None)


def tour(name):
    """classic_parity.py's tour `name` from a fresh game (each opens its screen itself): its pad work and waits, hashed."""
    def scene(g, cp):
        import collections
        getattr(cp, f"tour_{name}")(g, lambda *args, **kwargs: None, lambda: collections.defaultdict(int))
    return scene


def hud_tour(name):
    """classic_parity.py's tour_<name>(g, check, counters) (the HUD buff rows): its RPC shows and waits, hashed; every check passes."""
    def scene(g, cp):
        import collections
        getattr(cp, f"tour_{name}")(g, lambda ok, *args, **kwargs: True, lambda kind: collections.defaultdict(int))
    return scene


def scene_emote_arrow(g, cp):
    """The off-screen emote arrow (vs_battle_drawActorMarker's kind 4, whose edge arrow is vs_battle_drawDirectionalGroundMarker's shadow quad): at the opening
    (first_bubble) an actor shows the arrow emote and is moved through a grid of places around and beyond the view
    (classic_parity.py's OFFSETS), its position written each vsync; also every balloon emote once (the text-box icons)."""
    import struct
    kinds_at, sides_at = "vs_battle_actorMarkers", "vs_battle_actorMarkerSides"
    g.store_data("vs_battle_actorMarkersHidden", bytes(2))
    g.run(200)  # (the bubble's zoom)
    actors = cp.emote_actors(g)
    if not actors:
        return
    for kind in (1, 2, 3, 5, 6, 7):
        g.store_data(kinds_at, bytes([0] + [kind] * 15))
        g.store(sides_at, 0xFFFF if kind & 1 else 0)
        g.run(6)
    i, at = actors[0]
    x0, y0, z0 = struct.unpack("<hhh", g.data(at, 6))
    g.store_data(kinds_at, bytes([0] + [4 if a == i else 0 for a in range(1, 16)]))
    clamp = lambda v: max(-32768, min(32767, v))
    for dx, dy, dz in cp.OFFSETS:
        for _ in range(4):
            g.store_data(at, struct.pack("<hhh", clamp(x0 + dx), clamp(y0 + dy), clamp(z0 + dz)))
            g.run(1)
    g.store_data(at, struct.pack("<hhh", x0, y0, z0))


STORY_ROUTES = ("room-001-00-s000", "room-003-00-s000", "evt-0001", "evt-0002", "room-010-00-s000", "room-034-00-s034", "room-032-17-s038",
                "evt-0069", "evt-0036", "evt-0038")  # the story scenes whose drawers no room_goto route reaches
STORY_SETTLE = {"evt-0069": 30}  # vsyncs run before a scene is sampled
STORY_WARPS = ("room-034-00-s034", "room-032-17-s038")  # the scenes with a border, played again with the screen warp set
STORY_SCALED = ("room-001-00-s000",)  # the scenes with GIM images, played again with them drawn at another scale
CHECKPOINT = {"dialogue": "first_bubble", "emote_arrow": "first_bubble", "title": "title", "opening": "title", "opening_events": "title", "opening_quote": "title", **{f"story_{i}": "title" for i in STORY_ROUTES}, **{f"story_{i}_warp": "title" for i in STORY_WARPS}, **{f"story_{i}_scaled": "title" for i in STORY_SCALED}}  # (the routes that do not start in the save room)


def scene_dialogue(g, cp):
    """The duke's talk bubble (the first_bubble checkpoint, no card): its zoom; every bubble shape the frames' table has,
    each flip and tail, written into the open box's fields (classic_parity.py tour_text_frame); the next lines."""
    boxes, table = "vs_battle_textBoxes", "vs_event_textBoxFrameStyles"
    g.run(200)

    def open_box():
        for i in range(8):
            flags, state = g.value(f"{boxes}[{i}].flags"), g.value(f"{boxes}[{i}].state")
            if state != 0 and (flags & 15) in (2, 7):
                return i, flags
        return None, None
    box, flags = open_box()
    if box is None:
        raise SystemExit("build_compare dialogue: no talk bubble open")
    shapes = [k for k in range(16) if g.value(f"{table}[{k}]")]
    try:
        for shape in shapes:
            for flip in range(4):
                for tail in range(4):
                    g.store(f"{boxes}[{box}].flags", (flags & ~0xFFC0) | flip << 6 | shape << 8 | tail << 12
                            | (flags & 0xFFFF0000))
                    g.run(3)
    finally:
        g.store(f"{boxes}[{box}].flags", flags)
    for _ in range(3):  # the next lines: the bubble closes, the next one opens and zooms in
        g.press("circle", vsyncs=3, settle=0)
        g.run(300)


def scene_title(g, cp):
    """The title (no card needed to rest): its menu idle, then Start and Continue: the LOAD screen (TITLE 22C.c's copy of
    the file menu): the cards, card 1's files walked past the last page and back, the first file loaded."""
    def press(button, settle=8):
        g.press(button, vsyncs=3, settle=settle)
    g.run(300)
    g.press("start", vsyncs=4, settle=90)
    for button in ("down", "up", "down", "up"):
        press(button, 30)
    press("circle", 90)  # Continue: the LOAD screen, its cards
    for button in ("down", "up", "down", "up"):
        press(button)
    press("circle", 90)  # card 1's files
    for button in ("down",) * 17 + ("up",) * 17:
        press(button, 4)
    press("cross", 60)
    press("circle", 90)
    g.run(30)
    press("circle", 0)  # its first file: loaded
    g.run(500)


def parity_tour(name, scale=1):
    """One of classic_parity.py's battle HUD tours (tour_<name>(g, check, counters)) from the save room, the gate's parity mode on
    (the game draws its own packets, which is what is compared; the claims only compare). `scale`: the UI text scale (the
    popups are drawn that much larger by ui_text: ui_text font is on in these games). Known: against a build older than 739f4c808
    actor_word_x2's frames 667-668 (two labels at once) differ: that build scaled a label 2x for two frames on a stale member
    address of the popup placement (ui_text.c); later builds keep it at normal size, as in the frames before."""
    def scene(g, cp):
        g.call("classic", parity=True, reset=True)
        g.call("ui_text", scale=scale)
        getattr(cp, f"tour_{name}")(g, lambda ok, message="": ok, lambda kind: g.call("classic")["kinds"][kind])
    return scene


def platforms(rooms=((9, 5), (15, 7), (24, 2), (25, 2), (32, 0))):
    """The rooms whose moving platforms are above the floor, each left to run: the flat subtractive squares under them
    (146C.c vs_field_drawMovingPlatformShadows, room_shadows.zig; the native renderer gets each too). Found by a scan of all 419 rooms with a
    breakpoint on the draw: 9-5, 9-6, 15-7..10, 24-2, 24-3, 24-7, 24-8, 24-13, 24-14, 25-2, 25-3, 31-1, 32-0."""
    def scene(g, cp):
        for zone, room in rooms:
            g.call("room_goto", hold=True, zone=zone, room=room, enemies=False, scripts=False)
            for _ in range(80):
                g.run(20)
                if g.call("room_goto", action="status")["phase"] in (0, 4):
                    break
            g.run(200)
    return scene


def weather(zone, room):
    """A room with weather, left to run: zone 40 (Snowfly Forest) has the motes (146C.c vs_effects_drawScreenWeatherParticles), zone 48 the rain
    (vs_effects_drawRainParticles); no room has the snow or the falling particles (a scan of all 419 rooms), whose code is gone."""
    def scene(g, cp):
        g.call("room_goto", hold=True, zone=zone, room=room, enemies=False, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(400)
    return scene


def scene_opening(g, cp):
    """New Game's opening (the title, no card: Start, Circle): its picture cards (vs_render_drawGimLayer's tiled drawer, the scaled and
    fading images), the manor's exterior in the rain and the first dialogue, left to play with Circle now and then."""
    g.run(60)
    g.press("start", vsyncs=4, settle=90)
    g.press("circle", vsyncs=3, settle=0)
    for step in range(60):
        g.run(60)
        if step % 4 == 3:
            g.press("circle", vsyncs=2, settle=4)


def scene_opening_quote(g, cp):
    """The opening's quote (JO.GIM, the intro quote of A. J. Durai): New Game from the title (no card: Start), the manor's picture card (the
    first 15 s), then Start again, which skips the opening to the quote; the quote held on screen (the picture drawn as real text)."""
    g.run(60)
    g.press("start", vsyncs=4, settle=90)
    for _ in range(15):
        g.run(60)
    g.press("start", vsyncs=4, settle=0)
    for _ in range(10):
        g.run(60)


def popups(scale):
    """The damage and heal numbers (HP and MP, both signs, one to three digits) shown over the party, at UI text scale `scale`."""
    def scene(g, cp):
        g.call("classic", parity=True, reset=True)
        g.call("ui_text", scale=scale)
        for pool in ("hp", "mp"):
            for sign in (-1, 1):
                for value in (1, 9, 57, 100, 999):
                    g.call("hud", action="show", kind="damage", hold=True, pool=pool, sign=sign, value=value, age=10)
                    g.run(12)
        g.call("hud", action="clear")
        g.run(10)
    return scene


def weather_kind(kind):
    """The room's weather of `kind` (dev RPC weather: 2 snow, 4 falling particles, which no room's own data starts but a room
    script's command can) started in Snowfly Forest (a room with the weather section), left to run."""
    def scene(g, cp):
        g.call("room_goto", hold=True, zone=40, room=0, enemies=False, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(20)
        g.call("weather", kind=kind)
        g.run(400)
    return scene


def scene_opening_events(g, cp):
    """New Game's opening played through (its event script: the GIM images, the wipe among them, the screen effect's tiles, the
    five-panel screen freeze), Circle every 90 vsyncs to move its talk boxes along; for part of it the film's scanlines
    (vs_event_isScanlineOverlayEnabled, an event opcode's flag) are forced on, as EVT 6 and 15 turn them on (no room starts those)."""
    g.run(60)
    g.press("start", vsyncs=4, settle=90)
    g.press("circle", vsyncs=3, settle=0)
    for step in range(90):
        if 30 <= step < 40:
            g.store("vs_event_isScanlineOverlayEnabled", 1)
        g.run(30)
        g.press("circle", vsyncs=2, settle=4)


def room_script(zone, room, steps=90):
    """A room's own event script (the cutscene's GIM images, screen wipes, screen effects): warped to with the room's scripts on
    (as cutscene_scan.py does), Circle pressed now and then to move its talk boxes along, left to play."""
    def scene(g, cp):
        warp = g.call("room_goto", hold=True, zone=zone, room=room, enemies=False, scripts=True)
        if not warp.get("ok", True):  # (a room with no door into it: the story_ routes play those)
            raise RuntimeError(f"script_{zone}_{room}: {warp.get('message')}")
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        for step in range(steps):
            g.run(60)
            if step % 3 == 2:
                g.press("circle", vsyncs=2, settle=4)
    return scene


def story_scene(scene_id, warp=False, scaled=0):
    """A story scene (pc/assets/cutscenes/story.json) played as the cutscene player plays it (RPC cutscene start: the game started in the scene's
    room with the story's flags, its event run by the game's own entry, the dialogue going on by itself), from the title with no card. For the
    rooms whose scripts room_goto cannot warp to (no door into them), and the chained events (EVT 1, 2): the wipes, the screen effect, the
    border. Back at the scene's first frame, paused (the scene went on by itself, unpaced, while it was reached: the replay is exact), then run for the scene's frames (the player's count) and a little more.
    With `warp`: the screen effect's radial warp (SCREFF2, set by the event script's op 237, which no scene plays here) set in its state while the
    border is on, so the scene's frames are drawn through it (the warp deforms what the ordering table holds: packets and polygon items).
    With `scaled`: the scene's GIM images drawn at that scale (vs_render_gimLayers's records, unkC's low 14 bits; the scripts here leave them at 4096) from
    the first frame they show to the end: the textured quads of vs_render_drawGimTiles's scaled branch."""
    def scene(g, cp):
        story = json.loads((ROOT / "pc/assets/cutscenes/story.json").read_text())
        frames = next(s["frames"] for s in story["scenes"] if s["id"] == scene_id)
        g.call("cutscene", action="start", scene=scene_id)
        # (the game reaching the scene runs by itself; vsyncs run now would wait on it.) A hang is the game's clock standing still for
        # 30 s, not a wall-clock budget: a long chain (Hardin's past) on a loaded machine outran one.
        last, still = g.status()["vsync"], time.monotonic()
        while True:
            time.sleep(0.1)
            status = g.call("cutscene")
            if status["on"] and not status["busy"]:
                break
            now = g.status()["vsync"]
            if now != last:
                last, still = now, time.monotonic()
            elif time.monotonic() - still > 30:
                raise RuntimeError(f"{scene_id}: {status['message']} (the game's clock stood still for 30 s at vsync {now})")
        # (the scene went on by itself, unpaced, while it was reached: back to its first frame, paused, replayed exactly from there)
        g.call("cutscene", action="pause")
        g.call("cutscene", action="seek", frame=g.call("cutscene")["first"])
        for _ in range(300):
            time.sleep(0.1)
            if not g.call("cutscene")["busy"]:
                break
        if os.environ.get("BUILD_COMPARE_VRAM_STREAM"):  # (the digest runs from the first frame of the replay: the way there was unpaced and is not the same twice)
            g.call("vram_stream", reset=True)
        if os.environ.get("BUILD_COMPARE_ITEMS"):  # (the null renderer's chain: likewise)
            g.call("stream", on=True, reset=True)
        if scaled:
            for step in range(frames // 10 + 12):
                g.run(10)
                shown = [f"vs_render_gimLayers[{i}]" for i in range(4)
                         if g.value("vs_render_gimLayers") and g.value(f"vs_render_gimLayers[{i}].unk3")]  # (a record's unk3 is its brightness)
                for gim in shown:
                    unk_c = g.value(gim + ".unkC")
                    g.store(gim + ".unkC", (unk_c & 0xC000) | scaled)
                if step >= frames // 10 + 11:
                    break
            return
        if warp:
            state = "vs_effects_screenOverlayState"  # (the screen effect's state: words 4 and 5 the border's, 2 and 3 the warp's base scale and growth)
            for _ in range(frames // 10 + 12):
                g.run(10)
                if g.value(state + "[4]") or g.value(state + "[5]"):
                    break
            else:
                raise RuntimeError(f"{scene_id}: the border never came on")
            g.store_data(state + "[2]", struct.pack("<hh", 3400, -48))
            g.run(frames + 120)
            return
        if scene_id in STORY_SETTLE:  # (the frame the seek lands on is not the same to the pixel in every game: evt-0069's first)
            g.call("step", vsyncs=STORY_SETTLE[scene_id])  # (not sampled)
            g.wait_paused()
        g.run(frames + 120)
    return scene


def scene_areamap(g, cp):
    """The area map (146C.c vs_field_drawRoomScene: the room's map in the corner and its frame): Map Right set to Frame (vs_main_settings.simpleMap
    3), the map shown (vs_field_isMinimapVisible), in a room with a map section, the frame drawn with the weapon sheathed (green) and drawn (red, pulsing)."""
    g.call("room_goto", hold=True, zone=9, room=17, enemies=False, scripts=False)
    for _ in range(80):
        g.run(20)
        if g.call("room_goto", action="status")["phase"] in (0, 4):
            break
    g.store("vs_main_settings.simpleMap", 3)
    g.store("vs_field_isMinimapVisible", 1)
    g.run(120)
    g.press("circle", vsyncs=3, settle=90)  # (the weapon drawn)
    g.run(120)


def scene_transition(g, cp):
    """The screen transition's drawing (146C.c _drawScreenTransition): each effect (fade to black, to white, the wipe at both
    wipe angles) held at a few alphas, written each step (the transition's own step stays idle, so the room goes on)."""
    effect, alpha, angle = ("vs_battle_screenTransitionEffect", "vs_battle_screenTransitionAlpha",
                            "vs_battle_screenTransitionWipeAngle")
    g.run(120)
    for kind in (0, 1, 2, 4, 5):
        for wipe_angle in ((0, 1024, 2048) if kind == 2 else (0,)):
            for level in (16, 64, 128, 200, 254, 255):
                g.store(effect, kind)
                g.store(angle, wipe_angle)
                g.store(alpha, level)
                g.run(2)
    g.store(alpha, 0)
    g.run(20)


def scene_gameover(g, cp):
    """The game over's LOAD (MENU7 vs_menu7_gameOver): Ashley's HP to 0, Continue, the cards, card 1's files walked, the
    first file loaded."""
    def press(button, settle=8):
        g.press(button, vsyncs=3, settle=settle)

    def ashley():  # (his stats record's path, once the room has him)
        try:
            return cp.ASHLEY if g.value("vs_battle_actors[0]") and g.value(cp.ASHLEY) else 0
        except Exception:
            return 0
    g.until(ashley, step=10, guard=600, what="Ashley in the room")
    g.run(60)
    g.store(cp.ASHLEY + ".currentHP", 0)
    g.until(lambda: g.state()["game_over"], step=10, guard=200, what="Game Over")
    g.run(240)
    for _ in range(6):
        press("circle", 30)
        g.run(30)
    g.run(90)
    for button in ("down", "up"):
        press(button)
    press("circle", 90)
    for button in ("down",) * 17 + ("up",) * 17:
        press(button, 4)
    g.run(30)
    press("circle", 0)
    g.run(400)


SCENES = {"levelled": scene_levelled, "ending": scene_ending, "menuf": scene_menuf, "mainmenu": scene_mainmenu, "manual": scene_manual, "manual_cross": scene_manual_cross,
          "score": tour("score"), "emote_arrow": scene_emote_arrow, "buff": hud_tour("buff"), "map": tour("map"), "status": tour("status"), "setup": tour("setup"), "items": tour("items"),
          "magic": tour("magic"), "arts": tour("arts"), "abilities": tour("abilities"), "data": tour("data"),
          "loot": tour("loot"), "storage": tour("storage"), "dialogue": scene_dialogue, "title": scene_title,
          "gameover": scene_gameover, "damage": popups(1), "damage_x2": popups(2), "actor_word_x2": parity_tour("actor_word", 2),
          "text_band_x2": parity_tour("text_band", 2), "buff_x2": parity_tour("buff", 2), "transition": scene_transition, "areamap": scene_areamap, "opening": scene_opening, "opening_events": scene_opening_events, "opening_quote": scene_opening_quote,
          **{f"script_{z}_{r}": room_script(z, r) for z, r in ((9, 0), (48, 3), (9, 2), (22, 0), (9, 1), (22, 4), (22, 6), (24, 0), (24, 4), (24, 11), (24, 15), (25, 1), (39, 0), (40, 22), (41, 2), (49, 1), (49, 5), (50, 6), (50, 22), (51, 2), (51, 6), (53, 1), (53, 23), (53, 29), (54, 1), (55, 3), (55, 12), (56, 14), (56, 22))}, **{f"story_{i}": story_scene(i) for i in STORY_ROUTES}, **{f"story_{i}_warp": story_scene(i, warp=True) for i in STORY_WARPS}, **{f"story_{i}_scaled": story_scene(i, scaled=3000) for i in STORY_SCALED}, "platforms": platforms(), "forest": weather(40, 0), "rain": weather(48, 1), "snow": weather_kind(2), "fall": weather_kind(4),
          **{n: parity_tour(n) for n in ("gauges", "figure", "status_icons", "battle_mode", "buff", "actor_word", "timer", "text_band",
                                        "target_row", "target_line", "ability_icons")}}
def ui_counts(g, renderer):
    """The ui_text counters at this moment ({} when the renderer has none)."""
    if renderer == "null":
        return {}
    try:
        text = g.call("ui_text")
    except Exception:
        return {}
    counts = {k: text[k] for k in ("word_glyphs", "item_words", "status_glyphs") if isinstance(text.get(k), int)}
    if isinstance((text.get("status") or {}).get("glyphs"), int):
        counts["status.glyphs"] = text["status"]["glyphs"]
    return counts


def play_menus(binary, card, out, names, sample, claims, aspect="4:3", extra_env=(), renderer="vulkan", settings_lines=()):
    """The routes of `names`, each in a game of its own: {route: [display hashes]}."""
    os.environ.update(ROOD_BINARY=binary, ROOD_SYMBOLS=binary, ROOD_HEADLESS="egl", ROOD_RENDERER=renderer, ROOD_ARCH="64",
                      ROOD_TEST_SNAPSHOTS="0")
    own_shaders()
    sys.path[:0] = [str(ROOT / "pc/tools"), str(ROOT / "pc/tests")]
    cover(binary)
    import classic_parity as cp
    import rood_rpc
    from checkpoints import launch_at
    from rood_rpc import save_copy
    out = pathlib.Path(out)
    (out / "plugins").mkdir()
    settings = out / "settings.cfg"
    lines = {"ui_menus": "0", "ui_text": "font", "interpolate": "1" if INTERP else "0", "aspect": aspect, "shader_reload": "0"}
    if INTERP:
        lines["present_rate"] = str(INTERP)
    lines.update(kv.split(" ", 1) for kv in settings_lines)
    settings.write_text("".join(f"{k} {v}\n" for k, v in lines.items()))
    # (the variable and the settings line both: a build from before 2026-12-31 knows the line, a later one the variable)
    env = {"ROOD_SETTINGS": str(settings), "ROOD_TEST_INTERPOLATE": lines["interpolate"], "ROOD_PLUGINS": str(out / "plugins"), "ROOD_PLUGIN_DATA": str(out / "plugin_data"),
           "ROOD_GI": os.environ.get("BUILD_COMPARE_GI", "0"), "ROOD_AUDIO": "none", "ROOD_WINDOW": "1280x720" if aspect == "16:9" else "960x720", "ROOD_LIGHTS": str(out / "lights"),
           "ROOD_PREFABS": str(out / "prefabs"), "ROOD_OUT": str(out)}
    if aspect == "16:9":  # (the widescreen picture itself, not only a wide window: the setting is off by default)
        env["ROOD_WIDESCREEN"] = "1"
    env.update(kv.split("=", 1) for kv in extra_env)
    if renderer == "null":  # (the CPU reference frame: no GPU, the original drawing; quicker and the manual opens)
        env["SDL_VIDEO_DRIVER"] = "invalid-null-classic-parity"
    env["ROOD_PLUGINS_SHIPPED"] = frozen_plugins(out)
    results = {}
    for name in names:
        if name in ("dialogue", "emote_arrow", "opening", "opening_events", "opening_quote") or name.startswith("story_"):  # (no card: the title's cursor then rests on New Game, the checkpoint's way in)
            card_copy = out / "no-card.mcd"
        else:
            card_copy = save_copy(card, out / f"saves-{name}")
        g = launch_at(CHECKPOINT.get(name, "save_room"), card=str(card_copy), fast=not os.environ.get("BUILD_COMPARE_PACED"), log=out / f"{name}.log", extra_env=env)  # (BUILD_COMPARE_PACED=1: the game at its own speed, as played, not unpaced)
        if renderer == "null":  # (no pixels: the drawing stream's chain from here is the picture)
            os.environ["BUILD_COMPARE_ITEMS"] = "1"
            g.call("stream", on=True, reset=True)
        image_log = None
        if os.environ.get("BUILD_COMPARE_STATES"):  # (the state lane: what the route writes into VRAM, by content id: RPC images; a build without it has none)
            try:
                g.call("images", on=True, reset=True)
            except Exception:
                image_log = False
        hashes = []
        taken = stream_start(g)
        census_start(g)
        base = {}  # the ui_text counters at the route's first sample (see hashed)
        try:
            hashed(g, out, sample, hashes, taken, lambda: base.update(ui_counts(g, renderer)))
            SCENES[name](g, cp)
            census_write(g, name)
            text = g.call("ui_text") if renderer != "null" else {}
            try:
                if renderer != "null":
                    for call in (("emissive", {"action": "uses", "keys": True}), ("emissive", {"action": "texel", "u": 1, "v": 1, "tpage": 12, "clut": 0}), ("emissive", {"action": "lights"}), ("material", {})):  # the editors' readers once, for the counters
                        try:
                            g.call(call[0], **call[1])
                        except Exception:
                            pass
                published = g.call("emissive", action="published") if renderer != "null" else None
                try:
                    published["check"] = g.call("emissive", action="published_check")  # each published reader against the live state, same inputs
                except Exception:
                    pass  # the emissive reads served from the published copy
            except Exception:
                published = None  # ui_text's word-level drawing: small-capital words and the status words drawn
            try:
                stream_info = g.call("vram_stream")  # (the renderer's replay counters and the fences the game waited at; a build without them has none)
                stats = {**(stream_info.get("renderer") or {}), "fences": stream_info.get("fences")}
                if os.environ.get("BUILD_COMPARE_SNAPSHOT"):  # (a directory: the end state saved, for snapshot_diff.py)
                    pathlib.Path(os.environ["BUILD_COMPARE_SNAPSHOT"]).mkdir(parents=True, exist_ok=True)
                    g.call("snapshot", action="save", path=str(pathlib.Path(os.environ["BUILD_COMPARE_SNAPSHOT"]) / f"{name}-{os.getpid()}.snap"))
                final = {"snapshot": g.call("snapshot", action="hash"), "statics": state_hash(g, out).split(":")[0] if os.environ.get("BUILD_COMPARE_STATES") else None, "stream": stream_info["total"]["hash"],
                         "jitter": stream_info.get("jitter"), "images": None if image_log is False else {k: v for k, v in g.call("images").items() if k != "entries"}}  # (the end state: the game's, the VRAM stream's; the harness's counters)
            except Exception:
                stats, final = None, None
        finally:
            g.close()
        for key, was in base.items():  # the route's own count
            if isinstance(text.get(key), int):
                text[key] -= was
        if isinstance((text.get("status") or {}).get("glyphs"), int) and "status.glyphs" in base:
            text["status"]["glyphs"] -= base["status.glyphs"]
        results[name] = {"hashes": hashes, "stream": taken[1], "renderer": stats, "final": final, "word_glyphs": text.get("word_glyphs"), "regions": (text.get("regions"), text.get("failed")), "gi": gi_lines(out / f"{name}.log"), "published": published, "item_words": text.get("item_words"),
                         "status_glyphs": (text.get("status") or {}).get("glyphs") if isinstance(text.get("status"), dict) else text.get("status_glyphs")}
    keep_logs = os.environ.get("BUILD_COMPARE_LOGS")  # (a directory: the games' logs kept, as the casts lane keeps them)
    if keep_logs:
        pathlib.Path(keep_logs).mkdir(parents=True, exist_ok=True)
        for log in out.glob("*.log"):
            (pathlib.Path(keep_logs) / f"{os.getpid()}-{log.name}").write_bytes(log.read_bytes())
    tripwire(out)
    print("RESULT" + json.dumps(results))


def gi_lines(path):
    """The path tracer's own log lines in a route's game log: [ready, glows lines]; both 0 when ROOD_GI=0 (the positive control that
    BUILD_COMPARE_GI=1 ran with it on)."""
    try:
        text = pathlib.Path(path).read_text(errors="ignore")
    except OSError:
        return [-1, -1]
    return [text.count("[gi] path-traced global illumination ready"), text.count("[gi] ") - text.count("[gi] path-traced global illumination ready")]


def log_tails(out, lines=40):
    """The last lines of every game log under `out` (stderr is in them): a run that did not finish keeps its evidence in the message, the directory goes with it."""
    text = []
    for path in sorted(pathlib.Path(out).rglob("*.log")):
        try:
            text.append(f"--- {path.name} (last {lines} lines)\n" + "\n".join(path.read_text(errors='replace').splitlines()[-lines:]))
        except OSError:
            pass
    return "\n".join(text)


def env_of(lane, args):
    """--new-env's settings, for NEW's runs only."""
    return args.new_env if lane == "new" else []


@contextlib.contextmanager
def workdir():
    """The directory a lane's game runs in: a temporary one, or for the state lane the same path every time (the game keeps paths in its memory, which the state hashes cover)."""
    if os.environ.get("BUILD_COMPARE_STATES"):
        out = ROOT / "pc/build/states-lane"
        shutil.rmtree(out, ignore_errors=True)
        out.mkdir(parents=True)
        yield str(out)
    else:
        with tempfile.TemporaryDirectory(prefix="build-compare-", dir=ROOT / "pc/build") as out:
            yield out


def run_menus(lane, args, names):
    binary = getattr(args, lane)
    with workdir() as out:
        done = subprocess.run([sys.executable, __file__, "--play-menus", binary, "--menus", ",".join(names), "--menu-sample",
                               str(args.menu_sample), "--claims", args.claims, "--aspect", args.aspect, "--renderer", args.renderer] + [a for kv in args.setting for a in ("--setting", kv)] + [ "--card", args.card, "--out", out]
                              + [a for kv in env_of(lane, args) for a in ("--env", kv)],
                              capture_output=True, text=True, env=lane_env(lane, args, out))
        tails = log_tails(out) if not any(line.startswith("RESULT") for line in done.stdout.splitlines()) else ""
    note_tripwire(done.stdout)
    lines = [line for line in done.stdout.splitlines() if line.startswith("RESULT")]
    if not lines:
        sys.exit(f"build_compare: {binary} did not finish (exit {done.returncode}):\n{done.stderr[-1500:]}\n{done.stdout[-1500:]}\n{tails}")
    return json.loads(lines[-1][6:])


def stream_verdict(label, a, b, c):
    """--stream: old, old again (control) and new per-vsync digests. Returns 0 same, 1 new differs, 2 a
    build has no stream (it proves nothing); prints the first differing vsync."""
    if a is None or b is None or c is None:
        print(f"{label}: stream: a build has no `stream` RPC (OLD must be built from a tree that has it); nothing compared")
        return 2
    holes = [x.count("gap") for x in (a, b, c)]  # (a step longer than the ring held: those vsyncs are unread, not compared)
    a, b, c = ([e for e in x if e != "gap"] for x in (a, b, c))
    # (by the game's vsync number: where the runs' first reading falls can differ by a vsync, and the game draws every second one.
    # A route that rewinds (classic_parity's tours: menuf rewinds before every screen) takes the vsync count back, and the same numbers
    # come again: each frame is keyed by its pass (one more each time the count goes back) and its vsync, so every pass is compared.
    # A vsync where the control (old against old again) differs is noise of the build itself, not compared: it is counted and listed.)
    def by_pass(frames):
        keyed, run, last = {}, 0, None
        for vsync, digest in frames:
            if last is not None and vsync <= last:
                run += 1
            keyed[(run, vsync)] = digest
            last = vsync
        return keyed
    da, db, dc = by_pass(a), by_pass(b), by_pass(c)
    both = sorted(set(da) & set(db) & set(dc))
    noisy = [v for v in both if da[v] != db[v]]
    changed = next((v for v in both if v not in noisy and da[v] != dc[v]), None)
    common = len(both)
    print(f"{label}: stream {len(a)} vsyncs{f' ({holes} holes)' if any(holes) else ''} ({len({d for _, d in a})} distinct digests, {common} in all three runs); "
          f"control differs at {len(noisy)} vsyncs{f' (first: pass {noisy[0][0]}, vsync {noisy[0][1]})' if noisy else ''}; old against new "
          f"{'same' if changed is None else f'differs at vsync {changed[1]} (pass {changed[0]})'}")
    if common < len(a) // 2:
        print(f"{label}: stream: the runs overlap in too few vsyncs to prove anything")
        return 2
    return 0 if changed is None else 1


def control_run(args, first, again):
    """The control (OLD against OLD again): run only with --control; else the first run itself, so the control
    differs nowhere (the lane's verdict then rests on OLD against NEW alone)."""
    if args.control:
        return again()
    return first


def compare_menus(args):
    names = [n for n in args.menus.split(",") if n]
    unknown = [n for n in names if n not in SCENES]
    if unknown:
        sys.exit(f"build_compare: no route {unknown} (have {', '.join(SCENES)})")
    first = run_menus("old", args, names)
    control, new = control_run(args, first, lambda: run_menus("old", args, names)), run_menus("new", args, names)
    code = 0
    for name in names:
        a, b, c = first[name]["hashes"], control[name]["hashes"], new[name]["hashes"]
        words = [(r[name]["word_glyphs"], r[name]["status_glyphs"]) for r in (first, control, new)]
        regions = [r[name]["regions"] for r in (first, control, new)]  # ui_text regions drawn from a font / fell back: the layout path ran
        noise, changed = differing({"frames": a}, {"frames": b}), differing({"frames": a}, {"frames": c})
        print(f"{name}: {len(a)} frames ({len(set(a))} distinct, every {args.menu_sample} vsyncs); {f'control {len(noise)} differ' if args.control else 'control skipped (--control)'}; "
              f"old against new {len(changed)} differ{f' (first at frame {changed[0]})' if changed else ''}")
        print(f"{name}: ui_text word / status glyphs drawn: old {words[0]}, control {words[1]}, new {words[2]}"
              f", of the new's, found among draw items: {new[name]['item_words']}{'' if words[0] == words[2] else '  DIFFERENT'}")
        if new[name].get("published"):
            print(f"{name}: emissive reads from the published copy (new): {new[name]['published']}")
        print(f"{name}: [gi] log lines (ready, other): old {first[name]['gi']}, control {control[name]['gi']}, new {new[name]['gi']}")
        print(f"{name}: ui_text regions drawn (regions, failed): old {regions[0]}, control {regions[1]}, new {regions[2]}"
              f"{'' if regions[0] == regions[2] else '  DIFFERENT'}")
        if noise:
            code = 2
        elif (changed or regions[0] != regions[2] or words[0] != words[2]) and code == 0:
            code = 1
        if STREAM:
            v = stream_verdict(name, first[name]["stream"], control[name]["stream"], new[name]["stream"])
            code = 2 if v == 2 or code == 2 else (code or v)
    if code == 2:
        print("build_compare: the control differs, so this proves nothing")
    return code


def coverage(binary, sites):
    """(sites run, all sites, functions run, all functions) of the effect polygon calls in `binary`: the recorded return
    addresses against every call to pc_frame_poly_at, by the function holding each."""
    symbols = []
    for line in subprocess.run(["nm", "-n", "--defined-only", binary], capture_output=True, text=True).stdout.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1] in "Tt":
            symbols.append((int(parts[0], 16), parts[2]))
    starts = [a for a, _ in symbols]

    def function(address):
        import bisect
        return symbols[bisect.bisect_right(starts, address) - 1][1]

    calls, staged = [], set()
    for line in subprocess.run(["objdump", "-d", "--no-show-raw-insn", binary], capture_output=True, text=True).stdout.splitlines():
        if "call" in line and ("pc_frame_poly_at" in line or "pc_prim_stage" in line or "pc_prim_patch" in line):
            calls.append(int(line.split(":")[0], 16))
            if "pc_prim_stage" in line:
                staged.add(int(line.split(":")[0], 16))
    ran = {function(a) for a in sites}
    every = {function(a) for a in calls}
    if os.environ.get("BUILD_COMPARE_SITES"):  # (the functions the effect calls ran in, and those that did not: pc/docs/plans/2026-12-05-t24-effects.md)
        pathlib.Path(os.environ["BUILD_COMPARE_SITES"]).write_text(json.dumps({"ran": sorted(ran), "all": sorted(every), "stage": sorted({function(a) for a in staged})}))
    plugins = lambda names: {n.split("_")[0] for n in names if n.startswith("plg")}
    return len(set(sites)), len(calls), len(ran & every), len(every), len(plugins(ran)), len(plugins(every))


def run_casts(lane, args):
    binary = getattr(args, lane)
    keep = os.environ.get("ROOD_CAST_OUT")  # keep the game's logs here (a debug print in the game), one run per call
    with (contextlib.nullcontext(keep) if keep else tempfile.TemporaryDirectory(prefix="build-compare-", dir=ROOT / "pc/build")) as out:
        if keep:
            shutil.rmtree(keep, ignore_errors=True)
            os.makedirs(keep)
        done = subprocess.run([sys.executable, __file__, "--play-casts", binary, "--casts", args.casts, "--cast-limit",
                               str(args.cast_limit), "--card", args.card, "--out", out], stdout=subprocess.PIPE, stderr=None if os.environ.get("BUILD_COMPARE_STDERR") else subprocess.PIPE, text=True, env=lane_env(lane, args, out))  # (BUILD_COMPARE_STDERR: the driver's own messages, what it drives and what it refuses, as they come)
        tails = log_tails(out) if not any(line.startswith("RESULT") for line in done.stdout.splitlines()) else ""
    note_tripwire(done.stdout)
    lines = [line for line in done.stdout.splitlines() if line.startswith("RESULT")]
    if not lines:
        sys.exit(f"build_compare: {binary} did not finish (exit {done.returncode}):\n{done.stderr[-1500:]}\n{done.stdout[-1500:]}\n{tails}")
    return json.loads(lines[-1][6:])


def compare_casts(args):
    first = run_casts("old", args)
    control, new = control_run(args, first, lambda: run_casts("old", args)), run_casts("new", args)

    def differ(a, b):
        return [k for k in a["actions"] if a["actions"][k] != b["actions"].get(k)]
    noise, changed = differ(first, control), differ(first, new)
    done = [k for k, v in first["actions"].items() if v]
    print(f"{len(done)} actions cast ({len(first['actions']) - len(done)} refused here)")
    for name, why in sorted(first.get("why", {}).items()):
        print(f"  {name} refused: {why}")
    print(f"control (old against old): {len(noise)} actions differ" if args.control else "control (old against old): skipped (--control)")
    print(f"old against new: {len(changed)} actions differ{(': ' + ', '.join(changed[:8])) if changed else ''}")
    for name in changed[:3]:  # what differs first, by name (the samples' battle_state: the actors' and the effects' fields)
        a, b = first.get("states", {}).get(name), new.get("states", {}).get(name)
        if a and b and a[0] and b[0] and "effects" in a[0] and "effects" in b[0]:
            for step, (x, y) in enumerate(zip(a, b)):
                if x is None or y is None:
                    continue
                p, q = fields(x), fields(y)
                keys = [k for k in dict.fromkeys(list(p) + list(q)) if p.get(k) != q.get(k)]
                if keys:
                    print(f"  {name}: state differs from sample {step} ({len(keys)} fields): "
                          + "; ".join(f"{k}: {p.get(k)} -> {q.get(k)}" for k in keys[:4]))
                    if os.environ.get("ROOD_CAST_TRACE"):  # the effects of the samples around the first difference, both builds
                        for t in range(max(0, step - 3), min(len(a), len(b), step + 2)):
                            for label, run_ in (("old", a), ("new", b)):
                                for e in (run_[t] or {}).get("effects", [])[:2]:
                                    print(f"    {label} sample {t}: " + " ".join(f"{k}={e[k]}" for k in e if k not in ("particles", "end")
                                                                                 and not k.startswith("entry") or k in ("entry0", "entry1", "entry2")))
                    break
    if new["sites"]:
        ran, calls, fran, fall, pran, pall = coverage(args.new, new["sites"])
        print(f"effect polygon call sites run: {ran} of {calls}; functions {fran} of {fall}; plugins {pran} of {pall}; most items in a frame: {new['peak']}")
    else:
        print("effect polygon call sites: the new build does not record them (RPC effect_sites)")
    if noise:
        print("build_compare: the control differs, so this proves nothing")
        return 2
    return 0 if not changed else 1


def compare_rooms(args):
    """--rooms 40,3;10,1: the fight in each room (its enemies, their abilities), old, old again and new, frame by frame, and the
    effect polygon call sites the new build ran in them all."""
    sites, code = set(), 0
    for room in args.rooms.split(";"):
        env = dict(os.environ, BUILD_COMPARE_ROOM=room)
        first = run("old", args, env)
        control, new = control_run(args, first, lambda: run("old", args, env)), run("new", args, env)
        noise, changed = differing(first, control), differing(first, new)
        sites |= set(new.get("sites") or [])
        frames_n = len(first["frames"])
        control_text = f"control {len(noise)} of {frames_n} frames differ" if args.control else "control skipped"
        print(f"room {room}: casts old {len(first['casts'])} new {len(new['casts'])}; {control_text}; "
              f"old against new {len(changed)} differ{f' (first at {changed[0] / 4:.2f} s)' if changed else ''}", flush=True)
        if noise:
            code = 2
        elif (changed or first["casts"] != new["casts"]) and code == 0:
            code = 1
        if STREAM:
            v = stream_verdict(f"room {room}", first.get("stream"), control.get("stream"), new.get("stream"))
            code = 2 if v == 2 or code == 2 else (code or v)
    if sites:
        ran, calls, fran, fall, pran, pall = coverage(args.new, sorted(sites))
        print(f"effect polygon call sites run: {ran} of {calls}; functions {fran} of {fall}; plugins {pran} of {pall}")
    return code


STATE_ROUTES = "title,map,storage,manual,setup,score,items,status,data,loot,mainmenu,magic,arts,abilities,levelled"  # the menu routes of the state lane (the routes' list in the menus lane)


def run_states(lane, args, env=None):
    binary = getattr(args, lane)
    with workdir() as out:
        done = subprocess.run([sys.executable, __file__, "--play-states", binary, "--seconds", str(args.seconds), "--card", args.card,
                               "--out", out], capture_output=True, text=True, env=lane_env(lane, args, out, env))
        tails = log_tails(out) if not any(line.startswith("RESULT") for line in done.stdout.splitlines()) else ""
    lines = [line for line in done.stdout.splitlines() if line.startswith("RESULT")]
    if not lines:
        sys.exit(f"build_compare: {binary} did not finish (exit {done.returncode}):\n{done.stderr[-1500:]}\n{tails}")
    return json.loads(lines[-1][6:])


def compare_state_lane(args):
    """--states: the fight (and each of --rooms) and the menu routes, old and new, as the game's own state (see the top of this file).
    Gated on the game's statics (RPC snapshot hash `state`), the fight's actors field by field, the drawing stream's chain and the end
    state's statics. The heap and the overlays' statics are hashed too and reported, but two runs of one build differ in them (host
    pointers the game keeps: a saved stack address, a socket name), so they gate nothing: --control says how much they differ by themselves."""
    code, began = 0, time.time()
    os.environ["BUILD_COMPARE_STATES"] = "1"
    os.environ["ROOD_NO_ASLR"] = "1"  # (the game's memory holds pointers: two runs put them at the same addresses)
    os.environ["ROOD_RPC"] = str(ROOT / "pc/build/states-lane.sock")  # (and the RPC socket's path, which it holds too: not one with the process id in it)
    rooms = [None] + ([r for r in args.rooms.split(";") if r] if args.rooms else [])
    for room in rooms:
        env = dict(os.environ, **({"BUILD_COMPARE_ROOM": room} if room else {}))
        first = run_states("old", args, env)
        new = run_states("new", args, env)
        step = compare_states(first, new)
        statics = lambda r: [x.split(":")[0] for x in r["hashes"]]  # (state:heap:overlays)
        comparable = first["layout_key"] == new["layout_key"]  # (a build that changed the state sections' symbols or sizes hashes them differently)
        bad = next((i for i, (a, b) in enumerate(zip(statics(first), statics(new))) if a != b), None) if comparable else None
        rest = len([1 for a, b in zip(first["hashes"], new["hashes"]) if a.split(":")[1:3] != b.split(":")[1:3]])
        im = lambda r: (r.get("images") or None) and (r["images"]["events"], r["images"]["uploads"], r["images"]["bytes"], r["images"]["digest"])
        images_note = "images not compared (a build without RPC images)" if not (im(first) and im(new)) else (f"images equal ({im(first)[1]} uploads, {im(first)[2] // 1024} KB)" if im(first) == im(new) else "images DIFFER")
        if im(first) and im(new) and im(first) != im(new):
            code = 1
        print(f"fight {room or ','.join(map(str, ROOM))}: {len(first['hashes'])} samples; {images_note}; statics {'not comparable (the layout differs)' if not comparable else 'equal' if bad is None else f'differ from sample {bad}'}; heap and overlays differ at {rest} samples (not gated)", flush=True)
        if step is not None or bad is not None:
            code = 1
    names = [n for n in (args.menus or STATE_ROUTES).split(",") if n]
    unknown = [n for n in names if n not in SCENES]
    if unknown:
        sys.exit(f"build_compare: no route {unknown} (have {', '.join(SCENES)})")
    args.renderer = "null"
    first, new = run_menus("old", args, names), run_menus("new", args, names)
    for name in names:
        a, b = first[name], new[name]
        part = lambda r, i: [h.split(":")[i] for h in r["hashes"]]  # (the drawing stream's chain, the statics, the heap, the overlays' statics)
        chain = differing({"frames": part(a, 0)}, {"frames": part(b, 0)})
        comparable = ((a["final"] or {}).get("snapshot") or {}).get("layout_key") == ((b["final"] or {}).get("snapshot") or {}).get("layout_key")
        statics = differing({"frames": part(a, 1)}, {"frames": part(b, 1)}) if comparable else []
        rest = len(differing({"frames": [":".join(h.split(":")[2:4]) for h in a["hashes"]]}, {"frames": [":".join(h.split(":")[2:4]) for h in b["hashes"]]}))
        end, end_new = ((r["final"] or {}).get("snapshot") for r in (a, b))
        end_same = end is not None and end_new is not None and (not comparable or (a["final"].get("statics") or end.get("state")) == (b["final"].get("statics") or end_new.get("state")))
        im = lambda r: ((r["final"] or {}).get("images") or None) and (lambda i: (i["events"], i["uploads"], i["bytes"], i["digest"]))(r["final"]["images"])
        images_note = "images not compared" if not (im(a) and im(b)) else (f"images equal ({im(a)[1]} uploads, {im(a)[2] // 1024} KB)" if im(a) == im(b) else "images DIFFER")
        if im(a) and im(b) and im(a) != im(b):
            code = 1
        print(f"{name}: {len(a['hashes'])} samples; {images_note}; drawing stream {'equal' if not chain else f'differs from sample {chain[0]}'}, statics {'not comparable (the layout differs)' if not comparable else 'equal' if not statics else f'differ from sample {statics[0]}'}; "
              f"end statics {'equal' if end_same else 'DIFFERENT'}; heap and overlays differ at {rest} samples (not gated)", flush=True)
        if chain or statics or not end_same:
            code = 1
    print(f"states lane: {'every state equal' if not code else 'DIFFERENCES'} in {time.time() - began:.0f} s")
    return code


def run(lane, args, env=None):
    binary = getattr(args, lane)
    with tempfile.TemporaryDirectory(prefix="build-compare-", dir=ROOT / "pc/build") as out:
        done = subprocess.run([sys.executable, __file__, "--play", binary, "--seconds", str(args.seconds), "--card", args.card,
                               "--out", out], capture_output=True, text=True, env=lane_env(lane, args, out, env))
        tails = log_tails(out) if not any(line.startswith("RESULT") for line in done.stdout.splitlines()) else ""
    note_tripwire(done.stdout)
    lines = [line for line in done.stdout.splitlines() if line.startswith("RESULT")]
    if not lines:
        sys.exit(f"build_compare: {binary} did not finish (exit {done.returncode}):\n{done.stderr[-1500:]}\n{tails}")
    return json.loads(lines[-1][6:])


def new_env(args):
    """The process environment of NEW's fight (--new-env's KEY=VALUEs added), or None for as it is."""
    if not args.new_env:
        return None
    return {**os.environ, **dict(kv.split("=", 1) for kv in args.new_env)}


def differing(a, b, view=view):
    return [i for i, (x, y) in enumerate(zip(a["frames"], b["frames"])) if view(x) != view(y)] + list(range(min(len(a["frames"]), len(b["frames"])), max(len(a["frames"]), len(b["frames"]))))


def fields(state):
    """{slot.section.field: value} of one battle_state reply."""
    flat = {"rand": state["rand"]}
    for entry in state["actors"]:
        for section in ("actor", "object", "model", "ai"):
            for name, value in entry.get(section, {}).items():
                if name != "end":
                    flat[f"slot {entry['slot']} {section}.{name}"] = value
        if "slot" in entry:
            for section in ("actor", "object", "model", "ai"):
                flat.setdefault(f"slot {entry['slot']} {section}", entry.get(section) is not None)
    for index, effect in enumerate(state.get("effects", [])):
        for name, value in effect.items():
            if name == "particles":
                for k, text in enumerate(value[:-1]):
                    flat[f"effect {index} particle {k}"] = text
                flat[f"effect {index} particles"] = len(value) - 1
            elif name != "end":
                flat[f"effect {index} {name}"] = value
    flat["effects"] = len(state.get("effects", [])) - 1
    if "view" in state:
        flat["view"] = state["view"]
    return flat


def compare_states(old, new):
    """The first step whose actors', objects' or AI states differ, field by field: what the frames cannot show
    (an actor off screen). None when the builds agree or one lacks the RPC (printed)."""
    if not old["states"] or old["states"][0] is None or not new["states"] or new["states"][0] is None:
        print("states: not compared (a build without RPC battle_state)")
        return None
    for step, (a, b) in enumerate(zip(old["states"], new["states"])):
        x, y = fields(a), fields(b)
        keys = [k for k in dict.fromkeys(list(x) + list(y)) if x.get(k) != y.get(k)
                and not (k.startswith("effect") and ("effects" in a) != ("effects" in b))]  # (a build older than the effects dump)
        if keys:
            first = ", ".join(f"{k}: {x.get(k)} -> {y.get(k)}" for k in keys[:3])
            print(f"states: differ from step {step} ({step / 4:.2f} s), {len(keys)} fields: {first}")
            return step
    print(f"states: {len(old['states'])} steps, every named field of every actor equal")
    return None


def play_audio(binary, card, out):
    """The sound: the fight's room, then room 0 of zone 15 with its script (its entry sound effects), the mix recorded
    to out/audio.wav. Everything the sound drivers do reaches the wav, which no frame or actor field shows."""
    os.environ.update(ROOD_BINARY=binary, ROOD_SYMBOLS=binary, ROOD_HEADLESS="egl", ROOD_RENDERER="vulkan", ROOD_ARCH="64", ROOD_TEST_SNAPSHOTS="0")
    own_shaders()
    sys.path[:0] = [str(ROOT / "pc/tools"), str(ROOT / "pc/tests")]
    cover(binary)
    from checkpoints import launch_at
    out = pathlib.Path(out)
    g = launch_at("save_room", card=card, fast=True, log=out / "audio.log", audio=f"wav:{out / 'audio.wav'}", extra_env={
        "ROOD_GI": os.environ.get("BUILD_COMPARE_GI", "0"), "ROOD_INTERPOLATE": "0", "ROOD_WINDOW": "960x720", "ROOD_LIGHTS": str(out / "lights"), "ROOD_PREFABS": str(out / "prefabs"),
        "ROOD_PLUGINS_SHIPPED": frozen_plugins(out)})
    try:
        g.call("room_goto", hold=True, zone=ROOM[0], room=ROOM[1], enemies=True, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(1200)
        g.call("room_goto", hold=True, zone=15, room=0, enemies=True, scripts=True)
        g.run(900)
    finally:
        g.close()
    print("RESULT")


def run_audio(lane, args):
    """The recording's samples (the 44-byte header's length is only updated once a second: it is skipped)."""
    binary = getattr(args, lane)
    with tempfile.TemporaryDirectory(prefix="build-compare-", dir=ROOT / "pc/build") as out:
        done = subprocess.run([sys.executable, __file__, "--play-audio", binary, "--card", args.card, "--out", out], capture_output=True, text=True, env=lane_env(lane, args, out))
        wav = pathlib.Path(out) / "audio.wav"
        if "RESULT" not in done.stdout or not wav.exists():
            sys.exit(f"build_compare: {binary} did not finish the sound run:\n{done.stderr[-1500:]}")
        return wav.read_bytes()[44:]


def parse_audio_rooms(text):
    """'zone,room[=music];...' as [(zone, room, music or None)]: a room, and optionally the track (MUSIC<id>.DAT) it plays instead
    of its own, so a track no room plays by itself can be heard."""
    rooms = []
    for item in text.split(";"):
        where, _, music = item.partition("=")
        zone, room = (int(n) for n in where.split(","))
        rooms.append((zone, room, int(music) if music else None))
    return rooms


def play_audio_rooms(binary, card, out, rooms, settings, vsyncs):
    """The sound over a list of rooms: each room is a game of its own (a fresh launch at the card's save room: the sound
    driver and the music slots as a launch leaves them), `vsyncs` of it, with the room's track swapped in when the item
    names one; the mixes are recorded to out/audio-<n>.wav. `settings`: 'KEY VALUE' lines applied by RPC first."""
    os.environ.update(ROOD_BINARY=binary, ROOD_SYMBOLS=binary, ROOD_HEADLESS="egl", ROOD_RENDERER="vulkan", ROOD_ARCH="64", ROOD_TEST_SNAPSHOTS="0")
    own_shaders()
    sys.path[:0] = [str(ROOT / "pc/tools"), str(ROOT / "pc/tests")]
    cover(binary)
    from checkpoints import launch_at
    out = pathlib.Path(out)
    for n, (zone, room, music) in enumerate(rooms):
        g = launch_at("save_room", card=card, fast=True, log=out / f"audio-{n}.log", audio=f"wav:{out / f'audio-{n}.wav'}", extra_env={
            "ROOD_GI": os.environ.get("BUILD_COMPARE_GI", "0"), "ROOD_INTERPOLATE": "0", "ROOD_WINDOW": "960x720", "ROOD_LIGHTS": str(out / "lights"), "ROOD_PREFABS": str(out / "prefabs"),
            "ROOD_PLUGINS_SHIPPED": frozen_plugins(out)})
        try:
            if settings:
                g.call("settings", apply=list(settings))
            def visit(zone, room, record):
                g.call("room_goto", hold=True, zone=zone, room=room, enemies=True, scripts=False)
                for _ in range(80):
                    g.run(20)
                    if g.call("room_goto", action="status")["phase"] in (0, 4):
                        break
                g.run(record)
            if music is not None:
                # The zone's own track is loaded from the disc by its id: for this game that id's file is the wanted track's, after a
                # visit to a room of another track (an id already playing is not loaded again).
                track = int(g.value(f"vs_field_zoneMusicIds[{zone}]"))
                visit(*((15, 0) if zone != 15 else (48, 3)), 60)
                from rood_rpc import RpcError
                files = "_musicAssets"  # (a build before the asset ids names its table _musicLBAs)
                try:
                    g.value(f"{files}[0]")
                except RpcError:
                    files = "_musicLBAs"
                for table in (files, "_musicFileSizes"):
                    g.store(f"{table}[{track}]", int(g.value(f"{table}[{music}]")))
            visit(zone, room, vsyncs)
        finally:
            g.close()
    print("RESULT")


def run_audio_rooms(lane, args, settings=()):
    binary = getattr(args, lane)
    with tempfile.TemporaryDirectory(prefix="build-compare-", dir=ROOT / "pc/build") as out:
        command = [sys.executable, __file__, "--play-audio-rooms", args.audio_rooms, binary, "--card", args.card, "--out", out, "--audio-vsyncs", str(args.audio_vsyncs)]
        for line in settings:
            command += ["--audio-setting", line]
        done = subprocess.run(command, capture_output=True, text=True, env=lane_env(lane, args, out))
        wavs = [pathlib.Path(out) / f"audio-{n}.wav" for n in range(len(parse_audio_rooms(args.audio_rooms)))]
        if "RESULT" not in done.stdout or not all(w.exists() for w in wavs):
            sys.exit(f"build_compare: {binary} did not finish the sound run:\n{done.stderr[-1500:]}")
        if args.keep_audio:  # one wav per room, local only
            keep = pathlib.Path(args.keep_audio)
            keep.mkdir(parents=True, exist_ok=True)
            for n, w in enumerate(wavs):
                (keep / f"{pathlib.Path(binary).name}{'-' + '-'.join(s.replace(' ', '=') for s in settings) if settings else ''}-room{n}.wav").write_bytes(w.read_bytes())
        return b"".join(w.read_bytes()[44:] for w in wavs)  # the samples (the 44-byte header's length is only updated once a second)


def compare_audio_rooms(args):
    """The audio lane over rooms: OLD, OLD again (the control, with --control) and NEW (with the --audio-setting lines applied),
    each room's recorded mix byte for byte. 0 when NEW's recording is OLD's."""
    first = run_audio_rooms("old", args)
    control, new = control_run(args, first, lambda: run_audio_rooms("old", args)), run_audio_rooms("new", args, args.audio_setting)
    noise, changed = first_difference(first, control), first_difference(first, new)
    seconds = lambda i: i // 4 / 44100
    print(f"audio rooms {args.audio_rooms}: control {('identical' if noise is None else f'differs from {seconds(noise):.2f} s') if args.control else 'skipped'}; "
          f"old {len(first)} bytes ({seconds(len(first)):.1f} s), new {len(new)}; " + ("identical" if changed is None else f"first differs at {seconds(changed):.2f} s"))
    if noise is not None:
        print("build_compare: the control's audio differs, so the audio proves nothing")
        return 2
    return 0 if changed is None else 1


def first_difference(a, b):
    """The first differing byte of two recordings (None when equal), found in blocks."""
    n, step = min(len(a), len(b)), 1 << 16
    for i in range(0, n, step):
        if a[i:min(i + step, n)] != b[i:min(i + step, n)]:
            j = next(k for k in range(i, min(i + step, n)) if a[k] != b[k])
            return j
    return None if len(a) == len(b) else n


def compare_audio(args):
    """Old, old again (the control) and new: 0 when the new recording is the old one, byte for byte."""
    first = run_audio("old", args)
    control, new = control_run(args, first, lambda: run_audio("old", args)), run_audio("new", args)
    noise, changed = first_difference(first, control), first_difference(first, new)
    seconds = lambda i: i // 4 / 44100
    print(f"audio: control {('identical' if noise is None else f'differs from {seconds(noise):.2f} s') if args.control else 'skipped'}; "
          f"old {len(first)} bytes, new {len(new)}; " + ("identical" if changed is None else f"first differs at {seconds(changed):.2f} s"))
    if noise is not None:
        print("build_compare: the control's audio differs, so the audio proves nothing")
        return 2
    return 0 if changed is None else 1


def main():
    sys.path.insert(0, str(ROOT / "pc/tests"))
    from test_saves import default_save  # noqa: E402
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("old")
    parser.add_argument("new", nargs="?", default=str(ROOT / "pc/build/boot64/rood_battle_probe"))
    parser.add_argument("--old-plugins", metavar="DIR", help="OLD's shipped plugins (default: discover beside OLD or in its checkout)")
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--seconds", type=int, default=30)
    parser.add_argument("--present", action="store_true", help="the comparison is of the presented picture (RPC present_dump: what the player sees) and no RPC screenshot is taken (a screenshot reads the display back and bakes the text overlay where a stale area is read, which changes what is shown). Fight, rooms, --menus")
    parser.add_argument("--vram-stream", action="store_true", help="--menus: each sampled frame also carries the VRAM stream's running digest (RPC vram_stream; both builds need it)")
    parser.add_argument("--casts", nargs="?", const="spells", help="the wider lane: cast every spell (spells[,arts])")
    parser.add_argument("--cast-limit", type=int, default=0, help="--casts: stop after this many actions")
    parser.add_argument("--play", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--play-casts", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--play-states", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--states", action="store_true", help="the state lane, the routine gate: fight (and --rooms) and the menu routes (--menus, default all) with the null renderer, compared as the game's state, the memory hashes and the drawing stream; no pictures")
    parser.add_argument("--play-audio", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--play-audio-rooms", metavar="ROOMS", help=argparse.SUPPRESS)
    parser.add_argument("--audio-rooms", metavar="'zone,room[=music];...'", help="only the sound lane, over these rooms (=music: the id of MUSIC<id>.DAT the zone plays there): each room's recorded mix, old against new, byte for byte")
    parser.add_argument("--audio-vsyncs", type=int, default=900, help="--audio-rooms: vsyncs recorded in each room")
    parser.add_argument("--audio-setting", action="append", default=[], metavar="'KEY VALUE'", help="--audio-rooms: a settings line applied to NEW only, by RPC (sound_autopan_quirk 0)")
    parser.add_argument("--keep-audio", metavar="DIR", help="--audio-rooms: keep each recording as a wav in DIR (local only: game audio is never committed)")
    parser.add_argument("--audio", choices=["on", "off"], default="on", help="the sound lane after the fight: the room's recorded mix, old, old again and new, byte for byte")
    parser.add_argument("--menus", nargs="?", const="ending,menuf", help="the menus' lane: the routes to play (see the top of this file)")
    parser.add_argument("--menu-sample", type=int, default=MENU_SAMPLE, help="--menus: vsyncs between display hashes")
    parser.add_argument("--claims", choices=["on", "off"], default="on", help="--menus: rood.classic's claims on or off")
    parser.add_argument("--new-env", action="append", default=[], metavar="KEY=VALUE", help="the fight and --menus: set in NEW's game")
    parser.add_argument("--env", action="append", default=[], help=argparse.SUPPRESS)
    parser.add_argument("--renderer", choices=["vulkan", "null"], default="vulkan", help="--menus: null draws no pixels (no GPU, no CPU rasterizer): the sample is the drawing stream's chain, the items the game made; no ui_text")
    parser.add_argument("--setting", action="append", default=[], metavar="'KEY VALUE'", help="--menus: a settings.cfg line (ui_text original)")
    parser.add_argument("--interp", type=int, default=0, choices=range(0, 9), metavar="N", help="frame interpolation on, N images presented per vsync (1 to 8), and the presented pictures compared (implies --present): the interpolated frames the replay draws, which the default lanes (interpolation off) never show. Fight, rooms, --menus")
    parser.add_argument("--aspect", choices=["4:3", "16:9"], default="4:3", help="--menus: the display's aspect")
    parser.add_argument("--stream", action="store_true", help="also compare every vsync's drawing digest (RPC stream: the words the walk draws, native marker draws, environments); fight, --rooms and --menus lanes. OLD must have the RPC")
    parser.add_argument("--control", action="store_true", help="also run OLD against OLD again (the control): for when a lane differs and flakiness is suspected; off, each lane runs OLD and NEW once")
    parser.add_argument("--scale", type=int, default=1, choices=range(1, 9), metavar="N", help="the internal resolution multiple every lane renders at (ROOD_SCALE; default 1; ROOD_SCALE in the environment wins; not applied when BUILD_COMPARE_GI is on: the path tracer's lanes keep the game's default)")
    parser.add_argument("--rooms", help="the fight in each of these rooms, zone,room;zone,room")
    parser.add_argument("--play-menus", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--out", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if os.environ.get("BUILD_COMPARE_GI", "0") == "0":  # (the GI / lighting replay lanes keep the game's own resolution)
        os.environ.setdefault("ROOD_SCALE", str(args.scale))
    if args.stream:
        os.environ["BUILD_COMPARE_STREAM"] = "1"
        global STREAM
        STREAM = True
    if args.vram_stream:
        os.environ["BUILD_COMPARE_VRAM_STREAM"] = "1"
    if args.interp:
        os.environ["BUILD_COMPARE_INTERP"] = str(args.interp)
        global INTERP
        INTERP = args.interp
        args.present = True
    if args.present:
        global PRESENT
        os.environ["BUILD_COMPARE_PRESENT"] = "1"
        PRESENT = True
    if args.play:
        return play(args.old, args.seconds, args.card, args.out)
    if args.play_states:
        return play_states(args.old, args.seconds, args.card, args.out)
    if args.states:
        return compare_state_lane(args)
    if args.play_audio:
        return play_audio(args.old, args.card, args.out)
    if args.play_audio_rooms:
        return play_audio_rooms(args.old, args.card, args.out, parse_audio_rooms(args.play_audio_rooms), args.audio_setting, args.audio_vsyncs)
    if args.audio_rooms:
        return compare_audio_rooms(args)
    if args.play_casts:
        return play_casts(args.old, args.card, args.out, args.casts, args.cast_limit)
    if args.play_menus:
        return play_menus(args.old, args.card, args.out, args.menus.split(","), args.menu_sample, args.claims, args.aspect, args.env, args.renderer, args.setting)
    if args.rooms:
        return compare_rooms(args)
    if args.menus:
        return compare_menus(args)
    if args.casts:
        return compare_casts(args)
    first = run("old", args)
    control, new = control_run(args, first, lambda: run("old", args)), run("new", args, new_env(args))
    noise, changed = differing(first, control), differing(first, new)
    stream = stream_verdict("fight", first.get("stream"), control.get("stream"), new.get("stream")) if STREAM else 0
    if stream == 2:
        return 2
    print(f"control (old against old): {len(noise)} of {len(first['frames'])} frames differ" if args.control else "control (old against old): skipped (--control)")
    print(f"render thread [mode, active] (old, new): {first.get('render_thread')}, {new.get('render_thread')}")
    print(f"old against new: {len(changed)} of {len(first['frames'])} frames differ{f' (first at {changed[0] / 4:.2f} s)' if changed else ''}")
    print(f"casts: old {len(first['casts'])}, new {len(new['casts'])}; the same: {first['casts'] == new['casts']}")
    print(f"drops: old {len(first['drops'])}, new {len(new['drops'])}; the same: {first['drops'] == new['drops']}; control the same: {first['drops'] == control['drops']}")
    state_noise = compare_states(first, control)
    state_changed = compare_states(first, new)
    if state_noise is not None:
        print("build_compare: the control's states differ, so the states prove nothing")
        return 2
    if noise or first["drops"] != control["drops"] or first["casts"] != control["casts"]:
        print("build_compare: the control differs, so this proves nothing")
        return 2
    if not first["casts"]:
        print("build_compare: no enemy cast in this run: extend --seconds")
        return 2
    if not first["drops"]:
        print("build_compare: no enemy dropped anything")
        return 2
    verdict = 0 if not stream and not changed and first["casts"] == new["casts"] and first["drops"] == new["drops"] and state_changed is None else 1
    if args.audio == "on":
        sound = compare_audio(args)
        verdict = verdict or sound
    return verdict


if __name__ == "__main__":
    sys.exit(main())
