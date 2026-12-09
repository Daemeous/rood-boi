//! Clears byte frame of a battle state record and decrements its 16-bit counter queueDelay (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const psx = @import("common").psx;
const v = @import("views_2842C");

/// orig: vs_battle_advanceFloatingLabelQueue (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Zeroes the record's frame byte and decrements its queueDelay counter.
pub fn vs_battle_advanceFloatingLabelQueue(arg0: ?*v.D_800F1BAC_t) callconv(.c) void {
    const s = arg0.?;
    s.frame = 0;
    s.queueDelay = psx.conv(i16, @as(c_int, s.queueDelay) -% 1);
}
