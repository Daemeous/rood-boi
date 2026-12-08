//! Calls vs_effects_branchScriptIf with the flag from vs_effects_actionVariant, then returns 1 (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_branchIfActionVariantCleared (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Passes `arg0` to vs_effects_branchScriptIf with a flag that is set when vs_effects_actionVariant is zero; always returns 1.
pub fn vs_effects_branchIfActionVariantCleared(arg0: ?*v.vs_effects_EffectInstance) callconv(.c) c_int {
    c.vs_effects_branchScriptIf(@intFromBool(v.g.vs_effects_actionVariant().* == 0), @ptrCast(arg0));
    return 1;
}
