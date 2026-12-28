#!/usr/bin/env python3
"""The actors' texture slots as enemies come and go (T5 A7-3: parse_shp.zig, vs_content_releaseActorModel.zig, native_model.c
pc_nm_actor_slots_find): a texture goes only where every slot it takes is free, and the slot-20 fallback's page and image stay
while any actor still shares them. Both were faults of the original (a texture drawn over another's); here each would be a load
into a place an image still holds.

    python3 pc/tests/texture_slots_smoke.py [--card CARD] [--out DIR]

From the save room, the Wine Cellar (zone 9 room 18) by RPC room_goto with no enemies or scripts; enemies spawned passive by RPC
spawn_enemy and removed by its {action: "remove"} (the game's vs_actors_removeActorAtSlot). The bestiary entries are chosen by
their texture's slot count, read from the disc (model_ids_smoke.py's reading of a ZUD's SHP; one-part enemies with a texture of
their own).

- the 2-slot search: 1-slot enemies A and B in slots s (even) and s + 1, A removed, a 2-slot enemy C spawned: C does not take s
  (B still holds s + 1)
- the slot-20 fallback: slots 4-11 filled (3- or 4-slot enemies where a group of four is free, 1-slot ones in the gaps), enemy X spawned twice (the second shares the first's
  slot 20), one X removed, another 3- or 4-slot enemy Y spawned: Y does not take slot 20 (page 31 is still the other X's)

- the shared sheets over slot 20 (menus-free, menus-reserved, menus-full): slots 4-11 filled, enemy X spawned onto slot 20 (page 31,
  under the help's and the card screens' homes), the Quick Manual opened at a topic's page and closed, Data's LOAD list opened and closed
  (SAVE is taken at save points only; the same sheet). Of the lent pages only 0x19 can take it while the menus are up (0x1A-0x1C the
  main menu reserves; 0x1D-0x1F lie under the help's homes). menus-free: X's image moves there and its slot record's page word with it,
  the page reserved while it is there, its texels unchanged throughout; no second move; X removed, its slot names page 31 again and no
  lent page stays reserved; another X loaded into slot 20 holds the texels of the first; a save state after the move resumed in a new
  process and X released there (nothing left); a rewind to before the move (slot, image and reservations agree again). With page 0x19
  held (menus-reserved, two Xs sharing slot 20) or every lent page (menus-full), the sheet is placed and X's image gives its place up,
  marked "<name>.lost" (the original's result: the sheet's texels where X's were; one log line); the mark stays while an X holds the
  slot and goes with the last; menus-full: a rewind to before the mark brings the image back.
- Game Over with an enemy on slot 20 (game_over): the Game Over screen comes up with no image fault.

In each: every enemy spawned is parsed, the enemies that stay keep their texels (their image's words unchanged), the new
enemy's image holds its own texels (the words of the same enemy spawned alone), the model and weapon images are the slots in
use both ways (model_slots.py), right after each removal too (before the next load), and the game goes on with no image fault. Skips without the card or the disc image."""
import argparse
import os
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from analog_common import Checks, field_game, prepare, warp  # noqa: E402
import model_ids_smoke as models  # noqa: E402
from model_ids_smoke import u32  # noqa: E402  (a file's little-endian word)
import model_slots  # noqa: E402
from test_saves import default_save  # noqa: E402

ROOM = (9, 18)


