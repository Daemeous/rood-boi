//! Stores its argument in the battle global vs_effects_textureLoadState (pc/src/game/BATTLE/BATTLE.PRG/6F014.c).
const psx = @import("common").psx;
const v = @import("views_6F014");

/// orig: vs_effects_setEffectTextureLoadState (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Stores `arg0` in the battle global vs_effects_textureLoadState.
pub fn vs_effects_setEffectTextureLoadState(arg0: c_int) callconv(.c) void {
    v.g.vs_effects_textureLoadState().* = psx.conv(u32, arg0);
}
