//! Battle overlay unit pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c: a stub that calls vs_effects_screenDistortionAcquireScreenOverlay.
const c = @import("c_4A0A8");

/// orig: vs_event_commandLoadScreenEffects (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Calls vs_effects_screenDistortionAcquireScreenOverlay and returns 0; both arguments are unused.
pub fn vs_event_commandLoadScreenEffects(_: [*c]u8, _: c_short) callconv(.c) c_int {
    c.vs_effects_screenDistortionAcquireScreenOverlay();
    return 0;
}
