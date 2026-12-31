#!/usr/bin/env python3
"""What a room keeps across DATA > Save away from a save point (rood.save_rest) and title Continue. One case a kind.

    python3 pc/tests/room_state_smoke.py [--card pc/build/test-saves] [--cases a,b] [--out DIR]

  enemies  two rooms cleared, back in the first, saved there, Continue in a new process: no enemies in it, nor in the second
           on entering it. Negative controls: a third room, never entered, has its own; and the same save with its record of
           the rooms emptied brings the first room's back
  spawns   rooms where the last enemy's defeat sets a story flag that calls for other enemies on the next entry: cleared, saved
           there, Continue: nobody; out and back in: those the game spawns without a load. FIRST, which sets none, is empty both
           times. The negative control is the same save as version 2, from before the record: it loads, with the others there
  parts    a room whose script shows other parts of it once its enemies are dead, saved there, Continue: the same parts shown,
           the same cells solid, the same picture, no enemy. In BY_SCRIPT nothing sets them again, so the negative control, the
           same save with its record of the room emptied, shows the room as new; in BY_FLAG the room's script sets them by a story
           flag, and the emptied save shows what the recorded one does
  doors    shut, he cannot walk through one of a room's doors; opened, saved there, Continue: it stands open, its cell is free, the
           picture is the same, another door is shut and stops him, and he walks out through this one. The negative
           control: the record emptied, it is shut and he stays
  refused  Continue does not load a save that lists a part the room has not, a door less, or another room's parts
  limits   no room of the disc has more parts, inner doors or spawn lines than a save has places for (game_save.h); one with a
           line more, stored, cannot be saved in
"""
import argparse
import json
import math
import pathlib
import re
import struct
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from analog_common import Checks, prepare  # noqa: E402
from save_anywhere_smoke import CLEAR, Run, continue_newest, save_new  # noqa: E402
from save_safe_smoke import ASHLEY, CLOSED, Room, alive  # noqa: E402
from test_saves import default_save  # noqa: E402

FIRST, SECOND, UNSEEN = (53, 20), (53, 22), (53, 26)  # rooms with enemies that read ok once cleared

BY_SCRIPT, BY_FLAG = (55, 9), (24, 4)
DOORS, WEST, EAST = (53, 2), 2, 1     # its doors by index, all unlocked: WEST at tile (0, 2), EAST at (17, 3)
CALLED = (9, 9), (12, 1), (13, 14)    # cleared, they call for others
ELSEWHERE = (32, 19)
AT_WEST, BY_EAST = [1, 0, 2, 1], (16 * 128, 3 * 128 + 64)  # before WEST and facing it (room_goto); before EAST (x, z)
HIDDEN, TURNED_FROM = 0x100, 16  # a part's flag; where its angles are in its 64 bytes


def hostiles(g):
    return g.call("save_safe")["hostiles"]


def clear(g):
    """Every enemy defeated by the game's own rule (at 0 HP, as poison leaves one) and the loot taken; the answer then."""
    quiet = 0
    for step in range(400):
        g.store("vs_battle_actors[0]->stats->currentHP", g.value("vs_battle_actors[0]->stats->maxHP"))  # (he fights nobody here)
        s = g.call("save_safe")
        if s["hostiles"]:
            for i in range(1, 16):
                if alive(g, i):
                    g.store(f"vs_battle_actors[{i}]->stats->currentHP", 0)
        elif g.value("vs_battle_menuState.currentMenu") != CLOSED:
            g.press("square", vsyncs=3, settle=30)  # Take all
        elif s["code"] == "event":
            g.press("cross", vsyncs=3, settle=20)  # its message read
        elif s["code"] == "ok":
            quiet += 1
            if quiet == 10:
                return s
            g.run(20)
            continue
        quiet = 0
        g.run(10)
    return g.call("save_safe")


