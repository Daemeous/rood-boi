//! An effect-script opcode: vs_fadeOutTrails(0, 0) (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const c = @import("c_5BF94");

/// orig: vs_effects_fadeActionWeaponTrails (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Calls vs_fadeOutTrails(0, 0).
pub fn vs_effects_fadeActionWeaponTrails() callconv(.c) void {
    c.vs_fadeOutTrails(0, 0);
}
