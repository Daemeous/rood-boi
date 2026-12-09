//! Sets the position and pad word of battle object `arg0`'s slot record
//! (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_actors_startHeadTracking (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Stores `arg1` and a position (the given vector, else the record's own offsets) in object `arg0`'s record, then either settles it (`arg3 == -1`) or sets its pad word to `arg3`.
pub fn vs_actors_startHeadTracking(arg0: c_int, arg1: c_int, arg2: ?*v.SVECTOR, arg3: c_int) callconv(.c) c_int {
    // arg0 is not checked against the array's bound: the C indexes without one.
    const temp_s0: *v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), arg0).* orelse return -1;

    if (c.vs_actors_findBoneIndex(arg0, 2, 3) < 0) {
        return -2;
    }

    temp_s0.headTrackTarget = psx.conv(i8, arg1);
    if (arg2) |pos| {
        temp_s0.headTracking = pos.*;
    } else {
        temp_s0.headTracking.vx = psx.conv(i16, temp_s0.instance.lookPitch);
        temp_s0.headTracking.vy = psx.conv(i16, temp_s0.instance.lookYaw);
    }
    if (arg3 == -1) {
        c.vs_actors_headTrackingSpeed(@ptrCast(temp_s0));
    } else {
        temp_s0.headTracking.pad = psx.conv(i16, arg3);
    }
    return 0;
}
