#!/usr/bin/env python3
"""Refresh the PC build's reference tables from a completed PS1 decompilation build.

The decompilation's own tree (its Makefile, splat configs under config/ and build/) is not part of this repository: pass the checkout where it was built with
--decomp DIR. Nothing in the PC build reads it; the committed tables under pc/names/ are what the build reads."""

import argparse
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile


ROOT = pathlib.Path(__file__).resolve().parents[2]
DECOMP = ROOT  # the decompilation checkout (--decomp); this repository only has the keys under assets/
LD_FLAGS = ["-nostdlib", "--build-id=none", "--unresolved-symbols=ignore-all", "--noinhibit-exe"]
LD_NOISE = re.compile(
    r"relocation truncated to fit|: in function `|additional relocation overflows"
    r"|has a LOAD segment with RWX permissions"
)


def mips_tool(tool, args, work):
    """Use the host's cross-binutils or the decompilation's local image."""
    executable = f"mipsel-linux-gnu-{tool}"
    command = [executable, *args]
    if not shutil.which(executable):
        command = [
            "docker", "run", "--rm", "--pull=never", "--cpus=2",
            "-u", f"{os.getuid()}:{os.getgid()}",
            "-v", f"{DECOMP}:/work:ro", "-v", f"{work}:{work}",
            "-e", "LC_ALL=C", "-w", "/work", "rood-reverse-dev:local", *command,
        ]
    return subprocess.run(command, cwd=DECOMP, capture_output=True, text=True,
                          env={**os.environ, "LC_ALL": "C"})


def link_symbols(config, scripts, output, work, extra=()):
    args = [*LD_FLAGS, "-L", f"build/config/{config}"]
    for script in scripts:
        args.extend(("-T", script))
    result = mips_tool("ld", [*args, *extra, "-o", output], work)
    # The overlays use -R only for the symbol table. The resulting MIPS
    # relocation overflows are expected, but duplicate definitions are errors.
    shown = [line for line in (result.stdout + result.stderr).splitlines() if not LD_NOISE.search(line)]
    for line in shown:
        print(line, file=sys.stderr)
    if any("multiple definition" in line for line in shown):
        raise SystemExit(f"{output.name}: symbols defined twice in the reference link")
    result.check_returncode()


def elf_symbols(elf):
    result = subprocess.run(["readelf", "-sW", elf], cwd=DECOMP, check=True, capture_output=True,
                            text=True, env={**os.environ, "LC_ALL": "C"})
    return [parts for line in result.stdout.splitlines() if len(parts := line.split()) >= 8]


def reference_elfs(work):
    main = work / "main-symbols.elf"
    link_symbols("SLUS_010.40", ("link.ld", "undefined_funcs_auto.txt", "undefined_syms_auto.txt"), main, work)

    # Main's exported ELF keeps absolute symbols that other overlays define
    # themselves. Strip them in the copy passed to the overlay links.
    slus = pathlib.Path("build/data/SLUS_010.40.elf")
    foreign = sorted(p[7] for p in elf_symbols(slus) if p[6] == "ABS" and p[3] != "FILE")
    stripped = work / "slus-symbols.elf"
    result = mips_tool("objcopy", [*[f"--strip-symbol={n}" for n in foreign], slus, stripped], work)
    if result.returncode:
        raise SystemExit(f"objcopy {slus.name}: {result.stderr.strip()}")

    overlays = {"main": main, "title": DECOMP / "build/data/TITLE/TITLE.PRG.elf"}
    for key, config in (("battle", "BATTLE/BATTLE.PRG"), ("init", "BATTLE/INITBTL.PRG")):
        output = work / f"{key}-symbols.elf"
        link_symbols(config, ("link.ld",), output, work, ("-R", stripped))
        overlays[key] = output
    overlays["mainmenu"] = DECOMP / "build/data/MENU/MAINMENU.PRG.elf"
    for pattern in ("MENU/MENU?.PRG.elf", "EFFECT/PLG*.BIN.elf"):
        for elf in sorted((DECOMP / "build/data").glob(pattern)):
            overlays[elf.name.split(".")[0].lower()] = elf
    overlays["ending"] = DECOMP / "build/data/ENDING/ENDING.PRG.elf"
    return overlays