def case_enemies(r, check):
    g = r.field("enemies", True)
    room = Room(g)
    for where in (FIRST, SECOND):
        check(room.goto(where, enemies=True) and hostiles(g) > 0, f"{where}: {hostiles(g)} enemies")
        s = clear(g)
        check(s["ok"] and s["hostiles"] == 0, f"{where} cleared: {s}")
    check(room.goto(FIRST, enemies=True) and hostiles(g) == 0, f"back in {FIRST}: {hostiles(g)} enemies")
    save_new(r, g, "cleared", check)
    g = continue_newest(r, "cleared-continue", True)
    room = Room(g)
    st = g.state()
    check((st["zone"], st["room"]) == FIRST and hostiles(g) == 0, f"Continue in {FIRST}: {hostiles(g)} enemies")
    check(room.goto(SECOND, enemies=True) and hostiles(g) == 0, f"{SECOND} after it: {hostiles(g)} enemies")
    check(room.goto(UNSEEN, enemies=True) and hostiles(g) > 0, f"{UNSEEN}, never entered: {hostiles(g)} enemies")
    r.close()
    path = newest(r)
    doc = json.loads(path.read_text())
    for kept in doc["state"]["roomCache"]:
        for enemy in kept["actors"]:
            enemy["spawnSlot"] = 0
    path.write_text(json.dumps(doc))
    emptied(r)  # (its own room's lines keep them away as well)
    g = continue_newest(r, "forgotten-continue", True)
    check(one_of(g) == FIRST and hostiles(g) > 0, f"the save's records of the rooms emptied: {hostiles(g)} enemies in {one_of(g)}")


def room_look(g, out=None, name=None):
    """What the room shows and where he can walk: each part's flag and angles, each door, each cell's passability; its picture."""
    data = "vs_battle_roomData."
    parts = g.data(data + "geometrySection[1]", 64 * g.value(data + "geometrySection[0]"))
    doors = g.value(data + "header.sectionALen") // 20
    cells = g.data(data + "section3[0]", g.value(data + "header.section3Len"))
    if name:
        picture(g, out, name)
    return {"shown": [not struct.unpack_from("<I", parts, i)[0] & HIDDEN for i in range(0, len(parts), 64)],
            "angles": [tuple(a & 0xFFF for a in struct.unpack_from("<3i", parts, i + TURNED_FROM)) for i in range(0, len(parts), 64)],
            "doors": [g.value(f"{data}sectionA[{i}].interaction.door.isOpen") for i in range(doors)],
            "solid": [w >> 10 & 7 for w in struct.unpack(f"<{len(cells) // 4}I", cells)]}


def differing(a, b):
    return {k: [(i, x, y) for i, (x, y) in enumerate(zip(a[k], b[k])) if x != y][:6] for k in a if a[k] != b[k]}


def picture_apart(out, a, b):
    """The share of the picture (in %) that differs by more than 24 of 255."""
    x, y = (np.asarray(Image.open(out / f"{n}.png").convert("RGB"), dtype=np.int16) for n in (a, b))
    return 100 * float((np.abs(x - y).max(axis=2) > 24).mean())


def newest(r):
    return max((r.saves / "slot1").glob("*.json"), key=lambda p: p.stat().st_mtime_ns)


def emptied(r):
    """The newest save as one from before the room's record."""
    path = newest(r)
    doc = json.loads(path.read_text())
    doc["state"]["roomState"].update(parts=[], doors=[], spawns=[])
    path.write_text(json.dumps(doc))


def as_version_2(r):
    path = newest(r)
    doc = json.loads(path.read_text())
    doc["version"] = 2
    del doc["state"]["roomState"]
    path.write_text(json.dumps(doc))


def standing(g):
    """The room's enemies by their lines in its spawn table."""
    actors = (f"vs_battle_actors[{i}]" for i in range(1, 16))
    return sorted(g.value(a + "->roomSpawnIndex") for a in actors if g.value(a) and g.value(a + "->allegiance") & 7 == 4)


def out_and_back(t, room):
    """The enemies on the next entry, by a room that keeps this one's defeated remembered (the same area's) if there is one."""
    rooms = {(x["zone"], x["room"]): x for x in t.g.call("rooms")["rooms"]}
    near = [k for k, x in rooms.items() if k != room and k[0] == room[0] and x["scene"] == rooms[room]["scene"] and x["entries"]]
    t.goto(near[0] if near else ELSEWHERE)
    assert t.goto(room, enemies=True)
    return standing(t.g)


def recorded(state):
    """The save's record in room_look's terms."""
    kept = state["roomState"]
    return [bool(p["shown"]) for p in kept["parts"]], [d["open"] for d in kept["doors"]]


def loaded(r, name, before, check, same=True):
    """Continue from the newest save, against the room before it was saved: the same, or (a control) not."""
    g = continue_newest(r, name, True)
    g.run(60)
    after = room_look(g, r.out, name)
    s = g.call("save_safe")
    apart = differing(before[0], after)
    share = picture_apart(r.out, before[1], name)
    if same:
        check(not apart and share < 3, f"{name}: the parts, doors and cells as saved (differ: {apart}), the picture {share:.1f} % apart")
        check(s["ok"] and s["hostiles"] == 0, f"{name}: no enemy, and it can be saved again: {s}")
    return g, apart


