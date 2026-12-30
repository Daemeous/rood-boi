#!/usr/bin/env python3
"""Check the native function and callback tables against the extracted PS1 files."""

import argparse
import json
import pathlib
import re
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
BUILD = ROOT / "pc/build/boot64"
NAMES = ROOT / "pc/names"
sys.path.insert(0, str(ROOT / "pc/tools"))

import symbol_names  # noqa: E402
from ps1_tables import FUNCTION_TABLE_IMAGES, NULL_WORD, load_symbols, select_function_tables  # noqa: E402


# The explicitly rehomed BATTLE callbacks and their exact PS1 targets.
CALLBACK_TABLES = (
    (0x800EC25C, [0x800CBBCC, 0x800CC128, 0x800CC204, 0x800CC600]),
    (
        0x800F1760,
        [0x800E3EAC, 0x800E3C30] * 2
        + [0x800E3FF4, 0x800E3C3C] * 2
        + [0x800E40F0, 0x800E3C48] * 2,
    ),
    (
        0x800F1790,
        [
            0x800DBA4C,
            0x800DBA88,
            0x800DBB98,
            0x800DA5CC,
            0x800DA6A4,
            0x800DA738,
            0x800DAA6C,
            0x800DAAD8,
            0x800DBC0C,
            0,
        ],
    ),
    (
        0x800E85CC,
        [
            0x80091C6C,
            0x80091FE8,
            0x80091E10,
            0x80092540,
            0x80092540,
            0x80092540,
            0x800923F8,
        ],
    ),
    (
        0x800E85E8,
        [
            0x80092C68,
            0x80092E14,
            0x80092F6C,
            0x80092F74,
            0x80092F98,
            0x80092FBC,
            0x8009352C,
            0x800935B8,
            0x80092E7C,
            0x800935F8,
            0x8009361C,
            0x800936F0,
            0x80093640,
        ],
    ),
)


def read_generated(path):
    tables = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("/* ") or re.fullmatch(r"extern char \w+\[\];", line):
            continue
        declaration = re.fullmatch(r"void\* const (\w+)\[\] = \{ (.*) \};", line)  # (const: read-only data, 9cbeaf5ff)
        if not declaration:
            raise ValueError(f"invalid generated function table declaration: {line}")
        name, words = declaration.groups()
        if name in tables:
            raise ValueError(f"Function table {name} is defined twice")
        entries = []
        for word in words.split(", "):
            if word == "0":
                entries.append(NULL_WORD)
            elif target := re.fullmatch(r"\(void\*\)(\w+)", word):
                entries.append(target[1])
            else:
                raise ValueError(f"Function table {name} has invalid entry {word!r}")
        tables[name] = entries
    if not tables:
        raise ValueError("no generated function tables found")
    return tables


def verify_words(label, image, base, address, targets):
    offset = address - base
    if not 0 <= offset <= len(image) - 4 * len(targets):
        raise ValueError(f"{label} at {address:#010x} extends outside the image")
    actual = struct.unpack_from(f"<{len(targets)}I", image, offset)
    for index, (found, expected) in enumerate(zip(actual, targets)):
        if found != expected:
            raise ValueError(f"{label} differs at word {index} ({address + 4 * index:#010x}): "
                             f"image has {found:#010x}, expected {expected:#010x}")


def check(args, images):
    rename = symbol_names.renamer()
    addresses, functions, _, _ = load_symbols(args.symbols, rename, battle=True)
    tables = read_generated(args.generated)
    # Native imports also mark boundaries, even for labels containing only
    # zeros (e.g. vs_battle_vitalsTickCounter after _actionEffectMediators).
    # The LP64 import report preserves those names after function tables move.
    missing = tables.keys() | json.loads(args.imports.read_text(encoding="utf-8")).keys()
    bases = dict(FUNCTION_TABLE_IMAGES)
    ranges = [(key, base, len(images[key])) for key, base in bases.items()]
    selected = {name: (image_key, entries) for image_key, name, entries in select_function_tables(
        NAMES / "function_tables.tsv", rename, ranges, addresses, functions, missing
    )}
    for name, entries in tables.items():
        label = f"Function table {name}"
        if name not in selected:
            raise ValueError(f"{label} is absent from the committed table selection")
        image_key, expected = selected[name]
        if len(entries) != len(expected):
            raise ValueError(f"{label} has {len(entries)} words, expected {len(expected)}")
        try:
            targets = [0 if word == NULL_WORD else functions[word] for word in entries]
        except KeyError as error:
            raise ValueError(f"{label} has no PS1 function address for {error.args[0]}") from error
        verify_words(label, images[image_key], bases[image_key], addresses[name], targets)
        if entries != expected:
            raise ValueError(f"{label} has different function names than the committed table")
    if absent := selected.keys() - tables.keys():
        raise ValueError(f"Function table {min(absent)} is missing from the generated C")

    battle_key, battle_base = FUNCTION_TABLE_IMAGES[1]
    for address, targets in CALLBACK_TABLES:
        verify_words(f"Callback table {address:#010x}", images[battle_key], battle_base, address, targets)
    print(f"PASS: {len(tables)} function tables ({sum(map(len, tables.values()))} words) and "
          f"{len(CALLBACK_TABLES)} BATTLE callback tables ({sum(len(t) for _, t in CALLBACK_TABLES)} words)")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--slus", type=pathlib.Path, default=ROOT / "data/SLUS_010.40",
                        help="path to the extracted SLUS_010.40")
    parser.add_argument("--battle", type=pathlib.Path, default=ROOT / "data/BATTLE/BATTLE.PRG",
                        help="path to the extracted BATTLE.PRG")
    parser.add_argument("--generated", type=pathlib.Path, default=BUILD / "function_tables.c",
                        help="path to the generated function_tables.c")
    parser.add_argument("--imports", type=pathlib.Path, default=BUILD / "lp64_imports.json",
                        help="path to the build's lp64_imports.json")
    parser.add_argument("--symbols", type=pathlib.Path, default=NAMES / "symbols_ps1.tsv",
                        help="path to the PS1 symbol address table")
    args = parser.parse_args()
    for path in (args.slus, args.battle):
        if not path.is_file():
            print(f"SKIP: extracted PS1 file missing: {path}")
            return 77
    if not args.generated.is_file():
        print(f"SKIP: {args.generated} missing. This test requires a prior 64-bit build (pc/tools/build_boot.py --arch 64).")
        return 77
    try:
        images = {key: path.read_bytes() for (key, _), path in zip(FUNCTION_TABLE_IMAGES, (args.slus, args.battle))}
        check(args, images)
    except (OSError, ValueError) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
