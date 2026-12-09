//! Sends battle effect 20 to vs_effects_beginSecondaryEffects with a zeroed request (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const std = @import("std");
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_effects_spawnAbilityLearnedEffect (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Requests effect 20 from vs_effects_beginSecondaryEffects with the fields the C sets; the rest of the request is zero.
pub fn vs_effects_spawnAbilityLearnedEffect() callconv(.c) void {
    var sp10: v.func_800CF0E8_t = std.mem.zeroes(v.func_800CF0E8_t);

    sp10.effectId = 20;
    sp10.count = 1;
    sp10.sourceType = 5;
    sp10.firstTargetType = 4;
    sp10.otherCount = 0;
    sp10.firstTargetValueLow.u8[0] = 0;
    sp10.firstTargetValueHigh.u8[0] = 0xFD;
    _ = c.vs_effects_beginSecondaryEffects(psx.cptr(c.func_800CF0E8_t, &sp10), 0);
}
