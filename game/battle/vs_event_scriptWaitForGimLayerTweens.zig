//! Reports whether any of the three entries in the vs_event_splashTweens table has its unk3 flag set (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const v = @import("views_4A0A8");

/// orig: vs_event_scriptWaitForGimLayerTweens (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Returns 1 if unk3 is nonzero in any of vs_event_splashTweens[0..2], else 0.
pub fn vs_event_scriptWaitForGimLayerTweens(_: [*c]u8, _: c_short) callconv(.c) c_int {
    const table = v.g.vs_event_splashTweens();
    const bits: c_int = @as(c_int, table[2].durationFrames) | (@as(c_int, table[0].durationFrames) | @as(c_int, table[1].durationFrames));
    return @intFromBool(bits != 0);
}