def texture_slot_counts(table):
    """{entry: slots its texture takes} for the one-part entries whose SHP has a texture of its own."""
    disc = models.Disc(models.disc_image())
    counts = {}
    for e in table:
        if not e.get("ok") or e.get("two_part"):
            continue
        zud = disc.read(e["zud"])
        shp = zud[u32(zud, 8):u32(zud, 8) + u32(zud, 12)]
        block = 0xF8 + u32(shp, 0xF4)
        block += 8 + u32(shp, block + 4)
        if u32(shp, block) == 4:  # (a texture shared with a character)
            continue
        width, height = shp[block + 5] * 2, shp[block + 6] * 2
        counts[e["entry"]] = 8 if width == 0x100 else height // 64
    return counts


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    parser.add_argument("--cases", default="pair,twenty,menus-reserved,game_over,menus-full,menus-free",
                        help="the cases to run: pair (the 2-slot search), twenty (the slot-20 fallback), menus-full, menus-reserved, menus-free "
                             "(the shared sheets over slot 20), game_over")
    args = parser.parse_args()
    cases = set(args.cases.split(","))
    if not models.disc_image():
        print("SKIP: no disc image")
        return 0
    ready = prepare(args.card, args.out, "texture_slots")
    if not ready:
        return 0
    out, card = ready
    check = Checks()
    game = field_game(out, card)
    log = out / "game.log"
    try:
        def val(path):
            return game.value(path)

        def record(slot):
            r = f"vs_actors_actorRecords[{slot}]"
            if not val(r):
                return None
            return {"texture": val(r + "->textureSlot"), "count": val(r + "->instance.textureSlotCountMinusOne") + 1,
                    "parsed": val(r + "->instance.isParsed"), "model": val(r + "->modelId")}

        def refs():
            return [val(f"vs_render_legacyActorTextureSlots[{i}].refCount") for i in range(24)]

        def image_of(slot):
            """The placed image at the actor's texture slot: (name, entry) or (None, None)."""
            r = record(slot)
            live, _, _ = model_slots.mismatches(game)
            slots = model_slots.records(game)["model"]
            if not r or r["texture"] >= 24:
                return None, None
            at = model_slots.slot_origin("model", r["texture"], slots[r["texture"]][1])
            for name, e in live.items():
                if name.startswith("model.") and not name.endswith(".lost") and (e["x"], e["y"]) == at:
                    return name, e
            return None, None

        def words(e):
            reply = game.call("texmem", x=e["x"], y=e["y"], w=e["w"], h=e["h"])
            return reply.get("words") or reply.get("hex")

        def spawn(entry):
            # (the RPC's own choice is slots 2-9; the room's benched enemies may hold them: then the first free of 10-15)
            free = [s for s in range(2, 16) if not val(f"vs_battle_actors[{s}]") and not val(f"vs_actors_actorRecords[{s}]")]
            if not free:
                return None
            game.call("spawn_enemy", entry=entry, passive=True, slot=free[0])
            for _ in range(60):
                game.run(2)
                st = game.call("spawn_enemy", action="status")
                if st["phase"] == 0:
                    return st["slot"] if st["message"].startswith("spawned") else None
            return None

        def remove(slot, case):
            """The actor removed; then, before any other load, the images and the slots in use match both ways (a release that
            left its image would show here, whether or not a later load would have collided with it)."""
            game.call("spawn_enemy", action="remove", slot=slot)
            gone = False
            for _ in range(30):
                game.run(2)
                if not val(f"vs_actors_actorRecords[{slot}]"):
                    gone = True
                    break
            _, leaked, bare = model_slots.mismatches(game)
            check(not leaked and not bare, f"{case}: after the removal, the images are the slots in use, both ways (at no used slot: {leaked}; "
                                           f"used slots in no image: {bare})")
            return gone

        def healthy(case, spawned):
            _, leaked, bare = model_slots.mismatches(game)
            check(not leaked and not bare, f"{case}: the model and weapon images are the slots in use, both ways (at no used slot: {leaked}; "
                                           f"used slots in no image: {bare})")
            unparsed = [s for s in spawned if not (record(s) or {}).get("parsed")]
            check(not unparsed, f"{case}: every enemy spawned is parsed (not: {unparsed})")
            faults = [line for line in log.read_text(errors="replace").splitlines() if line.startswith("image:")]
            check(not faults and game.status().get("vsync", 0) > 0, f"{case}: the game goes on, no image fault ({faults[:3]})")

        def shot(name):
            if args.out:
                game.run(20)
                game.screenshot(str(out / f"{name}.png"))

        def alone(entry):
            """The words of the enemy's image when it is spawned into the marked room alone."""
            game.rewind()
            slot = spawn(entry)
            shot(f"alone-{entry}")
            name, e = image_of(slot) if slot else (None, None)
            return words(e) if e else None

        launches = [0]

        def relaunch():
            """A new process at the room, marked (a case that moved the mark leaves the room's no more)."""
            nonlocal game
            game.close()
            launches[0] += 1
            log.rename(out / f"game-{launches[0]}.log")
            game = field_game(out, card)
            check(warp(game, *ROOM), f"the scene again (process {launches[0] + 1})")
            game.mark()

        def fill():
            """From the marked room: slots 4-11 filled (a 3- or 4-slot enemy where a whole group of four is free, 1-slot enemies in the
            gaps). (the enemies spawned, the 3- and 4-slot entries not used)"""
            game.rewind()
            spawned = []
            pool, small = list(big), list(one)
            for _ in range(8):
                counted = refs()
                if all(counted[4:12]):
                    break
                group = any(not any(counted[g:g + 4]) for g in (4, 8))
                entry = pool.pop(0) if group and pool else small.pop(0) if small else None
                if entry is None:
                    break
                slot = spawn(entry)
                if slot is not None:
                    spawned.append(slot)
            check(all(refs()[4:12]), f"slots 4-11 filled ({refs()})")
            return spawned, pool

        def twenty():
            _twenty(game, check, val, record, refs, spawn, remove, healthy, shot, image_of, words, alone, fill, names)

        LENT = range(0x19, 0x1F)  # (0x1F is page 31: slot 20's own, reserved while the slot is used)

        def reservations():
            return [val(f"vs_render_legacyTexturePageReservations[{p}]") for p in LENT]

        def page_of(tpage):
            return (tpage & 15) + 16 * ((tpage >> 4) & 1)

        def slot20_page():
            return page_of(val("vs_render_legacyActorTextureSlots[20].tpage"))

        def lost_lines():
            return [line for line in log.read_text(errors="replace").splitlines() if line.startswith("[image] no free lent page")]

        def settle_retired():
            game.run(10)  # (a retired page is free again after the game's retirement frames)

        def menus(variant):
            """The shared sheets over slot 20 (see the module's notes). variant: free, reserved (page 0x19 held), full (every lent
            page held)."""
            case = f"menus-{variant}"
            lost = variant != "free"  # (page 0x19 the only lent page free while the menus are up: see the module's notes)
            spawned, pool = fill()
            x_entry = pool[0] if pool else None
            x = spawn(x_entry) if x_entry is not None else None
            r = record(x) if x else None
            check(r is not None and r["texture"] == 20, f"{case}: {names.get(x_entry)} spawned onto slot 20 ({r}; counts {refs()})")
            if r is None or r["texture"] != 20:
                return
            spawned.append(x)
            # (reserved: a second X shares slot 20 and follows the move with the first)
            x2 = spawn(x_entry) if variant == "reserved" else None
            if variant == "reserved":
                check(x2 is not None and record(x2)["texture"] == 20 and refs()[20] == 2, f"{case}: a second {names[x_entry]} shares slot 20 ({refs()})")
                if x2:
                    spawned.append(x2)
            held_by_test = {"full": list(LENT), "reserved": [0x19], "free": []}[variant]
            for page in held_by_test:
                if not val(f"vs_render_legacyTexturePageReservations[{page}]"):
                    game.store(f"vs_render_legacyTexturePageReservations[{page}]", 6)
            before = reservations()
            x_name, x_image = image_of(x)
            x_words = words(x_image) if x_image else None
            check(x_words is not None and slot20_page() == 31, f"{case}: {names[x_entry]}'s image on page 31 ({x_name})")
            marked = list(spawned)
            if variant in ("free", "full"):
                game.mark()
            lost_before = len(lost_lines())

            # the Quick Manual at a topic's page: the help's sheets placed over page 31, frame by frame to the move
            from classic_parity import manual_open, manual_wait, menu_close, MANUAL_PAGE, data_files_open, data_files_leave, DATA_LOAD
            manual_open(game)
            game.press("circle", vsyncs=2, settle=2)
            manual_wait(game, MANUAL_PAGE)
            page = slot20_page()
            now_name, now = image_of(x)
            if lost:
                marks = [e for n, e in model_slots.mismatches(game)[0].items() if n.endswith(".lost")]
                check(page == 31 and now is None and len(marks) == 1 and len(lost_lines()) == lost_before + 1,
                      f"{case}: no lent page free: the help's sheet placed, {names[x_entry]}'s image given up and marked ({[e['name'] for e in marks]}), "
                      f"its slot on page 31 ({page}), one log line ({lost_lines()[lost_before:]})")
            else:
                # (the main menu reserves 0x1A-0x1C as it opens: the move takes a lent page free then, not one the test holds)
                check(page in LENT and page not in held_by_test and reservations()[page - 0x19] == 4 and now is not None and words(now) == x_words,
                      f"{case}: {names[x_entry]}'s image moved to a free lent page with its slot ({page}; the test holds {held_by_test}), the page "
                      f"reserved ({reservations()}), its texels unchanged ({now_name} at {now and (now['x'], now['y'])})")
            healthy(f"{case}: the manual open", spawned)
            menu_close(game)
            shot(f"{case}-after-manual")
            if not lost:
                now_name, now = image_of(x)
                check(now is not None and words(now) == x_words and slot20_page() == page, f"{case}: after the manual, {names[x_entry]} keeps its texels")

            if variant == "full":
                # (the test's hold on the lent pages let go: the card screens reserve three of them for their own)
                for page in held_by_test:
                    game.store(f"vs_render_legacyTexturePageReservations[{page}]", 0)
                before = reservations()
            # Data's LOAD list (the card screens' sheet over page 31; SAVE is taken at save points only): no second move
            moved = reservations()
            data_files_open(game, DATA_LOAD)
            healthy(f"{case}: the load screen open", spawned)
            data_files_leave(game)
            shot(f"{case}-after-save")
            now_name, now = image_of(x)
            if not lost:
                check(now is not None and words(now) == x_words and slot20_page() == page and reservations() == moved,
                      f"{case}: after the load screen, {names[x_entry]} keeps its texels and its page, no other lent page taken ({reservations()})")
            healthy(f"{case}: the menus closed", spawned)

            if variant == "free":
                snap = out / "menus-moved.snap"
                game.call("snapshot", action="save", path=str(snap))
                for _ in range(60):
                    if snap.exists() and snap.stat().st_size:
                        break
                    game.run(2)

            if x2:
                # the second X released: the first still holds the slot and its image's mark
                check(remove(x2, case), f"{case}: the second {names[x_entry]} removed")
                spawned.remove(x2)
                settle_retired()
                marks = [n for n in model_slots.mismatches(game)[0] if n.endswith(".lost")]
                check(len(marks) == 1 and slot20_page() == 31 and reservations() == moved,
                      f"{case}: the first {names[x_entry]} still holds slot 20 and its image's mark ({marks}; {reservations()})")

            # X released: its slot on page 31 again, no lent page left reserved
            check(remove(x, case), f"{case}: {names[x_entry]} removed")
            spawned.remove(x)
            settle_retired()
            check(slot20_page() == 31 and reservations() == before,
                  f"{case}: after the removal, slot 20 names page 31 ({slot20_page()}), no lent page left reserved ({reservations()}, before {before})")
            healthy(f"{case}: after the removal", spawned)

            # slot 20 again: the next model there has its own texels where its slot says
            again = spawn(x_entry)
            ra = record(again) if again else None
            a_name, a_image = image_of(again) if again else (None, None)
            check(ra is not None and ra["texture"] == 20 and a_image is not None and words(a_image) == x_words,
                  f"{case}: {names[x_entry]} loaded into slot 20 again holds the texels of the first ({ra}, {a_name})")
            if again:
                spawned.append(again)
            shot(f"{case}-loaded-again")
            healthy(f"{case}: slot 20 loaded again", spawned)

            if variant == "full":
                # the rewind to before the mark: the image back at page 31, no mark
                game.rewind()
                now_name, now = image_of(x)
                marks = [n for n in model_slots.mismatches(game)[0] if n.endswith(".lost")]
                check(slot20_page() == 31 and now is not None and words(now) == x_words and not marks,
                      f"menus-full: the rewind to before the mark: {names[x_entry]}'s image on page 31 again, no mark ({now_name}; {marks})")
                healthy("menus-full: the rewind", marked)
            if variant == "free":
                # the rewind to before the move: the slot, its image and the reservations agree again
                game.rewind()
                now_name, now = image_of(x)
                check(slot20_page() == 31 and now is not None and words(now) == x_words and reservations() == before,
                      f"menus-free: the rewind to before the move: slot 20 on page 31, {names[x_entry]}'s image there, reservations {reservations()}")
                healthy("menus-free: the rewind", marked)
                # the state saved after the move, resumed in a new process: X released there leaves nothing
                from rood_rpc import Game
                # (a socket of its own: the first game is still running on the runner's ROOD_RPC)
                resumed = Game.launch(snapshot=snap, fast=True, log=out / "game-resumed.log", extra_env={"ROOD_WINDOW": "960x720", "ROOD_GI": "0"},
                                      socket_path=f"/tmp/rood-texture-slots-resumed-{os.getpid()}.sock")
                try:
                    def rval(path):
                        return resumed.value(path)
                    resumed.run(10)
                    moved_page = page_of(rval("vs_render_legacyActorTextureSlots[20].tpage"))
                    resumed.call("spawn_enemy", action="remove", slot=x)
                    for _ in range(30):
                        resumed.run(2)
                        if not rval(f"vs_actors_actorRecords[{x}]"):
                            break
                    resumed.run(10)
                    left = [rval(f"vs_render_legacyTexturePageReservations[{p}]") for p in LENT]
                    _, leaked, bare = model_slots.mismatches(resumed)
                    check(moved_page == page and not rval(f"vs_actors_actorRecords[{x}]") and left == before and not leaked and not bare
                          and page_of(rval("vs_render_legacyActorTextureSlots[20].tpage")) == 31,
                          f"menus-free: resumed after the move (slot 20 on page {moved_page}), {names[x_entry]} released: nothing left "
                          f"(reservations {left}; leaked {leaked}; bare {bare})")
                finally:
                    resumed.close()

        def game_over():
            """Game Over with an enemy on slot 20: the screen up, no image fault."""
            spawned, pool = fill()
            x = spawn(pool[0]) if pool else None
            r = record(x) if x else None
            check(r is not None and r["texture"] == 20, f"game over: {names.get(pool[0]) if pool else None} spawned onto slot 20 ({r})")
            if r is None:
                return
            spawned.append(x)
            game.store("vs_battle_actors[0]->stats->currentHP", 0)
            over = False
            for _ in range(600):
                game.run(10)
                if val("vs_battle_submenuStates[7]") == 2:
                    over = True
                    break
            shot("game-over-slot20")
            faults = [line for line in log.read_text(errors="replace").splitlines() if line.startswith("image:")]
            gim = [e["name"] for e in game.call("images", allocations=True)["live"] if e["name"].startswith("gim.")]
            check(over and not faults, f"game over: the Game Over screen up with an enemy on slot 20, no image fault ({faults[:3]}; pictures {gim})")

        check(warp(game, *ROOM), f"the scene: zone {ROOM[0]} room {ROOM[1]}, no enemies")
        table = game.call("spawn_enemy", action="table")["table"]
        counts = texture_slot_counts(table)
        names = {e["entry"]: e["name"] for e in table}
        one = [e for e, n in counts.items() if n == 1]
        two = [e for e, n in counts.items() if n == 2]
        big = [e for e, n in counts.items() if n in (3, 4)]
        print(f"entries by texture slots: 1: {one}, 2: {two}, 3-4: {big}")
        check(len(one) >= 4 and two and len(big) >= 4, "the bestiary has the enemies the cases need")
        if check.failures:
            return check.finish("texture_slots_smoke")
        game.mark()
        print(f"slots counted in the room: {refs()}")

        # ---- the 2-slot search
        spawned, held, kept = [], {}, None
        for entry in (one if "pair" in cases else []):
            slot = spawn(entry)
            if slot is None:
                continue
            spawned.append(slot)
            held[record(slot)["texture"]] = (slot, entry)
            pairs = [s for s in held if s % 2 == 0 and s + 1 in held]
            if pairs:
                kept = pairs[0]
                break
        if "pair" in cases:
            check(kept is not None, f"2-slot search: 1-slot enemies in an even slot and the next ({ {s: names[e] for s, (_, e) in held.items()} })")
        if kept is not None:
            (a_slot, a_entry), (b_slot, b_entry) = held[kept], held[kept + 1]
            b_name, b_image = image_of(b_slot)
            b_words = words(b_image) if b_image else None
            check(remove(a_slot, "2-slot search"), f"2-slot search: {names[a_entry]} (texture slot {kept}) removed")
            spawned.remove(a_slot)
            c_entry = two[0]
            c_slot = spawn(c_entry)
            c = record(c_slot) if c_slot else None
            check(c is not None and c["texture"] not in (kept, kept + 1),
                  f"2-slot search: {names[c_entry]} spawned and does not take slot {kept}, {kept + 1} still {names[b_entry]}'s ({c}; counts {refs()})")
            if c_slot:
                spawned.append(c_slot)
            name, now = image_of(b_slot)
            check(b_words is not None and now is not None and words(now) == b_words, f"2-slot search: {names[b_entry]} keeps its texels ({b_name})")
            _, c_image = image_of(c_slot) if c_slot else (None, None)
            c_words = words(c_image) if c_image else None
            healthy("2-slot search", spawned)
            check(c_words is not None and c_words == alone(c_entry), f"2-slot search: {names[c_entry]}'s image holds its own texels")

        # ---- the slot-20 fallback
        ran = "pair" in cases
        if "twenty" in cases:
            twenty()
            ran = True
        if "menus-reserved" in cases:
            menus("reserved")
            ran = True
        if "game_over" in cases:
            game_over()
            ran = True
        for variant in ("full", "free"):  # (each moves the mark: a new process first)
            if f"menus-{variant}" in cases:
                if ran:
                    relaunch()
                menus(variant)
                ran = True
    finally:
        game.close()
    return check.finish("texture_slots_smoke")


