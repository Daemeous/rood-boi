"""Read the committed PS1 symbol tables and select native function tables."""

NULL_WORD = "0x00000000"
FUNCTION_TABLE_IMAGES = (
    ("SLUS_010.40", 0x80010000 - 0x800),
    ("BATTLE/BATTLE.PRG", 0x80068800),
)


def load_symbols(path, rename, battle):
    addresses = {}
    function_addresses = {}
    function_sites = set()  # Static names shared by overlays keep every site.
    overlay_data = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.startswith("# overlay\t"):
            key = line.split("\t")[1]
            if battle or key in ("main", "title"):
                overlay_data[key] = {}
            continue
        if line.startswith("#"):
            continue
        source, kind, value, raw = line.split("\t")
        if kind != "addr" and source not in overlay_data:
            continue
        name, address = rename(raw), int(value, 16)
        if kind == "addr":
            addresses.setdefault(name, address)
            continue
        # Keep each overlay's own data addresses for name__overlay imports.
        if kind != "FUNC":
            overlay_data[source][name] = address
        if source.startswith("plg"):
            continue  # PLGs supply overlay-local data only.
        if kind == "FUNC":
            function_sites.add((name, address))
            destination = function_addresses
        else:
            destination = addresses
        if source == "ending":
            destination.setdefault(name, address)  # ENDING only fills gaps.
        else:
            destination[name] = address
    return addresses, function_addresses, function_sites, overlay_data


def table_rows(path):
    return [line.split("\t") for line in path.read_text(encoding="utf-8").splitlines()
            if not line.startswith("#")]


def select_function_tables(path, rename, image_ranges, addresses, functions, missing):
    """Yield the image, name and words for tables rehomed by the build."""
    table_labels = {}
    for image_key, label, *words in table_rows(path):
        table_labels.setdefault(image_key, []).append((label, words))

    def function_word(word):
        return word == NULL_WORD or word in functions

    for image_key, image_base, image_size in image_ranges:
        tables = {}
        order = []  # File order, including labels splat split off a table.
        for label, words in table_labels[image_key]:
            name = rename(label)
            tables[name] = None if words == ["-"] else [rename(word) for word in words]
            order.append(name)
        for name in sorted(missing):
            entries = tables.get(name)
            if not entries or name.startswith("jtbl_") or name not in addresses:
                continue
            if not 0 <= addresses[name] - image_base < image_size:
                continue
            # Rejoin contiguous function-only labels until native code
            # references a label by name (e.g. the next table).
            if all(map(function_word, entries)):
                index = order.index(name) + 1
                end = addresses[name] + 4 * len(entries)
                while index < len(order):
                    follow = order[index]
                    if follow in missing or addresses.get(follow) != end:
                        break
                    following_entries = tables[follow]
                    if not following_entries or not all(map(function_word, following_entries)):
                        break
                    entries = entries + following_entries
                    end += 4 * len(following_entries)
                    index += 1
            # Splat can leave unrelated trailing words under a table's label.
            # Keep the leading run if it ends at a literal. Mid-function
            # labels leave the table explicit.
            for cut, word in enumerate(entries):
                if not function_word(word):
                    if word.startswith("0x"):
                        entries = entries[:cut]
                    break
            if not entries or not all(map(function_word, entries)):
                continue
            if all(word == NULL_WORD for word in entries):
                continue
            yield image_key, name, entries
