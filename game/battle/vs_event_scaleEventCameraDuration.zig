//! Camera look-at and eye tween steps (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const psx = @import("common").psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_event_scaleEventCameraDuration (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Steps the camera look-at point (arg0 0) or eye (other nonzero); arg0 2 steps both and averages their durations.
pub fn vs_event_scaleEventCameraDuration(arg0: c_short) callconv(.c) void {
    const base = v.g.vs_event_camera().*.?;
    const temp_s0: *v.vs_event_CameraTrack = &base.lookAt;
    const temp_s1: *v.vs_event_CameraTrack = &base.eye;

    if (arg0 == 2) {
        c.vs_event_scaleEventCameraTrackDuration(psx.cptr(c.vs_event_CameraTrack, temp_s0));
        c.vs_event_scaleEventCameraTrackDuration(psx.cptr(c.vs_event_CameraTrack, temp_s1));
        // two u8 durations: the sum is at most 510.
        const averaged: u8 = psx.conv(u8, (@as(c_int, temp_s0.duration) + @as(c_int, temp_s1.duration)) >> 1);
        temp_s0.duration = averaged;
        temp_s1.duration = averaged;
        return;
    }

    const var_a0: *v.vs_event_CameraTrack = if (arg0 != 0) temp_s1 else temp_s0;
    c.vs_event_scaleEventCameraTrackDuration(psx.cptr(c.vs_event_CameraTrack, var_a0));
}
