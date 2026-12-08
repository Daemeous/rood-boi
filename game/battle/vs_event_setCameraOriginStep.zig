//! Camera step bookkeeping: on the 0x2000 step the eye and look-at points advance by their step vector (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_event_setCameraOriginStep (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Advances the camera's eye and look-at points on a change to step 0x2000, then records the step.
pub fn vs_event_setCameraOriginStep(arg0: c_ushort) callconv(.c) void {
    const cam = v.g.vs_event_camera().*.?;
    if (arg0 == 0x2000) {
        if (cam.originActorId != arg0) {
            _ = c._vectorAdd(
                psx.cptr(c.VECTOR, &cam.eye.current),
                psx.cptr(c.VECTOR, &cam.eye.current),
                psx.cptr(c.VECTOR, &cam.originOffset),
            );
            _ = c._vectorAdd(
                psx.cptr(c.VECTOR, &cam.lookAt.current),
                psx.cptr(c.VECTOR, &cam.lookAt.current),
                psx.cptr(c.VECTOR, &cam.originOffset),
            );
        }
    }
    cam.originActorId = arg0;
    c.vs_event_updateEventCameraOrigin();
}
