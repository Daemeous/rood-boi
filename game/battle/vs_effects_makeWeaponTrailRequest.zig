//! Forwards to vs_effects_makeBoneTrailRequest with two zero arguments (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const c = @import("c_146C");

/// orig: vs_effects_makeWeaponTrailRequest (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Calls vs_effects_makeBoneTrailRequest with its two arguments, then two zeros.
pub fn vs_effects_makeWeaponTrailRequest(arg0: c_int, arg1: c_int) callconv(.c) void {
    c.vs_effects_makeBoneTrailRequest(arg0, arg1, 0, 0);
}
