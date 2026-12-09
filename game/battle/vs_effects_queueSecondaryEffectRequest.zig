//! Forwards a call to vs_effects_spawnSecondaryEffectScripts (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_queueSecondaryEffectRequest (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Returns vs_effects_spawnSecondaryEffectScripts's result for the same arguments.
pub fn vs_effects_queueSecondaryEffectRequest(arg0: ?*v.func_800CF0E8_t, arg1: c_int, arg2: c_int) callconv(.c) c_int {
    const p: [*c]c.func_800CF0E8_t = @ptrCast(arg0);
    return psx.conv(c_int, c.vs_effects_spawnSecondaryEffectScripts(p, arg1, arg2));
}
