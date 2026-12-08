#!/usr/bin/env python3
"""Which effect plugins the game can reach, and so which stage builders (T24, pc/docs/plans/2026-12-05-t24-effects.md).

    python3 pc/tools/effect_reach.py [--data data] [--stage-only] [--json]

An effect plugin (PLGnnn) is loaded when its effect id is requested (EFFPURGE _configurePlg: `_plgFiles[effectId]`, the entry points
`_effectEntryPointIndices[effectId]`). The effect ids the game requests come from:

  actions   the action table's `.effect` (game/battle/start_cast.zig: request.effectId = actions[id].effect; 0x27 becomes 0x24 for one target kind),
            read from pc/src/game/SLUS_010.40/main.c: every action id of the table, the player's and the enemies';
  constants the effect ids code starts with a literal (`effectId = 56`, 20, 36, 54 ...): found in game/battle/*.zig;
  traps     vs_field_triggerActorTrap: effect and action `trigger.unk6 + 6` for the room's trap triggers (a byte of the room data, not read): bounded
            here to the rows of the action table whose type is a trap (7), which is what resolveActionTargets takes the damage of;
  scripts   the event opcode 0xA0 (vs_event_commandPlayActorEffect: vs_effects_startScriptedActorEffect(effect id, actor)), found by walking every block of
            data/EVENT/*.EVT with the opcode sizes of BATTLE.PRG (needs the disc data; without it the scripts are reported as not read);
  children  an effect starting another by id: none found (the plugins' `vs_effects_actionRequest` uses only read the request).

Output: for each plugin that draws through the stage builders (trails5/9, particleRender, particleLineRender, meshes10 and their users), its effect
ids and what refers to each. A plugin that nothing in the first four refers to is `unreferenced`; it is only provably unreachable when the traps range
and the unread scripts cannot hold its ids too (the report says which gaps remain). Nothing here deletes code: a cull is a commit that quotes this report.
"""
import argparse, glob, json, pathlib, re, struct, sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
EFFPURGE = ROOT / "pc/src/game/EFFECT/EFFPURGE.BIN/0.c"
ACTIONS_C = ROOT / "pc/src/game/SLUS_010.40/main.c"
EFFECT_SRC = ROOT / "pc/src/game/EFFECT"
BATTLE_BASE, OPCODE_SIZES, OP_PLAY_EFFECT = 0x80068800, 0x800E9C30, 0xA0
STAGE_HEADERS = ("trails5.h", "trails9.h", "particleRender.h", "particleLineRender.h", "meshes10.h")


def array(text, name):
    start = text.index(name + "[] = {")
    return text[start:text.index("};", start)].split("{", 1)[1]


def effect_tables():
    text = EFFPURGE.read_text()
    files = []
    for m in re.finditer(r"PLG\((\d+)\)|PLG_NONE", array(text, "_plgFiles")):
        files.append(m.group(1))
    indices = [int(v, 16) for v in re.findall(r"0x[0-9a-fA-F]+", array(text, "_effectEntryPointIndices"))]
    return files, indices


def duplicates():
    """Byte-identical plugins share one source: copy -> original (config/EFFECT/Makefile)."""
    text = (ROOT / "config/EFFECT/Makefile").read_text().replace("\\\n", " ")
    out = {}
    for copies, original in re.findall(r"\$\(call PLGBINS,([\d ]+)\):\s*\$\(call PLGBINS,(\d+)\)", text):
        for copy in copies.split():
            out[copy] = original
    return out


def stage_plugins():
    """The plugins whose source (or the original it is a copy of) includes a stage builder header."""
    users = {}
    for path in EFFECT_SRC.glob("PLG*.BIN/*.c"):
        text = path.read_text()
        hits = [h for h in STAGE_HEADERS if h in text]
        if hits:
            users.setdefault(re.match(r"PLG(\d+)", path.parent.name).group(1), set()).update(hits)
    for copy, original in duplicates().items():
        if original in users:
            users.setdefault(copy, set()).update(users[original])
    return users


def action_effects():
    """action id -> (effect id, type), from the table's initialiser."""
    text = ACTIONS_C.read_text()
    out = {}
    for m in re.finditer(r"\.id = (\d+),\s*\.effect = (\d+),\s*\.unk2_0 = \d+,\s*\.type = (\d+),", text):
        out[int(m.group(1))] = (int(m.group(2)), int(m.group(3)))
    return out


