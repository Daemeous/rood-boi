//! Battle-unit helper that copies a table entry into a record's slot 3 when the selector is below 4 (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const v = @import("views_5BF94");

/// orig: vs_effects_loadActionVariantRegister (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Copies the table entry selected by the global index into `arg0.registers[3]` when the index is below 4; always returns 1.
pub fn vs_effects_loadActionVariantRegister(arg0: ?*v.vs_effects_EffectInstance) callconv(.c) c_int {
    const index: u8 = v.g.vs_effects_actionVariant().*;
    if (@as(c_int, index) < 4) {
        arg0.?.registers[3] = v.g.vs_effects_actionVariantValues()[@as(usize, index)];
    }
    return 1;
}