def picture(g, out, name):
    """The room's picture. The field camera keeps its look-at height until he is 96 units off it (_clampPositionToZoneBounds), so it
    shows where he came from: it is put where it stands for a room entered at his height."""
    g.store("vs_view.camera.lookAt.vy", (g.value(ASHLEY + "position.vy") - 90) * 4096)
    g.run(120)
    g.present_screenshot(out / f"{name}.png")


def one_of(g):
    return g.state()["zone"], g.state()["room"]


def walk(t, to=None, heading=None, frames=240):
    """The stick held toward a point (x, z), until he is there, or toward a heading; the room he ends in."""
    g, room = t.g, one_of(t.g)
    for _ in range(frames // 4):
        x, z = (g.value(ASHLEY + "position.v" + a) for a in "xz")
        if to:
            if math.hypot(to[0] - x, to[1] - z) < 60:
                break
            heading = math.atan2(-(to[0] - x), -(to[1] - z)) * 4096 / (2 * math.pi)
        turn = math.radians(((heading - g.value("vs_battle_cameraCurrentSpherical.values.yaw")) % 4096) * 360 / 4096)
        g.call("input", vsyncs=4, left_stick=[math.sin(turn), -math.cos(turn)])
        g.run(4)
        if one_of(g) != room:
            break
    g.run(60)
    return one_of(g)


def case_spawns(r, check):
    for room in (*CALLED, FIRST):
        name = f"spawns-{room[0]}-{room[1]}"
        g = r.field(name, True)
        t = Room(g)
        check(t.goto(room, enemies=True) and hostiles(g) > 0, f"{name}: lines {standing(g)}")
        s = clear(g)
        check(s["ok"] and not standing(g), f"{name}: cleared, it can be saved: {s}")
        state, _ = save_new(r, g, name, check)
        lines = [e["standing"] for e in state["roomState"]["spawns"]]
        check(lines and not any(lines), f"{name}: the file's lines, all without their enemy: {lines}")
        own = out_and_back(t, room)
        check(bool(own) == (room in CALLED), f"{name}: the game's own next entry: lines {own}")
        r.close()
        g = continue_newest(r, f"{name}-continue", True)
        g.run(300)
        s = g.call("save_safe")
        check(one_of(g) == room and s["ok"] and not standing(g), f"{name}: Continue: lines {standing(g)}, {s}")
        again = out_and_back(Room(g), room)
        check(again == own, f"{name}: out and back in after it: lines {again}")
        r.close()
        as_version_2(r)
        g = continue_newest(r, f"{name}-version-2", True)
        check(one_of(g) == room and standing(g) == own, f"{name}: the save as version 2 loads, lines {standing(g)}")
        r.close()


def case_parts(r, check):
    for room, by_flag in ((BY_SCRIPT, False), (BY_FLAG, True)):
        name = f"parts-{room[0]}-{room[1]}"
        g = r.field(name, True)
        t = Room(g)
        check(t.goto(room, enemies=True) and hostiles(g) > 0, f"{name}: {hostiles(g)} enemies")
        new = room_look(g)
        s = clear(g)
        g.run(60)
        before = room_look(g, r.out, f"{name}-before"), f"{name}-before"
        changed = differing(new, before[0])
        check(s["ok"] and s["changes"] == ["parts"] and set(changed) == {"shown"}, f"{name}: cleared, it can be saved: {s}; its script changed {changed}")
        state, _ = save_new(r, g, name, check)
        check(recorded(state)[0] == before[0]["shown"], f"{name}: the file lists the {len(before[0]['shown'])} parts as they are")
        loaded(r, f"{name}-continue", before, check)
        r.close()
        emptied(r)
        _, apart = loaded(r, f"{name}-emptied", before, check, same=False)
        check(set(apart) == (set() if by_flag else {"shown"}), f"{name}: the record emptied: differs in {apart}, set again by {'a flag' if by_flag else 'nothing'}")
        r.close()


def case_doors(r, check):
    g = r.field("doors", True)
    t = Room(g)
    check(t.goto(DOORS, cell=AT_WEST), f"{DOORS}")
    west = g.value(ASHLEY + "facing")
    shut = room_look(g)
    check(shut["doors"] == [0, 0, 0] and walk(t, heading=west, frames=120) == DOORS, f"shut, he does not get through: {one_of(g)}")
    g.press("cross", vsyncs=8, settle=0)
    seen = t.codes(300)
    before = room_look(g, r.out, "doors-before"), "doors-before"
    changed = differing(shut, before[0])
    check("busy" in seen and seen[-1] == "ok" and before[0]["doors"] == [0, 0, 1] and set(changed) == {"angles", "doors", "solid"},
          f"opened: {seen}, changed {changed}")
    state, _ = save_new(r, g, "doors", check)
    check(recorded(state)[1] == [0, 0, 1], f"the file's doors: {state['roomState']['doors']}")
    g, _ = loaded(r, "doors-continue", before, check)
    t = Room(g)
    check(walk(t, to=BY_EAST, frames=900) == DOORS, "across the room")
    x = g.value(ASHLEY + "position.vx")
    check(walk(t, heading=3072, frames=120) == DOORS and x > 15 * 128, f"the door that was shut stops him (from x {x} to {g.value(ASHLEY + 'position.vx')})")
    walk(t, to=(1 * 128 + 64, 2 * 128 + 64), frames=900)
    out = walk(t, heading=west, frames=240)
    check(out != DOORS, f"through the one that was open: into {out}")
    r.close()
    emptied(r)
    g, apart = loaded(r, "doors-emptied", before, check, same=False)
    check(set(apart) == {"angles", "doors", "solid"} and walk(Room(g), heading=west, frames=240) == DOORS, f"the record emptied: shut again ({apart}), and he stays in {one_of(g)}")


def case_refused(r, check):
    g = r.field("refused", True)
    check(Room(g).goto(DOORS), f"{DOORS}")
    save_new(r, g, "refused", check)
    r.close()
    path = newest(r)
    good = path.read_text()
    others = {other: other.read_bytes() for other in path.parent.glob("*.json") if other != path}
    for other in others:  # (Continue would take the next one)
        other.unlink()

    def edited(change):
        doc = json.loads(good)
        change(doc["state"]["roomState"])
        return json.dumps(doc)

    for name, change in (("as-saved", lambda s: None),
                         ("part-more", lambda s: s["parts"].append({"part": len(s["parts"]), "shown": 1})),
                         ("door-less", lambda s: s["doors"].pop()),
                         ("other-room", lambda s: s.update(room=s["room"] + 1))):
        path.write_text(edited(change))
        g = continue_newest(r, f"refused-{name}", True)
        room = one_of(g) if g.value("vs_battle_execMode") == 1 else None
        r.close()
        said = [line.strip() for line in (r.out / f"refused-{name}.log").read_text(errors="replace").splitlines() if "[save] refused" in line]
        check((room == DOORS, bool(said)) == ((True, False) if name == "as-saved" else (False, True)), f"{name}: in {room}, {said[:1]}")
    path.unlink()
    for other, data in others.items():
        other.write_bytes(data)


def case_limits(r, check):
    limits = {n: int(v) for n, v in re.findall(r"PC_SAVE_ROOM_(\w+) = (\d+)", (ROOT / "pc/src/game_save.h").read_text())}
    g = r.field("limits", True)
    rooms = g.call("rooms")["rooms"]
    for key, limit in (("parts", "PARTS"), ("inner_doors", "DOORS"), ("spawns", "SPAWNS")):
        most = max(rooms, key=lambda room: room[key])
        check(0 < most[key] <= limits[limit], f"{key}: at most {most[key]} (zone {most['zone']} room {most['room']}) of {len(rooms)} rooms, places {limits[limit]}")
    check(Room(g).goto(CLEAR) and g.call("save_safe")["ok"], f"{CLEAR}: it can be saved")
    count = g.value("_zoneContext.mpdEnemyCount")
    g.store("_zoneContext.mpdEnemyCount", limits["SPAWNS"] + 1)
    s = g.call("save_safe")
    g.store("_zoneContext.mpdEnemyCount", count)
    check(not s["ok"] and s["code"] == "room_state", f"its spawn lines past the places: {s}")
    check(g.call("save_safe")["ok"], "and as they were: it can be again")


CASES = {name[5:]: f for name, f in list(globals().items()) if name.startswith("case_")}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--cases", help="comma-separated (default: all)")
    parser.add_argument("--out", help="output directory")
    args = parser.parse_args()
    ready = prepare(args.card, args.out, "room_state")
    if not ready:
        return 77
    out, card = ready
    check, r = Checks(), Run(card, out)
    for name in args.cases.split(",") if args.cases else CASES:
        try:
            CASES[name](r, lambda ok, message, name=name: check(ok, f"{name}: {message}"))
        finally:
            r.close()
    return check.finish("room_state_smoke")


if __name__ == "__main__":
    sys.exit(main())
