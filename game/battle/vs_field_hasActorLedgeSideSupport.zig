//! Ground clearance test for a battle actor, along one axis
//! (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const psx = common.psx;
const v = @import("views_3A1A0");
const c = @import("c_3A1A0");

/// orig: vs_field_hasActorLedgeSideSupport (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Tests the ground either side of arg0, a step out along x or z: returns 1 when both ends are within 64 of its height.
pub fn vs_field_hasActorLedgeSideSupport(arg0: ?*v.D_800F4538_t) callconv(.c) c_int {
    var vec: v.SVECTOR = .{ .vx = 0, .vy = 0, .vz = 0, .pad = 0 };
    var ret: c_int = 0;
    // rsin(ONE / 8): the product wraps in int, then truncates toward zero (signed /).
    var h: c_int = @divTrunc(fixed_angle.sineQ12(4096 / 8) *% @as(c_int, arg0.?.collisionRadius), 4096);

    if (((@as(c_int, v.g.vs_field_collisionProbeDirection().*) >> 1) & 1) != 0) {
        vec.vz = psx.conv(i16, h);
    } else {
        vec.vx = psx.conv(i16, h);
    }

    const base = psx.cptr(c.SVECTOR, v.g.vs_field_collisionProbePosition());
    // The call is made before vs_field_collisionProbePosition.vy is read, as the C orders it.
    h = c.vs_field_sampleActorSupportHeight(base, @as(c_int, vec.vx), @as(c_int, vec.vz), 1) -% @as(c_int, v.g.vs_field_collisionProbePosition().vy);
    if (h > -64) {
        h = c.vs_field_sampleActorSupportHeight(base, -%@as(c_int, vec.vx), -%@as(c_int, vec.vz), 1) -% @as(c_int, v.g.vs_field_collisionProbePosition().vy);
        if (h > -64) {
            ret = 1;
        }
    }
    return ret;
}
