//! Clears the ability window state (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_screenDistortionResetScreenOverlay (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// vs_effects_screenEffectOverlay = NULL; vs_effects_screenOverlayState zeroed (memset), then its third entry 0x1000.
pub fn vs_effects_screenDistortionResetScreenOverlay() callconv(.c) void {
    v.g.vs_effects_screenEffectOverlay().* = null;
    _ = c.memset(@as(?*anyopaque, @ptrCast(v.g.vs_effects_screenOverlayState())), @as(c_int, 0), @as(usize, @sizeOf([8]i16)));
    v.g.vs_effects_screenOverlayState()[2] = 0x1000;
}
