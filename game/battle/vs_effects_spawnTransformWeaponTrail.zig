//! An effect-script opcode: vs_effects_makeBoneTrailRequest between vs_effects_saveEffectResourceContext and vs_effects_restoreEffectResourceContext (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_spawnTransformWeaponTrail (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// vs_effects_makeBoneTrailRequest(entry's actor and bone, value % 10, value / 10) for entry transforms[index] (unchecked, as in the C).
pub fn vs_effects_spawnTransformWeaponTrail(script: ?*v.vs_effects_EffectInstance, index: u8, value: u8) callconv(.c) void {
    const s = script.?;
    c.vs_effects_saveEffectResourceContext();
    const entry = psx.at(&s.transforms, index);
    c.vs_effects_makeBoneTrailRequest(entry.actor, entry.bone, value % 10, value / 10);
    c.vs_effects_restoreEffectResourceContext();
}
