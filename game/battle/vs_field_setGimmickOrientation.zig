//! Sets a battle object's material and rotation matrix (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const objectInfo = @import("gimmick_object_info.zig").objectInfo;
const native_math = @import("c_boot_sdk");
const common = @import("common");
const pad = @import("common").pad;
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

// The rotation fields of the C gimmick instance, starting at rotationTicks.
const GimmickRotation = extern struct {
    rotationTicks: i16,
    mode: i16,
    positionX: i16,
    positionY: i16,
    positionZ: i16,
    positionPad: i16,
    rotationX: i16,
    rotationY: u16,
    rotationZ: u16,

    comptime {
        const Instance = v.D_800F45E0_t;
        const start = @offsetOf(Instance, "rotationTicks");
        if (@offsetOf(@This(), "rotationX") != @offsetOf(Instance, "rotationX") - start or
            @offsetOf(@This(), "rotationY") != @offsetOf(Instance, "rotationY") - start or
            @offsetOf(@This(), "rotationZ") != @offsetOf(Instance, "rotationZWord") - start)
            @compileError("gimmick rotation must match the shared instance");
    }
};

/// orig: vs_field_setGimmickOrientation (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Stores a material index in object `index`, builds its rotation matrix from the material's angles, and clears its state; -1 if the object is absent or its actor is 2 or more.
pub fn vs_field_setGimmickOrientation(index: c_int, material: c_int) callconv(.c) c_int {
    const obj: *v.D_800F45E0_t = psx.at(v.g.vs_field_gimmickInstances(), index).* orelse return -1;
    if (objectInfo(obj).flags.objectId >= 2) return -1;

    objectInfo(obj).material = psx.conv(u8, material);
    const m: c_int = material *% 4;
    const scratch: *v.D_1F80035C_t = pad.xform(v.D_1F80035C_t);
    const table = v.g.vs_field_gimmickOrientationRotations();
    scratch.rotationAngles.vx = psx.conv(i16, @as(c_int, psx.at(table, m).*) *% 1024);
    scratch.rotationAngles.vy = psx.conv(i16, @as(c_int, psx.at(table, m +% 1).*) *% 1024);
    scratch.rotationAngles.vz = psx.conv(i16, @as(c_int, psx.at(table, m +% 2).*) *% 1024);
    _ = native_math.vs_core_mathRotationYXZ(@ptrCast(&scratch.rotationAngles), @ptrCast(&obj.modelData.transform.bones[4]));
    const rotation: *GimmickRotation = @ptrCast(&obj.rotationTicks);
    rotation.rotationTicks = 0;
    rotation.rotationX = 0;
    rotation.rotationY = 0;
    rotation.rotationZ = 0;
    return 0;
}
