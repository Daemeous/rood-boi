# Battle: the state and meaning tables

Battle's logic is Zig (`game/battle/`, `game/ownership.toml` lists the original functions it implements).
The rules for writing it are in `../PORTING.md`.

## Files

| File | What |
|---|---|
| `STATE.tsv` | one row per global or static a battle function read, wrote or took the address of. **The build reads it**: `pc/tools/battle_statics.py` makes the rows that say "file static" global, so the Zig reaches the C's storage through the views |
| `MEANINGS.tsv` | hand-written meanings and value lifetimes for `STATE.tsv`, and the readable Zig names (`zig_name`, PORTING.md section 16) the views give globals and fields. **The build reads it** (`pc/tools/zig_views.py`) |

## Conventions

- `STATE.tsv` `meaning`: written by hand for the globals that matter most; the rest say `unreviewed:`.
- `lifetime`: the storage's lifetime (`static`, `per-overlay-load`, `per-frame`, `host`), then,
  where reviewed, the value's (`per-room`, `per-battle`, `per-action`, `per-frame`, `per-event`).
- The rows of the block-scope statics of deleted functions (`func_800AEF94__reported`) say "file static": the
  unit's C keeps the storage as a file-scope variable of that name.
