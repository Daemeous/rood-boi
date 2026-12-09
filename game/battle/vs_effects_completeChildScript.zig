//! Battle list helper: decrements the 5-bit count of the previous entry (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");

/// orig: vs_effects_completeChildScript (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Steps the previous entry's `childCount` count down by one (wrapping 0 to 31) and returns 1.
pub fn vs_effects_completeChildScript(arg0: ?*v.vs_effects_EffectInstance) callconv(.c) c_int {
    if (psx.get(arg0.?.previous)) |previous| {
        // --childCount on a u5 bitfield: promoted to int, decremented, truncated to 5 bits.
        const count = psx.getBits(previous, "childCount");
        psx.setBits(previous, "childCount", psx.conv(u5, @as(c_int, count) -% 1));
    }
    return 1;
}
