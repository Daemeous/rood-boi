#!/usr/bin/env python3
"""SPU RAM and relocated instrument digests from the 64-bit parent 2fd42c7f0.

Each checkpoint boots with the field clock and a private settings directory.
The card's first save must be in the save room.
"""
import argparse
import os
import pathlib
import shutil
import tempfile

from audio_golden_smoke import ending_input, fight
from checkpoints import ROOT, launch_at
from rood_rpc import OUT, Game, RpcError, save_copy
from test_saves import default_save  # noqa: E402


# Name, checkpoint, exact vsync, FNV-1a 64 of all SPU RAM and all instruments.
# The SPU RAM digest covers the reverb work area (0x75220 to the end), which holds
# the echo of whatever played in the last moments: a change in when sounds start
# moves it while every bank byte stays the same. Re-recorded 2026-12-22 after such
# shifts, checked against SPU RAM dumps of the last recording's build (2a0f4f8af):
# the bank log, every bank's bytes and the rest of RAM identical, only the reverb
# work area different. The first was the save room reached by the list of saves
# (cfaec6a8c: fight and ending), the last immediate disc loads (e683b804c, D2:
# opening and fight).
CHECKS = (
    ("title", "title", 960, "187b6105367e0bcf", "8f538b5813c67273"),
    ("opening", "opening", 3300, "9d1d484f5d26ce31", "e64b966865fa14a7"),
    ("fight", "save_room", 1873, "50156daf2fd94a6c", "23919e6df91fe21f"),
    ("ending", "save_room", 1793, "b0451e63bf965f0d", "371b1606ee00745a"),
)

# The title banks persist on all four paths.
MENU_BANKS = {
    0: ("declared", -1, 0, 32, 0x3100, 32768),
    5: ("declared", -1, 32, 32, 0x23100, 72960),
    200: ("effect", 0, 128, 96, 0xb100, 98304),
}
MUSIC_BANKS = {
    "opening": {69: ("music", 0, 64, 64, 0x35100, 256064)},
    "fight": {
        11: ("music", 0, 64, 32, 0x35100, 107584),
        95: ("music", 1, 96, 32, 0x55100, 124544),
    },
    "ending": {11: ("music", 0, 64, 32, 0x35100, 107584)},
}


def capture(name, checkpoint, card, scratch):
    env = {key: str(scratch / path) for key, path in (
        ("ROOD_OUT", "."), ("ROOD_SETTINGS", "settings.cfg"),
        ("ROOD_LIGHTS", "lights"), ("ROOD_PREFABS", "prefabs"),
        ("ROOD_PLUGINS", "plugins"), ("ROOD_PLUGIN_DATA", "plugin-data"),
        ("ROOD_CARD2", "card2-absent.mcd"),
        ("ROOD_SPU_BANK_LOG", f"{name}-banks.log"),
    )}
    play_card = scratch / f"{name}.mcd"
    if checkpoint == "save_room":
        save_copy(card, play_card)
    log = scratch / f"{name}.log"
    options = dict(card=str(play_card), fast=True, headless="null", extra_env=env)
    game = launch_at(checkpoint, log=log, **options)
    try:
        game.call("ui_menu", modern=False)
        if name == "opening":
            state = game.state()
            if (state["zone"], state["room"]) != (1, 0):
                raise RpcError("New Game did not reach zone 1 room 0")
        elif name == "fight":
            fight(game)
        elif name == "ending":
            ending_input(game)
            if game.call("spu")["xa_sector"] < 0:
                raise RpcError("the ending XA stream did not start")
        at, status = game.status()["vsync"], game.call("spu_banks")
        if name in ("opening", "fight"):
            snap = scratch / f"{name}.snap"
            game.call("snapshot", action="save", path=str(snap))
    finally:
        game.close()

    from_log = logged_banks(scratch / f"{name}-banks.log")
    # (the log has no declared_first: the first instrument's number as the bank declares it, which overrides name)
    if [{k: v for k, v in bank.items() if k != "declared_first"} for bank in status["banks"]] != from_log:
        raise RpcError(f"RPC banks {status['banks']} differ from loader log {from_log}")
    check_free_ranges(status)
    print(f"{name}: {len(from_log)} banks match the loader log, {len(status['free_ranges'])} free ranges")

    if name in ("opening", "fight"):
        game = Game.launch(snapshot=snap, log=scratch / f"{name}-restored.log", **options)
        try:
            if game.status()["vsync"] != at or game.call("spu_banks") != status:
                raise RpcError("a fresh process did not restore the checkpoint's SPU bank status")
            print(f"{name}: fresh-process restore matches at vsync {at}")
        finally:
            game.close()
    return at, status


