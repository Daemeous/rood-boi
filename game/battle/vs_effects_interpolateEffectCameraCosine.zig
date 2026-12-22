//! The camera between its two keyframes, eased by a cosine (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_interpolateEffectCameraCosine (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// vs_effects_effectCamera's position, look-at (in whole units, back in 4.12), roll, far and near clip from keyframes 0 and 1 at frame vs_effects_cameraMotionFrame of vs_effects_cameraMotionDuration, eased by a cosine.
pub fn vs_effects_interpolateEffectCameraCosine() callconv(.c) void {
    const keys = v.g.vs_effects_cameraMotionEnds();
    const camera = v.g.vs_effects_effectCamera();
    var start: v.VECTOR = undefined;
    var end: v.VECTOR = undefined;
    var result: v.VECTOR = undefined;
    start.vx = keys[0].position.vx >> 12;
    start.vy = keys[0].position.vy >> 12;
    start.vz = keys[0].position.vz >> 12;
    end.vx = keys[1].position.vx >> 12;
    end.vy = keys[1].position.vy >> 12;
    end.vz = keys[1].position.vz >> 12;
    c.vs_effects_easeWideVectorByStep(@ptrCast(&start), @ptrCast(&end), v.g.vs_effects_cameraMotionDuration().*, v.g.vs_effects_cameraMotionFrame().*, @ptrCast(&result));
    camera.position.vx = result.vx << 12;
    camera.position.vy = result.vy << 12;
    camera.position.vz = result.vz << 12;
    start.vx = keys[0].lookAt.vx >> 12;
    start.vy = keys[0].lookAt.vy >> 12;
    start.vz = keys[0].lookAt.vz >> 12;
    end.vx = keys[1].lookAt.vx >> 12;
    end.vy = keys[1].lookAt.vy >> 12;
    end.vz = keys[1].lookAt.vz >> 12;
    c.vs_effects_easeWideVectorByStep(@ptrCast(&start), @ptrCast(&end), v.g.vs_effects_cameraMotionDuration().*, v.g.vs_effects_cameraMotionFrame().*, @ptrCast(&result));
    camera.lookAt.vx = result.vx << 12;
    camera.lookAt.vy = result.vy << 12;
    camera.lookAt.vz = result.vz << 12;
    camera.roll = c.vs_effects_interpolateCameraCosine(keys[0].roll, keys[1].roll, v.g.vs_effects_cameraMotionDuration().*, v.g.vs_effects_cameraMotionFrame().*);
    camera.farClip = c.vs_effects_interpolateCameraCosine(keys[0].farClip, keys[1].farClip, v.g.vs_effects_cameraMotionDuration().*, v.g.vs_effects_cameraMotionFrame().*);
    camera.nearClip = c.vs_effects_interpolateCameraCosine(keys[0].nearClip, keys[1].nearClip, v.g.vs_effects_cameraMotionDuration().*, v.g.vs_effects_cameraMotionFrame().*);
}
