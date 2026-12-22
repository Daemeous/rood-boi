//! The battle functions that return 0: one body, routed under each of their names (game/ownership.toml).

/// orig: vs_actors_unusedLoadProbe (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Returns 0.
/// orig: vs_field_skipRoomEffectCommand (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// vs_field_skipRoomEffectCommand is the same code (Returns 0).
pub fn returnZero() callconv(.c) c_int {
    return 0;
}
