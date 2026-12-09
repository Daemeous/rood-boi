//! Builds a battle rotation block from a transform's values and its GTE rotation matrix (pc/src/game/BATTLE/BATTLE.PRG/58578.c).
const gte = @import("common").gte;
const common = @import("common");
const psx = common.psx;
const v = @import("views_58578");
const c = @import("c_58578");

/// orig: vs_battle_buildTargetVolumeTestTransform (pc/src/game/BATTLE/BATTLE.PRG/58578.c)
/// Copies the transform's vector and scale terms into the rotation block, then builds its matrix with RotMatrix_gte.
pub fn vs_battle_buildTargetVolumeTestTransform(arg0: ?*v.func_800C1564_t, arg1: ?*v.func_800C0FA8_t2, arg2: ?*v.MATRIX) callconv(.c) void {
    const src = arg0.?;
    const dst = arg1.?;

    var i: c_int = 0;
    while (i < 3) : (i +%= 1) {
        const k: usize = @intCast(i);
        dst.origin[k] = psx.at(&src.position.vx, i).*;
        dst.inverseExtents[k] = psx.conv(i16, @divTrunc(@as(c_int, 0x8000), @as(c_int, src.scale.values[k])));
    }

    dst.transformInput.vx = psx.conv(i16, @as(c_int, src.scale.values[3]) *% 0x10);
    dst.transformInput.vy = psx.conv(i16, -%@as(c_int, src.angle));
    dst.transformInput.vz = 0;

    const mat: [*c]c.MATRIX = if (arg2) |m| psx.cptr(c.MATRIX, m) else null;
    gte.rotationXYZ(&dst.transformInput, mat);
}
