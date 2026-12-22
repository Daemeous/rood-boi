//! Returns the battle word vs_effects_primaryPhase as an int (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");

/// orig: vs_effects_primaryEffectPhaseOf (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Returns the 32-bit word vs_effects_primaryPhase, converted to int as C does.
/// orig: vs_effects_scriptedEffectPlaybackState (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// vs_effects_scriptedEffectPlaybackState is the same code: the original's wrapper of it (the same body once inlined).
pub fn vs_effects_primaryEffectPhaseOf() callconv(.c) c_int {
    return psx.conv(c_int, v.g.vs_effects_primaryPhase().*);
}
