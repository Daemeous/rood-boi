//! Battle wrapper that forwards to vs_effects_reportDiagnosticCode with argument 0x1E (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_reportInvalidInstruction (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Calls vs_effects_reportDiagnosticCode(0x1E) and returns its result; the argument is unused.
pub fn vs_effects_reportInvalidInstruction(_: ?*v.vs_effects_EffectInstance) callconv(.c) c_int {
    return c.vs_effects_reportDiagnosticCode(0x1E);
}
