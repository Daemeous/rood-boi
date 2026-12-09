//! Forwards two bytes of a battle command record to vs_battle_forgetZoneEnemies (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const c = @import("c_4A0A8");

/// orig: vs_battle_script_53_forgetZoneEnemies (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Passes bytes 2 and 1 of its argument to vs_battle_forgetZoneEnemies and returns 0.
pub fn vs_battle_script_53_forgetZoneEnemies(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    c.vs_battle_forgetZoneEnemies(@as(c_int, arg0[2]), @as(c_int, arg0[1]));
    return 0;
}
