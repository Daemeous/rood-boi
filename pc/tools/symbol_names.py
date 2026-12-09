"""The names the game's symbols were given after the decomp (pc/names/symbols.tsv).

The reference ELFs and config/ (the decomp's own tree, src/) keep the decomp's names (vs_battle_drawLockedFloatingLabel, vs_battle_aiActorAiStates);
our code (pc/src, game/) uses the new ones. The build reads the reference through renamer(), which turns an
original name into ours, so every address lookup finds the symbol under the name the code uses.
Written by pc/tools/import_names.py.
"""
import pathlib

ROOT = pathlib.Path(__file__).resolve().parents[2]
SYMBOLS = ROOT / "pc/names/symbols.tsv"
SCOPED_SYMBOLS = ROOT / "pc/names/scoped_symbols.tsv"


def scoped(path=SCOPED_SYMBOLS):
    """Map (defining overlay, original name) to the native name."""
    result = {}
    for line in pathlib.Path(path).read_text().splitlines():
        if line and not line.startswith("#"):
            _, overlay, old, new, _, _ = line.split("\t")
            if (overlay, old) in result:
                raise ValueError(f"duplicate scoped symbol: {overlay} {old}")
            result[overlay, old] = new
    return result


def symbol_pairs(path):
    path = pathlib.Path(path)
    if path.exists():
        for line in path.read_text().splitlines():
            if line and not line.startswith("#"):
                columns = line.split("\t")
                yield columns[2], columns[3]


def load(path=SYMBOLS):
    """{original name: new name} (columns: kind, overlay, original, new, confidence, source)."""
    return dict(symbol_pairs(path))


def renamer(path=SYMBOLS):
    """A function name -> name that maps an original name to ours and leaves any other as it is."""
    table = load(path)
    return lambda name: table.get(name, name)


def reverse_names(path=SYMBOLS):
    back = {new: old for old, new in symbol_pairs(path)}
    if pathlib.Path(path).resolve() == SYMBOLS:
        back.update({new: old for (_, old), new in scoped().items()})
    return back


def canonicaliser(path=SYMBOLS):
    """A function text -> text that turns every new name back into the decomp's (an object's symbols, sections and
    relocation targets), so what is hashed does not depend on the names: the save states' keys
    (snapshot_layout.py) stay what they were before a rename. A name inside a longer one (ending_<name>,
    <name>__battle) counts; a name inside a word does not."""
    import re
    back = reverse_names(path)
    if not back:
        return lambda text: text
    pattern = re.compile(r"(?<![A-Za-z0-9])(?:" + "|".join(re.escape(n) for n in sorted(back, key=len, reverse=True))
                         + r")(?![A-Za-z0-9])")
    return lambda text: pattern.sub(lambda m: back[m.group(0)], text)
