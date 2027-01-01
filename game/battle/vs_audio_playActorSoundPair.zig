//! Plays the sound effect for a source actor, with its pan, and an optional second copy (pc/src/game/BATTLE/BATTLE.PRG/44F14.c).
const psx = @import("common").psx;
const v = @import("views_44F14");
const c = @import("c_44F14");
/// ROOD_PC: the pan and volume heard, by the view the player sees (pc/src/actor_prepare.c).
extern fn pc_actor_sound_heard(slot: c_int) c_int;

/// orig: vs_audio_playActorSoundPair (pc/src/game/BATTLE/BATTLE.PRG/44F14.c)
/// Plays sound `sfx` for `owner`'s slot, panned by its position, and `altSfx` too when nonzero.
pub fn vs_audio_playActorSoundPair(arg0: ?*v.D_800F4538_t, arg1: c_int, arg2: c_int) callconv(.c) void {
    // Array index is unchecked: the C indexes vs_actors_actorRecords by a u8.
    const temp: *v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), @as(c_uint, arg0.?.instance.slot)).*.?;
    var sp10: [2]c_int = undefined;

    if (temp.actorSoundOverride.sfxOverride.mode == 2) {
        sp10[0] = 0x80;
        sp10[1] = 0;
    } else {
        if (psx.getBits(&temp.instance, "actionAnimationState") != 0 or
            psx.getBits(&temp.instance, "isCulled") != 0 or
            psx.getBits(&temp.instance, "soundEnabled") == 0 or
            psx.getBits(&temp.instance, "movementMode") != 0 or
            psx.getBits(&temp.instance, "locomotionState") != 0 or
            psx.getBits(&temp.instance, "motionLocked") != 0)
        {
            _ = c.vs_actors_targetPoint(@as(c_int, arg0.?.instance.slot), @as(c_int, 0xFF), @ptrCast(&temp.soundPosition), @as(c_int, 0));
        }

        const temp_v0: c_int = pc_actor_sound_heard(@as(c_int, arg0.?.instance.slot));
        sp10[0] = temp_v0 >> 16;

        if (temp.actorSoundOverride.sfxOverride.pan != 0) {
            sp10[0] = @as(c_int, temp.actorSoundOverride.sfxOverride.pan);
        }

        sp10[1] = temp_v0 & 0xFFFF;

        if (temp.actorSoundOverride.sfxOverride.volume != 0) {
            sp10[1] = @as(c_int, temp.actorSoundOverride.sfxOverride.volume);
        }
    }

    if (sp10[1] != 0) {
        c.vs_main_playSfx(@as(c_int, 0x7E), @as(c_long, arg1), sp10[0], sp10[1]);
        if (arg2 != 0) {
            c.vs_main_playSfx(@as(c_int, 0x7E), @as(c_long, arg2), sp10[0], sp10[1]);
        }
    }
}