def symbol_rows(overlays):
    # Keep the original map precedence and ELF symbol order. Even different
    # raw names can collide when the PC build applies its aliases.
    for config in ("SLUS_010.40", "TITLE/TITLE.PRG", "BATTLE/BATTLE.PRG"):
        for source in (f"config/{config}/symbol_addrs.txt", f"build/config/{config}/undefined_syms_auto.txt"):
            path = DECOMP / source
            if path.exists():
                for name, value in re.findall(r"^(\w+)\s*=\s*(0x[0-9A-Fa-f]+)", path.read_text(), re.M):
                    yield source, "addr", f"0x{int(value, 16):08x}", name

    for key, elf in overlays.items():
        yield "# overlay", key
        kinds = ("OBJECT", "NOTYPE") if key.startswith("plg") else ("OBJECT", "FUNC", "NOTYPE")
        for parts in elf_symbols(elf):
            if parts[3] in kinds and parts[6] != "UND":
                yield key, parts[3], f"0x{int(parts[1], 16):08x}", parts[7]


def function_table_rows():
    for image in ("SLUS_010.40", "BATTLE/BATTLE.PRG"):
        files = sorted((DECOMP / "build/src" / image).glob("*data.s"))
        if not files:
            raise SystemExit(f"No *data.s files for {image}; run the PS1 decompilation build first")
        for path in files:
            # Keep invalid and empty labels as well: either can stop the PC
            # build from rejoining two labels in a split function table.
            label = None
            for line in path.read_text().splitlines():
                match = re.match(r"\s*dlabel (\w+)", line)
                if match or re.match(r"\s*enddlabel", line):
                    if label is not None:
                        yield image, label, *words
                    label = match[1] if match else None
                    words = []
                elif label is not None and words != ["-"] and line.strip():
                    word = re.search(r"\.word (\w+)", line)
                    if word:
                        words.append(word[1])
                    else:
                        words = ["-"]
            if label is not None:
                yield image, label, *words


def plg_duplicate_rows():
    makefile = (DECOMP / "config/EFFECT/Makefile").read_text().replace("\\\n", " ")
    for copies, original in re.findall(r"\$\(call PLGBINS,([\d ]+)\):\s*\$\(call PLGBINS,(\d+)\)", makefile):
        for copy in copies.split():
            yield copy, original


SEGMENT_SOURCES = ("SLUS_010.40", "BATTLE/BATTLE.PRG", "BATTLE/INITBTL.PRG", "ENDING/ENDING.PRG", "TITLE/TITLE.PRG")


def segment_rows():
    """The decompilation's segment starts and types of each file the pointer scan reads (config/<file>/splat.yaml), in file order:
    the build tells data from code and pixels by them (build_boot.py data_ranges)."""
    import yaml
    for source in SEGMENT_SOURCES:
        spec = yaml.safe_load((DECOMP / "config" / source / "splat.yaml").read_text())
        for segment in spec["segments"]:
            if not isinstance(segment, dict):
                continue
            for sub in segment.get("subsegments", [segment]):
                if isinstance(sub, dict):
                    yield source, str(sub["start"]), str(sub["type"])
                elif len(sub) > 1:
                    yield source, str(sub[0]), str(sub[1])


def disc_file_rows():
    """Every file of the retail disc as mkpsxiso laid it out (build/config/SLUS-01040_LBA.txt): path, kind, first sector, sectors, bytes. These are facts about
    the disc's files (where they start and how long they are), not their content."""
    stack = []
    for line in (DECOMP / "build/config/SLUS-01040_LBA.txt").read_text().splitlines():
        cells = [c.strip() for c in line.split("|")]
        if len(cells) < 6 or cells[0] in ("Type", ""):
            continue
        kind, name = cells[0], cells[1]
        if kind == "Dir":
            stack.append(name)
        elif kind == "End":
            stack.pop()
        elif kind in ("File", "XA", "STR", "CDDA"):
            yield "/".join(stack + [name]), kind, cells[3], cells[2], cells[5]


def string_files():
    return ("BATTLE/BATTLE.PRG", *sorted(p.parent.relative_to(DECOMP / "config").as_posix() for p in (DECOMP / "config/MENU").glob("*.PRG/splat.yaml")))


STRING_BINS = (("MENU/ITEMHELP.BIN", "table", 0), ("MENU/MCMAN.BIN", "table", 0), ("MENU/MENU12.BIN", "table", 0), ("MENU/ITEMNAME.BIN", "fixed", 24))


