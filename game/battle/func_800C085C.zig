//! Builds a scaled rotation matrix in the scratchpad from three scale bytes and an angle (pc/src/game/BATTLE/BATTLE.PRG/573B8.c).
const native_math = @import("c_boot_sdk");
const common = @import("common");
const pad = @import("common").pad;
const psx = common.psx;
const gte = common.gte;
const v = @import("views_573B8");
const c = @import("c_573B8");

/// orig: func_800C085C (pc/src/game/BATTLE/BATTLE.PRG/573B8.c)
/// Builds the rotation for `angle`, applies the per-axis scale bytes to it, and returns the transposed matrix in the scratchpad.
pub fn func_800C085C(scale: [*c]u8, angle: c_int) callconv(.c) ?*v.MATRIX {
    const scratch: [*]i16 = pad.many(i16, 0x350);
    const rotation: *v.MATRIX = pad.at(v.MATRIX, 0x330);

    scratch[0] = psx.conv(i16, -%(@as(c_int, scale[3]) << 4));
    scratch[1] = psx.conv(i16, angle);
    scratch[2] = 0;
    _ = native_math.vs_core_mathRotationYXZ(
        psx.cptr(native_math.SVECTOR, @as(*v.SVECTOR, @ptrCast(scratch))),
        @ptrCast(rotation),
    );

    var axis: usize = 0;
    while (axis < 3) : (axis += 1) {
        const value = scale[axis];
        var component: usize = 0;
        while (component < 3) : (component += 1) {
            scratch[component] = if (axis == component)
                psx.conv(i16, @as(c_int, value) << 5)
            else
                0;
        }
        gte.applyMatrixSV(@as(*v.SVECTOR, @ptrCast(&scratch[8 + axis * 4])), rotation, @as(*v.SVECTOR, @ptrCast(scratch)));
    }

    // Transpose in place: the output rows at scratch[8..19] are read and the
    // first nine entries written, in the C's order.
    axis = 0;
    while (axis < 3) : (axis += 1) {
        var component: usize = 0;
        while (component < 3) : (component += 1) {
            scratch[axis * 3 + component] = scratch[8 + component * 4 + axis];
        }
    }

    return pad.at(v.MATRIX, 0x350);
}
