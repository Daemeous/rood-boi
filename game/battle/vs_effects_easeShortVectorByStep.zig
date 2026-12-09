//! Eased interpolation between two SVECTORs by a cosine of step / steps (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const fixed_angle = @import("common").fixed_angle;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_easeShortVectorByStep (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// vs_effects_lerpShortVectorQ13 (the per-axis lerp) from `from` to `to` by 4096 - rcos(step * 2048 / steps) into `out`.
pub fn vs_effects_easeShortVectorByStep(from: ?*v.SVECTOR, to: ?*v.SVECTOR, steps: c_int, step: c_int, out: ?*v.SVECTOR) callconv(.c) void {
    c.vs_effects_lerpShortVectorQ13(@ptrCast(from), @ptrCast(to), 4096 -% fixed_angle.cosineQ12(@divTrunc(@divTrunc(step *% 4096, 2), steps)), @ptrCast(out));
}
