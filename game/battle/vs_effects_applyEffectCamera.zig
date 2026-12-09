//! Applies the effect camera (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const fixed_angle = @import("common").fixed_angle;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_applyEffectCamera (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Sets the game camera from an effect camera: its position and look-at moved by the shake offsets along its yaw and pitch, roll, clips and projection.
pub fn vs_effects_applyEffectCamera(camera_arg: ?*v.D_800F54D8_t) callconv(.c) void {
    const camera = camera_arg.?;
    var offset: v.VECTOR = undefined;
    var position: v.VECTOR = undefined;
    const dx = (camera.position.vx -% camera.lookAt.vx) >> 12;
    const dz = (camera.position.vz -% camera.lookAt.vz) >> 12;
    const yaw = fixed_angle.atan2Angle(dx, dz);
    offset.vx = fixed_angle.cosineQ12(yaw) *% (camera.shakeLateral >> 12);
    offset.vz = -%fixed_angle.sineQ12(yaw) *% (camera.shakeLateral >> 12);
    const pitch = fixed_angle.atan2Angle((camera.position.vy -% camera.lookAt.vy) >> 12, c.vs_gte_rsqrt(dx *% dx +% dz *% dz));
    offset.vy = -%fixed_angle.sineQ12(pitch) *% (camera.shakeDepth >> 12);
    var horizontal = -%fixed_angle.cosineQ12(pitch) *% (camera.shakeDepth >> 12);
    offset.vy +%= fixed_angle.cosineQ12(pitch) *% (camera.shakeVertical >> 12);
    horizontal +%= -%fixed_angle.sineQ12(pitch) *% (camera.shakeVertical >> 12);
    horizontal >>= 12;
    offset.vx +%= fixed_angle.sineQ12(yaw) *% horizontal;
    offset.vz +%= fixed_angle.cosineQ12(yaw) *% horizontal;
    position.vx = camera.position.vx +% offset.vx;
    position.vy = camera.position.vy +% offset.vy;
    position.vz = camera.position.vz +% offset.vz;
    c.vs_battle_setCameraPosition(@ptrCast(&position));
    position.vx = camera.lookAt.vx +% offset.vx;
    position.vy = camera.lookAt.vy +% offset.vy;
    position.vz = camera.lookAt.vz +% offset.vz;
    c.vs_battle_setCameraLookAt(@ptrCast(&position));
    const roll_offset = camera.shakeRoll -% 0x8000;
    c.vs_battle_setCameraRoll(camera.roll +% roll_offset);
    c.vs_battle_setNearClip(camera.nearClip);
    c.vs_battle_setProjectionDistance(camera.projectionDistance);
    // The C calls it through a cast with one argument: the second is whatever the register holds.
    const SetFarClip = *const fn (c_int) callconv(.c) void;
    @as(SetFarClip, @ptrCast(&c.vs_battle_setFarClip))(camera.farClip);
    c.vs_render_buildCameraViewMatrix();
}
