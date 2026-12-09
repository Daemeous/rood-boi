//! Walks the eight room-object slots and retires the ones whose timers have run out (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_updateGimmickAnimationQueue (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Ticks each active room-object slot: finishes state 1 when its callback reports done, and retires states 2 and 3 when their counters reach zero.
pub fn vs_field_updateGimmickAnimationQueue() callconv(.c) void {
    if (v.g.vs_field_pendingGimmickAnimationCount().* <= 0) {
        return;
    }

    const slots = v.g.vs_field_gimmickAnimationQueue();
    for (0..8) |i| {
        const slot = &slots[i];
        if (slot.jobKind == 1) {
            if (c.vs_field_finishDoorAnimation(@ptrCast(psx.get(slot.target))) != 0) {
                slot.jobKind = 0;
                psx.put(&slot.target, null);
                v.g.vs_field_pendingGimmickAnimationCount().* -%= 1;
            }
        } else if (slot.jobKind == 2) {
            const entry = psx.get(slot.target).?;
            // unkA is a u8 promoted to int before the shift: the shift wraps in C, so it wraps here.
            entry.trigger.parameter.lockDelayFrames -%= 1;
            const shifted: c_int = @bitCast(@as(c_uint, entry.trigger.parameter.lockDelayFrames) << 24);
            if (shifted <= 0) {
                c.vs_field_toggleRoomSwitch(@ptrCast(entry));
                slot.jobKind = 0;
                psx.put(&slot.target, null);
                v.g.vs_field_pendingGimmickAnimationCount().* -%= 1;
            }
        } else if (slot.jobKind == 3) {
            const entry = psx.get(slot.target).?;
            entry.delayFrames -%= 1;
            if (entry.delayFrames == 0) {
                _ = c.vs_field_startDoorAnimation(@ptrCast(entry));
                slot.jobKind = 0;
                psx.put(&slot.target, null);
                v.g.vs_field_pendingGimmickAnimationCount().* -%= 1;
            }
        }
    }
}