def string_asset_rows():
    """The string tables the C units are built against (VS_<table>_OFFSET enums and the u_short data of build/assets/**/*.h and *.vsString, which the decompilation's
    make wrote from the disc's files): the stem, the kind (table: a vsString table; fixed: records of one length), the disc file, where in it the table lies (start, end:
    the next segment's start, `end` for the file's end) and its record length. The names of the strings are the committed assets/<stem>.yaml keys."""
    import yaml
    for file in string_files():
        config = DECOMP / "config" / file / "splat.yaml"
        spec = yaml.safe_load(config.read_text())
        starts, tables = [], []
        for segment in spec["segments"]:
            entries = [segment] + (list(segment.get("subsegments", [])) if isinstance(segment, dict) else [])
            for entry in entries:
                if isinstance(entry, dict):
                    start, kind, name = entry["start"], entry.get("type"), entry.get("name")
                    length = entry.get("length", 0)
                else:
                    start, kind, name, length = entry[0], entry[1] if len(entry) > 1 else None, entry[2] if len(entry) > 2 else None, 0
                if isinstance(start, int):
                    starts.append(start)
                    if kind in ("vsStringTable", "vsStringFixedLengthTable"):
                        tables.append((start, kind, name, length))
        starts = sorted(set(starts))
        for start, kind, name, length in tables:
            if not (ROOT / "assets" / file / f"{name}.yaml").exists():
                continue  # (a table the decompilation has no key list for yet: nothing includes its header)
            later = [x for x in starts if x > start]
            yield (f"{file}/{name}", "fixed" if kind == "vsStringFixedLengthTable" else "table", file, str(start),
                   str(later[0]) if later else "end", str(length), f"{file}/{name}.yaml", "0")
    for stem, kind, length in STRING_BINS:
        yield stem, kind, stem, "0", "end", str(length), f"{stem}.yaml", "0"
    # not text: the sound driver's LFO quirk, the 0x40 bytes of the executable's code before Sound_Cmd_11_Nop read as 16-bit samples (25AC.c); a range
    # the game reads from the disc at start-up, like the tables (kind range: no header, no keys)
    yield "SLUS_010.40/lfoQuirk", "range", "SLUS_010.40", str(0x939C), str(0x939C + 72), "0", "-", "0"


def constant_rows():
    """Sizes of pieces the decompilation extracted from the files that the C source is compiled against: MENUBGSZ, the title screen's background (TITLE.PRG)."""
    yield "MENUBGSZ", str((DECOMP / "build/assets/TITLE/TITLE.PRG/_titleScreenBg.rleRgb555.img.bin").stat().st_size), "TITLE/TITLE.PRG _titleScreenBg.rleRgb555"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output-dir", type=pathlib.Path, default=ROOT / "pc/names",
                        help="where to write the TSV files (default: pc/names)")
    parser.add_argument("--disc-only", action="store_true",
                        help="write only the disc's file table and constants (they need no MIPS toolchain)")
    parser.add_argument("--decomp", type=pathlib.Path, required=True, help="the decompilation checkout whose build/ and config/ are read")
    args = parser.parse_args()
    global DECOMP
    DECOMP = args.decomp.resolve()
    tables = {
        "disc_files.tsv": ("path\tkind\tfirst sector\tsectors\tbytes", list(disc_file_rows())),
        "constants_ps1.tsv": ("name\tvalue\tsource", list(constant_rows())),
        "string_assets.tsv": ("stem\tkind\tdisc file\tstart\tend\trecord length\tkeys (assets/)\twords", list(string_asset_rows())),
    }
    if not args.disc_only:
        with tempfile.TemporaryDirectory(prefix="ps1-symbols-") as directory:
            symbols = list(symbol_rows(reference_elfs(pathlib.Path(directory).resolve())))
        tables.update({
            "symbols_ps1.tsv": ("source\tkind\taddress\tname", symbols),
            "function_tables.tsv": ("image\tlabel\twords...", list(function_table_rows())),
            "plg_duplicates.tsv": ("copy\toriginal", list(plg_duplicate_rows())),
            "segments_ps1.tsv": ("file\tstart\ttype", list(segment_rows())),
        })
    args.output_dir.mkdir(parents=True, exist_ok=True)
    for name, (columns, rows) in tables.items():
        path = args.output_dir / name
        path.write_text(f"# {columns}\n" + "".join("\t".join(row) + "\n" for row in rows),
                        encoding="utf-8", newline="\n")
        print(f"{path}: {sum(not row[0].startswith('#') for row in rows)} rows")
    if args.output_dir.resolve() == (ROOT / "pc/names").resolve():
        import string_assets  # the headers (names and offsets, no text) and the tables' sizes, from the user's disc: pc/names/string_headers
        string_assets.export()


if __name__ == "__main__":
    main()
