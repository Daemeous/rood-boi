#!/usr/bin/env python3
"""Native save fixtures: the tests' pinned saves (test_saves.default_save) edited as JSON by field name, written as a
save folder (slot1/BASLUS-01040VAGn.json, as pc/src/memory_card.c keeps them) that Game.launch(card=folder) seeds the
game's save root with. card_fixtures.py builds card images: the card import's own tests use those.

    save = read(source)                  # the folder's first save, parsed
    made = container(save)               # its container filled from its own bag
    write(dest, save)                    # dest/slot1/BASLUS-01040VAG1.json
"""
import copy
import json
import pathlib

CATEGORIES = ("weapons", "blades", "grips", "shields", "armor", "gems", "misc")
SHIELD_GEM = 0x80  # a gem's setItemIndex: the shield bit


def save_path(folder, file=1, slot=1):
    return pathlib.Path(folder) / f"slot{slot}" / f"BASLUS-01040VAG{file}.json"


def read(folder, file=1, slot=1):
    """Save `file` of save folder `folder`, parsed ({"version", "state", "storage"})."""
    if not pathlib.Path(folder).is_dir():
        raise ValueError(f"{folder}: not a save folder (a card image's saves: test_saves.make_test_saves)")
    return json.loads(save_path(folder, file, slot).read_text())


def write(folder, save, file=1, slot=1):
    """`save` as save `file` of save folder `folder` (made as needed). Returns the folder."""
    path = save_path(folder, file, slot)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(save, separators=(",", ":")))
    return pathlib.Path(folder)


def one(source, dest):
    """A save folder holding only `source`'s first save."""
    return write(dest, read(source))


def _zero(value):
    if isinstance(value, dict):
        return {k: _zero(v) for k, v in value.items()}
    if isinstance(value, list):
        return [_zero(v) for v in value]
    return 0


def _stored(category, entry):
    """A narrow container entry as the container store holds it (container_store.c canon): its own index and its
    narrow references cleared, the references as 1-based fields beside it (game_save.cpp wideItem)."""
    item = copy.deepcopy(entry)
    item["index"] = 0
    if category == "weapons":
        refs = {"blade": item["blade"], "grip": item["grip"], "firstGem": item["gems"][0],
                "secondGem": item["gems"][1], "thirdGem": item["gems"][2]}
        item.update(blade=0, grip=0, gems=[0] * len(item["gems"]))
    elif category == "shields":
        refs = {"firstGem": item["gems"][0], "secondGem": item["gems"][1], "thirdGem": item["gems"][2]}
        item["gems"] = [0] * len(item["gems"])
        item["base"]["index"] = 0
    elif category in ("blades", "grips"):
        refs = {"weapon": item["assembledWeaponIndex"]}
        item["assembledWeaponIndex"] = 0
    elif category == "gems":
        refs = {"parent": item["setItemIndex"] & ~SHIELD_GEM, "inShield": int(bool(item["setItemIndex"] & SHIELD_GEM))}
        item["setItemIndex"] = 0
    else:
        refs = {}
    return {"item": item, **refs}


def set_container(save, entries):
    """The save's container: `entries` ({category: [narrow entries in slot order, index fields set]}) in its narrow
    container (state.container, the rest of each list cleared) and in its container store (storage), containerEmpty
    cleared. What the card import makes of a card whose container section holds them."""
    state, store = save["state"], save["storage"]
    for category in CATEGORIES:
        narrow = state["container"][category]
        blank = _zero(narrow[0])
        listed = entries.get(category, [])
        state["container"][category] = [copy.deepcopy(e) for e in listed] + [copy.deepcopy(blank)
                                                                              for _ in range(len(narrow) - len(listed))]
        store[category] = [_stored(category, e) for e in listed]
    store["available"] = 1
    state["settings"]["containerEmpty"] = 0


def container_entries(save, misc_counts=(95, 70)):
    """The container card_fixtures.build_container builds, from the save's own bag (state.inventory): its first
    weapon with blade and grip (the bag's grip with the most gem slots, two at least; two synthetic gems set), its
    first shield (one synthetic gem set, a slot made when it has none), its first armor that is not an accessory
    (taken off), two loose gems, two stacks (misc_counts) of the bag's first misc item and one of its second. Nothing
    is equipped. Returns ({category: entries}, {what: slot})."""
    bag = save["state"]["inventory"]
    entries = {c: [] for c in CATEGORIES}
    made = {}

    def gem(gid, parent, strength):
        g = _zero(bag["gems"][0])
        slot = len(entries["gems"])
        g.update(id=gid, strength=strength, setItemIndex=parent, index=slot + 1)
        entries["gems"].append(g)
        return slot

    weapon = next((copy.deepcopy(w) for w in bag["weapons"] if w["blade"]), None)
    if weapon is None:
        raise ValueError("the bag has no weapon")
    blade = copy.deepcopy(bag["blades"][weapon["blade"] - 1])
    grips = [g for g in bag["grips"] if g["id"]]
    grip = copy.deepcopy(max(grips, key=lambda g: g["gemSlots"]))
    grip["gemSlots"] = max(grip["gemSlots"], 2)
    blade.update(assembledWeaponIndex=1, index=1)
    grip.update(assembledWeaponIndex=1, index=1)
    entries["blades"].append(blade)
    entries["grips"].append(grip)
    weapon.update(blade=1, grip=1, isEquipped=0, gems=[0] * len(weapon["gems"]), index=1)
    for i in range(min(2, grip["gemSlots"])):
        weapon["gems"][i] = gem(263 + i, 1, 1 + i) + 1
    entries["weapons"].append(weapon)
    made["weapon"] = 0
    shield = next((copy.deepcopy(s) for s in bag["shields"] if s["base"]["id"]), None)
    if shield:
        shield.update(isEquipped=0, gems=[0] * len(shield["gems"]), index=1)
        shield["base"]["gemSlots"] = shield["base"]["gemSlots"] or 1
        shield["gems"][0] = gem(265, 1 | SHIELD_GEM, 2) + 1
        entries["shields"].append(shield)
        made["shield"] = 0
    armor = next((copy.deepcopy(a) for a in bag["armor"] if a["id"] and a["category"] != 7), None)
    if armor:
        armor.update(limb=0, index=1)
        entries["armor"].append(armor)
        made["armor"] = 0
    for i in range(2):
        gem(266 + i, 0, 3)
    ids = list(dict.fromkeys(m["id"] for m in bag["misc"] if m["id"]))
    if not ids:
        raise ValueError("the bag has no misc item")
    stacks = [(ids[0], misc_counts[0]), (ids[0], misc_counts[1])] + ([(ids[1], 1)] if len(ids) > 1 else [])
    for slot, (mid, n) in enumerate(stacks):
        entries["misc"].append({"id": mid, "count": n, "index": slot + 1})
    made["misc_id"] = ids[0]
    made["gems"] = len(entries["gems"])
    return entries, made


def container(save, kind="container"):
    """The save's container filled (container_entries). "container_none": the same with the save's generation one
    ahead of its settings' (MENU7's _findCurrentSave finds no save of this journey: emptyCard, then containerWarn, unless the game holds the container).
    Returns {what: slot}."""
    entries, made = container_entries(save)
    set_container(save, entries)
    if kind == "container_none":
        save["state"]["fileIdentity"]["generation"] += 1
    elif kind != "container":
        raise ValueError(kind)
    return made


def container_saves(source, dest, kind="container"):
    """A save folder at `dest` holding `source`'s first save with its container filled (container). Returns
    {what: slot}."""
    save = read(source)
    made = container(save, kind)
    write(dest, save)
    return made
