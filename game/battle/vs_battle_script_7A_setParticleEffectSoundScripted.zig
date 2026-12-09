//! Acquires or releases the flag at vs_event_isAmbientSoundSuspended for a caller's request byte (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const psx = @import("common").psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_battle_script_7A_setParticleEffectSoundScripted (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// While arg0[1] is set, takes the flag at vs_event_isAmbientSoundSuspended and, if taken, saves the id from vs_field_setWeatherAmbientSound(-1) in vs_event_suspendedAmbientSoundId; when clear, releases it.
pub fn vs_battle_script_7A_setParticleEffectSoundScripted(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    if (arg0[1] != 0) {
        if (v.g.vs_event_isAmbientSoundSuspended().* != 0) return 0;
        // The flag is a byte: the returned value is truncated and the stored byte is what is tested next.
        v.g.vs_event_isAmbientSoundSuspended().* = psx.conv(u8, c.vs_field_isRoomAudioSequenceAbsent());
        if (v.g.vs_event_isAmbientSoundSuspended().* != 0) {
            v.g.vs_event_suspendedAmbientSoundId().* = psx.conv(i16, c.vs_field_setWeatherAmbientSound(-1));
        }
    } else if (v.g.vs_event_isAmbientSoundSuspended().* != 0) {
        _ = c.vs_field_setWeatherAmbientSound(@as(c_int, v.g.vs_event_suspendedAmbientSoundId().*));
        v.g.vs_event_isAmbientSoundSuspended().* = 0;
    }
    return 0;
}
