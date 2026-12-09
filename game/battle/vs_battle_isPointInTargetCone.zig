//! Tests a point against an actor's circle in the actor's frame (pc/src/game/BATTLE/BATTLE.PRG/58578.c).
const psx = @import("common").psx;
const gte = @import("common").gte;
const v = @import("views_58578");
const c = @import("c_58578");

/// orig: vs_battle_isPointInTargetCone (pc/src/game/BATTLE/BATTLE.PRG/58578.c)
/// Returns 1 when the point arg1 (less the actor's offset, raised by arg2 when nonzero) lies inside the actor's circle, else 0.
pub fn vs_battle_isPointInTargetCone(arg0: ?*v.func_800C1564_t, arg1: [*c]c_ushort, arg2: c_int) callconv(.c) c_int {
    var work: v.func_800C0FA8_t2 = undefined;
    var matrix: v.MATRIX = undefined;

    _ = c.vs_battle_buildTargetVolumeTestTransform(@ptrCast(arg0), @ptrCast(&work), @ptrCast(&matrix));

    for (0..3) |i| {
        const diff: c_int = @as(c_int, arg1[i]) -% @as(c_int, psx.conv(u16, work.origin[i]));
        const dst: *i16 = switch (i) {
            0 => &work.transformInput.vx,
            1 => &work.transformInput.vy,
            else => &work.transformInput.vz,
        };
        dst.* = psx.conv(i16, diff);
    }

    gte.applyMatrixSV(&work.localPoint, &matrix, &work.transformInput);

    const flags: *v.func_800C1564_flags = &arg0.?.scale.flags;
    const unk1: c_int = @as(c_int, psx.getBits(flags, "unk1"));

    if (arg2 != 0) {
        work.localPoint.vy = psx.conv(i16, @as(c_int, work.localPoint.vy) -% (unk1 << 5));
    }

    const negVy: c_int = @as(c_int, psx.conv(u16, -%@as(c_int, work.localPoint.vy)));
    if (!(negVy > (unk1 << 5))) {
        const num: c_int = -%((@as(c_int, work.localPoint.vy) << 16) >> 13);
        const divisor: c_int = @divTrunc(num, unk1);
        const temp1: c_int = (@as(c_int, work.localPoint.vx) *% @as(c_int, work.inverseExtents[0])) >> 12;
        const temp2: c_int = (@as(c_int, work.localPoint.vz) *% @as(c_int, work.inverseExtents[2])) >> 12;
        const radius: c_int = 0x100 -% divisor;

        if ((temp1 *% temp1 +% temp2 *% temp2) < (radius *% radius)) {
            return 1;
        }
    }
    return 0;
}
