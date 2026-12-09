//! Per-tick easing of a value pair toward its targets (pc/src/game/BATTLE/BATTLE.PRG/44F14.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_44F14");

/// orig: vs_actors_stepSoundTransition (pc/src/game/BATTLE/BATTLE.PRG/44F14.c)
/// Moves the eased pair toward its targets by a share of the tick speed and counts its timer down.
pub fn vs_actors_stepSoundTransition(arg0: ?*v.D_800F4538_t) callconv(.c) void {
    const s = arg0.?;
    const temp_state: c_int = s.actorSoundOverride.sfxOverride.mode;
    if (temp_state != 1 or s.actorSoundOverride.sfxOverride.duration == 0) return;

    var var_a2: c_int = @divTrunc(v.g.vs_gametime_tickspeed().*, 2);
    if (@as(c_int, s.actorSoundOverride.sfxOverride.duration) < var_a2) {
        var_a2 = @as(c_int, s.actorSoundOverride.sfxOverride.duration);
    }

    var temp_v1: c_int = @as(c_int, s.actorSoundOverrideTarget.sfxOverride.volume) -% @as(c_int, s.actorSoundOverride.sfxOverride.volume);
    if (temp_v1 != 0) {
        temp_v1 *%= var_a2;
        const v0: c_int = @divTrunc(temp_v1, @as(c_int, s.actorSoundOverride.sfxOverride.duration));
        s.actorSoundOverride.sfxOverride.volume = psx.conv(u8, @as(c_int, s.actorSoundOverride.sfxOverride.volume) +% v0);
    }

    temp_v1 = @as(c_int, s.actorSoundOverrideTarget.sfxOverride.pan) -% @as(c_int, s.actorSoundOverride.sfxOverride.pan);
    if (temp_v1 != 0) {
        temp_v1 *%= var_a2;
        const v0: c_int = @divTrunc(temp_v1, @as(c_int, s.actorSoundOverride.sfxOverride.duration));
        s.actorSoundOverride.sfxOverride.pan = psx.conv(u8, @as(c_int, s.actorSoundOverride.sfxOverride.pan) +% v0);
    }

    s.actorSoundOverride.sfxOverride.duration = psx.conv(u8, @as(c_int, s.actorSoundOverride.sfxOverride.duration) -% var_a2);
}
