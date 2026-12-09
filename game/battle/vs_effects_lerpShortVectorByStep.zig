//! Linear interpolation between two SVECTORs by step / steps (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_lerpShortVectorByStep (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// vs_effects_lerpShortVectorQ13 (the per-axis lerp) from `from` to `to` by step * 8192 / steps into `out`.
pub fn vs_effects_lerpShortVectorByStep(from: ?*v.SVECTOR, to: ?*v.SVECTOR, steps: c_int, step: c_int, out: ?*v.SVECTOR) callconv(.c) void {
    c.vs_effects_lerpShortVectorQ13(@ptrCast(from), @ptrCast(to), @divTrunc(step *% (4096 * 2), steps), @ptrCast(out));
}
