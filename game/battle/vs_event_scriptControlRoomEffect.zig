//! Dispatches script action codes 0 and 1 to the 4A0A8 helpers (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_event_scriptControlRoomEffect (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Runs the helper for action code arg0[1] on the entry in arg0[2]; the second argument is unused.
pub fn vs_event_scriptControlRoomEffect(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    c.pc_room_state_changed(c.PC_ROOM_CHANGE_EFFECT); // ROOD_PC: what a save cannot record (pc/src/room_state.c)
    const temp_s0: c_int = arg0[2];

    switch (@as(c_int, arg0[1])) {
        0 => {
            if (v.g.vs_event_skipState().* == 2 and c.vs_field_isRoomEffectActive(temp_s0) != 0) {
                c.vs_field_finishRoomDoorRotation(temp_s0);
            }
            _ = c.vs_field_startRoomEffect(temp_s0);
        },
        1 => {
            _ = c.vs_field_toggleRoomEffectUpdates(temp_s0);
        },
        else => {},
    }
    return 0;
}
