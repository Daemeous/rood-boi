#!/usr/bin/env python3
"""The models' and weapons' textures as images the host places (T5 A7-3, game/battle/model_images.zig) through the paths that load
and free them: the image of a texture slot lives exactly while the game counts users of the slot, so no load finds its slot's place
still held (pc_image_alloc stops the game on that).

    python3 pc/tests/model_images_smoke.py [--out DIR]

One run from the save room: the equipped weapon swapped again and again for another one-handed one and a two-handed one (the
optional weapon slots, RPC weapon_slots: the equip menu's sequence, the models released and loaded; the two-handed one's blade
shown as a weapon whose texture is wide, over two weapon slots), a warp into a fight with its enemies, Game Over there and Continue back into the save, the soft
reset and Continue (a save loaded from the title), the soft reset and New Game. After each step: the placed "model.*" / "weapon.*"
images are the texture slots whose count of users is above 0, both ways (model_slots.py), and the log has no image fault (the
loads into slots and the slots' sharing: texture_slots_smoke.py). Skips without the memory card."""
import argparse
import pathlib
import shutil
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))

import checkpoints  # noqa: E402
import model_slots  # noqa: E402
from audio_golden_smoke import fight  # noqa: E402
from rood_rpc import save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402

RESET = ["l1", "l2", "r1", "r2", "start", "select"]
WEAPON, BLADE, BLADES = 32, 44, 0x280  # vs_main_inventory: a weapon's record, a blade's, the blades' offset (weapon_slots_smoke.py)


def wide_weapon():
    """The first weapon file whose texture is wider than one weapon slot (65 texels or more: parse_wep.zig isWideTexture), from the
    disc; None without the disc image."""
    import model_ids_smoke as models
    from model_ids_smoke import u32  # (a file's little-endian word)
    if not models.disc_image():
        return None
    disc = models.Disc(models.disc_image())
    for ident in range(1, 0x80):
        path = f"OBJ/{ident:02X}.WEP"
        if path in disc.places:
            wep = disc.read(path)
            if wep[0x10 + u32(wep, 0xC) + 5] * 2 >= 65:
                return ident
    return None


