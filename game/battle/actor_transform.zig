//! Actor transforms through the scratchpad and the GTE
//! (pc/src/game/BATTLE/BATTLE.PRG/44F14.c).
const native_math = @import("c_boot_sdk");
const common = @import("common");
const pad = @import("common").pad;
const psx = common.psx;
const gte = common.gte;
const v = @import("views_44F14");
const c = @import("c_44F14");

/// orig: vs_actors_transformRootOffset (pc/src/game/BATTLE/BATTLE.PRG/44F14.c)
/// The scratchpad offset rotated by the actor's pitch, facing and roll, plus its position.
pub fn offsetToWorld(actor: ?psx.GuestPtr(v.D_800F4538_t)) callconv(.c) void {
    const scratch: *v.actorTransformScratch = pad.xform(v.actorTransformScratch);
    scratch.rotation.vx = actor.?.instance.pitch;
    scratch.rotation.vy = actor.?.instance.facing;
    scratch.rotation.vz = actor.?.instance.roll;
    _ = native_math.vs_core_mathRotationYXZ(@ptrCast(&scratch.rotation), @ptrCast(&scratch.matrix));
    scratch.matrix.t[0] = 0;
    scratch.matrix.t[1] = 0;
    scratch.matrix.t[2] = 0;
    const view = gte.viewOf(&scratch.matrix, gte.no_screen);
    gte.transformTo(&scratch.matrix.t, &view, &scratch.offset);
    scratch.offset.vx = psx.conv(i16, scratch.matrix.t[0]);
    scratch.offset.vy = psx.conv(i16, scratch.matrix.t[1]);
    scratch.offset.vz = psx.conv(i16, scratch.matrix.t[2]);
    scratch.offset.vx = psx.conv(i16, @as(c_int, scratch.offset.vx) +% actor.?.instance.position.vx);
    scratch.offset.vz = psx.conv(i16, @as(c_int, scratch.offset.vz) +% actor.?.instance.position.vz);
    scratch.offset.vy = psx.conv(i16, @as(c_int, scratch.offset.vy) +% actor.?.instance.position.vy);
}
