//! Battle unit 4A0A8: forwards whether byte 1 of its argument is set to vs_field_setFirstPersonViewDisabled.
const c = @import("c_4A0A8");

/// orig: vs_event_scriptSetFirstPersonViewDisabled (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Passes whether byte 1 of its argument is nonzero to vs_field_setFirstPersonViewDisabled; returns 0.
pub fn vs_event_scriptSetFirstPersonViewDisabled(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    _ = c.vs_field_setFirstPersonViewDisabled(@intFromBool(arg0[1] != 0));
    return 0;
}
