//! Assigns or releases one of the two armature slots of a battle actor (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const psx = @import("common").psx;
const v = @import("views_40564");
const c = @import("c_40564");

/// orig: vs_actors_setActorBonePoseLock (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Claims a free one of the two armature slots for armature `arg1` (`arg2 != 0`), or releases it (`arg2 == 0`).
pub fn vs_actors_setActorBonePoseLock(arg0: ?*v.D_800F4538_t, arg1: c_int, arg2: c_int) callconv(.c) void {
    const self = arg0.?;

    const model = psx.get(self.instance.model);

    var i: c_int = 0;
    while (i < 2) : (i +%= 1) {
        const idx: usize = @intCast(i);
        if (arg2 == 0) {
            if (@as(c_int, self.lockedBones[idx]) == arg1) {
                self.lockedBones[idx] = 0;
                const armature = psx.at(&model.?.armatures, arg1);
                armature.poseLockSlot = 0;
                return;
            }
        } else if (self.lockedBones[idx] == 0) {
            var sp10: c_int = undefined;
            c.vs_actors_readAttachmentMatrix(@as(c_int, self.instance.slot), arg1, &self.lockedBoneMatrices[idx], &sp10);
            const armature = psx.at(&model.?.armatures, arg1);
            armature.poseLockSlot = psx.conv(u8, i +% 1);
            self.lockedBones[idx] = psx.conv(u8, arg1);
            return;
        }
    }
}
