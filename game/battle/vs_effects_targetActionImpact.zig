//! An effect-script opcode: vs_battle_applyActionTargetEffects on a target (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_targetActionImpact (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// vs_battle_applyActionTargetEffects(id low byte, NULL) for a kind-4 unk18 target, else vs_battle_applyActionTargetEffects(its unk6, its data).
pub fn vs_effects_targetActionImpact(script: ?*v.vs_effects_EffectInstance) callconv(.c) void {
    const s = script.?;
    if (s.context.target.type == 4) {
        c.vs_battle_applyActionTargetEffects(@as(c_int, psx.conv(u8, s.context.target.value.actor.actorWord)), null);
    } else {
        c.vs_battle_applyActionTargetEffects(s.context.target.value.position.pad, @ptrCast(&s.context.target.value));
    }
}