def two_handed(category):
    return (0x1D4 >> (category - 1)) & 1


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--out")
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 0
    out = pathlib.Path(args.out) if args.out else pathlib.Path(tempfile.mkdtemp(prefix="model-images-"))
    out.mkdir(parents=True, exist_ok=True)
    save_copy(args.card, out / "card1.mcd")
    log = out / "game.log"
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    seen = {"steps": 0, "images": set(), "wide": set(), "multi": set()}

    def invariant(game, step):
        seen["steps"] += 1
        live, leaked, bare = model_slots.mismatches(game)
        seen["images"] |= set(live)
        seen["wide"] |= {n for n, e in live.items() if n.startswith("weapon.") and e["w"] > 32}  # (a weapon texture over two slots)
        seen["multi"] |= {n for n, e in live.items() if n.startswith("model.") and e["h"] > 64}  # (a model texture over more than one)
        faults = [line for line in log.read_text(errors="replace").splitlines() if line.startswith("image:")]
        check(not leaked and not bare, f"{step}: the model and weapon images are the texture slots in use, both ways (images {sorted(live)}; "
              f"at no used slot: {leaked}; used slots in no image: {bare})")
        check(not faults and game.status().get("vsync", 0) > 0, f"{step}: the game goes on, no image fault in the log ({faults[:3]})")
        return {name: e["handle"] for name, e in live.items()}

    def wait_title(game, since):
        for _ in range(200):
            game.run(30)
            if log.read_text(errors="replace").count("TITLE MENU READY") > since:
                return True
        return False

    def wait_field(game, room, limit=2400):
        for _ in range(limit // 20):
            game.run(20)
            state = game.state()
            if game.data("vs_battle_execMode", 1)[0] == 1 and (room is None or (state["zone"], state["room"]) == room):
                return True
        return False

    def starts():
        return log.read_text(errors="replace").count("[title] starting mode")

    def continue_game(game, room):
        before = starts()
        game.press("start", vsyncs=4, settle=90)
        for _ in range(2):  # Continue, the newest save
            game.press("circle", vsyncs=3, settle=90)
        for _ in range(120):
            if starts() > before:
                break
            game.run(20)
        return starts() > before and wait_field(game, room)

    def title_clear(game, step):
        """At the title the battle's images are gone (its slots' counts start over with the next battle)."""
        live = [e["name"] for e in game.call("images", allocations=True)["live"] if e["name"].startswith(("model.", "weapon."))]
        check(not live, f"{step}: no model or weapon image placed at the title ({live})")

    def soft_reset(game):
        since = log.read_text(errors="replace").count("TITLE MENU READY")
        game.call("input", buttons=RESET, vsyncs=6)
        return wait_title(game, since)

    game = checkpoints.launch_at("save_room", card=str(out / "card1.mcd"), fast=True, log=log)
    try:
        game.run(60)
        state = game.state()
        room = (state["zone"], state["room"])
        first = invariant(game, "save room")
        check(any(n.startswith("weapon.") for n in first), f"save room: Ashley's weapon has its image ({sorted(first)})")

        # equipment changed again and again: the optional weapon slots (weapon_slots.c, the equip menu's sequence: the weapon's and
        # shield's models released and loaded) swap the equipped weapon for the one-handed one, the two-handed one (no shield) and back
        inventory = game.data("vs_main_inventory", 0x540)
        owned = [i for i in range(8) if inventory[i * WEAPON + 1]]
        category = {i: inventory[BLADES + (inventory[i * WEAPON + 1] - 1) * BLADE + 3] for i in owned}
        equipped = game.call("weapon_slots")["equipped"]
        one = [i for i in owned if i != equipped and not two_handed(category[i])]
        two = [i for i in owned if two_handed(category[i])]
        check(one and two, f"equipment: the card has another one-handed weapon and a two-handed one (weapons {owned}, categories {category})")
        wide = wide_weapon()
        if one and two and wide is not None:
            # the two-handed weapon's blade shown as a weapon whose texture is wide (two weapon slots: native_model's search of a pair)
            blade = inventory[two[0] * WEAPON + 1] - 1
            game.store(f"vs_main_inventory.blades[{blade}].wepId", wide)
            print(f"equipment: weapon {two[0]}'s blade shown as OBJ/{wide:02X}.WEP (a wide texture)")
        if one and two:
            game.call("weapon_slots", enabled=True)
            for weapon, slot in ((equipped, 1), (one[0], 2), (two[0], 3)):
                game.store(f"vs_main_inventory.weapons[{weapon}].gems[3]", slot)  # (the weapon's quick-swap slot, as the mod writes it)
            images = set()
            for turn in range(3):
                for button, weapon in (("triangle", one[0]), ("square", two[0]), ("circle", equipped)):
                    game.call("input", buttons=["l2", "r2"], vsyncs=90)
                    game.run(25)
                    game.call("input", buttons=[button], vsyncs=3)
                    w = game.call("weapon_slots")
                    for _ in range(80):
                        game.run(6)
                        w = game.call("weapon_slots")
                        if not w["loading"] and w["field_mode"] == 1:
                            break
                    check(w["equipped"] == weapon, f"equipment {turn + 1}: weapon {weapon} equipped ({w['equipped']})")
                    images |= {n for n in invariant(game, f"equipment {turn + 1}, weapon {weapon}") if n.startswith("weapon.")}
            check(len(images) >= 3, f"equipment: each weapon's texture had its image ({sorted(images)})")
            if wide is not None:
                check(f"weapon.{wide}.texture" in seen["wide"], f"equipment: the wide weapon texture was placed over two slots, swapped in and "
                      f"out three times ({sorted(seen['wide'])})")
            game.call("weapon_slots", enabled=False)

        # a fight: the enemies' models and weapons loaded, then Game Over and Continue back into the save
        fight(game)
        game.run(200)
        invariant(game, "fight")
        game.store("vs_battle_actors[0]->stats->currentHP", 0)
        over = False
        for _ in range(600):
            game.run(10)
            if game.value("vs_battle_submenuStates[7]") == 2:
                over = True
                break
        check(over, "game over: the Game Over screen's LOAD menu opened")
        for _ in range(40):  # the LOAD menu: the card, then the newest save
            game.press("circle", vsyncs=3, settle=60)
            state = game.state()
            if game.data("vs_battle_execMode", 1)[0] == 1 and (state["zone"], state["room"]) == room:
                break
        check(wait_field(game, room), f"game over: Continue loaded the save's room {room}")
        game.run(60)
        invariant(game, "after Game Over, Continue")

        # the soft reset, then Continue: a save loaded from the title
        check(soft_reset(game), "soft reset: the title")
        title_clear(game, "the title after a soft reset")
        check(continue_game(game, room), f"soft reset: Continue loaded the save's room {room}")
        game.run(60)
        invariant(game, "after the soft reset, Continue")

        # the soft reset, then New Game
        check(soft_reset(game), "soft reset again: the title")
        title_clear(game, "the title after the second soft reset")
        game.run(120)
        before = log.read_text(errors="replace").count("[title] starting mode 0 ")
        if game.value("pc_title_cursor") != 0:
            game.press("up", vsyncs=4, settle=24)
        game.press("start", vsyncs=4, settle=90)
        game.press("circle", vsyncs=3, settle=60)
        for _ in range(60):
            game.run(20)
            if log.read_text(errors="replace").count("[title] starting mode 0 ") > before and game.state()["room"] == 0:
                break
        game.run(200)
        state = game.state()
        check((state["zone"], state["room"]) == (1, 0), f"new game: the first room ({state['zone']}, {state['room']})")
        invariant(game, "New Game")
    finally:
        game.close()
    print(f"seen: {seen['steps']} steps, images {sorted(seen['images'])}; wide weapon textures {sorted(seen['wide'])}, "
          f"model textures over more than one slot {sorted(seen['multi'])}")
    if not args.out:
        shutil.rmtree(out, ignore_errors=True)
    print(f"{len(failures)} failure(s)" if failures else "model_images_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