def logged_banks(log):
    banks = []
    for line in log.read_text(errors="replace").splitlines():
        if not line.startswith("[spu-bank] "):
            continue
        if line == "[spu-bank] reset":
            banks.clear()
            continue
        if line == "[spu-bank] clear-music":
            banks = [old for old in banks if old["kind"] != "music"]
            continue
        _, kind, slot, akao, asset_id, first, count, address, size, asset = line.split()
        slot, akao, asset_id, first, count, address, size = map(int, (slot, akao, asset_id, first, count, address, size))
        bank = dict(kind=kind, slot=slot, akao_id=akao, asset_id=asset_id,
                    asset=asset if asset != "-" else None, first_instrument=first,
                    instrument_count=count, address=address, end=address + size, size=size)
        banks = [old for old in banks if not (
            first < old["first_instrument"] + old["instrument_count"]
            and old["first_instrument"] < first + count
            or size and old["size"] and address < old["end"] and old["address"] < bank["end"]
            or old["kind"] == kind and kind != "declared"
            and (old["akao_id"] == akao or kind == "music" and (count > 32 or size > 0x20000))
        )]
        banks.append(bank)
    return sorted(banks, key=lambda bank: bank["first_instrument"])


def check_free_ranges(status):
    ram_size = 512 * 1024
    if status["ram_size"] != ram_size or status["reserved_ranges"][0] != dict(address=0, end=0x3100, size=0x3100):
        raise RpcError(f"wrong SPU RAM size or fixed reservation: {status['reserved_ranges']}")
    available = bytearray(b"\1") * ram_size
    for region in status["banks"] + status["reserved_ranges"]:
        start, end = region["address"], region["end"]
        if not 0 <= start <= end <= ram_size or end - start != region["size"]:
            raise RpcError(f"invalid SPU RAM range: {region}")
        available[start:end] = bytes(end - start)
    free = []
    start = 0
    while (start := available.find(b"\1", start)) != -1:
        end = available.find(b"\0", start)
        end = ram_size if end == -1 else end
        free.append(dict(address=start, end=end, size=end - start))
        start = end
    if status["free_ranges"] != free:
        raise RpcError(f"RPC free ranges {status['free_ranges']} differ from expected {free}")


def check_banks(name, banks):
    by_id = {bank["akao_id"]: bank for bank in banks}
    fields = ("kind", "slot", "first_instrument", "instrument_count", "address", "size")
    expected_banks = MENU_BANKS | MUSIC_BANKS.get(name, {})
    for akao_id, expected in expected_banks.items():
        bank = by_id.get(akao_id)
        if not bank or bank["asset_id"] < 0 or tuple(bank[key] for key in fields) != expected:
            raise RpcError(f"unexpected bank {akao_id}: {bank}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--card", type=pathlib.Path, default=default_save())
    parser.add_argument("--out", type=pathlib.Path, default=OUT)
    args = parser.parse_args()
    if not args.card.exists():
        parser.error(f"saves not found: {args.card}")

    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    failed = False
    with tempfile.TemporaryDirectory(prefix="sound-bank-", dir=out) as work:
        scratch = pathlib.Path(work)
        for name, checkpoint, vsync, ram, instruments in CHECKS:
            try:
                at, status = capture(name, checkpoint, args.card, scratch)
                observed = (at, status["ram_fnv1a"], status["instruments_fnv1a"])
                print(f"{name}: vsync {at}, SPU RAM {observed[1]}, instruments {observed[2]}", flush=True)
                if observed != (vsync, ram, instruments):
                    raise RpcError(f"expected vsync {vsync}, SPU RAM {ram}, instruments {instruments}")
                check_banks(name, status["banks"])
            except (OSError, RpcError) as exc:
                print(f"FAIL: {name}: {exc}", flush=True)
                failed = True
        for log in scratch.glob("*.log"):
            shutil.copyfile(log, out / log.name)
    print("FAIL" if failed else "PASS", flush=True)
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
