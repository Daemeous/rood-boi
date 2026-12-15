//! Plays a sound for an actor record, panned and voiced from the actor's sound
//! values (pc/src/game/BATTLE/BATTLE.PRG/44F14.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_44F14");
const c = @import("c_44F14");

/// The vector's x and y as the one word the pan routine takes (`*(int*)&soundPosition`): x low, y high.
fn soundPositionXy(p: *const v.SVECTOR) c_int {
    return @bitCast([2]i16{ p.vx, p.vy });
}

/// orig: vs_audio_playActorModelSound (pc/src/game/BATTLE/BATTLE.PRG/44F14.c)
/// Plays sound `kind` at the record's position: panned, with the actor's sound overrides applied.
pub fn vs_audio_playActorModelSound(arg0: ?*v.vs_actors_ModelInstance, arg1: c_int) callconv(.c) void {
    const rec = arg0.?;
    const kind: c_int = arg1;

    if (@as(c_int, rec.position.vy) >= 0xBB8) return;

    const actor = psx.at(v.g.vs_actors_actorRecords(), rec.slot).*.?;

    var sp0: c_int = undefined;
    var sp1: c_int = undefined;
    if (actor.actorSoundOverride.sfxOverride.mode == 2) {
        sp0 = 0x80;
        sp1 = 0;
    } else {
        // The original tested the bits word at byte 8 against 0x3F9F00 == 0x8000: soundEnabled set and the animation, culled and
        // movement states and the motion lock clear.
        const inst = &actor.instance;
        if (psx.getBits(inst, "actionAnimationState") != 0 or
            psx.getBits(inst, "isCulled") != 0 or
            psx.getBits(inst, "soundEnabled") == 0 or
            psx.getBits(inst, "movementMode") != 0 or
            psx.getBits(inst, "locomotionState") != 0 or
            psx.getBits(inst, "motionLocked") != 0)
        {
            _ = c.vs_actors_targetPoint(@as(c_int, rec.slot), 0xFF, @ptrCast(&actor.soundPosition), 0);
        }

        const temp = c.vs_main_computeSfxPan(soundPositionXy(&actor.soundPosition), @as(c_int, actor.soundPosition.vz));
        sp0 = temp >> 16;
        if (actor.actorSoundOverride.sfxOverride.pan != 0) {
            sp0 = @as(c_int, actor.actorSoundOverride.sfxOverride.pan);
        }

        sp1 = temp & 0xFFFF;
        if (actor.actorSoundOverride.sfxOverride.volume != 0) {
            sp1 = @as(c_int, actor.actorSoundOverride.sfxOverride.volume);
        }
    }

    // ROOD_PC: every actor sound asked for, heard or not, counted for the smokes (RPC sfx "actors", pc/src/dev_rpc.c).
    c.pc_actor_sfx_played(rec.slot, kind, @intFromBool(sp1 != 0));
    if (sp1 == 0) return;

    // The model's sound bank: akaoOffset bytes from the model's own address, as the file stores it.
    const model = psx.get(rec.model).?;
    const model_bytes: [*]align(4) u8 = @ptrCast(model);
    const akao: [*c]c_uint = @ptrCast(@alignCast(model_bytes + model.akaoOffset));

    if (kind == 8) {
        _ = c.vs_audio_playRandomActorImpactSound(@ptrCast(akao), sp0, sp1);
    } else if (kind == 4) {
        c.vs_audio_playBankSfx(0x7E, akao, psx.conv(c_uint, @rem(common.nextRandom15(), 4) +% 4), sp0, sp1);
    } else {
        c.vs_audio_playBankSfx(0x180, akao, psx.conv(c_uint, kind), sp0, sp1);
    }
}
