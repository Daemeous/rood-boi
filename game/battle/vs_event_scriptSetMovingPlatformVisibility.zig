//! Forwards two bytes of a script record to vs_field_setMovingPlatformVisibility (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const c = @import("c_4A0A8");

/// orig: vs_event_scriptSetMovingPlatformVisibility (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Passes bytes 1 and 2 of its record to vs_field_setMovingPlatformVisibility and returns 0.
pub fn vs_event_scriptSetMovingPlatformVisibility(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    c.pc_room_state_changed(c.PC_ROOM_CHANGE_PLATFORM); // ROOD_PC: what a save cannot record (pc/src/room_state.c)
    c.vs_field_setMovingPlatformVisibility(@as(c_int, arg0[1]), @as(c_int, arg0[2]));
    return 0;
}
