//! Writes the camera yaw's cos and sin to the scratchpad as a 2x2 rotation and stores the yaw in vs_battle_targetSphere (pc/src/game/BATTLE/BATTLE.PRG/58578.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const pad = @import("common").pad;
const psx = common.psx;
const v = @import("views_58578");
const c = @import("c_58578");

/// orig: func_800C282C (pc/src/game/BATTLE/BATTLE.PRG/58578.c)
/// Syncs the camera angles, writes the yaw's rotation matrix terms to the scratchpad, stores the yaw in vs_battle_targetSphere and returns the scratchpad block.
pub fn func_800C282C() callconv(.c) ?*anyopaque {
    var camera: v._sphericalCamera = undefined;
    const p: [*]i16 = pad.many(i16, 0x350);
    _ = c.vs_battle_syncCameraAnglesFromPosition(psx.cptr(c._sphericalCamera, &camera));
    const yaw: c_int = camera.values.yaw;
    const cosYaw: c_int = fixed_angle.cosineQ12(yaw);
    const sinYaw: c_int = fixed_angle.sineQ12(yaw);
    p[0] = psx.conv(i16, cosYaw);
    p[2] = psx.conv(i16, sinYaw);
    p[8] = psx.conv(i16, -%sinYaw);
    p[10] = psx.conv(i16, cosYaw);
    v.g.vs_battle_targetSphere().*.?.unk22 = psx.conv(i16, yaw);
    return pad.at(u8, 0x350);
}
