//! Clears the two bytes at unk18D0 and the armature byte poseLockSlot of every bone
//! (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");

/// orig: vs_actors_clearActorBonePoseLocks (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Clears the two bytes at unk18D0 and the armature poseLockSlot of each of the unit's bones.
pub fn vs_actors_clearActorBonePoseLocks(unit: ?*v.D_800F4538_t) callconv(.c) void {
    const s = unit.?;
    s.lockedBones[0] = 0;
    s.lockedBones[1] = 0;

    var i: c_int = 0;
    while (i < @as(c_int, s.instance.nBones)) : (i +%= 1) {
        // The C re-reads unk68 on every iteration; the armature array is zero-length, so no bounds check.
        const armatures = &psx.get(s.instance.model).?.armatures;
        psx.at(armatures, i).poseLockSlot = 0;
    }
}
