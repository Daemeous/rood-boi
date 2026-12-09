//! Battle script opcode: calls vs_audio_fadeSfxPitch with a table entry and three script bytes (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const psx = @import("common").psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_battle_script_9B_rampSfxPitch (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Calls vs_audio_fadeSfxPitch with a table entry and three script bytes; returns 0.
pub fn vs_battle_script_9B_rampSfxPitch(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    c.vs_audio_fadeSfxPitch(
        v.g.vs_event_sfxSourceIds()[@as(usize, arg0[1])],
        @as(c_int, arg0[2]),
        @as(c_int, psx.conv(i8, arg0[3])),
        arg0[4],
    );
    return 0;
}
