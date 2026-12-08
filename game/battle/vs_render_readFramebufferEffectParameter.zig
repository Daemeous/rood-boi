//! Returns the battle global vs_render_framebufferEffectParameter (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");

/// orig: vs_render_readFramebufferEffectParameter (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Returns the value of vs_render_framebufferEffectParameter.
pub fn vs_render_readFramebufferEffectParameter() callconv(.c) c_int {
    return v.g.vs_render_framebufferEffectParameter().*;
}
