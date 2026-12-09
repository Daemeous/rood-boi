//! Requests effect 54 (a damage number) (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const std = @import("std");
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_makeBoneTrailRequest (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// vs_effects_beginSecondaryEffects of a zeroed effect-54 request with the four values packed into its second argument.
pub fn vs_effects_makeBoneTrailRequest(arg0: c_int, arg1: c_int, arg2: c_int, arg3: c_int) callconv(.c) void {
    var request = std.mem.zeroes(v.func_800CF0E8_t); // the ROOD_PC branch zeroes the request
    request.effectId = 54;
    request.count = 1;
    request.sourceType = 5;
    request.firstTargetType = 5;
    request.sourceValueLow.s16 = 0;
    request.sourceValueHigh.s16 = 0;
    request.sourcePositionZ = 0;
    request.firstTargetValueLow.u16 = 0;
    request.firstTargetValueHigh.u16 = 0;
    request.firstTargetPositionZ = 0;
    request.otherCount = 0;
    _ = c.vs_effects_beginSecondaryEffects(@ptrCast(&request), (arg0 & 0xFF) | ((arg1 & 0xFF) << 8) | ((arg2 & 0xF) << 0x10) | ((arg3 & 0xF) << 0x14) | @as(c_int, @bitCast(@as(c_uint, 0xFF000000))));
}
