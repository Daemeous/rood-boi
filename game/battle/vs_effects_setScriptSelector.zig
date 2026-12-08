//! Stores vs_effects_readScriptByte's result for a battle record in vs_effects_scriptSelector
//! (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_setScriptSelector (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Runs vs_effects_readScriptByte on the record, stores its result in vs_effects_scriptSelector and returns 1.
pub fn vs_effects_setScriptSelector(arg0: ?*v.vs_effects_EffectInstance) callconv(.c) c_int {
    v.g.vs_effects_scriptSelector().* = psx.conv(i32, c.vs_effects_readScriptByte(@ptrCast(arg0)));
    return 1;
}