def constant_effects():
    found = {}
    for path in sorted((ROOT / "game/battle").glob("*.zig")):
        for m in re.finditer(r"\.effectId = (\d+|0x[0-9a-fA-F]+);", path.read_text()):
            found.setdefault(int(m.group(1), 0), []).append(path.stem)
    return found


def script_effects(data):
    """effect id -> [event files], from the opcode 0xA0 of every block of data/EVENT/*.EVT; None when the disc data is not there."""
    battle = data / "BATTLE/BATTLE.PRG"
    events = sorted(glob.glob(str(data / "EVENT/*.EVT")))
    if not battle.exists() or not events:
        return None, 0, 0
    blob = battle.read_bytes()
    sizes = blob[OPCODE_SIZES - BATTLE_BASE:OPCODE_SIZES - BATTLE_BASE + 256]
    found, walked, stuck = {}, 0, 0
    for path in events:
        code = open(path, "rb").read()
        header = struct.unpack_from("<4H", code, 0)
        starts = sorted({16, *[h for h in header[1:] if 16 < h < len(code)]})
        for i, start in enumerate(starts):
            end = starts[i + 1] if i + 1 < len(starts) else len(code)
            pc = start
            while pc < end:
                size = sizes[code[pc]]
                if size == 0:
                    stuck += 1
                    break
                if code[pc] == OP_PLAY_EFFECT and pc + 3 <= len(code):
                    found.setdefault(struct.unpack_from("<H", code, pc + 1)[0], set()).add(pathlib.Path(path).stem)
                pc += size
            walked += 1
    return found, walked, stuck


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--data", default=str(ROOT / "data"))
    parser.add_argument("--stage-only", action="store_true", help="only the plugins that draw through the stage builders")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args()
    files, indices = effect_tables()
    stage = stage_plugins()
    rows_of = action_effects()
    actions = {a: e for a, (e, _) in rows_of.items()}
    trap_ids = {a for a, (_, t) in rows_of.items() if t == 7}
    constants = constant_effects()
    scripts, walked, stuck = script_effects(pathlib.Path(args.data))
    by_plugin = {}
    for effect, plg in enumerate(files):
        if plg is not None:
            by_plugin.setdefault(plg, []).append(effect)
    rows = []
    for plg, effects in sorted(by_plugin.items()):
        if args.stage_only and plg not in stage:
            continue
        refs = {}
        for effect in effects:
            r = []
            r += [f"action {a}" for a, e in sorted(actions.items()) if e == effect or (effect == 0x24 and e == 0x27)]
            r += [f"constant ({', '.join(constants[effect])})"] if effect in constants else []
            if scripts is not None and effect in scripts:
                r += [f"script {', '.join(sorted(scripts[effect])[:6])}" + (" ..." if len(scripts[effect]) > 6 else "")]
            if effect in trap_ids:
                r += ["trap row (6 + a byte)"]
            refs[effect] = r
        direct = {e: [x for x in r if not x.startswith("trap")] for e, r in refs.items()}
        rows.append({"plugin": plg, "stage": sorted(stage.get(plg, [])), "effects": effects, "refs": refs,
                     "status": "referenced" if any(direct.values()) else "unreferenced"})
    if args.json:
        print(json.dumps(rows, indent=1))
        return 0
    print(f"actions in the table: {len(actions)}; effect ids requested by literals in code: {sorted(constants)}")
    if scripts is None:
        print("event scripts: not read (no data/EVENT and data/BATTLE/BATTLE.PRG)")
    else:
        print(f"event scripts: {walked} blocks walked ({stuck} stopped at an opcode of size 0); effect ids played by opcode 0xA0: {sorted(scripts)}")
    print(f"traps: effect ids 6 + trigger.unk6 (a room-data byte, not read here), bounded to the trap rows of the action table: {sorted(trap_ids)}")
    for row in rows:
        print(f"PLG{row['plugin']}  stage {','.join(row['stage']) or '-'}  effects {row['effects']}  {row['status']}")
        for effect, r in row["refs"].items():
            print(f"    effect {effect}: {'; '.join(r) if r else 'nothing'}")
    unreferenced = [r["plugin"] for r in rows if r["status"] == "unreferenced"]
    print(f"{sum(1 for r in rows if r['status'] == 'referenced')} plugins referenced by actions, constants or scripts; unreferenced by those: {unreferenced}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
