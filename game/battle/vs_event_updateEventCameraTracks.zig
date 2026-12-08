//! The event camera's frame update (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const psx = @import("common").psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// vs_event_camera, read again for every statement as the C does (its stores and calls may change it).
fn camera() *v.vs_event_CameraState {
    return v.g.vs_event_camera().*.?;
}

/// orig: vs_event_updateEventCameraTracks (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Each point targets the other's current position, then the look-at and eye moves step
/// (vs_event_updateEventCameraTrack), the roll and capturedScreenRoll (vs_event_updateEventAngleTween), the projection and clip ramps
/// (vs_event_updateEventLensTween) and vs_event_updateEventCameraShake.
pub fn vs_event_updateEventCameraTracks() callconv(.c) void {
    camera().eye.target.vx = camera().lookAt.current.vx;
    camera().eye.target.vy = camera().lookAt.current.vy;
    camera().eye.target.vz = camera().lookAt.current.vz;
    camera().lookAt.target.vx = camera().eye.current.vx;
    camera().lookAt.target.vy = camera().eye.current.vy;
    camera().lookAt.target.vz = camera().eye.current.vz;
    var cam = camera();
    c.vs_event_updateEventCameraTrack(psx.cptr(c.vs_event_CameraTrack, &cam.lookAt), psx.cptr(c.vs_event_CameraTrack, &cam.eye));
    cam = camera();
    c.vs_event_updateEventCameraTrack(psx.cptr(c.vs_event_CameraTrack, &cam.eye), psx.cptr(c.vs_event_CameraTrack, &cam.lookAt));
    c.vs_event_updateEventAngleTween(psx.cptr(c.vs_event_AngleTween, &camera().cameraRoll));
    c.vs_event_updateEventAngleTween(psx.cptr(c.vs_event_AngleTween, &camera().capturedScreenRoll));
    c.vs_event_updateEventLensTween(psx.cptr(c.vs_event_LensTween, &camera().projectionDistance));
    c.vs_event_updateEventLensTween(psx.cptr(c.vs_event_LensTween, &camera().nearClip));
    c.vs_event_updateEventLensTween(psx.cptr(c.vs_event_LensTween, &camera().farClip));
    c.vs_event_updateEventCameraShake();
}
