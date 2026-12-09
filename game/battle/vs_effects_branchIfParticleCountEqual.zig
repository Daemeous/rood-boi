//! Calls vs_effects_branchScriptIf with whether the unit's particleCount matches vs_effects_readScriptByte's result (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_branchIfParticleCountEqual (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Passes whether `arg0.particleCount` equals vs_effects_readScriptByte(arg0) on to vs_effects_branchScriptIf; always returns 1.
pub fn vs_effects_branchIfParticleCountEqual(arg0: ?*v.vs_effects_EffectInstance) callconv(.c) c_int {
    // The load of particleCount comes before the call, as GCC's gimplifier orders the operands of `==`.
    const particleCount: u8 = arg0.?.particleCount;
    const result: u8 = c.vs_effects_readScriptByte(@ptrCast(arg0));
    const flag: c_int = @intFromBool(particleCount == result);
    c.vs_effects_branchScriptIf(flag, @ptrCast(arg0));
    return 1;
}
