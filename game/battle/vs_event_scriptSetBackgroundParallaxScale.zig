//! Passes bytes 1 and 2 of a script record, as signed values scaled by 128, to vs_field_setBackgroundParallaxScale (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const c = @import("c_4A0A8");

/// orig: vs_event_scriptSetBackgroundParallaxScale (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Calls vs_field_setBackgroundParallaxScale with the signed bytes 1 and 2 of the record, each shifted left 7; returns 0.
pub fn vs_event_scriptSetBackgroundParallaxScale(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    // (signed char) promotes to int before the shift; |x| <= 128, so the shifted value fits in int.
    const first: c_int = @as(i8, @bitCast(arg0[1]));
    const second: c_int = @as(i8, @bitCast(arg0[2]));
    c.vs_field_setBackgroundParallaxScale(first << 7, second << 7);
    return 0;
}
