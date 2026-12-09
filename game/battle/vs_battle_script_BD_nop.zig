//! Battle overlay stub with no effect (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).

/// orig: vs_battle_script_BD_nop (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Does nothing and returns 0.
pub fn vs_battle_script_BD_nop(arg0: [*c]u8, arg1: c_short) callconv(.c) c_int {
    _ = arg0;
    _ = arg1;
    return 0;
}
