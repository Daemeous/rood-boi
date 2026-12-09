//! An effect-script opcode: a camera move to look at an entry (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_focusCameraOnEffectTransform (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Both keyframes from the current camera, keyframe 1 looking at transforms[index]'s translation, over `frames` (0 means 1): vs_effects_setEffectCameraTransitionMode(2).
pub fn vs_effects_focusCameraOnEffectTransform(script: ?*v.vs_effects_EffectInstance, index: u8, frames_arg: u8) callconv(.c) void {
    const s = script.?;
    var frames = frames_arg;
    const keys = v.g.vs_effects_cameraMotionEnds();
    c.vs_effects_captureEffectCamera(@ptrCast(&keys[0]));
    c.vs_effects_captureEffectCamera(@ptrCast(&keys[1]));
    const entry = psx.at(&s.transforms, index); // transforms[16]: the index is not checked
    keys[1].lookAt.vx = entry.world.t[0] *% 4096;
    keys[1].lookAt.vy = entry.world.t[1] *% 4096;
    keys[1].lookAt.vz = entry.world.t[2] *% 4096;
    v.g.vs_effects_cameraMotionFrame().* = 0;
    if (frames == 0) {
        frames = 1;
    }
    v.g.vs_effects_cameraMotionDuration().* = frames;
    c.vs_effects_setEffectCameraTransitionMode(2);
}
