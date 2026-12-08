//! Battle state helper: the low two bits of vs_effects_effectBusyFlags (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");

/// orig: vs_effects_actionEffectBusyFlags (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Returns the low two bits of the global vs_effects_effectBusyFlags.
pub fn vs_effects_actionEffectBusyFlags() callconv(.c) c_int {
    return v.g.vs_effects_effectBusyFlags().* & 3;
}
