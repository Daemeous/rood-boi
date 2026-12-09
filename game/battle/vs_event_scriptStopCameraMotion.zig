//! Battle overlay stub that calls vs_event_stopEventCameraMotion (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const c = @import("c_4A0A8");

/// orig: vs_event_scriptStopCameraMotion (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Calls vs_event_stopEventCameraMotion and returns 0.
pub fn vs_event_scriptStopCameraMotion(_: [*c]u8, _: c_short) callconv(.c) c_int {
    c.vs_event_stopEventCameraMotion();
    return 0;
}
