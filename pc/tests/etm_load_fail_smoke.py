#!/usr/bin/env python3
"""A failed ETM load leaves nothing held: the next ETM load runs (game/battle/load_etm.zig).

    python3 pc/tests/etm_load_fail_smoke.py --card pc/build/test-card1.mcd

The object-data queue (vs_battle_objectDataSlots, run each field frame) drops a request whose load fails. An ETM load (type 9,
a weapon's effect texture) reads its file and frees the read before it reserves its texture page; a page already reserved
fails it. This test reserves the page a request names, queues the request, and checks the failure leaves the loader idle
(_loadEtmState 0), the read pool empty and the heap as it was; then frees the page and queues the same request again, which
must load (a loader left at 1 took the dropped load's freed read for its own, and the game stopped on it). Its texels are a placed
image at the page; the object's next load at another page gives it up with the page and places the next there.
"""
import argparse
import pathlib
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from checkpoints import launch_at  # noqa: E402
from rood_rpc import OUT, RpcError  # noqa: E402
from test_saves import default_save  # noqa: E402

PAGES = range(0x19, 0x20)  # the pages vs_render_reserveTexturePages takes
OBJECTS = 16       # object indices (vs_actors_sequenceTexturePagesOneBased)
POOL = 32          # the read pool's slots (game_cd_queue.h), 16 bytes each, the state first


def pool_held(g):
    raw = g.data("_cdQueue", POOL * 16)
    return [i for i in range(POOL) if struct.unpack_from("<h", raw, i * 16)[0]]


def queue(g, model, obj, page):
    g.store_data("vs_battle_objectDataSlots[0]", bytes(g.info("vs_battle_objectDataSlots[0]")["size"]))
    g.store("vs_battle_objectDataSlots[0].index", obj)
    g.store("vs_battle_objectDataSlots[0].modelId", model)
    g.store("vs_battle_objectDataSlots[0].asset.textureSlot", page)
    g.store("vs_battle_objectDataSlots[0].dataType", 9)


def settle(g, limit=20):
    for _ in range(limit):
        g.run(1)
        if g.value("vs_battle_objectDataSlots[0].dataType") == 0 and g.value("_loadEtmState") == 0:
            return True
    return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--card", type=pathlib.Path, default=default_save())
    args = ap.parse_args()
    out = OUT / "etm_load_fail"
    out.mkdir(parents=True, exist_ok=True)
    g = launch_at("save_room", card=args.card, fast=True, log=out / "game.log",
                  extra_env={"ROOD_WINDOW": "640x480", "ROOD_GI": "0"})
    fails = []
    try:
        sizes = g.data("_etmFileSectorSizes", 64)
        model = next(i for i, s in enumerate(sizes) if s)
        if g.value("vs_battle_objectDataSlots[0].dataType") or g.value("_loadEtmState") or pool_held(g):
            raise RuntimeError("the room is still loading")
        flags = g.data("vs_render_legacyTexturePageReservations", 0x20)
        pages = g.data("vs_actors_sequenceTexturePagesOneBased", OBJECTS)
        page = next(p for p in PAGES if not flags[p])  # a page no one holds
        obj = max(i for i in (1, 2, 3) if not pages[i])  # a shared sequence bank (objects 1-3: the scripts' ETM loads) without a page
        print(f"model {model}, page {page:#x}, object {obj}")
        heap = g.heap_free()

        g.store(f"vs_render_legacyTexturePageReservations[{page}]", 4)  # the page is taken: the load fails
        queue(g, model, obj, page)
        if not settle(g):
            fails.append(f"the failed load left the queue at {g.value('vs_battle_objectDataSlots[0].dataType')}, "
                         f"the loader at {g.value('_loadEtmState')}")
        if pool_held(g):
            fails.append(f"the failed load left reads held: {pool_held(g)}")
        if g.heap_free() != heap:
            fails.append(f"the failed load left the heap at {g.heap_free()} free (was {heap})")
        print(f"failed load: loader {g.value('_loadEtmState')}, reads held {pool_held(g)}, heap {g.heap_free()} (was {heap})")

        g.store(f"vs_render_legacyTexturePageReservations[{page}]", 0)
        queue(g, model, obj, page)
        if not settle(g):
            fails.append("the second load did not finish")
        # The load reserves the page (4).
        elif g.value(f"vs_render_legacyTexturePageReservations[{page}]") != 4:
            fails.append(f"the second load did not reserve page {page:#x}")
        if pool_held(g) or g.heap_free() != heap:
            fails.append(f"the second load left reads {pool_held(g)}, heap {g.heap_free()} (was {heap})")
        print(f"second load: page {page:#x} reserved {g.value(f'vs_render_legacyTexturePageReservations[{page}]')}, reads held {pool_held(g)}")

        # The ETM's texels are a placed image at its page (load_etm.zig): one after the second load; the bank's next load at another page
        # gives the first up with its page (freed after the retirement frames) and places the next there.
        def etm_images():
            return {e["name"]: e for e in g.call("images", allocations=True)["live"] if e["name"].startswith("etm.")}
        name = f"etm.{model}.{page}"
        placed = etm_images().get(name)
        if not placed or (placed["x"], placed["y"], placed["w"], placed["retiring"]) != ((page & 15) * 64, 256, 64, 0):
            fails.append(f"the second load's image is not at page {page:#x}: {etm_images()}")
        flags = g.data("vs_render_legacyTexturePageReservations", 0x20)
        other = next((p for p in PAGES if not flags[p] and p != page), None)
        if other is not None:
            queue(g, model, obj, other)
            if not settle(g):
                fails.append("the third load did not finish")
            g.run(10)
            now = etm_images()
            kept = g.value(f"vs_render_legacyTexturePageReservations[{page}]") != 0
            want = {f"etm.{model}.{other}"}
            nxt = now.get(f"etm.{model}.{other}")
            if kept or set(now) != want or not nxt or (nxt["x"], nxt["retiring"]) != ((other & 15) * 64, 0):
                fails.append(f"after the load at page {other:#x}: the images {list(now)} (want {sorted(want)}: page {page:#x} "
                             f"{'still reserved' if kept else 'given up'})")
            print(f"third load: page {page:#x} {'still reserved' if kept else 'given up'}, images {[(n, e['x'], e['retiring']) for n, e in now.items()]}")
    except (RpcError, ConnectionError, OSError) as e:
        fails.append(f"the game stopped: {e}")
    finally:
        try:
            g.close()
        except BaseException:
            pass
    for f in fails:
        print("FAIL: " + f)
    if not fails:
        print("PASS: a failed ETM load leaves the loader idle, no read held and the heap as it was; the next load runs")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
