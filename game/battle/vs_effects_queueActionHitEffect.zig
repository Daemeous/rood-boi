//! Builds a hit request for a hit entity and passes it to vs_effects_beginSecondaryEffects
//! (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const std = @import("std");
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_effects_queueActionHitEffect (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Fills a request from the current battle actor and hit entity `arg1` against `targetLimb`, then hands it to vs_effects_beginSecondaryEffects.
pub fn vs_effects_queueActionHitEffect(arg0: c_int, arg1: ?*v._hitEntity_t, targetLimb: c_int) callconv(.c) void {
    const base = v.g.vs_battle_actionState().*.?;
    const temp = &base.queue[base.queueIndex & 3];

    // Zeroed first: the fields the request does not set reach vs_effects_beginSecondaryEffects as zero.
    var sp10 = std.mem.zeroes(v.func_8006C4C4_t);
    // vs_effects_beginSecondaryEffects copies a whole func_800CF0E8_t from it: the C's ROOD_PC `unkE4` makes the request that big.
    comptime std.debug.assert(@sizeOf(v.func_8006C4C4_t) >= @sizeOf(v.func_800CF0E8_t));

    sp10.effectId = psx.conv(i16, arg0);
    sp10.count = 1;
    sp10.otherCount = 0;
    sp10.sourceType = 4;
    sp10.targetActor = temp.primaryTarget.target.targetActor;
    sp10.sourcePart = 0;

    const hit = arg1.?;
    if (hit.kind == 0) {
        sp10.targetType = 4;
        sp10.targetValue.targetActor = hit.target.targetActor;
        sp10.targetValue.targetLimb = psx.conv(i8, targetLimb);
        sp10.targetValue.hitThreshold = psx.conv(u8, c.vs_actors_findBoneIndex(
            @as(c_int, hit.target.targetActor),
            @as(c_int, hit.target.targetLimb),
            2,
        ));
    } else {
        sp10.targetType = 5;
        sp10.targetValue = hit.target;
    }

    sp10.targetAffinity = psx.conv(i16, temp.affinity);

    _ = c.vs_effects_beginSecondaryEffects(@ptrCast(&sp10), 0);
}
