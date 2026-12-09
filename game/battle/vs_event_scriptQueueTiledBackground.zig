//! Battle forwarder from pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c.
const c = @import("c_4A0A8");

/// orig: vs_event_scriptQueueTiledBackground (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Passes the byte at arg0[1] to vs_field_queueTiledBackgroundLoad and returns 0.
pub fn vs_event_scriptQueueTiledBackground(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    _ = c.vs_field_queueTiledBackgroundLoad(@as(c_int, arg0[1]));
    return 0;
}
