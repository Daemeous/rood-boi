//! Builds a scaled rotation matrix in the targeting workspace from three scale bytes and an angle (pc/src/game/BATTLE/BATTLE.PRG/573B8.c).
const native_math = @import("c_boot_sdk");
const common = @import("common");
const sphere_workspace = @import("target_sphere_workspace.zig");
const psx = common.psx;
const gte = common.gte;
const v = @import("views_573B8");
const c = @import("c_573B8");

/// orig: vs_battle_buildSphereVolumeTransform (pc/src/game/BATTLE/BATTLE.PRG/573B8.c)
/// Builds the rotation for `angle`, applies the per-axis scale bytes to it, and returns the transposed matrix in the targeting workspace.
pub fn vs_battle_buildSphereVolumeTransform(scale: [*c]u8, angle: c_int) callconv(.c) ?*v.MATRIX {
    const work = sphere_workspace.get();
    var angles = v.SVECTOR{ .vx = psx.conv(i16, -%(@as(c_int, scale[3]) << 4)), .vy = psx.conv(i16, angle), .vz = 0, .pad = 0 };
    var rotation: v.MATRIX = undefined;
    _ = native_math.vs_core_mathRotationYXZ(psx.cptr(native_math.SVECTOR, &angles), @ptrCast(&rotation));

    var rows: [3]v.SVECTOR = undefined;
    for (0..3) |axis| {
        var basis = v.SVECTOR{ .vx = 0, .vy = 0, .vz = 0, .pad = 0 };
        const value = psx.conv(i16, @as(c_int, scale[axis]) << 5);
        switch (axis) {
            0 => basis.vx = value,
            1 => basis.vy = value,
            2 => basis.vz = value,
            else => unreachable,
        }
        gte.applyMatrixSV(&rows[axis], &rotation, &basis);
    }

    for (rows, 0..) |row, axis| {
        work.scaled.m[0][axis] = row.vx;
        work.scaled.m[1][axis] = row.vy;
        work.scaled.m[2][axis] = row.vz;
    }
    return &work.scaled;
}