def _twenty(game, check, val, record, refs, spawn, remove, healthy, shot, image_of, words, alone, fill, names):
    """The slot-20 fallback (see the module's notes)."""
    spawned, pool = fill()
    x_entry, y_entry = (pool + [None, None])[:2]
    x1 = spawn(x_entry) if x_entry is not None else None
    x2 = spawn(x_entry) if x1 else None
    r1, r2 = (record(x1) if x1 else None), (record(x2) if x2 else None)
    check(r1 and r2 and r1["texture"] == r2["texture"] == 20 and refs()[20] == 2,
          f"slot 20: {names.get(x_entry)} spawned twice, both on slot 20 ({r1}, {r2}; counts {refs()})")
    if r1 and r2 and y_entry is not None:
        spawned += [x1, x2]
        x_name, x_image = image_of(x2)
        x_words = words(x_image) if x_image else None
        check(remove(x1, "slot 20"), f"slot 20: one {names[x_entry]} removed")
        spawned.remove(x1)
        game.run(10)  # (a retired page is free again after the game's retirement frames)
        y_slot = spawn(y_entry)
        y = record(y_slot) if y_slot else None
        check(y is not None and y["texture"] != 20,
              f"slot 20: {names[y_entry]} spawned and does not take slot 20, still the other {names[x_entry]}'s ({y}; counts {refs()})")
        if y_slot:
            spawned.append(y_slot)
        shot(f"slot20-{y_entry}-beside-{x_entry}")
        name, now = image_of(x2)
        check(x_words is not None and now is not None and words(now) == x_words, f"slot 20: the other {names[x_entry]} keeps its texels ({x_name})")
        y_name, y_image = image_of(y_slot) if y_slot else (None, None)
        y_words = words(y_image) if y_image else None
        healthy("slot 20", spawned)
        # (no slot of its own left: the game's fallback shares slot 0's texture, holding no image of its own)
        if y and y["texture"] == 0 and y["count"] == 1 and y_image is not None and not y_name.startswith(f"model.{y['model']}."):
            print(f"slot 20: {names[y_entry]} took the game's last fallback, slot 0's texture ({y_name})")
            alone(y_entry)  # (its picture alone, beside the fallback's, with --out)
        else:
            check(y_words is not None and y_words == alone(y_entry), f"slot 20: {names[y_entry]}'s image holds its own texels")


if __name__ == "__main__":
    sys.exit(main())
