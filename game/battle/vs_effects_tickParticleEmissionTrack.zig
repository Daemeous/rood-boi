//! An effect command: a timed vs_effects_emitParticleEvent call (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_tickParticleEmissionTrack (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// From the command's frame on: vs_effects_sampleAllEffectCurves(curveFrame), vs_effects_emitParticleEvent with the entry's fields, curveFrame + 1; keyTimer counts down unless the script is paused (unk1 bit 0); the next command at 0.
pub fn vs_effects_tickParticleEmissionTrack(script: ?*v.vs_effects_EffectInstance, cmd_arg: ?*v.func_800D5780_t) callconv(.c) c_int {
    const s = script.?;
    const cmd = cmd_arg.?;
    const e: [*]v.func_800D57FC_t = @ptrCast(psx.get(cmd.keys).?);
    var ret: c_int = 1;
    const key: c_int = psx.getBits(psx.at(e, cmd.keyIndex), "unk0_0");
    const cur: c_int = psx.get(s.context.timeline).?.frame;
    if (cur < key) {
        return ret;
    }
    c.vs_effects_sampleAllEffectCurves(cmd.curveFrame);
    const entry = psx.at(e, cmd.keyIndex);
    c.vs_effects_emitParticleEvent(@ptrCast(s), psx.getBits(entry, "unk0_20"), psx.getBits(entry, "unk0_26"), psx.getBits(entry, "unk0_16"), null);
    cmd.curveFrame +%= 1;
    if ((psx.get(s.context.timeline).?.flags & 1) == 0) {
        cmd.keyTimer -%= 1;
    }
    if (cmd.keyTimer == 0) {
        ret = c.vs_effects_advanceTimelineKey(@ptrCast(cmd));
        cmd.curveFrame = 0;
    }
    return ret;
}
