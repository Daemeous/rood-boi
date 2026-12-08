//! Syncs the spherical camera's yaw, pitch and distance to the scratchpad camera position
//! (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const fixed_angle = @import("common").fixed_angle;
const native_math = @import("c_boot_sdk");
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_syncCameraAnglesFromPosition (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Derives the view direction from the camera position and look-at point, stores the angles in the scratchpad, and fills the spherical camera when given.
pub fn syncCameraAnglesFromPosition(camera: ?*v._sphericalCamera) callconv(.c) c_int {
    const view = v.g.vs_view();

    var toCamera: v.VECTOR = undefined;
    var toCameraNorm: v.VECTOR = undefined;

    toCamera.vx = @divTrunc(view.camera.position.vx -% view.camera.lookAt.vx, 4096);
    toCamera.vz = @divTrunc(view.camera.position.vz -% view.camera.lookAt.vz, 4096);
    toCamera.vy = @divTrunc(view.camera.position.vy -% view.camera.lookAt.vy, 4096);

    _ = native_math.vs_core_mathNormalizeVectorQ12(@ptrCast(&toCamera), @ptrCast(&toCameraNorm));

    var yaw: c_int = fixed_angle.atan2Angle(toCameraNorm.vx, toCameraNorm.vz);
    yaw = @rem(yaw +% 4096, 4096);
    view.camera.angles.vy = yaw;

    const horiz: c_int = @divTrunc(toCameraNorm.vx *% toCameraNorm.vx, 4096) +%
        @divTrunc(toCameraNorm.vz *% toCameraNorm.vz, 4096);
    const pitch: c_int = fixed_angle.atan2Angle(toCameraNorm.vy, native_math.vs_core_mathSqrtQ12(horiz));
    view.camera.angles.vx = pitch;

    if (camera) |sph| {
        sph.values.yaw = yaw;
        sph.values.pitch = pitch;
        if (toCamera.vx != 0) {
            sph.values.distance = @divTrunc(toCamera.vx *% 4096, toCameraNorm.vx);
        } else if (toCamera.vz != 0) {
            sph.values.distance = @divTrunc(toCamera.vz *% 4096, toCameraNorm.vz);
        } else {
            sph.values.distance = 4096 / 4;
        }
    }
    return yaw;
}
