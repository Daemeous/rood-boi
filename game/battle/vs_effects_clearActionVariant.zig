//! Clears the battle flag at vs_effects_actionVariant (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const v = @import("views_5BF94");

/// orig: vs_effects_clearActionVariant (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Clears vs_effects_actionVariant and reports success.
pub fn vs_effects_clearActionVariant(_: ?*v.vs_effects_EffectInstance) callconv(.c) c_int {
    v.g.vs_effects_actionVariant().* = 0;
    return 1;
}
