//! Copies the five colour-curve entries of the current block-5 record for a
//! curve set (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const v = @import("views_5BF94");

/// orig: vs_effects_applyColorPresetTable (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Writes the R, G and B curve bytes of the five curve entries selected for `arg0`'s curve set.
pub fn vs_effects_applyColorPresetTable(arg0: ?*v.vs_effects_EffectInstance) callconv(.c) c_int {
    var i: usize = 0;
    while (i < 5) : (i += 1) {
        const dst = psx.at(
            &psx.get(v.g.vs_effects_package().*.?.block5Data).?.definitions,
            v.g.vs_effects_particleColorPresetTable()[arg0.?.context.target.colorPreset][i][3],
        );
        dst.rCurve = v.g.vs_effects_particleColorPresetTable()[arg0.?.context.target.colorPreset][i][0];
        dst.gCurve = v.g.vs_effects_particleColorPresetTable()[arg0.?.context.target.colorPreset][i][1];
        dst.bCurve = v.g.vs_effects_particleColorPresetTable()[arg0.?.context.target.colorPreset][i][2];
    }
    return 1;
}
