"""Symbolic results of the initial-data and pointer analysis for native imports."""

import re

from ps1_tables import table_rows

SYMBOL = r"[A-Za-z_]\w*"
PATH = r"(?:SLUS_010\.40|(?:BATTLE|TITLE|ENDING|EFFECT|MENU)/[A-Z0-9]+\.(?:PRG|BIN|SYD))"
NATURAL = r"(?:0|[1-9][0-9]*)"
OWNER = r"(?:-|ending|title|plg[0-9]{3})"
REGION = r"rood_lp64_(?:plain_)?[0-9a-f]{8}(?:_(?:ending|title|plg[0-9]{3}))?"


def read_rows(directory, name, *columns):
    path = directory / f"import_{name}.tsv"
    seen = set()
    for row in table_rows(path):
        if len(row) != len(columns) or any(not re.fullmatch(pattern, cell, re.ASCII)
                                           for pattern, cell in zip(columns, row)):
            raise ValueError(f"{path}: invalid symbolic row {row!r}")
        key = tuple(row[:2] if name == "relocations" else row[:1])
        if key in seen:
            raise ValueError(f"{path}: duplicate row for {key}")
        seen.add(key)
        yield row


class ImportTables:
    def __init__(self, directory):
        self.files = {path: (int(size), digest) for path, size, digest in
                      read_rows(directory, "files", PATH, NATURAL, "[0-9a-f]{64}")}
        self.file_sizes = {path: size for path, (size, _) in self.files.items()}
        self.candidates = {name: (owner, int(start), int(size)) for name, owner, start, size in
                           read_rows(directory, "candidates", SYMBOL, OWNER, NATURAL, NATURAL)}
        self.regions = {name: (kind, path, int(offset), int(size), initializer)
                        for name, kind, path, offset, size, initializer in
                        read_rows(directory, "regions", REGION, "plain|ptr", f"{PATH}|-", NATURAL, NATURAL, "disc|zero")}
        self.relocations = {}
        for region, offset, target, addend in read_rows(directory, "relocations", REGION, NATURAL, REGION, NATURAL):
            self.relocations.setdefault(region, []).append((int(offset), target, int(addend)))

    def write_file_identities(self, output):
        output.write_text("/* Generated from pc/names/import_files.tsv. */\n" + "".join(
            f'    {{ "{path}", {size}, "{digest}" }},\n'
            for path, (size, digest) in self.files.items()), encoding="ascii")

    def check_candidates(self, candidates, native=()):
        for name, (start, size, kind, _) in candidates.items():
            owner = kind[0] or "-"
            if self.candidates.get(name) != (owner, start, size):
                raise ValueError(f"Unverified native import candidate {name}: {owner}, {size} bytes (import_candidates.tsv)")
        # Both ways: a row the build no longer computes (its import gone, renamed or pinned) is stale, not verified.
        stale = sorted(set(self.candidates) - set(candidates) - set(native))
        if stale:
            raise ValueError(f"Stale native import candidates (the build computes none of them): {', '.join(stale)} (import_candidates.tsv)")

    def initializers(self, placements, image_file):
        manifest, reloc_lists = [], {}
        native_sizes = {region: (end - start) * (2 if kind == "ptr" else 1) + pad
                        for kind, _, start, end, region, pad in placements}
        for kind, owner, start, end, region, pad in placements:
            size = end - start
            path, offset = image_file(start, size, owner)
            row = self.regions.get(region)
            if row is None or row[:4] != (kind, path, offset, size):
                raise ValueError(f"Unverified native import region {region}: {kind}, {path}+{offset}, {size} bytes (import_regions.tsv)")
            if path != "-" and (offset < 0 or size <= 0 or offset + size > self.file_sizes[path]):
                raise ValueError(f"Native import {region} lies outside {path}")
            if row[4] == "zero":
                if region in self.relocations:
                    raise ValueError(f"Zero-initialized import {region} has relocations")
                continue
            if path == "-":
                raise ValueError(f"Native import {region} has no disc file")
            manifest.append((region, native_sizes[region], int(kind == "ptr"), path, offset, size, pad))
            for slot, target, addend in self.relocations.get(region, ()):
                if kind != "ptr" or slot % 8 or slot + 8 > native_sizes[region]:
                    raise ValueError(f"Native import relocation {region}+{slot} is outside a pointer slot")
                if target not in native_sizes or addend >= native_sizes[target]:
                    raise ValueError(f"Native import relocation {region}+{slot} has no target {target}+{addend}")
                expression = f"(unsigned long long)((char*)&{target}[0] + {addend})"
                reloc_lists.setdefault(region, []).append((slot, expression))
        return manifest, reloc_lists
