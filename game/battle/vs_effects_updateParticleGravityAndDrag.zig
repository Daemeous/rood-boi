//! Interpolates a block-9 vector and a curve value from the file's block 9, then passes both on
//! (pc/src/game/BATTLE/BATTLE.PRG/6F014.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_6F014");
const c = @import("c_6F014");

/// orig: vs_effects_updateParticleGravityAndDrag (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Lerps a block-9 vector and computes a curve value from block 9, then hands both to the next steps.
pub fn vs_effects_updateParticleGravityAndDrag() callconv(.c) void {
    var sp10: v.VECTOR = undefined;
    var sp20: c_int = undefined;
    // ROOD_PC: the pad is zeroed (vs_effects_setParticleGravity copies the whole VECTOR).
    sp10.pad = 0;

    const block9 = psx.get(v.g.vs_effects_package().*.?.block9Data).?;
    c.vs_battle_lerpVector(@ptrCast(&block9.gravityRange), v.g.vs_effects_curveSamples()[block9.gravityCurve], @ptrCast(&sp10));
    sp20 = c.vs_core_mathInterpolateShortPairQ7(@ptrCast(&block9.dragRange), v.g.vs_effects_curveSamples()[block9.dragCurve]);
    c.vs_effects_setParticleGravity(@ptrCast(&sp10));
    c.vs_effects_setParticleDrag(@ptrCast(&sp20));
}
