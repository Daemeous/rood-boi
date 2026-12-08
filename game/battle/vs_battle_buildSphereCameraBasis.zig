//! Writes the camera yaw's cos and sin to the scratchpad as a 2x2 rotation and stores the yaw in vs_battle_targetSphere (pc/src/game/BATTLE/BATTLE.PRG/58578.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const psx = common.psx;
const v = @import("views_58578");
const c = @import("c_58578");

const sphere_workspace = @import("target_sphere_workspace.zig");

/// orig: vs_battle_buildSphereCameraBasis (pc/src/game/BATTLE/BATTLE.PRG/58578.c)
/// Syncs the camera angles, writes the yaw's rotation matrix terms to the scratchpad, stores the yaw in vs_battle_targetSphere and returns the scratchpad block.
pub fn vs_battle_buildSphereCameraBasis() callconv(.c) ?*anyopaque {
    const camera_basis = &sphere_workspace.get().cameraBasis;
    var camera: v._sphericalCamera = undefined;
    _ = c.vs_battle_syncCameraAnglesFromPosition(psx.cptr(c._sphericalCamera, &camera));
    const yaw: c_int = camera.values.yaw;
    const cosYaw: c_int = fixed_angle.cosineQ12(yaw);
    const sinYaw: c_int = fixed_angle.sineQ12(yaw);
    camera_basis[0][0] = psx.conv(i16, cosYaw);
    camera_basis[0][2] = psx.conv(i16, sinYaw);
    camera_basis[2][0] = psx.conv(i16, -%sinYaw);
    camera_basis[2][2] = psx.conv(i16, cosYaw);
    v.g.vs_battle_targetSphere().*.?.cameraYaw = psx.conv(i16, yaw);
    return camera_basis;
}
