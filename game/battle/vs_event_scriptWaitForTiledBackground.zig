//! Reports whether the unit's helper `vs_field_finishTiledBackgroundLoad` returns zero (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const c = @import("c_4A0A8");

/// orig: vs_event_scriptWaitForTiledBackground (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Returns 1 when vs_field_finishTiledBackgroundLoad returns 0, else 0; the arguments are unused.
pub fn vs_event_scriptWaitForTiledBackground(_: [*c]u8, _: c_short) callconv(.c) c_int {
    return @intFromBool(c.vs_field_finishTiledBackgroundLoad() == 0);
}
