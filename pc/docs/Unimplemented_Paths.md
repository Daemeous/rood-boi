# `pc_unimplemented` paths

`pc_unimplemented(name)` (`pc/src/boot_runtime.c`) prints `[UNIMPLEMENTED] name (battle frame N)` and a stack, then
exits with status 2. `pc/tools/where.sh resolve` turns the stack into source lines. Native code calls it where the
original would do something the port does not reproduce. To list every site:

```sh
git grep -n pc_unimplemented -- pc/src game
```

The sites are in `pc/src` (the room and effect code, `boot_runtime.c`, `boot_sdk.c`, `movie.c`, `asset_catalog.c`, the
GPU packet walkers) and in the Zig battle code (`game/battle/pc/*.zig`, `game/battle/memcpy.zig`). The build also
generates a trap that calls it for a function import left unresolved. `pc_require_native_callback` is the same stop
for a callback field that holds something other than a native function.

## Three classes

- **Guard**: the input cannot happen with the game's data, or would be corrupt (truncated packets, out-of-range
  indices, buffer overflows, an empty list the original would spin on). On the PS1 these mostly meant a crash, a hang
  or a write into unrelated memory. Most sites are guards, and the stop stays.
- **Untranslated**: game logic that normal play can reach. Translate it and remove the stop; a hit in normal play is a
  bug to fix, not a guard to leave.
- **Unclear**: not shown to be unreachable, and the original's behaviour cannot be reproduced exactly. An unhandled
  GP0 command in a drawing packet is the one known case.

## Finding a hit

A hit in play or in a test is a report of one of these: look at the call site's comment, decide the class, and either
fix the data path that produced it (a guard hit means corrupt input) or translate the logic.
`pc/tests/enemy_soak.py` warps into every room with a door and plays seeded battle scripts in each (RPC `room_goto`
with `enemies` on), and `pc/tests/enemy_soak_report.py` summarises the run directories; it is the broad check that
normal play reaches no stop. The non-battle `rood_boot` build also traps the battle functions by design: it has no
battle overlay.
