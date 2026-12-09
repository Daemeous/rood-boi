//! Builds a moving part's matrix each frame: rotate, translate and scale from lerped
//! parameters, or clear the translation (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const gte = @import("common").gte;
const psx = @import("common").psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_buildAnimatedLocalTransform (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Lerps a part's rotation, translation and scale into its matrix when arg0.flags bit 0 is set; otherwise resets the matrix and zeroes its translation.
pub fn vs_effects_buildAnimatedLocalTransform(arg0: ?*v.func_800D0B30_t, arg1: ?*v.SVECTOR, arg2: ?*v.func_800D0B30_t2) callconv(.c) void {
    const desc = arg0.?;
    const work = arg2.?;

    if ((desc.flags & 1) != 0) {
        const vec = arg1.?; // the C touches arg1 on this path only
        c.vs_battle_lerpSvector(@ptrCast(&desc.rotationRange), v.g.vs_effects_curveSamples()[desc.rotationCurve], psx.cptr(c.SVECTOR, &work.rotationOffset));
        vec.vx = psx.conv(i16, @as(c_int, vec.vx) +% work.rotationOffset.vx);
        vec.vy = psx.conv(i16, @as(c_int, vec.vy) +% work.rotationOffset.vy);
        vec.vz = psx.conv(i16, @as(c_int, vec.vz) +% work.rotationOffset.vz);
        gte.rotationXYZ(vec, &work.local);
        c.vs_battle_lerpVector(@ptrCast(&desc.translationRange), v.g.vs_effects_curveSamples()[desc.translationCurve], psx.cptr(c.VECTOR, &work.translation));
        const translation = &work.translation;
        work.local.t = .{ translation.vx, translation.vy, translation.vz };
        c.vs_battle_lerpVector(@ptrCast(&desc.scaleRange), v.g.vs_effects_curveSamples()[desc.scaleCurve], psx.cptr(c.VECTOR, &work.scale));
        gte.scaleRotationColumns(psx.cptr(c.MATRIX, &work.local), psx.cptr(c.VECTOR, &work.scale));
        return;
    }

    _ = c.vs_core_mathIdentityRotation(@ptrCast(&work.local));
    work.local.t[2] = 0;
    work.local.t[1] = 0;
    work.local.t[0] = 0;
}
