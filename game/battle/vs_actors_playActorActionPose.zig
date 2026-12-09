//! Battle actor slot setup for a chosen action kind (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_actors_playActorActionPose (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Sets up actor slot `slot` for action kind `kind` at `position`, then starts its animation.
pub fn vs_actors_playActorActionPose(slot: c_int, position: ?*v.SVECTOR, kind: c_int) callconv(.c) void {
    // The slot pointer is loaded before the switch; it is only dereferenced in the cases that use it.
    const temp: ?*v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), slot).*;

    var var_s1: c_int = undefined;
    switch (kind) {
        1, 2, 3, 4 => var_s1 = kind +% 0x5F,
        5 => var_s1 = 0x1E,
        6 => {
            const t = temp.?;
            var_s1 = 0x1C;
            if ((@as(c_int, psx.getBits(t, "isCarrying")) << 3) != 0) {
                var_s1 = 1;
            }
            if (psx.getBits(&t.instance, "movementMode") == 3 or psx.getBits(&t.instance, "locomotionState") == 2) {
                return;
            }
        },
        7 => var_s1 = 0x1D,
        else => return,
    }

    // The call happens before the store, as in the C: a null slot faults at the store.
    const result = c.vs_actors_actorFacingDeltaToPoint(@ptrCast(temp), @ptrCast(position));
    const t = temp.?;
    t.instance.facingDelta = psx.conv(i16, result);
    t.instance.turnFrames = 0xA;
    t.runFrames = 0;
    psx.setBits(t, "actionLocked", 1);
    _ = c.vs_actors_playActorAnimation(slot, var_s1, 0, 6);
    t.queuedAnimation = 0;
}
