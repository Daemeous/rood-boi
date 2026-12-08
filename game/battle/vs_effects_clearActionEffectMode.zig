//! Clears the battle flag byte vs_effects_actionVariant (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const v = @import("views_5BF94");

/// orig: vs_effects_clearActionEffectMode (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Clears the battle flag byte vs_effects_actionVariant.
pub fn vs_effects_clearActionEffectMode() callconv(.c) void {
    v.g.vs_effects_actionVariant().* = 0;
}
