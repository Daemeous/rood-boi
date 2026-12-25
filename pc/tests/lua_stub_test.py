#!/usr/bin/env python3
"""The editor's type stub for `rood` (pc/docs/lua/*.lua, read by a language server through .luarc.json)
names exactly what the game gives a plugin.

    python3 pc/tests/lua_stub_test.py            the game's own `rood`, walked in a running game
    python3 pc/tests/lua_stub_test.py --static   only the stub's own checks and its names against the host's list of
                                                 its functions (pc/src/lua/lua_api_table.cpp; no game)

The ground truth is the game: a plugin that declares every capability (granted over RPC) walks `rood`
recursively and lists each name with its type; the stub's `function rood.a.b()` and `rood.a.b = value`
lines must be that list, name for name and type for type. A name the game binds that the stub lacks,
a name the stub declares that the game does not have, and a different type all fail. The stub's
`rood.HudKind` alias is held against the game's list of HUD kinds (pc/src/hud/hud_elements.cpp).
"""
import argparse
import pathlib
import re
import shutil
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from rood_rpc import OUT, Game  # noqa: E402

STUB = ROOT / "pc/docs/lua"
CAPABILITIES = ["fs.read", "fs.write", "net:example.com", "exec", "memory.read", "memory.write", "flags.write",
                "native", "game.pause", "camera", "post", "ui.hide", "capture", "input.capture", "dev.tools"]

# Every name under rood with its Lua type, written as one text (a plugin's eval returns it).
WALK = r'''
local out = {}
local function walk(t, path, depth)
  local keys = {}
  for k in pairs(t) do if type(k) == "string" then keys[#keys + 1] = k end end
  table.sort(keys)
  for _, k in ipairs(keys) do
    local v, p = t[k], path .. "." .. k
    out[#out + 1] = p .. " " .. type(v)
    if type(v) == "table" and depth < 6 then walk(v, p, depth + 1) end
  end
end
walk(rood, "rood", 1)
return table.concat(out, "\n")
'''

FUNCTION = re.compile(r"^function (rood(?:\.[A-Za-z_]\w*)+)\(")
FIELD = re.compile(r"^(rood(?:\.[A-Za-z_]\w*)+)\s*=\s*(.+?)\s*$")


def value_type(text):
    if text.startswith("{"):
        return "table"
    if text[0] in "\"'":
        return "string"
    if text in ("true", "false"):
        return "boolean"
    if re.fullmatch(r"-?[0-9][0-9a-fA-Fx.e+-]*", text):
        return "number"
    raise AssertionError(f"a stub value the test cannot type: {text}")


def stub_names():
    """{path: type} of everything the stub declares, and the HudKind alias members."""
    names, kinds, files = {}, [], sorted(STUB.glob("*.lua"))
    assert files, f"no stub in {STUB}"
    for file in files:
        lines = file.read_text().splitlines()
        assert lines and lines[0] == "---@meta", f"{file.name}: a stub file starts with ---@meta"
        in_kinds = False
        for number, line in enumerate(lines, 1):
            where = f"{file.name}:{number}"
            if line.startswith("---@alias rood.HudKind"):
                in_kinds = True
                continue
            if in_kinds:
                if line.startswith("---| "):
                    kinds.append(line[5:].strip().strip('"'))
                    continue
                in_kinds = False
            m = FUNCTION.match(line)
            if m:
                path, kind = m.group(1), "function"
            elif (m := FIELD.match(line)):
                path, kind = m.group(1), value_type(m.group(2))
            else:
                continue
            assert path not in names, f"{where}: {path} is declared twice"
            names[path] = kind
    return names, kinds


def hud_kinds_in_source():
    text = (ROOT / "pc/src/hud/hud_elements.cpp").read_text()
    block = re.search(r"const char\* const KINDS\[PC_HUD_KINDS\] = \{(.*?)\};", text, re.S).group(1)
    return [k for k in re.findall(r'"([a-z_]*)"', block) if k]


API_TABLE = ROOT / "pc/src/lua/lua_api_table.cpp"


