//! Dispatches three 2-bit option fields of byte 1 of a script to C helpers (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const c = @import("c_4A0A8");

/// orig: vs_event_scriptApplyFieldVisibilityFlags (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Calls one helper per 2-bit field of byte 1 of `arg0` (bits 0-1, 2-3, 4-5); returns 0.
pub fn vs_event_scriptApplyFieldVisibilityFlags(arg0: [*c]u8, arg1: c_short) callconv(.c) c_int {
    _ = arg1;
    const flags: c_int = @as(c_int, arg0[1]);

    switch (flags & 3) {
        0 => c.vs_event_hideFieldDisplay(),
        1 => c.vs_event_showFieldDisplay(),
        else => {},
    }

    switch ((flags >> 2) & 3) {
        0 => c.vs_field_hidePrimaryRoomGeometry(),
        1 => c.vs_field_showPrimaryRoomGeometry(),
        else => {},
    }

    switch ((flags >> 4) & 3) {
        0 => c.vs_actors_disableAllActorModels(),
        1 => c.vs_actors_enableAllActorModels(),
        else => {},
    }

    return 0;
}
