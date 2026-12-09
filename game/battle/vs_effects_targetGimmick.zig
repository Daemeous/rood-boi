//! An effect-script opcode: vs_field_applyUnlockEffectToRoomObject on a kind-5 target (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_targetGimmick (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// If the script's unk18 target is of kind 5, vs_field_applyUnlockEffectToRoomObject on its data.
pub fn vs_effects_targetGimmick(script: ?*v.vs_effects_EffectInstance) callconv(.c) void {
    const s = script.?;
    if (s.context.target.type == 5) {
        c.vs_field_applyUnlockEffectToRoomObject(@ptrCast(&s.context.target.value));
    }
}
