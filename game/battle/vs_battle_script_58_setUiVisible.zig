//! Passes the inverted low bit of arg0[1] to vs_battle_setUiHidden (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const c = @import("c_4A0A8");

/// orig: vs_battle_script_58_setUiVisible (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Calls vs_battle_setUiHidden with arg0[1] ^ 1 and returns 0.
pub fn vs_battle_script_58_setUiVisible(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    _ = c.vs_battle_setUiHidden(@as(c_int, arg0[1] ^ 1));
    if (comptime @hasDecl(c, "vs_mod_cutscene")) c.vs_mod_cutscene(@as(c_int, arg0[1] ^ 1)); // Merlose (mod/hooks.h)
    return 0;
}
