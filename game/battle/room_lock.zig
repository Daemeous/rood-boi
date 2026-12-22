//! Room locks (map section A: doors with a key or sigil) (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_operateRoomLock (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Operates an idle lock: a locked one (state 0) is queued as event 2 with a 20-tick delay, an open one toggles now.
pub fn operateLock(lock: ?*v._mpdRoomSectionA) callconv(.c) void {
    if (psx.conv(i8, lock.?.trigger.markerFade) == 0) {
        lock.?.trigger.markerFade = 1;
        if (lock.?.trigger.lockState.s16 == 0) {
            lock.?.trigger.parameter.lockDelayFrames = 0x14;
            c.vs_field_queueGimmickAnimation(2, psx.cptr(c._mpdRoomSectionA, lock.?));
            return;
        }
        c.vs_field_toggleRoomSwitch(psx.cptr(c._mpdRoomSectionA, lock.?));
    }
}