def classified_names():
    """The rood functions the host classifies (pc/src/lua/lua_api_table.cpp TABLE: every function the game binds is there,
    lua_smoke fails an unclassified one): the names, and the prefixes of its "name.*" entries."""
    text = API_TABLE.read_text()
    found = re.findall(r'\b[IRWG]\("(rood(?:\.[A-Za-z_]\w*)+(?:\.\*)?)"', text)
    assert found, f"no classified names in {API_TABLE}"
    return {n for n in found if not n.endswith(".*")}, {n[:-2] for n in found if n.endswith(".*")}


def check_static(names, kinds):
    problems = []
    # (the stub against the host's own list of its functions: a module added without its stub fails here, no game needed)
    functions, prefixes = classified_names()
    for path in sorted(functions):
        if names.get(path) != "function":
            problems.append(f"{API_TABLE.name} classifies {path} and the stub does not declare it as a function")
    for prefix in sorted(prefixes):
        if names.get(prefix) != "table" or not any(p.startswith(prefix + ".") for p in names):
            problems.append(f"{API_TABLE.name} classifies {prefix}.* and the stub declares nothing under it")
    for path, kind in sorted(names.items()):
        if kind == "function" and path not in functions and not any(path.startswith(p + ".") for p in prefixes):
            problems.append(f"the stub declares the function {path} and {API_TABLE.name} does not classify it")
    for path in names:  # every name's parent is a table the stub declares
        parent = path.rsplit(".", 1)[0]
        if parent != "rood" and names.get(parent) != "table":
            problems.append(f"{path}: its parent {parent} is not declared as a table")
    source = hud_kinds_in_source()
    if kinds != source:
        problems.append("rood.HudKind differs from the game's kinds (pc/src/hud/hud_elements.cpp KINDS): "
                        f"stub only {sorted(set(kinds) - set(source))}, game only {sorted(set(source) - set(kinds))}")
    return problems


def game_names(out):
    """Walk the running game's `rood` as a plugin with every capability."""
    work = out / "lua-stub"
    shutil.rmtree(work, ignore_errors=True)
    plugin = work / "plugins/stub.probe"
    plugin.mkdir(parents=True)
    caps = ", ".join(f'"{c}"' for c in CAPABILITIES)
    (plugin / "plugin.lua").write_text(
        f'return {{ id = "stub.probe", version = "1.0.0", api_version = 1, capabilities = {{ {caps} }} }}\n')
    (plugin / "main.lua").write_text("-- the walk is an eval\n")
    game = Game.launch(fast=True, extra_env={"ROOD_PLUGINS": str(work / "plugins"), "ROOD_PLUGIN_DATA": str(work / "data"),
                                             "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_PLUGINS_SHIPPED": ""})
    try:
        for capability in CAPABILITIES:
            game.call("lua", action="grant", plugin="stub.probe", capability=capability, elevated=True)
        granted = game.lua_plugins()["stub.probe"]["granted"]
        assert granted == CAPABILITIES, f"granted {granted}"
        result = game.lua(WALK, plugin="stub.probe")
        assert result["ok"], result
        text = result["results"][0]
    finally:
        game.close()
    names = {}
    for line in text.splitlines():
        path, kind = line.split(" ", 1)
        names[path] = kind
    return names


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--static", action="store_true", help="only the stub's own checks (no game)")
    args = parser.parse_args()
    names, kinds = stub_names()
    problems = check_static(names, kinds)
    print(f"stub: {len(names)} names in {len(list(STUB.glob('*.lua')))} files, {len(kinds)} HUD kinds")
    if not args.static:
        truth = game_names(OUT)
        print(f"game: {len(truth)} names under rood")
        for path in sorted(truth.keys() - names.keys()):
            problems.append(f"the game has {path} ({truth[path]}) and the stub does not declare it")
        for path in sorted(names.keys() - truth.keys()):
            problems.append(f"the stub declares {path} ({names[path]}) and the game has no such name")
        for path in sorted(truth.keys() & names.keys()):
            if truth[path] != names[path]:
                problems.append(f"{path}: the game's is a {truth[path]}, the stub's a {names[path]}")
    for problem in problems:
        print("FAIL:", problem)
    if problems:
        print(f"{len(problems)} problem(s): edit the stub in pc/docs/lua/ (pc/docs/Extensions.md, \"Editor setup\" at the top)")
        return 1
    print("PASS: the stub names exactly what the game binds")
    return 0


if __name__ == "__main__":
    sys.exit(main())
