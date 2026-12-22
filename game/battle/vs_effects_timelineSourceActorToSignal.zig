//! An effect-script opcode: vs_effects_signalActorEffectAnimation on a kind-4 target (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_timelineSourceActorToSignal (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// If the script's unk0 target is of kind 4, vs_effects_signalActorEffectAnimation on its id's low byte.
pub fn vs_effects_timelineSourceActorToSignal(script: ?*v.vs_effects_EffectInstance) callconv(.c) void {
    const s = script.?;
    if (s.context.source.type == 4) {
        c.vs_effects_signalActorEffectAnimation(@as(c_int, psx.conv(u8, s.context.source.value.actor.actorWord)));
    }
}
