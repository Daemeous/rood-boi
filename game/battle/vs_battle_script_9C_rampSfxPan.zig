//! Calls vs_audio_fadeSfxPan with a vs_event_sfxSourceIds entry and three script bytes (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_battle_script_9C_rampSfxPan (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Calls vs_audio_fadeSfxPan with vs_event_sfxSourceIds indexed by the script's second byte and the next three bytes; returns 0.
pub fn vs_battle_script_9C_rampSfxPan(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    c.vs_audio_fadeSfxPan(v.g.vs_event_sfxSourceIds()[arg0[1]], @as(c_int, arg0[2]), @as(c_int, arg0[3]), arg0[4]);
    return 0;
}
