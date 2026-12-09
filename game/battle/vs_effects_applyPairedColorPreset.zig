//! Copies the R, G and B curves of the selected colour curve into the two
//! entries of the block 5 data (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");

/// orig: vs_effects_applyPairedColorPreset (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Writes the R, G and B curves of the current curve kind into both block 5 entries.
pub fn vs_effects_applyPairedColorPreset(arg0: ?*v.vs_effects_EffectInstance) callconv(.c) c_int {
    var i: usize = 0;
    while (i < 2) : (i += 1) {
        const dst = psx.at(&psx.get(v.g.vs_effects_package().*.?.block5Data).?.definitions, i);
        const kind: usize = @as(usize, arg0.?.context.target.colorPreset);
        const curve = v.g.vs_effects_pairedParticleColorPresets();
        dst.rCurve = curve[kind][i][0];
        dst.gCurve = curve[kind][i][1];
        dst.bCurve = curve[kind][i][2];
    }

    return 1;
}
