//! An effect-script opcode: func_8006CDB8 on a kind-4 target (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_timelineSourceActorToSignal (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// If the script's unk0 target is of kind 4, func_8006CDB8 on its id's low byte.
pub fn vs_effects_timelineSourceActorToSignal(script: ?*v.vs_effects_EffectInstance) callconv(.c) void {
    const s = script.?;
    if (s.context.source.type == 4) {
        c.func_8006CDB8(@as(c_int, psx.conv(u8, s.context.source.value.actor.actorWord)));
    }
}
