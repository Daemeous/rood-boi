//! Battle unit 4A0A8: a test on the result of vs_effects_isScriptedEffectTriggerReady (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const c = @import("c_4A0A8");

/// orig: vs_event_commandWaitEffectContinuation (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Returns 1 when vs_effects_isScriptedEffectTriggerReady does not return 1, else 0; both arguments are unused.
pub fn vs_event_commandWaitEffectContinuation(_: [*c]u8, _: c_short) callconv(.c) c_int {
    return @as(c_int, @intFromBool(c.vs_effects_isScriptedEffectTriggerReady() != 1));
}
