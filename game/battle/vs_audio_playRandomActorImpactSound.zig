//! Battle helper that forwards to vs_audio_playBankSfx with a random offset (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const c = @import("c_146C");

/// orig: vs_audio_playRandomActorImpactSound (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Calls vs_audio_playBankSfx with id 0x7E, the given pointer and arg1/arg2, and a random count of 8..10.
pub fn vs_audio_playRandomActorImpactSound(arg0: [*c]c_uint, arg1: c_int, arg2: c_int) callconv(.c) void {
    const rand: c_int = c.vs_main_getRand(3) +% 8;
    // ROOD_PC: volume 0 (in the game's range, out of the drawn view's): the number is drawn and nothing plays.
    if (arg2 != 0) c.vs_audio_playBankSfx(0x7E, arg0, psx.conv(c_uint, rand), arg1, arg2);
}
