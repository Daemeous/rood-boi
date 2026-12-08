//! Battle unit 146C: stores a single value in the global vs_render_framebufferEffectParameter.
const v = @import("views_146C");

/// orig: vs_render_setFramebufferEffectParameter (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Stores `arg0` in the global vs_render_framebufferEffectParameter.
pub fn vs_render_setFramebufferEffectParameter(arg0: c_int) callconv(.c) void {
    v.g.vs_render_framebufferEffectParameter().* = arg0;
}
