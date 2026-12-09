//! An effect-script opcode: vs_effects_emitParticleEvent on a register byte (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_emitRegisterParticles (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// vs_effects_emitParticleEvent(script, registers[next byte], 0, 0, NULL); returns 1.
pub fn vs_effects_emitRegisterParticles(script: ?*v.vs_effects_EffectInstance) callconv(.c) c_int {
    const s = script.?;
    const index = c.vs_effects_readScriptByte(@ptrCast(s));
    c.vs_effects_emitParticleEvent(@ptrCast(s), psx.at(&s.registers, index).*, 0, 0, null); // the byte index can pass registers's 4 (the C does not check)
    return 1;
}
