//! Camera setting defaults: a bit for each camera field still at its default (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const v = @import("views_4A0A8");

/// orig: vs_event_eventCameraCompletionMask (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Returns a bit for each camera setting that is at its default value.
pub fn vs_event_eventCameraCompletionMask() callconv(.c) c_int {
    const d = v.g.vs_event_camera().*.?;
    var temp: c_int = @intFromBool(d.lookAt.mode == 0xF);
    if (d.eye.mode == 0xF) temp |= 2;
    if (d.cameraRoll.durationFrames == 0) temp |= 4;
    if (d.projectionDistance.durationFrames == 0) temp |= 8;
    if (d.nearClip.durationFrames == 0) temp |= 0x10;
    if (d.farClip.durationFrames == 0) temp |= 0x20;
    if (d.screenEffectTween.durationFrames == 0) temp |= 0x40;
    if (@as(c_int, d.shakeOscillatorA.reserved0b) + @as(c_int, d.shakeOscillatorB.reserved0b) == 0) temp |= 0x80;
    return temp;
}
