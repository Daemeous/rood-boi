//! Samples a curve for an entry when its flag is set, else returns the stored value (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_cameraShakePhaseStep (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Returns the curve sample for the entry when its stepUsesCurve flag is set, else its stepCurve value.
pub fn vs_effects_cameraShakePhaseStep(arg0: ?*v.D_800F54B8_t) callconv(.c) u8 {
    const entry = arg0.?;
    const value: c_int = if (psx.getBits(entry, "stepUsesCurve") != 0)
        c.vs_battle_sampleCurve(@as(c_int, entry.stepCurve), @as(c_int, entry.phase))
    else
        @as(c_int, entry.stepCurve);
    return psx.conv(u8, value);
}
