//! Forwards four bytes of a script record to vs_battle_setTileBlocked (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const c = @import("c_4A0A8");

/// orig: vs_battle_script_67_setTileBlocked (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Calls vs_battle_setTileBlocked with bytes 1, 3, 2 and 4 of the record; returns 0.
pub fn vs_battle_script_67_setTileBlocked(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    c.pc_room_state_changed(c.PC_ROOM_CHANGE_TILE); // ROOD_PC: what a save cannot record (pc/src/room_state.c)
    _ = c.vs_battle_setTileBlocked(@as(c_int, arg0[1]), @as(c_int, arg0[3]), @as(c_int, arg0[2]), @as(c_int, arg0[4]));
    return 0;
}
