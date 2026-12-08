//! Camera transition setup: direction, frame count, look-at point and per-frame steps
//! toward a target position (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const fixed_angle = @import("common").fixed_angle;
const native_math = @import("c_boot_sdk");
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: _computeCameraTransition (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Sets up the camera transition toward targetPosition: direction, frame count, look-at point and per-frame steps.
pub fn computeCameraTransition(targetPosition: ?*v.VECTOR) callconv(.c) void {
    const target = targetPosition.?;
    const view = v.g.vs_view();
    const ct = v.g.vs_battle_cameraTransition().*.?;
    var cameraToTarget: v.VECTOR = undefined;

    cameraToTarget.vx = @divTrunc(target.vx -% view.camera.position.vx, 4096);
    cameraToTarget.vz = @divTrunc(target.vz -% view.camera.position.vz, 4096);
    cameraToTarget.vy = @divTrunc(target.vy -% view.camera.position.vy, 4096);

    _ = native_math.vs_core_mathNormalizeVectorQ12(@ptrCast(&cameraToTarget), @ptrCast(&ct.direction));

    ct.transitionSpeed = 0x80;

    ct.targetPosition.vx = target.vx;
    ct.targetPosition.vy = target.vy;
    ct.targetPosition.vz = target.vz;

    cameraToTarget.vy = target.vy -% view.camera.position.vy;

    ct.transitionFrames = @divTrunc(cameraToTarget.vy, ct.direction.vy *% ct.transitionSpeed);

    ct.targetLookAt.vx = -%fixed_angle.sineQ12(ct.toSpherical.values.yaw);
    ct.targetLookAt.vz = -%fixed_angle.cosineQ12(ct.toSpherical.values.yaw);
    ct.targetLookAt.vy = @divTrunc((-%fixed_angle.sineQ12(ct.toSpherical.values.pitch)) *% 4096, fixed_angle.cosineQ12(ct.toSpherical.values.pitch));

    _ = native_math.vs_core_mathNormalizeVectorQ12(@ptrCast(&ct.targetLookAt), @ptrCast(&ct.targetLookAt));

    ct.targetLookAt.vx = (ct.targetLookAt.vx *% 0x900) +% ct.targetPosition.vx;
    ct.targetLookAt.vz = (ct.targetLookAt.vz *% 0x900) +% ct.targetPosition.vz;
    ct.targetLookAt.vy = (ct.targetLookAt.vy *% 0x900) +% ct.targetPosition.vy;

    ct.lookAtStep.vx = @divTrunc(ct.targetLookAt.vx -% view.camera.lookAt.vx, ct.transitionFrames);
    ct.lookAtStep.vz = @divTrunc(ct.targetLookAt.vz -% view.camera.lookAt.vz, ct.transitionFrames);
    ct.lookAtStep.vy = @divTrunc(ct.targetLookAt.vy -% view.camera.lookAt.vy, ct.transitionFrames);

    ct.farClipStep = @divTrunc(ct.toFarClip -% view.camera.farClip, ct.transitionFrames);
    ct.nearClipStep = @divTrunc(ct.toNearClip -% v.g.vs_main_nearClip().*, ct.transitionFrames);
    ct.projectionDistanceStep = @divTrunc(ct.toProjectionDistance -% v.g.vs_main_projectionDistance().*, ct.transitionFrames);
}
