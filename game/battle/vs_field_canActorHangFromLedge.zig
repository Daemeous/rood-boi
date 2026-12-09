//! Probes whether the actor can stand at a sideways offset from its position (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const psx = common.psx;
const v = @import("views_3A1A0");
const c = @import("c_3A1A0");

/// orig: vs_field_canActorHangFromLedge (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Lifts the actor 0xEC units, tests the ground at a sideways offset in both directions, and restores its position.
pub fn vs_field_canActorHangFromLedge(actor: ?*v.D_800F4538_t, offset: ?*v.SVECTOR, motion: ?*v.SVECTOR) callconv(.c) c_int {
    const a = actor.?;
    var height: c_int = 0;
    var valid: c_int = 0;
    if (@as(c_int, a.ledgeHeight) <= @as(c_int, v.g.vs_field_collisionProbeHeight().*)) {
        return 0;
    }
    const off = offset.?;
    off.vx = 0;
    off.vz = 0;
    off.vy = psx.conv(i16, @as(c_int, off.vy) +% 0xEC);
    const saved: v.probePosition = @as(*align(1) v.probePosition, @ptrCast(&a.instance.position)).*;
    const pos = &a.instance.position;
    pos.vx = psx.conv(i16, @as(c_int, pos.vx) +% @as(c_int, off.vx));
    pos.vy = psx.conv(i16, @as(c_int, pos.vy) +% @as(c_int, off.vy));
    pos.vz = psx.conv(i16, @as(c_int, pos.vz) +% @as(c_int, off.vz));
    psx.setBits(&a.instance, "locomotionState", 2);
    if (c.vs_field_resolveActorTerrainMotion(@ptrCast(a), @ptrCast(motion), &height, 0) != 3 and
        psx.getBits(a, "onLedge") == 0 and height < 5)
    {
        height = fixed_angle.sineQ12(0x200);
        height = @divTrunc(height *% @as(c_int, a.collisionRadius), 4096);
        if (((@as(c_int, v.g.vs_field_collisionProbeDirection().*) >> 1) & 1) != 0) {
            off.vz = psx.conv(i16, height);
        } else {
            off.vx = psx.conv(i16, height);
        }
        height = c.vs_field_sampleActorSupportHeight(psx.cptr(c.SVECTOR, v.g.vs_field_collisionProbePosition()), @as(c_int, off.vx), @as(c_int, off.vz), 1);
        height -%= @as(c_int, v.g.vs_field_collisionProbePosition().vy);
        if (height >= -0x3F) {
            height = c.vs_field_sampleActorSupportHeight(psx.cptr(c.SVECTOR, v.g.vs_field_collisionProbePosition()), -%@as(c_int, off.vx), -%@as(c_int, off.vz), 1);
            height -%= @as(c_int, v.g.vs_field_collisionProbePosition().vy);
            if (height >= -0x3F) {
                valid = 1;
            }
        }
    }
    psx.setBits(&a.instance, "locomotionState", 0);
    psx.setBits(&a.instance, "movementPending", 0);
    off.vx = 0;
    off.vz = 0;
    @as(*align(1) v.probePosition, @ptrCast(&a.instance.position)).* = saved;
    return valid;
}
