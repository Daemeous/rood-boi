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
- no slot left (unplaced): slots 4-11 filled and X twice on slot 20 (page 31 held), Y spawned: it holds no slot (its record names slot 0,
  the game's value) and its texture is an image of its own with no place (images {allocations}: unplaced), holding Y's texels (as Y
  spawned alone), drawn with by its record only. A second Y (a copy) is added to it; the first removed, the copy keeps it; the copy
  removed: nothing left and its strips free. Then the same record loads another enemy Z: Z's own texture, only Z's record. A rewind to
  before a Y's load leaves nothing of it, and Z loads into that record; the two-part enemy (kind 79, its second part referencing the
  first's texture) unplaced: both parts draw with it, both removed together (the owner's model first), then nothing; a texture of
  eight slots (that enemy) with slots 4-11 not whole and page 31 free: unplaced too, no slot counted; across a room change (a
  Y unplaced, the next room and back) nothing is left, and Z loads into the crowded room again with its own texture.

- the shared sheets over slot 20 (menus-free, menus-reserved, menus-full): slots 4-11 filled, enemy X spawned onto slot 20 (page 31,
  under the help's and the card screens' homes), the Quick Manual opened at a topic's page and closed, Data's LOAD list opened and
  closed (SAVE is taken at save points only; the same sheet). Of the lent pages only 0x19 can take it while the menus are up (0x1A-0x1C
  the main menu reserves; 0x1D-0x1F lie under the help's homes). menus-free: X's image moves there and its slot record's page word with
  it, the page reserved while it is there, its texels unchanged throughout; no second move; X removed, its slot names page 31 again and
  no lent page stays reserved; another X loaded into slot 20 holds the texels of the first; a save state after the move resumed in a new
  process and X released there (nothing left); a rewind to before the move (slot, image and reservations agree again). With page 0x19
  held (menus-reserved, two Xs sharing slot 20) or every lent page (menus-full), the sheet is placed and X's image is parked
  (the sheet's texels where X's were, as the original; X's kept by the host) and back at its place with its own texels once the
  menu has given its sheet up; with two Xs sharing the slot the first keeps it after the second's release; menus-full: a rewind to
  before the manual has nothing parked.
- A model whose texture does not load (failed-load; forced by RPC spawn_enemy {fail_texture}, as a file that does not decode would):
  a one-part enemy and a two-part one. Nothing of it is left (no record, actor, slot, image or queued load), the game goes on with
  no table refusal, and the same enemy spawned after loads whole.
- Game Over with an enemy on slot 20 (game_over): the Game Over screen comes up with no image fault.
- An actor mesh with no twin (twin-faults; processes of its own), forced by RPC images {twins, force}: "none" (as if no image held its
  texels) and "full" (as if every twin were taken). In a player's game (ROOD_TEST=0) the game goes on: each record's mesh is counted
  once per texture word and cause, not every frame, the first fault is said in the log, and Ashley is drawn from the texture space as
  before S2, the same picture as from his twins from the same mark. An enemy whose texture is unplaced (no slot left) drawn so shows
  slot 0's texels, which his page word names: a picture unlike his own. In a test run each stops the game, the fault named.
- Parked textures in chains (parks): slots 4-11 filled, two enemies' images one above the other in a page; a test's claim over both
  (pc_image_claim_from_models, as a GIM picture's load; no lent page can take an image of the first row) and its images placed there,
  the test's texels written: both parked. The claim's first part given up: that image back at its place with its own texels, the other
  still parked; the second part given up and claimed again before its retirement ran out (the same name: kept): still parked; a state
  saved and a mark set there; the claimer gone: back with its own texels; the rewind to the mark: parked again, and back after; the
  enemy released while parked: its kept texels go with it (the claimer's texels left where it was); the saved state resumed in a new
  process: parked there, and back with its own texels once the claimer is gone. Then the claim's hold (pc_image_claims): the first
  image's place claimed and an unrelated image's retirement run out before the claimer is placed: still parked, and the claimer placed
  at its claimed place; a state saved and a mark set in that window: the rewind to it and the state resumed in a new process place the
  claimer too; a claim whose claimer never comes, given up: back with its own texels.
- Texture moves while parked (moves; a process of its own, the opening): an actor's texture frame starts to move (a blink: its frames
  from ETM page 0x1C); its image's place claimed (the test's claim: parked) until the blink is over: given up, it comes back with the frame
  it shows when it is never parked (the run again from the mark, no claim), not the one it showed at the claim (the frame, overlay and
  scroll moves, and a script's patch, are made into the kept texels while parked: model_images.zig move).
  Then the ETM the frames come from (load_etm.zig): a placed image at its page; its page claimed (a test's claimer placed there, its
  texels written) from the vsync before the actor's next blink until the blink is over: the ETM parked, the actor's texture as in the
  same run with no claim (its frames from the ETM's kept texels); the claimer gone, the ETM back at its page with its own texels. A state
  saved there (parked, the blink to come) resumed in a new process: the same, there.
- An effect's package textures over the enemies' pages (effects-free, effects-full; game/battle/effect_images.zig). An effect's texture
  files load at page 24 + the file's slot: 25-27 for most, 25-30 for Bloody Sin (action 181, effect 128), 25-31 for effect 272. Enemies
  lie in slots 4-11 (pages 10-11) and the slot-20 fallback (page 31); slots 12-19 (pages 29-30) the game gives only to actor objects 1
  and 16 (parse_shp.zig), never to a room's enemy. So an effect meets an enemy's image where a shared sheet's claim lent it a page
  (25-30). Slots 4-11 filled and Death spawned onto slot 20. effects-free: Bloody Sin started by Death through the game's own entry for
  an actor's action (action_driver.c), its six images by name ("effect.128.<n>" at page 24 + n), every enemy's texels unchanged and slot
  20 on page 31 throughout and after, no lent page left reserved, and Triangle opens no menu while it runs (no shared sheet goes over an
  effect's pages in play). Then Death's image moved to lent page 0x19 by the Quick Manual (as menus-free), and effects started by Death
  the same way over it: a two-page effect (action 55, effect 2, pages 25-26, as the attack's hit effect, effect 1, the commonest):
  Death's image moves on with its slot, its texels unchanged throughout and after; Solid Shock (97, effect 44, pages 25-27) and Bloody
  Sin: the lent pages they leave lie under the shared images' homes, which a full-height image may not take, so Death's image is parked
  while the effect holds its place (the effect's texels there, as the original) and back with its own texels after it. effects-full:
  every lent page but 0x19 held by the test, the two-page effect: the same. After each effect every enemy, Death included, holds its own
  texels. A state saved while Solid Shock holds Death's place, resumed in a new process and the effect ended there: Death back with his
  own texels. Each effect's cues come from its carrier's sequence; with an enemy that does not carry it the effect waits for them at
  phase 5 (as in actor_action_smoke.py), so after 300 vsyncs the test ends it there as the last cue would leave it (every track started,
  the camera back on the action's), and the game's own end runs: the pages given back, the images freed after the retirement frames,
  nothing left. With --out, beside each effect's pictures the same vsyncs from the mark with no effect. Then the enemies are released:
  no lent page stays reserved.

In each: every enemy spawned is parsed, the enemies that stay keep their texels (their image's words unchanged), the new
enemy's image holds its own texels (the words of the same enemy spawned alone), the model and weapon images are the slots in
use both ways (model_slots.py), right after each removal too (before the next load), and the game goes on with no image fault and no
twin fault (images {twins} faults 0). Skips without the card or the disc image."""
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
BLOODY_SIN, SOLID_SHOCK, SMALL = 181, 97, 55  # (actions: effects 128, 44 and 2)
SMALL_IMAGES = {f"effect.2.{n}": 24 + n for n in range(1, 3)}  # (an effect of two pages, 25-26, as the attack's hit, effect 1)
BLOODY_SIN_IMAGES = {f"effect.128.{n}": 24 + n for n in range(1, 7)}  # (E128_<n>.FBT at page 24 + its slot, n)
SOLID_SHOCK_IMAGES = {f"effect.44.{n}": 24 + n for n in range(1, 4)}
BLOODY_SIN_PAGES, SOLID_SHOCK_PAGES = tuple(BLOODY_SIN_IMAGES.values()), tuple(SOLID_SHOCK_IMAGES.values())



def image_faults(log):
    """The image table's faults in a game's log ("image: ..."), and the twins' records the renderer refused (a twin made for one extent and
    copied at another: gpu_hw.c pc_hw_image)."""
    return [line for line in pathlib.Path(log).read_text(errors="replace").splitlines()
            if line.startswith("image:") or line.startswith("[gpu] a host image's record refused")]

def same_picture(a, b):
    """The box of the pixels that differ between two pictures (None: the same)."""
    from PIL import Image, ImageChops
    return ImageChops.difference(Image.open(a).convert("RGB"), Image.open(b).convert("RGB")).getbbox()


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
    parser.add_argument("--cases", default="pair,twenty,unplaced,menus-reserved,failed-load,game_over,menus-full,menus-free,twin-faults",
                        help="the cases to run: pair (the 2-slot search), twenty (the slot-20 fallback), unplaced (no slot left), menus-full, "
                             "menus-reserved, menus-free "
                             "(the shared sheets over slot 20), failed-load (a model whose texture does not load), game_over, twin-faults (an actor mesh with no twin, forced); parks, moves, effects-free, effects-full (parked textures in chains, an effect's "
                             "pages over an enemy's: run.py's texture_slots_effects_smoke)")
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
                if name.startswith("model.") and not e.get("parked") and (e["x"], e["y"]) == at:
                    return name, e
            return None, None

        def words(e):
            if e["w"] <= 0:  # (no place: none of its own)
                return None
            reply = game.call("texmem", x=e["x"], y=e["y"], w=e["w"], h=e["h"])
            return reply.get("words") or reply.get("hex")

        armed = set()  # (the armed entries: from the table, below)
        spawn_why = [""]

        def spawn(entry, order=None):
            # (an armed enemy in 2-9, the slots with weapon records (game/battle/weapon_records.zig); another in the first free of 10-15,
            # leaving 2-9 to the armed, else of 2-9, or of `order`)
            slots = range(2, 10) if entry in armed else order or [*range(10, 16), *range(2, 10)]
            # (spawn_why: why the last spawn gave no slot, for the checks that need one)
            free = [s for s in slots if not val(f"vs_battle_actors[{s}]") and not val(f"vs_actors_actorRecords[{s}]")]
            if not free:
                spawn_why[0] = f"no free record of {list(slots)} for entry {entry}"
                return None
            game.call("spawn_enemy", entry=entry, passive=True, slot=free[0])
            st = {}
            for _ in range(60):
                game.run(2)
                st = game.call("spawn_enemy", action="status")
                if st["phase"] == 0:
                    spawn_why[0] = "" if st["message"].startswith("spawned") else f"record {free[0]}: {st['message']}"
                    return st["slot"] if st["message"].startswith("spawned") else None
            spawn_why[0] = f"record {free[0]}: not done after 120 vsyncs ({st})"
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

        def table_refusals():
            """The game's table refusals so far ("[table] ...": an index past its table, boot_runtime.c pc_table_index_refused)."""
            return [line for line in log.read_text(errors="replace").splitlines() if line.startswith("[table]")]

        def healthy(case, spawned):
            _, leaked, bare = model_slots.mismatches(game)
            check(not leaked and not bare, f"{case}: the model and weapon images are the slots in use, both ways (at no used slot: {leaked}; "
                                           f"used slots in no image: {bare})")
            unparsed = [s for s in spawned if not (record(s) or {}).get("parsed")]
            check(not unparsed, f"{case}: every enemy spawned is parsed (not: {unparsed})")
            faults = image_faults(log)
            check(not faults and game.status().get("vsync", 0) > 0, f"{case}: the game goes on, no image fault ({faults[:3]})")
            twins = game.call("images", twins=True)
            check(twins.get("faults") == 0, f"{case}: every actor mesh drew from its twin (images {{twins}} faults {twins.get('faults')})")
            # (every texture the frames read had a layer or a palette slot: the pools hold the pages, the twins and a held frame's)
            stats = game.call("render_stats")
            check(stats.get("fills_refused") == 0, f"{case}: no texture fill refused, the pools full ({stats.get('fills_refused')}, "
                                                   f"unresolved {stats.get('tex_unresolved')})")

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

        def fill(rewind=True, order=None):
            """From the marked room (`rewind`; else from the room as it is): slots 4-11 filled (a 3- or 4-slot enemy where a whole group
            of four is free, 1-slot enemies in the gaps; in the first free records of `order`, spawn's). (the enemies spawned, the 3- and
            4-slot entries not used)"""
            if rewind:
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
                slot = spawn(entry, order)
                if slot is not None:
                    spawned.append(slot)
            check(all(refs()[4:12]), f"slots 4-11 filled ({refs()})")
            return spawned, pool

        def twenty():
            _twenty(game, check, val, record, refs, spawn, remove, healthy, shot, image_of, words, alone, fill, names)

        def unplaced():
            _unplaced(game, check, val, record, refs, spawn, remove, healthy, shot, fill, names, table)

        LENT = range(0x19, 0x1F)  # (0x1F is page 31: slot 20's own, reserved while the slot is used)

        def reservations():
            return [val(f"vs_render_legacyTexturePageReservations[{p}]") for p in LENT]

        def page_of(tpage):
            return (tpage & 15) + 16 * ((tpage >> 4) & 1)

        def slot20_page():
            return page_of(val("vs_render_legacyActorTextureSlots[20].tpage"))

        def parked():
            """The model images parked (their place claimed with no lent page free: their texels kept by the host)."""
            return [n for n, e in model_slots.mismatches(game)[0].items() if e.get("parked")]

        def settle_retired():
            game.run(10)  # (a retired page is free again after the game's retirement frames)

        def menus(variant):
            """The shared sheets over slot 20 (see the module's notes). variant: free, reserved (page 0x19 held), full (every lent
            page held)."""
            case = f"menus-{variant}"
            parks = variant != "free"  # (page 0x19 the only lent page free while the menus are up: see the module's notes)
            spawned, pool = fill()
            x_entry = pool[0] if pool else None
            x = spawn(x_entry) if x_entry is not None else None
            r = record(x) if x else None
            check(r is not None and r["texture"] == 20, f"{case}: {names.get(x_entry)} spawned onto slot 20 ({r}; counts {refs()}"
                                                         f"{'; ' + spawn_why[0] if r is None else ''})")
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

            # the Quick Manual at a topic's page: the help's sheets placed over page 31, frame by frame to the move
            from classic_parity import manual_open, manual_wait, menu_close, MANUAL_PAGE, data_files_open, data_files_leave, DATA_LOAD
            manual_open(game)
            game.press("circle", vsyncs=2, settle=2)
            manual_wait(game, MANUAL_PAGE)
            page = slot20_page()
            now_name, now = image_of(x)
            if parks:
                check(page == 31 and now is None and parked() == [x_name],
                      f"{case}: no lent page free: the help's sheet placed, {names[x_entry]}'s image parked ({parked()}), its slot on page 31 ({page})")
            else:
                # (the main menu reserves 0x1A-0x1C as it opens: the move takes a lent page free then, not one the test holds)
                check(page in LENT and page not in held_by_test and reservations()[page - 0x19] == 4 and now is not None and words(now) == x_words,
                      f"{case}: {names[x_entry]}'s image moved to a free lent page with its slot ({page}; the test holds {held_by_test}), the page "
                      f"reserved ({reservations()}), its texels unchanged ({now_name} at {now and (now['x'], now['y'])})")
            healthy(f"{case}: the manual open", spawned)
            menu_close(game)
            settle_retired()
            shot(f"{case}-after-manual")
            now_name, now = image_of(x)
            check(now is not None and words(now) == x_words and slot20_page() == page and not parked(),
                  f"{case}: after the manual, {names[x_entry]}'s image {'back at its place' if parks else 'kept'}, its own texels (page "
                  f"{slot20_page()}, {now_name}; parked {parked()})")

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
            settle_retired()
            shot(f"{case}-after-save")
            now_name, now = image_of(x)
            check(now is not None and words(now) == x_words and not parked(),
                  f"{case}: after the load screen, {names[x_entry]}'s image holds its own texels ({now_name}; parked {parked()})")
            if not parks:
                check(slot20_page() == page and reservations() == moved,
                      f"{case}: after the load screen, {names[x_entry]} keeps its page, no other lent page taken ({reservations()})")
            healthy(f"{case}: the menus closed", spawned)

            if variant == "free":
                snap = out / "menus-moved.snap"
                game.call("snapshot", action="save", path=str(snap))
                for _ in range(60):
                    if snap.exists() and snap.stat().st_size:
                        break
                    game.run(2)

            if x2:
                # the second X released: the first still holds the slot and its image, its own texels
                check(remove(x2, case), f"{case}: the second {names[x_entry]} removed")
                spawned.remove(x2)
                settle_retired()
                now_name, now = image_of(x)
                check(now is not None and words(now) == x_words and slot20_page() == 31 and reservations() == moved,
                      f"{case}: the first {names[x_entry]} still holds slot 20 and its image ({now_name}; {reservations()})")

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
                # the rewind to before the manual: the image on page 31, nothing parked
                game.rewind()
                now_name, now = image_of(x)
                check(slot20_page() == 31 and now is not None and words(now) == x_words and not parked(),
                      f"menus-full: the rewind to before the manual: {names[x_entry]}'s image on page 31, nothing parked ({now_name}; {parked()})")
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
            check(r is not None and r["texture"] == 20, f"game over: {names.get(pool[0]) if pool else None} spawned onto slot 20 ({r}"
                                                         f"{'; ' + spawn_why[0] if r is None else ''})")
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
            faults = image_faults(log)
            gim = [e["name"] for e in game.call("images", allocations=True)["live"] if e["name"].startswith("gim.")]
            check(over and not faults, f"game over: the Game Over screen up with an enemy on slot 20, no image fault ({faults[:3]}; pictures {gim})")

        def twin_faults():
            """An actor mesh with no twin, forced (RPC images {twins, force}): "none" (as if no image held its texels) and "full" (as if
            every twin were taken). In a player's game (ROOD_TEST=0) the game goes on, each record's mesh counted once per texture and
            cause (not every frame), the fault said in the log, and Ashley drawn from the texture space as before S2: the same picture as
            from his twins, from the same mark. An enemy whose texture is unplaced (no slot left), drawn so, reads slot 0's page, which
            its page word names: another's texels, a picture unlike his own (the comparison's negative control).
            In a test run each stops the game (abort) with the fault named."""
            from checkpoints import launch_at
            causes = {"none": "no model's or weapon's image holds its texels", "full": "every twin is taken"}
            env = {"ROOD_WINDOW": "960x720", "ROOD_GI": "0"}

            def start(tag, test):
                g = launch_at("save_room", card=card, fast=True, log=out / f"game-twins-{tag}.log",
                              socket_path=f"/tmp/rood-texture-slots-twins-{tag}-{os.getpid()}.sock",
                              extra_env={**env, "ROOD_TEST": "1" if test else "0"})
                g.run(300)
                for _ in range(2):
                    g.press("cross", vsyncs=3, settle=30)
                check(warp(g, *ROOM), f"twin faults ({tag}): the scene")
                return g

            def faults(g):
                return g.call("images", twins=True)["faults"]

            g = start("player", False)
            try:
                g.mark()
                g.run(20)
                g.present_screenshot(out / "twins-from-twins.png")
                check(faults(g) == 0, "twin faults (player): none before any is forced")
                total = 0
                for force in ("none", "full"):
                    g.rewind()
                    g.call("images", twins=True, force=force)
                    g.run(20)
                    g.present_screenshot(out / f"twins-forced-{force}.png")
                    first = faults(g)
                    g.run(60)
                    later = faults(g)
                    check(first > total and later == first, f"twin faults (player, {force}): counted once per record, texture and cause, "
                                                            f"not every frame (before {total}, after 20 vsyncs {first}, 60 more {later})")
                    total = later
                    box = same_picture(out / "twins-from-twins.png", out / f"twins-forced-{force}.png")
                    check(box is None, f"twin faults (player, {force}): Ashley drawn from the texture space as from his twins (differing: {box})")
                    g.call("images", twins=True, force="off")
                g.run(30)
                check(faults(g) == total and g.status().get("vsync", 0) > 0, f"twin faults (player): forced off, no more counted and the "
                                                                             f"game goes on ({total})")
                # (the negative control: an unplaced texture drawn from the space is slot 0's. The crowd as in unplaced: slots 4-11
                # filled, X on slot 20 in record 12, then Y in record 10 finds no slot; the helpers drive this game meanwhile)
                nonlocal game
                outer, game = game, g
                try:
                    g.rewind()
                    _, pool = fill(False, [*range(2, 10), 15])
                    unarmed = [e for e in pool if e not in armed]
                    x = spawn(unarmed[0], [12]) if len(unarmed) > 1 else None
                    y = spawn(unarmed[1], [10]) if x == 12 else None
                finally:
                    game = outer
                unplaced = g.call("images", allocations=True)["unplaced"]
                check(y == 10 and len(unplaced) == 1, f"twin faults (player): an enemy spawned with no slot left, his texture unplaced "
                                                      f"({unarmed[:2]}, records {x}, {y}; {unplaced})")
                g.run(30)
                g.mark()
                g.run(20)
                g.present_screenshot(out / "twins-unplaced-from-twin.png")
                g.rewind()
                g.call("images", twins=True, force="none")
                g.run(20)
                g.present_screenshot(out / "twins-unplaced-forced.png")
                g.call("images", twins=True, force="off")
                check(faults(g) > total, f"twin faults (player): his meshes counted ({total} -> {faults(g)})")
                box = same_picture(out / "twins-unplaced-from-twin.png", out / "twins-unplaced-forced.png")
                check(box is not None, f"twin faults (player): the unplaced enemy drawn from the space shows slot 0's texels, not his own "
                                       f"(differing: {box})")
            finally:
                g.close()
            said = [line for line in image_faults(out / "game-twins-player.log") if "with no twin" in line]
            check(said and causes["none"] in said[0], f"twin faults (player): the first said in the log, by its cause ({said[:2]})")
            for force, cause in causes.items():
                g = start(f"test-{force}", True)
                died = None
                try:
                    g.call("images", twins=True, force=force)
                    for _ in range(10):
                        g.run(5)
                except Exception:
                    pass
                finally:
                    died = g.processes[0].poll() if g.processes else None
                    g.close()
                said = [line for line in image_faults(out / f"game-twins-test-{force}.log") if "with no twin" in line]
                check(died not in (None, 0) and said and cause in said[0],
                      f"twin faults (test run, {force}): the game stops at the fault, named ({died}; {said[:1]})")

        def failed_load():
            """A model whose texture does not load (forced: spawn_enemy {fail_texture}, as a file that does not decode would), from the
            marked room: a one-part enemy and a two-part one (its body's load fails). Nothing of it is left: no record, no actor, no
            slot counted, no image, nothing queued (the loads that built on it dropped: its sequences, its weapons or second part), and
            the game goes on with no table refusal (a record with no texture slot drawn or moved: slot 0xFF read in a 24-slot table).
            The same enemy spawned after loads whole: its own texture slot, parsed (a later load of the model copies nothing of the
            failed one)."""
            case = "failed load"
            game.rewind()
            parted = next((e["entry"] for e in table if e.get("ok") and e.get("two_part")), None)
            check(parted is not None, f"{case}: the bestiary has a two-part enemy")
            images = lambda: sorted(n for n in model_slots.mismatches(game)[0])  # noqa: E731
            for entry in [one[0]] + ([parted] if parted is not None else []):
                two_part = entry == parted
                order = range(2, 8) if two_part else range(2, 10) if entry in armed else range(10, 16)
                free = [k for k in order if not record(k) and not val(f"vs_battle_actors[{k}]")
                        and (not two_part or (not record(k + 4) and not val(f"vs_battle_actors[{k + 4}]")))]
                if not free:
                    check(False, f"{case}: a free record for {names[entry]}")
                    continue
                slot, refused = free[0], len(table_refusals())
                held, placed = refs(), images()
                game.call("spawn_enemy", entry=entry, passive=True, slot=slot, fail_texture=True)
                st = {}
                for _ in range(60):
                    game.run(2)
                    st = game.call("spawn_enemy", action="status")
                    if st["phase"] == 0:
                        break
                what = f"{names[entry]}{' (two parts)' if two_part else ''}"
                check(st.get("message") == "its models did not load: nothing spawned", f"{case}: {what}: the spawn says its models did not load ({st})")
                left = [k for k in ([slot, slot + 4] if two_part else [slot]) if record(k) or val(f"vs_battle_actors[{k}]")]
                check(not left, f"{case}: {what}: no record or actor left (in {left})")
                check(refs() == held and images() == placed, f"{case}: {what}: no slot counted, no image left ({held} -> {refs()}; "
                                                             f"{placed} -> {images()})")
                check(val("vs_battle_objectDataSlots[0].dataType") == 0, f"{case}: {what}: nothing left in the load queue")
                game.run(120)
                check(game.status().get("vsync", 0) > 0 and len(table_refusals()) == refused,
                      f"{case}: {what}: the game goes on, no table refused (no record with texture slot 0xFF used: {table_refusals()[refused:]})")
                again = spawn(entry)
                r = record(again) if again else None
                check(r is not None and r["parsed"] and r["texture"] < 24, f"{case}: {what} spawned again: whole, its own texture slot ({r})")
                healthy(f"{case}: {what} spawned again", [again] if again else [])
                if again:
                    remove(again, case)

        vsyncs_run = [0]  # (the vsyncs the last start_effect or end_effect ran)

        def parks():
            """Parked textures in chains (see the module's notes), the claimer a test's image placed after a claim of its rectangle
            (pc_image_claim_from_models, as a GIM picture's load) over the enemies' own pages, where no lent page can take them."""
            case = "parks"
            spawned, _ = fill()
            images = sorted(((e["y"], s, name, e) for s in spawned for name, e in [image_of(s)] if e is not None and e["y"] < 256),
                            key=lambda t: (t[3]["x"], t[0]))
            pair = next(((a, b) for a, b in zip(images, images[1:]) if a[3]["x"] == b[3]["x"] and a[3]["y"] + a[3]["h"] == b[3]["y"]), None)
            check(pair is not None, f"{case}: two enemies' images one above the other in a page ({[(t[2], t[3]['x'], t[3]['y']) for t in images]})")
            if pair is None:
                return
            (_, sa, na, ea), (_, sb, nb, eb) = pair
            wa, wb = words(ea), words(eb)
            fill_word = 0x1234

            def claimed(tag, e):
                game.call("images", place={"name": f"test.claim.{tag}", "w": e["w"], "h": e["h"], "x": e["x"], "y": e["y"]})
                game.call("ui_upscale", poke=[e["x"], e["y"], e["w"], e["h"], fill_word])

            def own(s, e, want):
                _, now = image_of(s)
                return now is not None and (now["x"], now["y"]) == (e["x"], e["y"]) and words(now) == want

            # 1. one claimer over two images: both parked, the claimer's texels where they were
            game.call("images", claim={"name": "test.claim", "x": ea["x"], "y": ea["y"], "w": ea["w"], "h": ea["h"] + eb["h"]})
            claimed("a", ea)
            claimed("b", eb)
            game.call("images", unclaim="test.claim")  # (its claimer's images are placed under other names: the claim given up, they hold the place)
            check(sorted(parked()) == sorted([na, nb]) and image_of(sa)[1] is None and image_of(sb)[1] is None,
                  f"{case}: one claim over {na} and {nb}: both parked ({parked()})")
            healthy(f"{case}: both parked", spawned)
            # 2. the claimer's place partly given up: the image under that part back with its own texels, the other still parked
            game.call("images", release="test.claim.a")
            settle_retired()
            check(own(sa, ea, wa) and parked() == [nb], f"{case}: the claim's first part given up: {na} back with its own texels, {nb} still "
                                                         f"parked ({parked()})")
            # 3. a second claimer of the same place before the first's retirement runs out (the same name asked for again: kept): still parked
            game.call("images", release="test.claim.b")
            game.call("images", claim={"name": "test.claim.b", "x": eb["x"], "y": eb["y"], "w": eb["w"], "h": eb["h"]})
            game.call("images", place={"name": "test.claim.b", "w": eb["w"], "h": eb["h"], "x": eb["x"], "y": eb["y"]})
            settle_retired()
            check(parked() == [nb] and image_of(sb)[1] is None, f"{case}: claimed again before its retirement ran out: {nb} still parked ({parked()})")
            # 4. a state saved and a mark while it is parked: the kept texels are in both
            snap = out / "parks.snap"
            game.call("snapshot", action="save", path=str(snap))
            for _ in range(60):
                if snap.exists() and snap.stat().st_size:
                    break
                game.run(2)
            game.mark()
            game.call("images", release="test.claim.b")
            settle_retired()
            check(own(sb, eb, wb) and not parked(), f"{case}: the claimer gone: {nb} back with its own texels ({parked()})")
            healthy(f"{case}: both back", spawned)
            game.rewind()
            check(parked() == [nb] and image_of(sb)[1] is None, f"{case}: the rewind to the mark: {nb} parked again ({parked()})")
            game.call("images", release="test.claim.b")
            settle_retired()
            check(own(sb, eb, wb) and not parked(), f"{case}: after the rewind, the claimer gone: {nb} back with its own texels ({parked()})")
            # 5. unloaded while parked: its kept texels go with it, never written over what lies there next
            game.rewind()
            remove(sb, case)
            spawned.remove(sb)
            check(not parked(), f"{case}: {nb}'s enemy released while parked: nothing parked ({parked()})")
            reply = game.call("texmem", x=eb["x"], y=eb["y"], w=eb["w"], h=eb["h"])
            claimers = reply.get("words") or reply.get("hex")
            game.call("images", release="test.claim.b")
            settle_retired()
            reply = game.call("texmem", x=eb["x"], y=eb["y"], w=eb["w"], h=eb["h"])
            got = reply.get("words") or reply.get("hex")
            check(got == claimers and got != wb and image_of(sa)[1] is not None,
                  f"{case}: the claimer gone after the release: {nb}'s texels not written back (the claimer's left there)")
            healthy(f"{case}: released while parked", spawned)
            # 6. the state saved while parked, resumed in a new process: the claimer gone, the image back with its own texels
            from rood_rpc import Game
            resumed = Game.launch(snapshot=snap, fast=True, log=out / "game-parks-resumed.log", extra_env={"ROOD_WINDOW": "960x720", "ROOD_GI": "0"},
                                  socket_path=f"/tmp/rood-texture-slots-parks-{os.getpid()}.sock")
            try:
                resumed.run(10)
                live = {e["name"]: e for e in resumed.call("images", allocations=True)["live"]}
                was = live.get(nb, {})
                resumed.call("images", release="test.claim.b")
                resumed.run(10)
                live = {e["name"]: e for e in resumed.call("images", allocations=True)["live"]}
                back = live.get(nb, {})
                reply = resumed.call("texmem", x=eb["x"], y=eb["y"], w=eb["w"], h=eb["h"])
                check(was.get("parked") and back.get("w") == eb["w"] and not back.get("parked") and (back.get("x"), back.get("y")) == (eb["x"], eb["y"])
                      and (reply.get("words") or reply.get("hex")) == wb,
                      f"{case}: the state saved while {nb} was parked, resumed: parked there ({was.get('parked')}), back with its own texels once "
                      f"the claimer is gone ({back})")
            finally:
                resumed.close()
            # 7. the claim holds the place until its claimer is placed: an unrelated image's retirement runs out between the claim and the
            # placement (the parked image does not come back), a state saved there, and a claim whose claimer never comes given up
            def place_claimer(g, tag):
                try:
                    return g.call("images", place={"name": f"test.claim.{tag}", "w": ea["w"], "h": ea["h"], "x": ea["x"], "y": ea["y"]})["handle"]
                except Exception as error:  # (refused: an RPC error with the reason)
                    return str(error)

            game.call("images", claim={"name": "test.claim.c", "x": ea["x"], "y": ea["y"], "w": ea["w"], "h": ea["h"]})
            game.call("images", place={"name": "test.unrelated", "w": eb["w"], "h": eb["h"], "x": eb["x"], "y": eb["y"]})
            game.call("images", release="test.unrelated")
            settle_retired()
            check(parked() == [na] and image_of(sa)[1] is None, f"{case}: an unrelated image's retirement run out between the claim and its "
                                                                 f"claimer's placement: {na} still parked ({parked()})")
            window = out / "parks-window.snap"
            game.call("snapshot", action="save", path=str(window))
            for _ in range(60):
                if window.exists() and window.stat().st_size:
                    break
                game.run(2)
            game.mark()
            for attempt in ("placed", "after the rewind into the window"):
                handle = place_claimer(game, "c")
                game.call("ui_upscale", poke=[ea["x"], ea["y"], ea["w"], ea["h"], fill_word])
                check(isinstance(handle, int) and handle > 0 and parked() == [na], f"{case}: the claimer {attempt}: at its claimed place "
                                                                                   f"({handle}), {na} parked ({parked()})")
                game.call("images", release="test.claim.c")
                settle_retired()
                check(own(sa, ea, wa) and not parked(), f"{case}: the claimer {attempt} gone: {na} back with its own texels ({parked()})")
                if attempt == "placed":
                    game.rewind()
            healthy(f"{case}: the claim held", spawned)
            game.call("images", claim={"name": "test.claim.d", "x": ea["x"], "y": ea["y"], "w": ea["w"], "h": ea["h"]})
            game.run(10)
            check(parked() == [na], f"{case}: claimed by one that never comes: {na} parked ({parked()})")
            game.call("images", unclaim="test.claim.d")
            check(own(sa, ea, wa) and not parked(), f"{case}: the claim given up: {na} back with its own texels ({parked()})")
            resumed = Game.launch(snapshot=window, fast=True, log=out / "game-parks-window.log", extra_env={"ROOD_WINDOW": "960x720", "ROOD_GI": "0"},
                                  socket_path=f"/tmp/rood-texture-slots-window-{os.getpid()}.sock")
            try:
                resumed.run(10)
                was = {e["name"]: e for e in resumed.call("images", allocations=True)["live"]}.get(na, {})
                handle = place_claimer(resumed, "c")
                check(was.get("parked") and isinstance(handle, int) and handle > 0, f"{case}: the state saved between the claim and its "
                                                                                    f"placement, resumed: {na} parked ({was}), the claimer placed ({handle})")
            finally:
                resumed.close()

        def moves():
            """An actor's texture frames moved while it is parked (see the module's notes): the opening's blinks."""
            case = "moves"
            from checkpoints import launch_at
            from rood_rpc import Game
            g = launch_at("title", fast=True, log=out / "game-moves.log", socket_path=f"/tmp/rood-texture-slots-moves-{os.getpid()}.sock",
                          extra_env={"ROOD_WINDOW": "640x480", "ROOD_GI": "0", "ROOD_CARD1": str(out / "absent-card1.mcd"),
                                     "ROOD_CARD2": str(out / "absent-card2.mcd")})
            try:
                def frames():
                    """{actor: (texture slot, its two texture animation slots' frames)} of the actors with a texture map row."""
                    got = {}
                    for i in range(16):
                        r = f"vs_actors_actorRecords[{i}]"
                        if g.value(r) and g.value(f"{r}->textureRowOffsets[0]") != 0xFF:
                            got[i] = (g.value(f"{r}->textureSlot"),
                                      tuple(g.value(f"{r}->textureAnimationSlots[{k}].currentFrame") for k in range(2)))
                    return got

                g.call("cutscene", action="start", scene="opening")
                blink = None
                for _ in range(6000):  # (the opening's first blink: an actor's frame leaves 1)
                    before = frames()
                    g.run(1)
                    now = frames()
                    blink = next((a for a, (slot, f) in now.items() if a in before and f != before[a][1] and max(f) > 1 and slot < 24), None)
                    if blink is not None:
                        break
                check(blink is not None and g.value("vs_actors_sharedSequenceBankTexturePages[0]") != 0,
                      f"{case}: an actor's texture frame moves in the opening (actor {blink}: {frames().get(blink)})")
                if blink is None:
                    return
                slot = frames()[blink][0]
                word = g.value(f"vs_render_legacyActorTextureSlots[{slot}].tpage")
                at = model_slots.slot_origin("model", slot, word)
                e = next(e for e in g.call("images", allocations=True)["live"] if e["name"].startswith("model.") and (e["x"], e["y"]) == at)

                def texels():
                    reply = g.call("texmem", x=e["x"], y=e["y"], w=e["w"], h=e["h"])
                    return reply.get("words") or reply.get("hex")

                def to_rest():
                    """Run on until the blink is over and its last frame drawn (then 30 vsyncs): the frames seen on the way."""
                    seen = []
                    for _ in range(600):
                        g.run(1)
                        f = frames()[blink][1]
                        seen.append(f)
                        if max(f) <= 1:
                            break
                    g.run(30)
                    return seen

                opened = texels()
                for _ in range(8):  # (the moved frame in the texture memory: drawn with the frame after the move)
                    if texels() != opened or max(frames()[blink][1]) <= 1:
                        break
                    g.run(1)
                g.mark()
                closed = texels()
                g.call("images", claim={"name": "test.moves", "x": e["x"], "y": e["y"], "w": e["w"], "h": e["h"]})
                parked_now = {x["name"]: x for x in g.call("images", allocations=True)["live"]}.get(e["name"], {}).get("parked")
                seen = to_rest()
                g.call("images", unclaim="test.moves")
                back = texels()
                g.rewind()
                to_rest()
                stayed = texels()
                if args.out:  # (the texture's words, for a look: at the claim, back, never parked)
                    import json
                    (out / "moves-texels.json").write_text(json.dumps({"image": e, "claim": closed, "back": back, "stayed": stayed}))
                check(parked_now and len(set(seen)) > 1, f"{case}: {e['name']} (actor {blink}, slot {slot}) parked while its frame changes "
                                                         f"({sorted(set(seen))})")
                check(back == stayed and back != closed, f"{case}: after the blink, back with the frame it shows had it stayed (the moves "
                                                         f"made into its kept texels; the frame at the claim {'differs' if closed != stayed else 'the same'})")
                # The ETM the frames come from: a placed image at its page; under a claim of its page (as an effect's) it is parked, the
                # actor's frames come from its kept texels (the claimer's there are not the frames), and it comes back whole after
                bank = g.value("vs_actors_sharedSequenceBankTexturePages[0]")
                etm = next((x for x in g.call("images", allocations=True)["live"] if x["name"].startswith("etm.")), None)
                check(etm is not None and (etm["x"], etm["y"], etm["w"]) == ((bank & 15) * 64, 256, 64),
                      f"{case}: the ETM is a placed image at its page {bank:#x} ({etm})")
                if etm is not None:
                    def etm_texels():
                        reply = g.call("texmem", x=etm["x"], y=etm["y"], w=etm["w"], h=etm["h"])
                        return reply.get("words") or reply.get("hex")
                    own_etm = etm_texels()
                    g.mark()
                    n = 0
                    for n in range(1, 1200):  # (the actor's next blink, counted from the mark)
                        g.run(1)
                        if max(frames()[blink][1]) > 1:
                            break
                    g.rewind()
                    g.run(n - 1)
                    g.mark()
                    to_rest()
                    unclaimed = texels()
                    g.rewind()
                    g.call("images", claim={"name": "test.etm", "x": etm["x"], "y": etm["y"], "w": etm["w"], "h": etm["h"]})
                    g.call("images", place={"name": "test.etm", "w": etm["w"], "h": etm["h"], "x": etm["x"], "y": etm["y"]})
                    g.call("ui_upscale", poke=[etm["x"], etm["y"], etm["w"], etm["h"], 0x1234])
                    held = {x["name"]: x for x in g.call("images", allocations=True)["live"]}.get(etm["name"], {}).get("parked")
                    snap = out / "etm-parked.snap"  # (a state saved while the ETM is parked, the blink still to come)
                    g.call("snapshot", action="save", path=str(snap))
                    for _ in range(60):
                        if snap.exists() and snap.stat().st_size:
                            break
                        g.run(2)
                    g.rewind()  # (the save's own vsyncs undone: the run below as the control's)
                    g.call("images", claim={"name": "test.etm", "x": etm["x"], "y": etm["y"], "w": etm["w"], "h": etm["h"]})
                    g.call("images", place={"name": "test.etm", "w": etm["w"], "h": etm["h"], "x": etm["x"], "y": etm["y"]})
                    g.call("ui_upscale", poke=[etm["x"], etm["y"], etm["w"], etm["h"], 0x1234])
                    seen = to_rest()
                    claimed = texels()
                    if args.out:
                        import json
                        (out / "etm-texels.json").write_text(json.dumps({"image": e, "unclaimed": unclaimed, "claimed": claimed}))
                    check(held and len(set(seen)) > 1 and claimed == unclaimed,
                          f"{case}: {etm['name']} parked under a claim of its page ({held}) while {e['name']} blinks ({sorted(set(seen))}): "
                          f"its frames from the ETM's kept texels, as with no claim ({'the same' if claimed == unclaimed else 'differ'})")
                    g.call("images", release="test.etm")
                    g.run(10)
                    back = {x["name"]: x for x in g.call("images", allocations=True)["live"]}.get(etm["name"], {})
                    check(back.get("w") == etm["w"] and not back.get("parked") and etm_texels() == own_etm,
                          f"{case}: the claimer gone: {etm['name']} back at its page with its own texels ({back})")
                    # the state saved while parked, resumed in a new process: the blink from the kept texels there too, the ETM back after
                    r = Game.launch(snapshot=snap, fast=True, log=out / "game-etm-resumed.log", extra_env={"ROOD_WINDOW": "640x480", "ROOD_GI": "0"},
                                    socket_path=f"/tmp/rood-texture-slots-etm-{os.getpid()}.sock")
                    try:
                        was = {x["name"]: x for x in r.call("images", allocations=True)["live"]}.get(etm["name"], {}).get("parked")
                        blinked = set()
                        for _ in range(600):
                            r.run(1)
                            f = tuple(r.value(f"vs_actors_actorRecords[{blink}]->textureAnimationSlots[{k}].currentFrame") for k in range(2))
                            blinked.add(f)
                            if max(f) <= 1 and len(blinked) > 1:
                                break
                        r.run(30)

                        def rtex(x):
                            reply = r.call("texmem", x=x["x"], y=x["y"], w=x["w"], h=x["h"])
                            return reply.get("words") or reply.get("hex")
                        resumed_actor = rtex(e)
                        r.call("images", release="test.etm")
                        r.run(10)
                        check(was and len(blinked) > 1 and resumed_actor == unclaimed and rtex(etm) == own_etm,
                              f"{case}: the state saved while {etm['name']} is parked, resumed: parked there ({was}), {e['name']} blinks "
                              f"({sorted(blinked)}) from its kept texels ({'as with no claim' if resumed_actor == unclaimed else 'differs'}), "
                              f"and it is back with its own texels once the claimer is gone")
                        faults = image_faults(out / "game-etm-resumed.log")
                        check(not faults, f"{case}: no image fault in the resumed state ({faults[:3]})")
                    finally:
                        r.close()
                faults = image_faults(out / "game-moves.log")
                check(not faults, f"{case}: no image fault ({faults[:3]})")
            finally:
                g.close()

        def effect_phase():
            return val("vs_effects_primaryPhase")

        def start_effect(case, action, actor, pages):
            """Action `action` by `actor` through the game's own entry for an actor's action (action_driver.c), run to the vsync where
            its package's textures are up at `pages`: {image name: page} of the effect's images then (None if it did not get there)."""
            started = game.call("action")["started"]
            reply = game.call("action", id=action, actor=actor)
            check(reply["accepted"], f"{case}: action {action} by actor {actor} accepted ({reply['why']})")
            want = sum(1 << p for p in pages)
            for vsyncs_run[0] in range(1, 901):
                game.run(1)
                if val("vs_effects_loadedTextureSlots") & want == want and effect_phase() != 2:  # (past the texture loading)
                    break
            else:
                seen = sorted(p for p in range(24, 32) if val("vs_effects_loadedTextureSlots") >> p & 1)
                check(False, f"{case}: action {action} started ({game.call('action')['started'] > started}) and its textures up at {pages} "
                             f"(held: {seen}; effect {val('vs_effects_actionRequest.effectId')}, phase {effect_phase()})")
                return None
            return {e["name"]: e["x"] // 64 + 16 * (e["y"] // 256) for e in game.call("images", allocations=True)["live"]
                    if e["name"].startswith("effect.") and not e["retiring"]}

        def end_effect(case):
            """The effect ended as the game's last cue would leave it, and the game's own end run (see the module's notes)."""
            for i in range(900):
                vsyncs_run[0] = i + 1
                if i >= 300 and effect_phase() == 5:  # (still waiting for its carrier's cues: ended as the last would leave it)
                    game.store("vs_effects_startedTrackCount", val("vs_effects_trackCount"))
                    game.store("vs_effects_primaryPhase", 4)
                game.run(1)
                if not val("vs_effects_loadedTextureSlots") & 0xFE000000:
                    break
            saved = game.data("vs_effects_savedActionCamera")
            if game.data("vs_effects_effectCamera") != saved:
                # (the camera back on the action's, as the carrier's last cue moves it, vs_effects_restoreActionEffectCamera: an enemy
                # that does not carry the effect has none, and the view would stay where the effect left it)
                game.store_data("vs_view.camera.position", saved[0:12])
                game.store_data("vs_view.camera.lookAt", saved[16:28])
            game.run(10)
            left = [e["name"] for e in game.call("images", allocations=True)["live"] if e["name"].startswith("effect.")]
            check(not val("vs_effects_loadedTextureSlots") & 0xFE000000 and not left,
                  f"{case}: the effect ended: its pages given back, its images freed after the retirement frames (left: {left})")

        def resumed_effect(snap, name, want):
            """A state saved while the effect held Death's place (his texture parked), resumed in a new process and the effect ended there
            (as end_effect): his image back with its own texels."""
            from rood_rpc import Game
            resumed = Game.launch(snapshot=snap, fast=True, log=out / "game-effect-resumed.log", extra_env={"ROOD_WINDOW": "960x720", "ROOD_GI": "0"},
                                  socket_path=f"/tmp/rood-texture-slots-effect-{os.getpid()}.sock")
            try:
                def rval(path):
                    return resumed.value(path)
                was = {e["name"]: e for e in resumed.call("images", allocations=True)["live"]}.get(name, {})
                for i in range(900):
                    if i >= 300 and rval("vs_effects_primaryPhase") == 5:
                        resumed.store("vs_effects_startedTrackCount", rval("vs_effects_trackCount"))
                        resumed.store("vs_effects_primaryPhase", 4)
                    resumed.run(1)
                    if not rval("vs_effects_loadedTextureSlots") & 0xFE000000:
                        break
                resumed.run(10)
                back = {e["name"]: e for e in resumed.call("images", allocations=True)["live"]}.get(name, {})
                reply = resumed.call("texmem", x=back.get("x", 0), y=back.get("y", 0), w=max(back.get("w", 1), 1), h=max(back.get("h", 1), 1))
                faults = image_faults(out / "game-effect-resumed.log")
                check(was.get("parked") and back.get("w") and not back.get("parked") and (reply.get("words") or reply.get("hex")) == want and not faults,
                      f"the state saved during Solid Shock ({name} parked: {was.get('parked')}), resumed and the effect ended there: {name} back with "
                      f"its own texels ({back}; faults {faults[:2]})")
            finally:
                resumed.close()

        def effects(variant):
            """An effect's package textures over the enemies' texture pages (see the module's notes). variant: free (the lent pages free
            but the effect's), full (every lent page held but the moved image's)."""
            case = f"effects-{variant}"
            spawned, pool = fill()
            death = next((e for e in pool if names.get(e) == "Death"), pool[0] if pool else None)
            x = spawn(death) if death is not None else None
            r = record(x) if x else None
            check(r is not None and r["texture"] == 20, f"{case}: {names.get(death)} spawned onto slot 20 ({r})")
            if r is None:
                return
            spawned.append(x)
            room_reservations = reservations()

            def images():
                return {s: (image_of(s), val(f"vs_render_legacyActorTextureSlots[{record(s)['texture']}].tpage")) for s in spawned}
            first = {s: (name, words(e) if e else None, tpage) for s, ((name, e), tpage) in images().items()}
            check(all(w for _, w, _ in first.values()), f"{case}: every enemy has its image ({ {s: k[0] for s, k in first.items()} })")

            def unchanged(what, but=()):
                for s, ((name, e), tpage) in images().items():
                    if s not in but:
                        check(e is not None and words(e) == first[s][1], f"{case}: {what}: {name or first[s][0]} keeps its texels (slot page {page_of(tpage)})")

            game.mark()
            if variant == "free":
                # 1. Bloody Sin (effect 128: pages 25-30), Death on slot 20 (page 31), the enemies on slots 4-11 (pages 10-11)
                pages = start_effect(f"{case} Bloody Sin", BLOODY_SIN, x, BLOODY_SIN_PAGES)
                check(pages == BLOODY_SIN_IMAGES, f"{case}: Bloody Sin's images by name at the pages its draws name ({pages})")
                game.run(20)
                shot(f"{case}-bloody-sin")
                # (no menu opens while an action runs, so no shared sheet is placed over an effect's pages in play: Triangle does nothing)
                game.press("triangle", vsyncs=3, settle=60)
                opened = val("vs_battle_menuState.currentMenu") != 0x3F
                check(not opened, f"{case}: Triangle opens no menu while Bloody Sin runs (menu {val('vs_battle_menuState.currentMenu'):#x})")
                if opened:
                    shot(f"{case}-menu-during-bloody-sin")
                    from classic_parity import menu_close
                    menu_close(game)
                unchanged("Bloody Sin up")
                check(slot20_page() == 31, f"{case}: slot 20 untouched by Bloody Sin (page {slot20_page()})")
                healthy(f"{case}: Bloody Sin up", spawned)
                end_effect(f"{case} Bloody Sin")
                unchanged("after Bloody Sin")
                check(reservations() == room_reservations, f"{case}: after Bloody Sin no lent page reserved ({reservations()})")
                game.rewind()

            # 2. Death's image moved to lent page 0x19 by the Quick Manual's sheet (the menus-free set-up)
            from classic_parity import manual_open, manual_wait, menu_close, MANUAL_PAGE
            manual_open(game)
            game.press("circle", vsyncs=2, settle=2)
            manual_wait(game, MANUAL_PAGE)
            menu_close(game)
            (d_name, d), _ = images()[x]
            check(slot20_page() == 0x19 and d is not None and words(d) == first[x][1],
                  f"{case}: {names[death]}'s image on lent page 0x19 after the manual ({slot20_page()}, {d_name})")
            if slot20_page() != 0x19:
                return
            def on_lent():
                return [(e["name"], e["x"] // 64 + 16 * (e["y"] // 256)) for e in game.call("images", allocations=True)["live"]
                        if e["y"] >= 256 and e["w"] > 0 and 0x19 <= e["x"] // 64 + 16 <= 0x1E and not e["retiring"]]
            print(f"{case}: after the manual, lent pages reserved {reservations()}, images on them {on_lent()}", flush=True)
            held_by_test = [p for p in LENT if p != 0x19] if variant == "full" else []
            for page in held_by_test:
                if not val(f"vs_render_legacyTexturePageReservations[{page}]"):
                    game.store(f"vs_render_legacyTexturePageReservations[{page}]", 6)
            game.mark()
            shot(f"{case}-before-effects")

            def over_moved(what, action, images_want, moves, actor=None):
                """`action` by Death, whose effect takes pages from 25: Death's image moves off them with its slot (moves), or is parked
                (the effect's texels where it was, as the original wrote over it; its own kept by the host) and comes back with its own
                texels once the effect has given the page up."""
                pages = start_effect(f"{case} {what}", action, x if actor is None else actor, tuple(images_want.values()))
                during_at = vsyncs_run[0] + 20
                check(pages == images_want, f"{case}: {what}'s images by name at the pages its draws name ({pages})")
                game.run(20)
                tag = what.lower().replace(" ", "-")
                shot(f"{case}-{tag}")
                (n_name, n), _ = images()[x]
                now = slot20_page()
                if moves:
                    check(now in LENT and now not in images_want.values() and n is not None and words(n) == first[x][1] and not parked(),
                          f"{case}: {what}: {names[death]}'s image moved off the effect's pages with its slot (to page {now}), its texels "
                          f"unchanged ({n_name})")
                else:
                    check(n is None and parked() == [first[x][0]] and now in LENT,
                          f"{case}: {what}: no lent page free, {names[death]}'s image parked ({parked()}; its slot on page {now})")
                unchanged(f"{what} up", but=(x,))
                healthy(f"{case}: {what} up", spawned)
                during = None
                if not moves and variant == "free" and action == SOLID_SHOCK:
                    during = out / "solid-shock-parked.snap"
                    game.call("snapshot", action="save", path=str(during))
                    for _ in range(60):
                        if during.exists() and during.stat().st_size:
                            break
                        game.run(2)
                end_effect(f"{case} {what}")
                after_at = during_at + vsyncs_run[0] + 10 + 20
                game.run(20)
                shot(f"{case}-after-{tag}")
                (n_name, n), _ = images()[x]
                check(n is not None and words(n) == first[x][1] and not parked(),
                      f"{case}: after {what}: {names[death]}'s image holds its own texels (page {slot20_page()}, {n_name}; parked {parked()})")
                unchanged(f"after {what}")
                healthy(f"{case}: after {what}", spawned)
                # the same vsyncs from the mark with no effect: the pictures beside these (Death's pose is his own there, his texels the same)
                game.rewind()
                game.run(during_at)
                shot(f"{case}-without-{tag}")
                game.run(after_at - during_at)
                shot(f"{case}-after-without-{tag}")
                if during is not None:
                    resumed_effect(during, first[x][0], first[x][1])

            # 3. a two-page effect (action 55, effect 2: pages 25-26, as the attack's hit, effect 1, the commonest, which the driver's
            # actor entry does not land): Death's image moves on to page 27 (free variant), or with
            # every other lent page held gives its place up
            over_moved("a two-page effect", SMALL, SMALL_IMAGES, variant == "free")
            if variant == "free":
                # 4. a spell (Solid Shock, effect 44: pages 25-27): the lent pages it leaves (28-30) lie under the shared images' homes
                # (the help's, the card screens'), which a full-height image may not take, so Death's image gives its place up
                game.rewind()
                over_moved("Solid Shock", SOLID_SHOCK, SOLID_SHOCK_IMAGES, False)
                # 5. Bloody Sin (effect 128: every lent page): the same
                game.rewind()
                over_moved("Bloody Sin over 0x19", BLOODY_SIN, BLOODY_SIN_IMAGES, False)

            for page in held_by_test:
                game.store(f"vs_render_legacyTexturePageReservations[{page}]", 0)
            for s in list(spawned):
                for _ in range(20):
                    try:
                        remove(s, case)
                        break
                    except Exception:  # (the last removal still under way)
                        game.run(10)
                spawned.remove(s)
            settle_retired()
            check(reservations() == room_reservations, f"{case}: the enemies released, no lent page left reserved ({reservations()}; "
                                                       f"the room's {room_reservations})")
            healthy(f"{case}: the enemies released", [])

        check(warp(game, *ROOM), f"the scene: zone {ROOM[0]} room {ROOM[1]}, no enemies")
        table = game.call("spawn_enemy", action="table")["table"]
        armed.update(e["entry"] for e in table if e.get("armed"))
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
        if "unplaced" in cases:
            unplaced()
            ran = True
            if "menus-reserved" in cases or "game_over" in cases:
                relaunch()  # (unplaced moves the mark: the next cases fill from the room's)
        if "menus-reserved" in cases:
            menus("reserved")
            ran = True
        if "failed-load" in cases:
            failed_load()
            ran = True
        if "game_over" in cases:
            game_over()
            ran = True
        if "parks" in cases:
            if ran:
                relaunch()
            parks()
            ran = True
        if "moves" in cases:
            moves()
        for variant in ("free", "full"):
            if f"effects-{variant}" in cases:
                if ran:
                    relaunch()
                effects(variant)
                ran = True
        for variant in ("full", "free"):  # (each moves the mark: a new process first)
            if f"menus-{variant}" in cases:
                if ran:
                    relaunch()
                menus(variant)
                ran = True
        if "twin-faults" in cases:
            twin_faults()  # (processes of its own)
    finally:
        game.close()
    # (the renderer takes the twins' records when it next draws, or at the end: read once every game has ended)
    refused = [f"{log.name}: {line}" for log in sorted(out.glob("game*.log")) for line in image_faults(log) if not line.startswith("image:")]
    check(not refused, f"no twin's record refused by the renderer in any game ({refused[:3]})")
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
        # (no slot of its own left: the game's last fallback names slot 0, whose image is another's; its own texture is unplaced, the
        # unplaced case's)
        if y and y["texture"] == 0 and y["count"] == 1 and y_image is not None and not y_name.startswith(f"model.{y['model']}."):
            print(f"slot 20: {names[y_entry]} took the game's last fallback, no slot (its record names slot 0, {y_name})")
            alone(y_entry)  # (its picture alone, beside the fallback's, with --out)
        else:
            check(y_words is not None and y_words == alone(y_entry), f"slot 20: {names[y_entry]}'s image holds its own texels")


def _unplaced(game, check, val, record, refs, spawn, remove, healthy, shot, fill, names, table):
    """No slot left (see the module's notes): the load's texture is an image of its own with no place in the space (boot_sdk.c
    pc_image_unplaced_place), which only the records that draw with it hold. The records are chosen: X in record 12, the enemies whose
    texture is unplaced in 10 (its copy in 13; a two-part enemy's second part in 14). A load into record 13 once set a bit of record 3's
    slot count (an actor slot's weapon records read past their table: weapon_records.zig): the copy there checks the others stay. A
    texture of eight slots (The Paling's boss) with slots 4-11 not whole goes unplaced too, not onto slot 20's four (parse_shp.zig)."""
    def images():
        return game.call("images", allocations=True)

    def kept(name, w, h):
        rows = max(1, 16384 // w)  # (a read holds 16,384 words at most: The Paling's boss's texture is 128 x 256)
        return [x for y in range(0, h, rows)
                for x in game.call("images", read={"name": name, "x": 0, "y": y, "w": w, "h": min(rows, h - y)})["words"]]

    def spawn_at(slot, **what):
        game.call("spawn_enemy", passive=True, slot=slot, **what)
        for _ in range(60):
            game.run(2)
            st = game.call("spawn_enemy", action="status")
            if st["phase"] == 0:
                return slot if st["message"].startswith("spawned") else None
        return None

    def alone_words(clear=False, **what):
        """The words of the enemy's texture spawned into the marked room alone (its image placed on a slot), and its size. (`clear`:
        the room's own actors removed first, their slots 4-6 free for a texture of eight slots: 4-11 whole)"""
        game.rewind()
        for k in range(2, 10) if clear else ():
            if record(k):
                remove(k, f"alone: the room's actor in record {k}")
        slot = spawn_at(10, **what)
        r = record(slot) if slot is not None else None
        live = {e["name"]: e for e in images()["live"]}
        e = live.get(f"model.{r['model']}.texture") if r else None
        return (kept(e["name"], e["w"], e["h"]), e["w"], e["h"]) if e else (None, 0, 0)

    def own(case, slot, name, users, want=None):
        """The record holds no slot and draws with its own unplaced texture, the only one, drawn with by `users` (and, `want`: holding
        those texels, as the enemy spawned alone at the same vsync from its load)."""
        r = record(slot) or {}
        held = val(f"vs_actors_actorRecords[{slot}]->holdsTextureSlots")
        listed = images()["unplaced"]
        image = f"model.{r.get('model')}.texture"
        check(r.get("texture") == 0 and r.get("count") == 1 and held == 0,
              f"{case}: {name} holds no slot (its record names slot 0, the game's value: {r}, holds {held})")
        check(len(listed) == 1 and listed[0]["name"] == image and listed[0]["users"] == sum(1 << u for u in users),
              f"{case}: {name}'s texture unplaced, drawn with by records {users} ({listed})")
        if want is not None:
            words, w, h = want
            check(words is not None and listed and kept(image, w, h) == words, f"{case}: it holds {name}'s own texels")
        return listed[0]["handle"] if listed else None

    def gone(case):
        a = images()
        check(not a["unplaced"] and a["unplaced_strips_free"] == 8, f"{case}: no unplaced texture left, its strips free ({a['unplaced']}, "
                                                                    f"{a['unplaced_strips_free']} free)")

    def crowd(rewind=True):
        """From the marked room (or the room as it is): slots 4-11 filled and X in record 12 on slot 20 (page 31 held)."""
        enemies, _ = fill(rewind, LOW)
        x = spawn_at(12, entry=x_entry)
        check(x == 12 and (record(12) or {}).get("texture") == 20, f"unplaced: {names[x_entry]} on slot 20 ({record(12)}, {refs()})")
        return enemies + [12]

    # (The Paling's boss: zone 27's two-part enemy, kind 79, whose second part, kind 80, draws with the first's texture)
    disc = models.Disc(models.disc_image())
    znd = disc.read("MAP/ZONE027.ZND")
    part = u32(znd, 8)
    count = u32(znd, part)
    pair = next((k for k in range(count) if znd[part + 4 + 8 * count + 0x464 * k + 2] == 79), None)
    LOW = [*range(2, 10), 15]  # (the fills in records 2-9: 10-14 are the case's own)
    _, pool = fill(order=LOW)
    # (records 10-13 have no weapon records: unarmed enemies there, game/battle/weapon_records.zig)
    unarmed = [e for e in pool if not next((t for t in table if t["entry"] == e), {}).get("armed")]
    x_entry, y_entry, z_entry = (unarmed + [None, None, None])[:3]
    if z_entry is None or pair is None:
        check(False, f"unplaced: three more unarmed 3- or 4-slot enemies ({unarmed} of {pool}) and zone 27's kind 79 ({pair})")
        return
    y_want, z_want = alone_words(entry=y_entry), alone_words(entry=z_entry)
    pair_want = alone_words(clear=True, zone=27, record=pair)
    y, z, p = names[y_entry], names[z_entry], "The Paling's boss"

    # (a texture of eight slots with 4-11 not whole: the fallback is slot 20's four, so it goes unplaced, page 31 left free; the
    # original took slot 20 for it and counted slots 24-27, past the table)
    game.rewind()
    held = refs()
    check(not all(held[4:12]) and any(held[4:12]) and not val("vs_render_legacyTexturePageReservations[31]"),
          f"eight: the room's own actors hold some of slots 4-11, page 31 free ({held})")
    check(spawn_at(10, zone=27, record=pair) == 10 and record(14), f"eight: {p} spawned, both parts (records 10 and 14)")
    own("eight", 10, p, [10, 14], pair_want)
    check(refs() == held and not val("vs_render_legacyTexturePageReservations[31]"),
          f"eight: no slot counted, page 31 not reserved ({held} -> {refs()})")
    shot("eight")
    check(remove(10, "eight") and not record(14), f"eight: both parts removed (the second part's model goes with the first's actor)")
    gone("eight")

    enemies = crowd()
    counted = refs()
    check(spawn_at(10, entry=y_entry) == 10 and refs() == counted, f"unplaced: {y} spawned, no slot counted ({refs()})")
    first = own("unplaced", 10, y, [10], y_want)
    shot(f"unplaced-{y_entry}")
    healthy("unplaced", enemies + [10])
    counts = {k: (record(k) or {}).get("count") for k in range(17) if k != 13}
    check(spawn_at(13, entry=y_entry) == 13, f"unplaced copy: a second {y} spawned (a copy of the loaded actor)")
    after = {k: (record(k) or {}).get("count") for k in range(17) if k != 13}
    check(after == counts, f"unplaced copy: no other record's slot count changed by a load into record 13 ({counts} -> {after})")
    check(own("unplaced copy", 13, y, [10, 13]) == first, f"unplaced copy: the same image")
    check(remove(10, "unplaced copy"), f"unplaced copy: the first {y} removed (the one that loaded it)")
    check(own("unplaced copy", 13, y, [13]) == first, f"unplaced copy: the copy keeps the same image")
    check(remove(13, "unplaced copy"), f"unplaced copy: the copy removed")
    gone("unplaced copy")
    # (the record used again: another enemy's texture, its own)
    check(spawn_at(10, entry=z_entry) == 10, f"unplaced reuse: {z} loaded into the record {y} had")
    own("unplaced reuse", 10, z, [10], z_want)
    shot(f"unplaced-reuse-{z_entry}")
    healthy("unplaced reuse", enemies + [10])
    remove(10, "unplaced reuse")
    gone("unplaced reuse")

    # (a rewind to before the load: nothing of it left; the record loads another's texture)
    game.mark()
    check(spawn_at(10, entry=y_entry) == 10 and images()["unplaced"], f"unplaced rewind: {y} spawned, unplaced")
    game.rewind()
    gone("unplaced rewind")
    check(not val("vs_actors_actorRecords[10]"), f"unplaced rewind: its record empty again")
    check(spawn_at(10, entry=z_entry) == 10, f"unplaced rewind: {z} loaded into that record")
    own("unplaced rewind", 10, z, [10], z_want)
    remove(10, "unplaced rewind")

    # (a part that references the other's texture, the owner released first)
    check(spawn_at(10, zone=27, record=pair) == 10 and record(14), f"unplaced pair: {p} spawned, both parts (records 10 and 14)")
    own("unplaced pair", 10, p, [10, 14], pair_want)
    r14 = record(14) or {}
    check(r14.get("texture") == 0 and val("vs_actors_actorRecords[14]->holdsTextureSlots") == 0,
          f"unplaced pair: the second part holds no slot either ({r14})")
    shot("unplaced-pair")
    # (the removal releases the first part's model, the texture's owner, then the second's (_removeActorAtIndex, slot + 4): the
    # owner first, as the copy above shows between two removals)
    check(remove(10, "unplaced pair") and not record(14), f"unplaced pair: both parts removed")
    gone("unplaced pair")

    # (across a room change: the room's enemies go, and with them the texture; the room again, another's texture in that record)
    check(spawn_at(10, entry=y_entry) == 10 and images()["unplaced"], f"unplaced room change: {y} spawned, unplaced")
    check(warp(game, 9, 17) and warp(game, *ROOM), "unplaced room change: the next room and back")
    gone("unplaced room change")
    enemies = crowd(rewind=False)
    check(spawn_at(10, entry=z_entry) == 10, f"unplaced room change: {z} loaded into the record {y} had")
    own("unplaced room change", 10, z, [10], z_want)
    healthy("unplaced room change", enemies + [10])

if __name__ == "__main__":
    sys.exit(main())

