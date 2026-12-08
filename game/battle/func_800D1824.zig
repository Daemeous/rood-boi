//! Eased interpolation between two VECTORs by a cosine of step / steps (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const fixed_angle = @import("common").fixed_angle;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: func_800D1824 (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// func_800D17A8 (the per-axis lerp) from `from` to `to` by 4096 - rcos(step * 2048 / steps) into `out`.
pub fn func_800D1824(from: ?*v.VECTOR, to: ?*v.VECTOR, steps: c_int, step: c_int, out: ?*v.VECTOR) callconv(.c) void {
    c.func_800D17A8(@ptrCast(from), @ptrCast(to), 4096 -% fixed_angle.cosineQ12(@divTrunc(@divTrunc(step *% 4096, 2), steps)), @ptrCast(out));
}
