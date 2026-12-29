"""The models' and weapons' texture slots against the images the host places for them (T5 A7-3, game/battle/model_images.zig), both
ways: every placed "model.*" / "weapon.*" image lies at the place of a slot of its kind whose count of users is above 0, and every slot
whose count is above 0 lies inside an image of its kind. A slot's place: the page its record's page word names, its row and column in
the page from native_model's slot tables (pc/src/native_model/native_model.c actor_origin; a weapon's: half a page's width per slot,
row 0xE0). An image whose place a claimer took with no lent page free (boot_sdk.c pc_image_move_tenants) is parked: its texels kept by
the host, its entry of no width (it holds no place) at the image's place with its rows ("parked": its width): the slots it spanned count
as holding it, by that entry alone."""
import pathlib
import re

ROOT = pathlib.Path(__file__).resolve().parents[2]


def _actor_origins():
    text = (ROOT / "pc/src/native_model/native_model.c").read_text()
    body = re.search(r"actor_origin\[24\]\[3\] = \{(.*?)\};", text, re.S).group(1)
    rows = [tuple(int(n) for n in row.split(",")) for row in re.findall(r"\{([^{}]*)\}", body)]
    assert len(rows) == 24, rows
    return rows


ORIGINS = _actor_origins()
COUNT = {"model": 24, "weapon": 20}
TABLE = {"model": "vs_render_legacyActorTextureSlots", "weapon": "vs_battle_wepTextures"}


def slot_origin(kind, slot, tpage):
    if kind == "model":
        dx, dy = 0, ORIGINS[slot][2] << 6
    else:
        dx, dy = (slot & 1) * 32, 0xE0
    return ((tpage & 15) << 6) + dx, ((tpage >> 4) & 1) * 256 + dy


def records(game):
    """{kind: [(slot, page word, users)]}"""
    return {kind: [(i, game.value(f"{TABLE[kind]}[{i}].tpage"), game.value(f"{TABLE[kind]}[{i}].refCount")) for i in range(COUNT[kind])]
            for kind in COUNT}


def mismatches(game):
    """(images, leaked, bare): the live model / weapon images by name, the images at no used slot ((name, x, y)), the used slots in no
    image ((kind, slot))."""
    slots = records(game)
    live = [e for e in game.call("images", allocations=True)["live"] if e["name"].startswith(("model.", "weapon.")) and not e["retiring"]]
    leaked, bare = [], []
    for e in live:
        kind = e["name"].split(".")[0]
        if not any(users > 0 and slot_origin(kind, s, tpage) == (e["x"], e["y"]) for s, tpage, users in slots[kind]):
            leaked.append((e["name"], e["x"], e["y"]))
    for kind, rows in slots.items():
        for s, tpage, users in rows:
            if users <= 0:
                continue
            x, y = slot_origin(kind, s, tpage)
            if not any(e["name"].startswith(kind + ".") and (e["x"] <= x < e["x"] + e["w"] and e["y"] <= y < e["y"] + e["h"]
                                                             or e.get("parked") and e["x"] == x and e["y"] <= y < e["y"] + e["h"]) for e in live):
                bare.append((kind, s))
    return {e["name"]: e for e in live}, leaked, bare
